#include "ssh_client.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace openus {
namespace {
constexpr size_t chunk_size = 256 * 1024;
using SftpHandle = std::unique_ptr<LIBSSH2_SFTP_HANDLE, decltype(&libssh2_sftp_close_handle)>;
} // namespace
void SshClient::files() {
    sftp = libssh2_sftp_init(session);
    if (!sftp)
        throw std::runtime_error(error("SFTP недоступен на сервере"));
}
void SshClient::sftp_check(int rc, const std::string &message) {
    if (rc < 0)
        throw std::runtime_error(message + " (SFTP " +
                                 std::to_string(libssh2_sftp_last_error(sftp)) + ")");
}
std::string SshClient::canonical(const std::string &path) {
    std::array<char, 4096> buf{};
    int n = libssh2_sftp_realpath(sftp, path.c_str(), buf.data(), buf.size());
    sftp_check(n, "Не удалось открыть путь");
    return std::string(buf.data(), n);
}
Reply SshClient::rpc(const json &args, const std::string &bytes) {
    const auto op = args.at("op").get<std::string>();
    if (op == "list")
        return list_directory(args);
    if (op == "mkdir") {
        auto path = checked_path(args);
        sftp_check(libssh2_sftp_mkdir(sftp, path.c_str(), 0755), "Не удалось создать каталог");
    } else if (op == "rename") {
        auto path = checked_path(args), target = checked_path(args, "target");
        sftp_check(
            libssh2_sftp_rename_ex(sftp, path.data(), path.size(), target.data(), target.size(), 0),
            "Не удалось переместить файл (возможно, имя уже занято)");
    } else if (op == "remove") {
        auto path = checked_path(args);
        int rc = args.value("directory", false) ? libssh2_sftp_rmdir(sftp, path.c_str())
                                                : libssh2_sftp_unlink(sftp, path.c_str());
        sftp_check(rc, "Не удалось удалить (каталог должен быть пустым)");
    } else if (op == "read") {
        return read_file(args);
    } else if (op == "upload-begin") {
        return begin_upload(args);
    } else if (op == "upload-write" || op == "upload-finish" || op == "upload-cancel") {
        return update_upload(args, bytes);
    } else
        throw std::runtime_error("Неизвестная операция SFTP");
    return {200, {{"ok", true}}};
}

Reply SshClient::list_directory(const json &args) {
    auto path = canonical(checked_path(args));
    SftpHandle dir(libssh2_sftp_opendir(sftp, path.c_str()), libssh2_sftp_close_handle);
    if (!dir)
        throw std::runtime_error("Нет доступа к каталогу");
    json entries = json::array();
    std::array<char, 4096> name{};
    LIBSSH2_SFTP_ATTRIBUTES attr{};
    int n;
    while ((n = libssh2_sftp_readdir(dir.get(), name.data(), name.size(), &attr)) > 0) {
        std::string filename(name.data(), n);
        if (filename == "." || filename == "..")
            continue;
        if (entries.size() >= 20000) {
            throw std::runtime_error("В каталоге больше 20 000 файлов");
        }
        bool directory =
            (attr.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) && LIBSSH2_SFTP_S_ISDIR(attr.permissions);
        bool link =
            (attr.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) && LIBSSH2_SFTP_S_ISLNK(attr.permissions);
        if (link) {
            LIBSSH2_SFTP_ATTRIBUTES target{};
            auto fullpath = path + (path == "/" ? "" : "/") + filename;
            if (libssh2_sftp_stat(sftp, fullpath.c_str(), &target) == 0) {
                directory = (target.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) &&
                            LIBSSH2_SFTP_S_ISDIR(target.permissions);
                attr.filesize = target.filesize;
            }
        }
        entries.push_back({{"name", filename},
                           {"directory", directory},
                           {"symlink", link},
                           {"size", attr.filesize},
                           {"modified", attr.mtime},
                           {"permissions", attr.permissions}});
    }
    sftp_check(n, "Не удалось прочитать каталог");
    return {200, {{"path", path}, {"entries", entries}}};
}

Reply SshClient::read_file(const json &args) {
    auto path = checked_path(args);
    SftpHandle handle(libssh2_sftp_open(sftp, path.c_str(), LIBSSH2_FXF_READ, 0),
                      libssh2_sftp_close_handle);
    if (!handle)
        throw std::runtime_error("Не удалось открыть файл");
    libssh2_sftp_seek64(handle.get(), args.value("offset", uint64_t(0)));
    std::string data(std::min(args.value("length", chunk_size), chunk_size), '\0');
    size_t total = 0;
    while (total < data.size()) {
        auto n = libssh2_sftp_read(handle.get(), data.data() + total, data.size() - total);
        if (n < 0) {
            throw std::runtime_error("Ошибка чтения файла");
        }
        if (n == 0)
            break;
        total += n;
    }
    data.resize(total);
    return {200, json::object(), std::move(data), true};
}

Reply SshClient::begin_upload(const json &args) {
    if (uploads.size() >= 4)
        throw std::runtime_error("Дождитесь завершения загрузок");
    auto path = checked_path(args);
    auto size = args.at("size").get<uint64_t>();
    auto upload_id = args.value("upload", random_id());
    if (upload_id.empty() || upload_id.size() > 80 ||
        upload_id.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") !=
            std::string::npos ||
        uploads.count(upload_id))
        throw std::runtime_error("Некорректный идентификатор загрузки");
    LIBSSH2_SFTP_ATTRIBUTES attr{};
    auto stat = libssh2_sftp_stat(sftp, path.c_str(), &attr);
    if (stat == 0)
        throw std::runtime_error("Файл с таким именем уже существует");
    auto temporary = path + ".openus-" + upload_id + ".part";
    auto *handle = libssh2_sftp_open(
        sftp, temporary.c_str(), LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_EXCL, 0644);
    if (!handle)
        throw std::runtime_error("Не удалось создать файл. Проверьте права");
    uploads.emplace(upload_id, Upload{handle, temporary, path, 0, size});
    return {200, {{"upload", upload_id}}};
}

Reply SshClient::update_upload(const json &args, const std::string &bytes) {
    const auto op = args.at("op").get<std::string>();

    auto found = uploads.find(args.at("upload").get<std::string>());
    if (found == uploads.end()) {
        if (op == "upload-cancel")
            return {200, {{"ok", true}}};
        throw std::runtime_error("Загрузка не найдена");
    }
    auto &upload = found->second;
    if (op == "upload-write") {
        if (bytes.size() > chunk_size || args.at("offset").get<uint64_t>() != upload.written ||
            upload.written + bytes.size() > upload.size)
            throw std::runtime_error("Неверный размер или порядок частей файла");
        size_t offset = 0;
        while (offset < bytes.size()) {
            auto n =
                libssh2_sftp_write(upload.handle, bytes.data() + offset, bytes.size() - offset);
            if (n <= 0)
                throw std::runtime_error("Не удалось записать файл");
            offset += n;
            upload.written += n;
        }
    } else {
        if (op == "upload-finish" && upload.written != upload.size)
            throw std::runtime_error("Файл передан не полностью");
        int close_rc = libssh2_sftp_close(upload.handle);
        auto temporary = upload.temporary, target = upload.target;
        uploads.erase(found);
        if (op == "upload-cancel" || close_rc < 0) {
            libssh2_sftp_unlink(sftp, temporary.c_str());
            if (close_rc < 0)
                throw std::runtime_error("Не удалось завершить запись файла");
        } else {
            int rc = libssh2_sftp_rename_ex(sftp, temporary.data(), temporary.size(), target.data(),
                                            target.size(), 0);
            if (rc < 0)
                libssh2_sftp_unlink(sftp, temporary.c_str());
            sftp_check(rc, "Не удалось сохранить файл (возможно, имя уже занято)");
        }
    }

    return {200, {{"ok", true}}};
}
} // namespace openus

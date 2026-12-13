#include "known_hosts.hpp"
#include <fstream>
#include <sys/stat.h>

namespace openus {
KnownHosts::KnownHosts(std::filesystem::path path) : path_(std::move(path)) {
    if (std::filesystem::exists(path_)) {
        std::ifstream input(path_);
        input >> hosts_;
        if (!hosts_.is_object())
            throw std::runtime_error("Некорректный файл доверенных серверов");
    }
}
int KnownHosts::check(const std::string &host, const std::string &fingerprint) {
    std::lock_guard lock(mutex_);
    if (!hosts_.contains(host))
        return 0;
    return hosts_[host] == fingerprint ? 1 : -1;
}
void KnownHosts::trust(const std::string &host, const std::string &fingerprint) {
    std::lock_guard lock(mutex_);
    if (hosts_.contains(host) && hosts_[host] != fingerprint)
        throw std::runtime_error("Ключ сервера изменился");
    std::filesystem::create_directories(path_.parent_path());
    chmod(path_.parent_path().c_str(), 0700);
    auto updated = hosts_;
    updated[host] = fingerprint;
    auto temporary = path_.string() + ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        if (!output)
            throw std::runtime_error("Не удалось сохранить доверенный ключ");
        chmod(temporary.c_str(), 0600);
        output << updated.dump(2);
        output.flush();
        if (!output)
            throw std::runtime_error("Не удалось сохранить доверенный ключ");
    }
    std::filesystem::rename(temporary, path_);
    hosts_ = std::move(updated);
}
} // namespace openus

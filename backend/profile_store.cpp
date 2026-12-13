#include "profile_store.hpp"
#include "host_os.hpp"
#include <cstdlib>
#include <sys/stat.h>

namespace openus {
namespace {
void execute(sqlite3 *database, const char *sql) {
    if (sqlite3_exec(database, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error("Не удалось обновить базу профилей");
}

class Statement {
  public:
    Statement(sqlite3 *database, const char *sql) {
        if (sqlite3_prepare_v2(database, sql, -1, &statement_, nullptr) != SQLITE_OK)
            throw std::runtime_error("Не удалось открыть базу профилей");
    }
    ~Statement() {
        sqlite3_finalize(statement_);
    }
    Statement(const Statement &) = delete;
    Statement &operator=(const Statement &) = delete;
    void text(int index, const std::string &value) {
        if (sqlite3_bind_text(statement_, index, value.data(), value.size(), SQLITE_TRANSIENT) !=
            SQLITE_OK)
            throw std::runtime_error("Не удалось подготовить профиль");
    }
    void number(int index, int value) {
        sqlite3_bind_int(statement_, index, value);
    }
    bool step() {
        int result = sqlite3_step(statement_);
        if (result == SQLITE_ROW)
            return true;
        if (result == SQLITE_DONE)
            return false;
        throw std::runtime_error("Не удалось сохранить изменения профилей");
    }
    json profile() const {
        auto text = [&](int column) {
            const auto *value = sqlite3_column_text(statement_, column);
            return value ? std::string(reinterpret_cast<const char *>(value)) : std::string();
        };
        return {{"id", text(0)},
                {"name", text(1)},
                {"host", text(2)},
                {"port", sqlite3_column_int(statement_, 3)},
                {"username", text(4)},
                {"auth", text(5)},
                {"hasCredentials", sqlite3_column_int(statement_, 6) != 0},
                {"os", text(7)}};
    }

  private:
    sqlite3_stmt *statement_ = nullptr;
};

json validated_profile(const json &input) {
    json profile;
    profile["id"] = input.value("id", random_id());
    const auto id = profile["id"].get<std::string>();
    if (id.empty() || id.size() > 80 ||
        id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") !=
            std::string::npos)
        throw std::runtime_error("Некорректный идентификатор профиля");
    for (const auto *key : {"name", "host", "username"}) {
        const auto text = input.at(key).get<std::string>();
        if (text.empty() || text.size() > 255 || text.find('\0') != std::string::npos)
            throw std::runtime_error("Заполните название, адрес и пользователя");
        if (std::string(key) != "name" && text.find_first_of(" \t\r\n") != std::string::npos)
            throw std::runtime_error("В адресе и имени пользователя не должно быть пробелов");
        profile[key] = text;
    }
    int port = input.value("port", 22);
    if (port < 1 || port > 65535)
        throw std::runtime_error("Порт должен быть от 1 до 65535");
    const auto auth = input.value("auth", "password");
    if (auth != "password" && auth != "key")
        throw std::runtime_error("Выберите пароль или SSH-ключ");
    profile["port"] = port;
    profile["auth"] = auth;
    return profile;
}

json validated_credentials(const json &input, const std::string &auth) {
    if (auth == "password") {
        auto password = input.at("password").get<std::string>();
        if (password.size() > 8192 || password.find('\0') != std::string::npos)
            throw std::runtime_error("Некорректный пароль");
        return {{"password", std::move(password)}};
    }
    auto key = input.at("privateKey").get<std::string>();
    auto passphrase = input.value("passphrase", "");
    if (key.empty() || key.size() > 128 * 1024 || key.find("PRIVATE KEY-----") == std::string::npos)
        throw std::runtime_error("Выберите приватный ключ OpenSSH или PEM до 128 КБ");
    if (passphrase.size() > 8192 || passphrase.find('\0') != std::string::npos)
        throw std::runtime_error("Некорректный пароль ключа");
    return {{"privateKey", std::move(key)}, {"passphrase", std::move(passphrase)}};
}

void write_profile(sqlite3 *database, const json &profile, bool import = false) {
    const char *sql =
        import ? "INSERT OR IGNORE INTO profiles(id,name,host,port,username,auth,has_credentials,os) "
                 "VALUES(?,?,?,?,?,?,?,?)"
               : "INSERT INTO profiles(id,name,host,port,username,auth,has_credentials,os) "
                 "VALUES(?,?,?,?,?,?,?,?) "
                 "ON CONFLICT(id) DO UPDATE SET "
                 "name=excluded.name,host=excluded.host,port=excluded.port,"
                 "username=excluded.username,auth=excluded.auth,has_credentials=excluded.has_"
                 "credentials,os=excluded.os";
    Statement statement(database, sql);
    statement.text(1, profile.at("id"));
    statement.text(2, profile.at("name"));
    statement.text(3, profile.at("host"));
    statement.number(4, profile.at("port"));
    statement.text(5, profile.at("username"));
    statement.text(6, profile.at("auth"));
    statement.number(7, profile.value("hasCredentials", false));
    statement.text(8, profile.value("os", "unknown"));
    statement.step();
}
} // namespace

std::filesystem::path default_data_directory() {
#ifndef __APPLE__
    if (const char *path = std::getenv("XDG_DATA_HOME");
        path && std::filesystem::path(path).is_absolute())
        return std::filesystem::path(path) / "openus";
#endif
    const char *home = std::getenv("HOME");
    if (!home || !*home)
        throw std::runtime_error("Задайте OPENUS_DATA_DIR: домашний каталог недоступен");
#ifdef __APPLE__
    return std::filesystem::path(home) / "Library/Application Support/Openus";
#else
    return std::filesystem::path(home) / ".local/share/openus";
#endif
}

ProfileStore::ProfileStore(const std::filesystem::path &directory)
    : secrets_(std::filesystem::absolute(directory).lexically_normal().string()) {
    std::filesystem::create_directories(directory);
    chmod(directory.c_str(), 0700);
    const auto path = directory / "openus.sqlite3";
    if (sqlite3_open_v2(path.c_str(), &database_,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        nullptr) != SQLITE_OK) {
        sqlite3_close(database_);
        database_ = nullptr;
        throw std::runtime_error("Не удалось открыть хранилище профилей");
    }
    chmod(path.c_str(), 0600);
    sqlite3_busy_timeout(database_, 5000);
    try {
        execute(
            database_,
            "PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; BEGIN IMMEDIATE;"
            "CREATE TABLE IF NOT EXISTS profiles("
            "id TEXT PRIMARY KEY NOT NULL,name TEXT NOT NULL,host TEXT NOT NULL,port INTEGER NOT "
            "NULL,"
            "username TEXT NOT NULL,auth TEXT NOT NULL,has_credentials INTEGER NOT NULL DEFAULT 0);");
        bool has_os;
        {
            Statement columns(database_, "SELECT 1 FROM pragma_table_info('profiles') WHERE name='os'");
            has_os = columns.step();
        }
        if (!has_os)
            execute(database_, "ALTER TABLE profiles ADD COLUMN os TEXT NOT NULL DEFAULT 'unknown'");
        execute(database_, "PRAGMA user_version=2; COMMIT;");
    } catch (...) {
        sqlite3_close(database_);
        database_ = nullptr;
        throw;
    }
}
ProfileStore::~ProfileStore() {
    sqlite3_close(database_);
}

std::optional<json> ProfileStore::find(const std::string &id) {
    Statement statement(
        database_,
        "SELECT id,name,host,port,username,auth,has_credentials,os FROM profiles WHERE id=?");
    statement.text(1, id);
    if (!statement.step())
        return std::nullopt;
    return statement.profile();
}
json ProfileStore::list() {
    std::lock_guard lock(mutex_);
    Statement statement(
        database_,
        "SELECT id,name,host,port,username,auth,has_credentials,os FROM profiles ORDER BY rowid");
    json profiles = json::array();
    while (statement.step())
        profiles.push_back(statement.profile());
    return profiles;
}
json ProfileStore::get(const std::string &id) {
    std::lock_guard lock(mutex_);
    auto profile = find(id);
    if (!profile)
        throw ProfileNotFound();
    return *profile;
}

json ProfileStore::save_locked(const json &profile, const std::optional<json> &credentials) {
    auto saved = profile;
    const auto id = profile.at("id").get<std::string>();
    const auto previous = find(id);
    const bool same_host = previous && previous->at("host") == profile.at("host") &&
                           previous->at("port") == profile.at("port");
    saved["os"] = same_host ? previous->value("os", "unknown") : "unknown";
    const bool auth_changed = previous && previous->at("auth") != profile.at("auth");
    const bool change_secret = credentials.has_value() || auth_changed;
    std::optional<json> previous_secret;
    if (change_secret && previous && previous->value("hasCredentials", false))
        previous_secret = secrets_.get(id);
    if (credentials)
        secrets_.put(id, *credentials);
    else if (auth_changed && previous_secret)
        secrets_.remove(id);
    saved["hasCredentials"] = credentials.has_value() || (!auth_changed && previous &&
                                                          previous->value("hasCredentials", false));
    try {
        write_profile(database_, saved);
    } catch (...) {
        if (change_secret) {
            if (previous_secret)
                secrets_.put(id, *previous_secret);
            else
                secrets_.remove(id);
        }
        if (previous_secret)
            wipe_credentials(*previous_secret);
        throw;
    }
    if (previous_secret)
        wipe_credentials(*previous_secret);
    return saved;
}
json ProfileStore::save(const json &input) {
    auto profile = validated_profile(input);
    std::optional<json> credentials;
    if (input.contains("credentials"))
        credentials = validated_credentials(input.at("credentials"), profile.at("auth"));
    std::lock_guard lock(mutex_);
    try {
        auto saved = save_locked(profile, credentials);
        if (credentials)
            wipe_credentials(*credentials);
        return saved;
    } catch (...) {
        if (credentials)
            wipe_credentials(*credentials);
        throw;
    }
}
json ProfileStore::save_credentials(const std::string &id, const json &input) {
    std::lock_guard lock(mutex_);
    auto profile = find(id);
    if (!profile)
        throw ProfileNotFound();
    auto credentials = validated_credentials(input, profile->at("auth"));
    try {
        auto saved = save_locked(*profile, credentials);
        wipe_credentials(credentials);
        return saved;
    } catch (...) {
        wipe_credentials(credentials);
        throw;
    }
}
void ProfileStore::remove(const std::string &id) {
    std::lock_guard lock(mutex_);
    auto profile = find(id);
    if (!profile)
        return;
    std::optional<json> secret;
    if (profile->value("hasCredentials", false)) {
        secret = secrets_.get(id);
        secrets_.remove(id);
    }
    try {
        Statement statement(database_, "DELETE FROM profiles WHERE id=?");
        statement.text(1, id);
        statement.step();
    } catch (...) {
        if (secret) {
            secrets_.put(id, *secret);
            wipe_credentials(*secret);
        }
        throw;
    }
    if (secret)
        wipe_credentials(*secret);
}
json ProfileStore::session_config(const std::string &id) {
    std::lock_guard lock(mutex_);
    auto profile = find(id);
    if (!profile)
        throw ProfileNotFound();
    if (!profile->value("hasCredentials", false))
        throw CredentialsRequired();
    auto secret = secrets_.get(id);
    if (!secret)
        throw CredentialsRequired();
    auto config = *profile;
    config.update(*secret);
    wipe_credentials(*secret);
    return config;
}
bool ProfileStore::update_os(const std::string &id, const std::string &host, int port,
                              const std::string &os) {
    if (!supported_host_os(os))
        return false;
    std::lock_guard lock(mutex_);
    Statement statement(database_, "UPDATE profiles SET os=? WHERE id=? AND host=? AND port=?");
    statement.text(1, os);
    statement.text(2, id);
    statement.text(3, host);
    statement.number(4, port);
    statement.step();
    return sqlite3_changes(database_) != 0;
}
void ProfileStore::import_profiles(const json &input) {
    if (!input.is_array() || input.size() > 1000)
        throw std::runtime_error("Некорректный список профилей");
    json profiles = json::array();
    for (const auto &item : input)
        profiles.push_back(validated_profile(item));
    std::lock_guard lock(mutex_);
    execute(database_, "BEGIN IMMEDIATE");
    try {
        for (const auto &profile : profiles)
            write_profile(database_, profile, true);
        execute(database_, "COMMIT");
    } catch (...) {
        execute(database_, "ROLLBACK");
        throw;
    }
}
} // namespace openus

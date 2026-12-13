#pragma once
#include "common.hpp"
#include "secrets.hpp"
#include <filesystem>
#include <mutex>
#include <optional>
#include <sqlite3.h>

namespace openus {
class ProfileNotFound : public std::runtime_error {
  public:
    ProfileNotFound() : std::runtime_error("Профиль не найден") {}
};
class CredentialsRequired : public std::runtime_error {
  public:
    CredentialsRequired() : std::runtime_error("Введите данные входа заново") {}
};

class ProfileStore {
  public:
    explicit ProfileStore(const std::filesystem::path &directory);
    ~ProfileStore();
    ProfileStore(const ProfileStore &) = delete;
    ProfileStore &operator=(const ProfileStore &) = delete;
    json list();
    json get(const std::string &id);
    json save(const json &input);
    void remove(const std::string &id);
    json save_credentials(const std::string &id, const json &credentials);
    json session_config(const std::string &id);
    bool update_os(const std::string &id, const std::string &host, int port,
                   const std::string &os);
    void import_profiles(const json &profiles);

  private:
    sqlite3 *database_ = nullptr;
    SecretStore secrets_;
    std::mutex mutex_;
    std::optional<json> find(const std::string &id);
    json save_locked(const json &profile, const std::optional<json> &credentials);
};

std::filesystem::path default_data_directory();
} // namespace openus

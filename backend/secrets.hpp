#pragma once
#include "common.hpp"
#include <optional>
#include <stdexcept>

namespace openus {
class SecretStoreError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// Metadata stays in SQLite. Credential JSON is kept by the operating system.
class SecretStore {
  public:
    explicit SecretStore(std::string workspace) : workspace_(std::move(workspace)) {}
    std::optional<json> get(const std::string &profile_id) const;
    void put(const std::string &profile_id, const json &credentials) const;
    void remove(const std::string &profile_id) const;

  private:
    std::string workspace_;
};
} // namespace openus

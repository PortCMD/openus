#pragma once
#include "common.hpp"
#include <filesystem>
#include <mutex>

namespace openus {
class KnownHosts {
    std::filesystem::path path_;
    std::mutex mutex_;
    json hosts_ = json::object();

  public:
    explicit KnownHosts(std::filesystem::path path);
    int check(const std::string &host, const std::string &fingerprint);
    void trust(const std::string &host, const std::string &fingerprint);
};
} // namespace openus

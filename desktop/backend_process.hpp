#pragma once
#include <filesystem>
#include <mutex>
#include <string>
#include <sys/types.h>

namespace openus {
// Owns only the child it spawned. The lifetime pipe also closes it if the UI crashes.
class BackendProcess {
  public:
    BackendProcess(const std::filesystem::path &executable, int port);
    ~BackendProcess();
    BackendProcess(const BackendProcess &) = delete;
    BackendProcess &operator=(const BackendProcess &) = delete;
    bool running();
    const std::string &url() const {
        return url_;
    }
    void stop() noexcept;

  private:
    pid_t pid_ = -1;
    int lifetime_ = -1;
    std::mutex mutex_;
    std::string url_;
};
} // namespace openus

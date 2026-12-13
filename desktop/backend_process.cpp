#include "backend_process.hpp"
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <stdexcept>
#include <sys/wait.h>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <vector>

extern char **environ;

namespace openus {
namespace {
constexpr int ready_descriptor = 198;
constexpr int lifetime_descriptor = 199;

class Pipe {
  public:
    Pipe() {
        if (pipe(descriptors_.data()) != 0)
            throw std::system_error(errno, std::generic_category(), "pipe");
        for (int descriptor : descriptors_) {
            if (fcntl(descriptor, F_SETFD, FD_CLOEXEC) < 0) {
                const int error = errno;
                close(descriptors_[0]);
                close(descriptors_[1]);
                throw std::system_error(error, std::generic_category(), "fcntl");
            }
        }
    }
    ~Pipe() {
        for (int descriptor : descriptors_)
            if (descriptor >= 0)
                close(descriptor);
    }
    int read_end() const {
        return descriptors_[0];
    }
    int write_end() const {
        return descriptors_[1];
    }
    int take_write_end() {
        int value = descriptors_[1];
        descriptors_[1] = -1;
        return value;
    }
    void close_write_end() {
        close(descriptors_[1]);
        descriptors_[1] = -1;
    }

  private:
    std::array<int, 2> descriptors_{};
};

class SpawnActions {
  public:
    SpawnActions() {
        check(posix_spawn_file_actions_init(&actions_));
    }
    ~SpawnActions() {
        posix_spawn_file_actions_destroy(&actions_);
    }
    void close_fd(int descriptor) {
        check(posix_spawn_file_actions_addclose(&actions_, descriptor));
    }
    void duplicate(int from, int to) {
        check(posix_spawn_file_actions_adddup2(&actions_, from, to));
    }
    posix_spawn_file_actions_t *get() {
        return &actions_;
    }

  private:
    posix_spawn_file_actions_t actions_;
    static void check(int error) {
        if (error)
            throw std::system_error(error, std::generic_category(), "posix_spawn");
    }
};

std::string read_startup_message(int descriptor) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    std::string message;
    while (std::chrono::steady_clock::now() < deadline) {
        pollfd event{descriptor, POLLIN | POLLHUP, 0};
        int ready = poll(&event, 1, 100);
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready < 0)
            throw std::system_error(errno, std::generic_category(), "poll");
        if (!ready)
            continue;
        char buffer[512];
        auto count = read(descriptor, buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            break;
        message.append(buffer, count);
        auto newline = message.find('\n');
        if (newline != std::string::npos)
            return message.substr(0, newline);
        if (message.size() > 4096)
            break;
    }
    throw std::runtime_error("Локальный сервер Openus не запустился вовремя");
}
} // namespace

BackendProcess::BackendProcess(const std::filesystem::path &executable, int port) {
    Pipe ready;
    Pipe lifetime;
    SpawnActions actions;
    actions.close_fd(ready.read_end());
    actions.close_fd(lifetime.write_end());
    actions.duplicate(ready.write_end(), ready_descriptor);
    actions.duplicate(lifetime.read_end(), lifetime_descriptor);
    actions.close_fd(ready.write_end());
    actions.close_fd(lifetime.read_end());
    std::vector<std::string> arguments = {executable.string(),
                                          "--server",
                                          "--port",
                                          std::to_string(port),
                                          "--ready-fd",
                                          std::to_string(ready_descriptor),
                                          "--lifetime-fd",
                                          std::to_string(lifetime_descriptor)};
    std::vector<char *> argv;
    for (auto &argument : arguments)
        argv.push_back(argument.data());
    argv.push_back(nullptr);
    int error =
        posix_spawn(&pid_, executable.c_str(), actions.get(), nullptr, argv.data(), environ);
    if (error)
        throw std::system_error(error, std::generic_category(), "Не удалось запустить Openus");
    lifetime_ = lifetime.take_write_end();
    ready.close_write_end();
    try {
        auto message = read_startup_message(ready.read_end());
        if (message.rfind("ERROR ", 0) == 0)
            throw std::runtime_error(message.substr(6));
        int bound_port = 0;
        auto parsed = std::from_chars(message.data(), message.data() + message.size(), bound_port);
        if (parsed.ec != std::errc() || parsed.ptr != message.data() + message.size() ||
            bound_port < 1 || bound_port > 65535)
            throw std::runtime_error("Не удалось определить адрес локального сервера");
        url_ = "http://127.0.0.1:" + std::to_string(bound_port);
    } catch (...) {
        stop();
        throw;
    }
}

BackendProcess::~BackendProcess() {
    stop();
}

bool BackendProcess::running() {
    std::lock_guard lock(mutex_);
    if (pid_ <= 0)
        return false;
    int status;
    auto result = waitpid(pid_, &status, WNOHANG);
    if (result == 0 || (result < 0 && errno == EINTR))
        return true;
    pid_ = -1;
    return false;
}

void BackendProcess::stop() noexcept {
    {
        std::lock_guard lock(mutex_);
        if (lifetime_ >= 0) {
            close(lifetime_);
            lifetime_ = -1;
        }
    }
    // Let the server observe EOF, close sockets and flush its database first.
    for (int attempt = 0; attempt < 30 && running(); ++attempt)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    std::lock_guard lock(mutex_);
    if (pid_ <= 0)
        return;
    kill(pid_, SIGKILL);
    int status;
    while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
    }
    pid_ = -1;
}
} // namespace openus

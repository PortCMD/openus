#pragma once
#include <filesystem>
#include <functional>

namespace openus {
struct ServerOptions {
    int port = 8317;
    std::filesystem::path ui_directory;
    std::filesystem::path data_directory;
    std::function<void(int)> on_started;
    int lifetime_fd = -1;
};
void run_server(const ServerOptions &options);
} // namespace openus

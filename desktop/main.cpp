#include "cli.hpp"
#include "native.hpp"
#include "paths.hpp"
#include "profile_store.hpp"
#include "server.hpp"
#include "window.hpp"
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <iostream>
#include <libssh2.h>
#include <unistd.h>

namespace {
void report_startup(int &descriptor, const std::string &message) {
    if (descriptor < 0)
        return;
    const std::string data = message + "\n";
    size_t written = 0;
    while (written < data.size()) {
        auto count = write(descriptor, data.data() + written, data.size() - written);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            break;
        written += count;
    }
    close(descriptor);
    descriptor = -1;
}
} // namespace
int main(int argc, char **argv) {
    openus::CommandLine command;
    try {
        command = openus::parse_arguments(argc, argv);
        if (command.help) {
            std::cout
                << "Usage: openus [--port PORT]\n"
                   "       openus --server [PORT]\n\n"
                   "Default: native application window, automatically selected localhost port.\n"
                   "--server: HTTP backend only (default port 8317). Port 0 selects a free port.\n"
                   "OPENUS_UI_DIR and OPENUS_DATA_DIR override paths.\n";
            return 0;
        }
        std::signal(SIGPIPE, SIG_IGN);
        const auto executable = openus::executable_path();
        if (!command.server)
            return openus::run_desktop(executable, command.port);
        if (command.lifetime_fd >= 0)
            fcntl(command.lifetime_fd, F_SETFD, FD_CLOEXEC);
        openus::ServerOptions options;
        options.port = command.port;
        options.lifetime_fd = command.lifetime_fd;
        options.ui_directory = openus::ui_directory(executable);
        if (const char *path = std::getenv("OPENUS_DATA_DIR"))
            options.data_directory = path;
        else
            options.data_directory = openus::default_data_directory();
        options.on_started = [&](int port) {
            if (command.ready_fd >= 0)
                report_startup(command.ready_fd, std::to_string(port));
            else
                std::cout << "Openus → http://127.0.0.1:" << port << '\n' << std::flush;
        };
        if (libssh2_init(0))
            throw std::runtime_error("libssh2 initialization failed");
        openus::run_server(options);
        // SSH workers keep their own resources until process teardown.
    } catch (const std::exception &error) {
        report_startup(command.ready_fd, "ERROR " + std::string(error.what()));
        std::cerr << "Openus: " << error.what() << '\n';
        if (!command.server)
            openus::show_app_error(error.what());
        return 1;
    }
}

#include "backend_process.hpp"
#include "cli.hpp"
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

using namespace openus;
namespace {
void expect(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
int port_of(const std::string &url) {
    return std::stoi(url.substr(url.rfind(':') + 1));
}
int connect_to(int port) {
    int descriptor = socket(AF_INET, SOCK_STREAM, 0);
    if (descriptor < 0)
        throw std::runtime_error("socket failed");
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    if (connect(descriptor, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
        close(descriptor);
        return -1;
    }
    return descriptor;
}
void expect_health(int port) {
    int descriptor = connect_to(port);
    expect(descriptor >= 0, "Readiness was reported before the socket was ready");
    timeval timeout{3, 0};
    setsockopt(descriptor, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    const auto request = "GET /api/health HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
                         "\r\nConnection: close\r\n\r\n";
    send(descriptor, request.data(), request.size(), 0);
    std::string response;
    char buffer[2048];
    ssize_t count;
    while ((count = recv(descriptor, buffer, sizeof(buffer), 0)) > 0)
        response.append(buffer, count);
    close(descriptor);
    expect(response.find("200 OK") != std::string::npos &&
               response.find("\"ok\":true") != std::string::npos,
           "Dynamic port was not accepted by the HTTP origin check");
}
} // namespace
int main() {
    char temporary[] = ".deps/desktop-test-XXXXXX";
    if (!mkdtemp(temporary))
        return 1;
    setenv("OPENUS_DATA_DIR", std::filesystem::absolute(temporary).c_str(), 1);
    int result = 0;
    try {
        const auto executable = std::filesystem::canonical("build/openus");
        int port = 0;
        {
            BackendProcess first(executable, 0);
            port = port_of(first.url());
            expect_health(port);
            BackendProcess second(executable, 0);
            expect(port_of(second.url()) != port, "Instances reused the same port");
            expect_health(port_of(second.url()));
            bool rejected = false;
            try {
                BackendProcess conflict(executable, port);
            } catch (const std::exception &) {
                rejected = true;
            }
            expect(rejected, "An occupied port was silently reused");
        }
        int socket = connect_to(port);
        if (socket >= 0)
            close(socket);
        expect(socket < 0, "Backend survived normal owner destruction");

        int channel[2];
        if (pipe(channel) != 0)
            throw std::runtime_error("pipe failed");
        pid_t child = fork();
        if (child == 0) {
            close(channel[0]);
            try {
                BackendProcess backend(executable, 0);
                int port = port_of(backend.url());
                write(channel[1], &port, sizeof(port));
                _exit(0); // Simulate an owner that exits without running destructors.
            } catch (...) {
                _exit(1);
            }
        }
        close(channel[1]);
        expect(child > 0, "fork failed");
        int abandoned_port = 0;
        const auto count = read(channel[0], &abandoned_port, sizeof(abandoned_port));
        close(channel[0]);
        int status = 0;
        while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
        }
        expect(count == sizeof(abandoned_port) && WIFEXITED(status) && WEXITSTATUS(status) == 0,
               "Owner crash fixture failed");
        bool stopped = false;
        for (int attempt = 0; attempt < 40; ++attempt) {
            int descriptor = connect_to(abandoned_port);
            if (descriptor < 0) {
                stopped = true;
                break;
            }
            close(descriptor);
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        expect(stopped, "Backend survived loss of its owner process");
        std::cout << "PASS desktop backend readiness, dynamic ports, collision, normal close and "
                     "owner crash\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    std::filesystem::remove_all(temporary);
    return result;
}

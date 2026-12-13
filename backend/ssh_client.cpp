#include "ssh_client.hpp"
#include "host_os.hpp"
#include <array>
#include <chrono>
#include <poll.h>
#include <stdexcept>

namespace openus {
using namespace std::chrono_literals;
SshClient::~SshClient() {
    if (session)
        libssh2_session_set_blocking(session, 1);
    for (auto &[id, upload] : uploads) {
        libssh2_sftp_close(upload.handle);
        libssh2_sftp_unlink(sftp, upload.temporary.c_str());
    }
    if (channel) {
        libssh2_channel_close(channel);
        libssh2_channel_free(channel);
    }
    if (sftp)
        libssh2_sftp_shutdown(sftp);
    if (session) {
        libssh2_session_disconnect(session, "Openus session closed");
        libssh2_session_free(session);
    }
}
std::string SshClient::error(const std::string &prefix) const {
    char *message = nullptr;
    libssh2_session_last_error(session, &message, nullptr, 0);
    return prefix + (message ? ": " + std::string(message) : "");
}
void SshClient::connect(const std::string &host, int port) {
    asio::ip::tcp::resolver resolver(io);
    asio::steady_timer timer(io, 10s);
    asio::error_code result = asio::error::timed_out;
    timer.async_wait([&](asio::error_code ec) {
        if (!ec) {
            resolver.cancel();
            socket.cancel();
            socket.close();
        }
    });
    resolver.async_resolve(host, std::to_string(port), [&](asio::error_code ec, auto endpoints) {
        if (ec) {
            result = ec;
            timer.cancel();
            return;
        }
        asio::async_connect(socket, endpoints, [&](asio::error_code ec, auto) {
            result = ec;
            timer.cancel();
        });
    });
    io.run();
    if (result)
        throw std::runtime_error("Не удалось подключиться: " + result.message());
    socket.set_option(asio::ip::tcp::no_delay(true));
    session = libssh2_session_init();
    if (!session)
        throw std::runtime_error("Не удалось создать SSH-сессию");
    libssh2_session_set_timeout(session, 10000);
    if (libssh2_session_handshake(session, socket.native_handle()))
        throw std::runtime_error(error("Ошибка SSH handshake"));
}
std::string SshClient::fingerprint() const {
    const char *hash = libssh2_hostkey_hash(session, LIBSSH2_HOSTKEY_HASH_SHA256);
    if (!hash)
        throw std::runtime_error("Сервер не предоставил ключ");
    auto encoded = base64(hash, 32);
    while (!encoded.empty() && encoded.back() == '=')
        encoded.pop_back();
    return "SHA256:" + encoded;
}
void SshClient::authenticate(const json &config) {
    const auto user = config.at("username").get<std::string>();
    int rc;
    if (config.value("auth", "password") == "key") {
        const auto &key = config.at("privateKey").get_ref<const std::string &>();
        const auto phrase = config.value("passphrase", "");
        rc = libssh2_userauth_publickey_frommemory(session, user.data(), user.size(), nullptr, 0,
                                                   key.data(), key.size(),
                                                   phrase.empty() ? nullptr : phrase.c_str());
    } else {
        const auto &password = config.at("password").get_ref<const std::string &>();
        rc = libssh2_userauth_password_ex(session, user.data(), user.size(), password.data(),
                                          password.size(), nullptr);
    }
    if (rc)
        throw AuthenticationError(
            error("Не удалось авторизоваться. Проверьте пользователя и данные входа"));
}
void SshClient::terminal(int cols, int rows) {
    channel = libssh2_channel_open_session(session);
    if (!channel ||
        libssh2_channel_request_pty_ex(channel, "xterm-256color", 14, nullptr, 0, cols, rows, 0,
                                       0) ||
        libssh2_channel_shell(channel))
        throw std::runtime_error(error("Не удалось открыть терминал"));
    libssh2_session_set_blocking(session, 0);
}

std::string SshClient::detect_os() {
    // A separate exec channel keeps the probe out of the user's terminal/history.
    // Restricted SSH accounts may reject it; this must not prevent connecting.
    const auto previous_timeout = libssh2_session_get_timeout(session);
    libssh2_session_set_timeout(session, 1500);
    auto *probe = libssh2_channel_open_session(session);
    std::string release;
    if (probe) {
        const int result = libssh2_channel_exec(
            probe, "cat /etc/os-release 2>/dev/null || cat /usr/lib/os-release 2>/dev/null");
        if (!result) {
            libssh2_channel_handle_extended_data2(probe, LIBSSH2_CHANNEL_EXTENDED_DATA_IGNORE);
            libssh2_session_set_blocking(session, 0);
            const auto deadline = std::chrono::steady_clock::now() + 1500ms;
            std::array<char, 4096> buffer;
            bool complete = false;
            while (std::chrono::steady_clock::now() < deadline && release.size() < 16384) {
                const auto count = libssh2_channel_read(probe, buffer.data(), buffer.size());
                if (count > 0) {
                    release.append(buffer.data(), count);
                    continue;
                }
                if (libssh2_channel_eof(probe)) {
                    complete = true;
                    break;
                }
                if (count < 0 && count != LIBSSH2_ERROR_EAGAIN)
                    break;
                pollfd descriptor{socket.native_handle(), POLLIN, 0};
                poll(&descriptor, 1, 25);
            }
            if (!complete || libssh2_channel_get_exit_status(probe) != 0)
                release.clear();
            libssh2_session_set_blocking(session, 1);
        }
        libssh2_session_set_timeout(session, 250);
        libssh2_channel_free(probe);
    }
    libssh2_session_set_timeout(session, previous_timeout);
    return host_os_from_release(release);
}
} // namespace openus

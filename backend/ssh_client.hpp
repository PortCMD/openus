#pragma once
#include "common.hpp"
#include <asio.hpp>
#include <libssh2.h>
#include <libssh2_sftp.h>
#include <unordered_map>

namespace openus {
class AuthenticationError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};
// Owns one SSH connection and all channels/temporary SFTP uploads on it.
// Session's worker is the only thread allowed to call these methods.
class SshClient {
  public:
    SshClient() = default;
    ~SshClient();
    SshClient(const SshClient &) = delete;
    SshClient &operator=(const SshClient &) = delete;

    void connect(const std::string &host, int port);
    std::string fingerprint() const;
    void authenticate(const json &config);
    std::string detect_os();
    void terminal(int cols, int rows);
    void files();
    Reply rpc(const json &args, const std::string &bytes);
    std::string error(const std::string &prefix) const;
    LIBSSH2_SESSION *native_session() const {
        return session;
    }
    LIBSSH2_CHANNEL *native_channel() const {
        return channel;
    }

  private:
    struct Upload {
        LIBSSH2_SFTP_HANDLE *handle;
        std::string temporary;
        std::string target;
        uint64_t written;
        uint64_t size;
    };
    asio::io_context io;
    asio::ip::tcp::socket socket{io};
    LIBSSH2_SESSION *session = nullptr;
    LIBSSH2_CHANNEL *channel = nullptr;
    LIBSSH2_SFTP *sftp = nullptr;
    std::unordered_map<std::string, Upload> uploads;

    void sftp_check(int result, const std::string &message);
    std::string canonical(const std::string &path);
    Reply list_directory(const json &args);
    Reply read_file(const json &args);
    Reply begin_upload(const json &args);
    Reply update_upload(const json &args, const std::string &bytes);
};
} // namespace openus

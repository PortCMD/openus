#include "session.hpp"
#include "ssh_client.hpp"
#include "profile_store.hpp"
#include <algorithm>
#include <array>

namespace openus {
using namespace std::chrono_literals;
void Session::start(std::shared_ptr<KnownHosts> known, std::shared_ptr<ProfileStore> profiles) {
    std::thread([self = shared_from_this(), settings = std::move(config),
                 known = std::move(known), profiles = std::move(profiles)]() mutable {
        self->run(std::move(settings), *known, *profiles);
    }).detach();
}
void Session::stop() {
    stopped = true;
    ready = false;
    cv_.notify_all();
}
void Session::enqueue(Task task) {
    std::lock_guard lock(mutex_);
    if (stopped || tasks_.size() >= 256 || queued_bytes_ + task.bytes.size() > 2 * 1024 * 1024)
        throw std::runtime_error("Сессия закрыта или очередь заполнена");
    queued_bytes_ += task.bytes.size();
    tasks_.push_back(std::move(task));
    cv_.notify_all();
}
void Session::accept_key(std::string fingerprint) {
    std::lock_guard lock(mutex_);
    accepted_fingerprint_ = std::move(fingerprint);
    cv_.notify_all();
}
void Session::emit(json event) {
    std::lock_guard lock(mutex_);
    event_bytes_ += event.dump(-1, ' ', false, json::error_handler_t::replace).size();
    if (event_bytes_ > 4 * 1024 * 1024) {
        events_.clear();
        event_bytes_ = 0;
        stopped = true;
        events_.push_back(
            {{"type", "error"},
             {"message", "Терминал не успевает принимать данные. Подключитесь снова"}});
        return;
    }
    events_.push_back(std::move(event));
}
bool Session::can_read() {
    std::lock_guard lock(mutex_);
    return event_bytes_ < 1024 * 1024;
}
std::vector<json> Session::drain() {
    std::lock_guard lock(mutex_);
    std::vector<json> result;
    while (!events_.empty()) {
        result.push_back(std::move(events_.front()));
        events_.pop_front();
    }
    event_bytes_ = 0;
    return result;
}
bool Session::verify_host_key(SshClient &ssh, const std::string &host, int port,
                              KnownHosts &known) {
    auto fingerprint = ssh.fingerprint(), identity = host + ":" + std::to_string(port);
    int trusted = known.check(identity, fingerprint);
    if (trusted < 0)
        throw std::runtime_error("Ключ сервера изменился. Соединение остановлено. Проверьте "
                                 "ключ сервера перед изменением known_hosts.json");
    if (!trusted) {
        emit({{"type", "hostkey"}, {"host", identity}, {"fingerprint", fingerprint}});
        std::unique_lock lock(mutex_);
        cv_.wait_for(lock, 120s, [&] { return stopped || !accepted_fingerprint_.empty(); });
        if (stopped) {
            return false;
        }
        if (accepted_fingerprint_ != fingerprint)
            throw std::runtime_error("Ключ сервера не подтверждён");
        lock.unlock();
        known.trust(identity, fingerprint);
    }

    return true;
}

void Session::process_tasks(SshClient &ssh, std::string &pending) {
    const bool is_sftp = kind == "sftp";
    std::deque<Task> tasks;
    {
        std::unique_lock lock(mutex_);
        if (tasks_.empty())
            cv_.wait_for(lock, is_sftp ? 100ms : 8ms);
        tasks.swap(tasks_);
        queued_bytes_ = 0;
    }
    for (auto &task : tasks) {
        try {
            auto op = task.args.at("op").get<std::string>();
            if (is_sftp) {
                if (!task.result)
                    continue;
                task.result->set_value(ssh.rpc(task.args, task.bytes));
            } else if (op == "input") {
                if (pending.size() + task.bytes.size() > 1024 * 1024)
                    throw std::runtime_error("Слишком много данных для терминала");
                pending += task.bytes;
            } else if (op == "resize") {
                libssh2_session_set_blocking(ssh.native_session(), 1);
                int rc = libssh2_channel_request_pty_size(ssh.native_channel(),
                                                          task.args.at("cols").get<int>(),
                                                          task.args.at("rows").get<int>());
                libssh2_session_set_blocking(ssh.native_session(), 0);
                if (rc)
                    throw std::runtime_error("Не удалось изменить размер терминала");
            }
        } catch (const std::exception &e) {
            if (task.result)
                task.result->set_value({400, {{"error", e.what()}}});
            else
                throw;
        }
    }
}

bool Session::pump_terminal(SshClient &ssh, std::string &pending) {
    std::array<char, 32768> buffer;

    if (!pending.empty()) {
        auto n = libssh2_channel_write(ssh.native_channel(), pending.data(), pending.size());
        if (n > 0)
            pending.erase(0, n);
        else if (n != LIBSSH2_ERROR_EAGAIN)
            throw std::runtime_error(ssh.error("Ошибка записи SSH"));
    }
    for (int stream : {0, 1})
        for (int i = 0; i < 16 && can_read(); ++i) {
            auto n =
                libssh2_channel_read_ex(ssh.native_channel(), stream, buffer.data(), buffer.size());
            if (n > 0)
                emit({{"type", "output"}, {"data", base64(buffer.data(), n)}});
            else if (n == 0 || n == LIBSSH2_ERROR_EAGAIN)
                break;
            else
                throw std::runtime_error(ssh.error("Соединение прервано"));
        }
    if (libssh2_channel_eof(ssh.native_channel())) {
        emit({{"type", "exit"}, {"code", libssh2_channel_get_exit_status(ssh.native_channel())}});
        return false;
    }

    return true;
}

void Session::run(json settings, KnownHosts &known, ProfileStore &profiles) {
    try {
        SshClient ssh;
        emit({{"type", "status"}, {"message", "Соединение с сервером…"}});
        const auto host = settings.at("host").get<std::string>();
        const auto port = settings.value("port", 22);
        ssh.connect(host, port);
        if (stopped) {
            wipe_credentials(settings);
            return;
        }
        if (!verify_host_key(ssh, host, port, known)) {
            wipe_credentials(settings);
            return;
        }
        emit({{"type", "status"}, {"message", "Авторизация…"}});
        ssh.authenticate(settings);
        wipe_credentials(settings);
        if (stopped)
            return;
        const auto os = ssh.detect_os();
        if (settings.contains("id")) {
            try {
                if (profiles.update_os(settings.at("id"), host, port, os))
                    emit({{"type", "os"}, {"os", os}});
            } catch (const std::exception &) {
                // Metadata storage failure must not interrupt an SSH/SFTP session.
            }
        }
        if (stopped)
            return;
        bool is_sftp = settings.at("kind") == "sftp";
        if (is_sftp)
            ssh.files();
        else
            ssh.terminal(settings.value("cols", 100), settings.value("rows", 30));
        ready = true;
        emit({{"type", "ready"}, {"kind", is_sftp ? "sftp" : "ssh"}});
        std::string pending;
        auto last_keepalive = std::chrono::steady_clock::now();
        libssh2_keepalive_config(ssh.native_session(), 1, 15);
        while (!stopped) {
            process_tasks(ssh, pending);
            if (!is_sftp && !pump_terminal(ssh, pending))
                break;
            if (std::chrono::steady_clock::now() - last_keepalive > 15s) {
                int next;
                int rc = libssh2_keepalive_send(ssh.native_session(), &next);
                if (rc < 0 && rc != LIBSSH2_ERROR_EAGAIN)
                    throw std::runtime_error("Соединение с сервером потеряно");
                last_keepalive = std::chrono::steady_clock::now();
            }
        }
    } catch (const AuthenticationError &error) {
        wipe_credentials(settings);
        emit({{"type", "error"}, {"code", "authentication_failed"}, {"message", error.what()}});
    } catch (const std::exception &e) {
        wipe_credentials(settings);
        emit({{"type", "error"}, {"message", e.what()}});
    }
    stop();
    std::lock_guard lock(mutex_);
    for (auto &task : tasks_)
        if (task.result)
            task.result->set_value({410, {{"error", "Сессия закрыта"}}});
    tasks_.clear();
}
} // namespace openus

#pragma once
#include "common.hpp"
#include "known_hosts.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace openus {
class SshClient;
class ProfileStore;
class Session : public std::enable_shared_from_this<Session> {
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Task> tasks_;
    std::deque<json> events_;
    size_t queued_bytes_ = 0;
    size_t event_bytes_ = 0;
    std::string accepted_fingerprint_;
    void run(json config, KnownHosts &known, ProfileStore &profiles);
    bool verify_host_key(SshClient &ssh, const std::string &host, int port, KnownHosts &known);
    void process_tasks(SshClient &ssh, std::string &pending);
    bool pump_terminal(SshClient &ssh, std::string &pending);

  public:
    const std::string id = random_id();
    const std::string kind;
    std::atomic<bool> stopped{false}, ready{false}, attached{false};
    const std::chrono::steady_clock::time_point created = std::chrono::steady_clock::now();
    json config;
    explicit Session(json settings)
        : kind(settings.at("kind").get<std::string>()), config(std::move(settings)) {}
    void start(std::shared_ptr<KnownHosts> known, std::shared_ptr<ProfileStore> profiles);
    void stop();
    void enqueue(Task task);
    void accept_key(std::string fingerprint);
    std::vector<json> drain();
    void emit(json event);
    bool can_read();
};
} // namespace openus

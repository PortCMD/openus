#pragma once
#include "session.hpp"
#include <mutex>
#include <unordered_map>

namespace openus {
class SessionStore {
    std::mutex mutex_;
    std::unordered_map<std::string, std::shared_ptr<openus::Session>> items_;

  public:
    std::shared_ptr<openus::Session> get(const std::string &id) {
        std::lock_guard lock(mutex_);
        auto item = items_.find(id);
        return item == items_.end() ? nullptr : item->second;
    }
    std::string add(json config) {
        std::lock_guard lock(mutex_);
        for (auto i = items_.begin(); i != items_.end();) {
            if (!i->second->attached &&
                std::chrono::steady_clock::now() - i->second->created > std::chrono::minutes(2))
                i = items_.erase(i);
            else
                ++i;
        }
        if (items_.size() >= 32)
            throw std::runtime_error("Достигнут лимит в 32 сессии");
        auto session = std::make_shared<openus::Session>(std::move(config));
        items_[session->id] = session;
        return session->id;
    }
    void remove(const std::string &id) {
        std::lock_guard lock(mutex_);
        auto item = items_.find(id);
        if (item != items_.end()) {
            item->second->stop();
            items_.erase(item);
        }
    }
    void stop() {
        std::lock_guard lock(mutex_);
        for (auto &[id, session] : items_)
            session->stop();
    }
};
} // namespace openus

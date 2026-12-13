#pragma once
#include <future>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>

namespace openus {
using json = nlohmann::json;
struct Reply {
    int status = 200;
    json body = json::object();
    std::string bytes;
    bool binary = false;
    Reply(int code = 200, json value = json::object(), std::string data = {}, bool raw = false)
        : status(code), body(std::move(value)), bytes(std::move(data)), binary(raw) {}
};
struct Task {
    json args;
    std::string bytes;
    std::shared_ptr<std::promise<Reply>> result;
};
std::string random_id();

std::string base64(const char *data, size_t size);
std::string checked_path(const json &args, const char *field = "path");
void wipe_credentials(json &config);
} // namespace openus

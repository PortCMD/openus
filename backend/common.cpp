#include "common.hpp"
#include <algorithm>
#include <iomanip>
#include <random>
#include <sstream>
#include <stdexcept>

namespace openus {
std::string base64(const char *data, size_t size) {
    static constexpr char table[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    for (size_t i = 0; i < size; i += 3) {
        unsigned value = static_cast<unsigned char>(data[i]) << 16;
        if (i + 1 < size)
            value |= static_cast<unsigned char>(data[i + 1]) << 8;
        if (i + 2 < size)
            value |= static_cast<unsigned char>(data[i + 2]);
        out += table[(value >> 18) & 63];
        out += table[(value >> 12) & 63];
        out += i + 1 < size ? table[(value >> 6) & 63] : '=';
        out += i + 2 < size ? table[value & 63] : '=';
    }
    return out;
}
std::string checked_path(const json &args, const char *field) {
    auto path = args.at(field).get<std::string>();
    if (path.empty() || path.size() > 4096 || path.find('\0') != std::string::npos)
        throw std::runtime_error("Некорректный путь");
    return path;
}
void wipe_credentials(json &config) {
    for (auto key : {"password", "privateKey", "passphrase"}) {
        if (config.contains(key) && config[key].is_string()) {
            auto &text = config[key].get_ref<std::string &>();
            std::fill(text.begin(), text.end(), '\0');
            config.erase(key);
        }
    }
}
std::string random_id() {
    std::random_device random;
    std::ostringstream result;
    for (int i = 0; i < 8; ++i)
        result << std::hex << std::setw(8) << std::setfill('0') << random();
    return result.str();
}
} // namespace openus

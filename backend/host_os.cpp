#include "host_os.hpp"
#include <sstream>

namespace openus {
bool supported_host_os(std::string_view os) {
    return os == "debian" || os == "ubuntu" || os == "arch" || os == "unknown";
}

std::string host_os_from_release(std::string_view release) {
    std::istringstream input{std::string(release)};
    std::string line, id, family;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const auto separator = line.find('=');
        if (separator == std::string::npos)
            continue;
        auto value = line.substr(separator + 1);
        if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') &&
            value.back() == value.front())
            value = value.substr(1, value.size() - 2);
        if (line.substr(0, separator) == "ID")
            id = value;
        else if (line.substr(0, separator) == "ID_LIKE")
            family = value;
    }
    if (supported_host_os(id))
        return id;
    std::istringstream relatives(family);
    while (relatives >> id)
        if (id != "unknown" && supported_host_os(id))
            return id;
    return "unknown";
}
} // namespace openus

#pragma once
#include <string>
#include <string_view>

namespace openus {
// Parses os-release as data; never evaluates its shell syntax.
std::string host_os_from_release(std::string_view release);
bool supported_host_os(std::string_view os);
} // namespace openus

#pragma once
#include <filesystem>

namespace openus {
int run_desktop(const std::filesystem::path &executable, int port);
}

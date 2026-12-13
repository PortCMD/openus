#pragma once
#include <filesystem>

namespace openus {
std::filesystem::path executable_path();
std::filesystem::path ui_directory(const std::filesystem::path &executable);
std::filesystem::path app_icon_path();
} // namespace openus

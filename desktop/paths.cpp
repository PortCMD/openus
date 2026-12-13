#include "paths.hpp"
#include <cstdlib>
#include <stdexcept>
#include <vector>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#else
#include <unistd.h>
#endif

namespace openus {
std::filesystem::path executable_path() {
#ifdef __APPLE__
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::vector<char> buffer(size);
    if (_NSGetExecutablePath(buffer.data(), &size) != 0)
        throw std::runtime_error("Не удалось определить путь приложения");
    return std::filesystem::canonical(buffer.data());
#else
    std::vector<char> buffer(65536);
    auto length = readlink("/proc/self/exe", buffer.data(), buffer.size());
    if (length <= 0 || static_cast<size_t>(length) == buffer.size())
        throw std::runtime_error("Не удалось определить путь приложения");
    return std::filesystem::canonical(std::string(buffer.data(), length));
#endif
}

std::filesystem::path ui_directory(const std::filesystem::path &executable) {
    if (const char *path = std::getenv("OPENUS_UI_DIR")) {
        if (std::filesystem::is_regular_file(std::filesystem::path(path) / "index.html"))
            return std::filesystem::canonical(path);
        throw std::runtime_error("В OPENUS_UI_DIR не найден index.html");
    }
    const auto directory = executable.parent_path();
    for (const auto &candidate :
         {directory / "../Resources/ui", // macOS .app
          directory / "ui",              // local Linux build
          directory / "../share/openus/ui", std::filesystem::path(OPENUS_UI_DIR)}) {
        if (std::filesystem::is_regular_file(candidate / "index.html"))
            return std::filesystem::canonical(candidate);
    }
    throw std::runtime_error("Не найдены файлы интерфейса Openus");
}

std::filesystem::path app_icon_path() {
    const auto directory = executable_path().parent_path();
    for (const auto &candidate : {directory / "../Resources/Openus.icns",
                                  directory / "openus.png",
                                  directory / "../share/pixmaps/openus.png"}) {
        if (std::filesystem::is_regular_file(candidate))
            return std::filesystem::canonical(candidate);
    }
    return {};
}
} // namespace openus

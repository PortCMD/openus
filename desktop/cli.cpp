#include "cli.hpp"
#include <charconv>
#include <stdexcept>
#include <string>

namespace openus {
namespace {
int number(const std::string &value, int maximum) {
    int parsed = -1;
    auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc() || result.ptr != value.data() + value.size() || parsed < 0 ||
        parsed > maximum)
        throw std::runtime_error("Некорректный аргумент: " + value);
    return parsed;
}
} // namespace
CommandLine parse_arguments(int argc, char **argv) {
    CommandLine options;
    bool has_port = false;
    for (int index = 1; index < argc; ++index) {
        std::string argument = argv[index];
        auto next = [&]() -> std::string {
            if (++index >= argc)
                throw std::runtime_error("Отсутствует значение " + argument);
            return argv[index];
        };
        if (argument == "--help" || argument == "-h")
            options.help = true;
        else if (argument == "--server" || argument == "--headless")
            options.server = true;
        else if (argument == "--port") {
            if (has_port)
                throw std::runtime_error("Порт указан дважды");
            options.port = number(next(), 65535);
            has_port = true;
        } else if (argument == "--ready-fd")
            options.ready_fd = number(next(), 1024);
        else if (argument == "--lifetime-fd")
            options.lifetime_fd = number(next(), 1024);
        else if (!argument.empty() && argument.front() != '-') {
            if (has_port)
                throw std::runtime_error("Порт указан дважды");
            options.port = number(argument, 65535);
            has_port = true;
        } else
            throw std::runtime_error("Неизвестный аргумент: " + argument);
    }
    if (!options.server && (options.ready_fd >= 0 || options.lifetime_fd >= 0))
        throw std::runtime_error("Служебные дескрипторы доступны только в режиме --server");
    if (!has_port)
        options.port = options.server ? 8317 : 0;
    return options;
}
} // namespace openus

#pragma once

namespace openus {
struct CommandLine {
    bool server = false;
    bool help = false;
    int port = 0;
    int ready_fd = -1;
    int lifetime_fd = -1;
};
CommandLine parse_arguments(int argc, char **argv);
} // namespace openus

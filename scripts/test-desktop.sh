#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
${CXX:-c++} -std=c++17 -Wall -Wextra -pthread -Idesktop \
    tests/desktop.cpp desktop/backend_process.cpp desktop/cli.cpp -o build/test-desktop
./build/test-desktop

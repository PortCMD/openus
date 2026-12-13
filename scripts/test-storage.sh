#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
case "$(uname -s)" in
    Darwin) OPENUS_TEST_CFLAGS=""; OPENUS_TEST_LIBS="-lsqlite3 -framework Security -framework CoreFoundation" ;;
    Linux) OPENUS_TEST_CFLAGS="$(pkg-config --cflags sqlite3 libsecret-1)"; OPENUS_TEST_LIBS="$(pkg-config --libs sqlite3 libsecret-1)" ;;
    *) exit 1 ;;
esac
${CXX:-c++} -std=c++17 -Wall -Wextra -pthread -Ibackend \
    -isystem .deps/json/single_include $OPENUS_TEST_CFLAGS \
    tests/storage.cpp backend/profile_store.cpp backend/host_os.cpp backend/secrets.cpp backend/common.cpp \
    $OPENUS_TEST_LIBS -o build/test-storage
./build/test-storage

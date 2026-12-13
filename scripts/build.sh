#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
if [ ! -f .deps/crow/include/crow.h ] || [ ! -f .deps/asio/asio/include/asio.hpp ] || \
   [ ! -f .deps/json/single_include/nlohmann/json.hpp ] || \
   [ ! -f .deps/webview/core/include/webview/webview.h ] || [ ! -f ui/vendor/xterm.js ]; then
    python3 scripts/fetch-deps.py
fi
if command -v brew >/dev/null 2>&1; then
    PKG_CONFIG_PATH="$(brew --prefix libssh2)/lib/pkgconfig:${PKG_CONFIG_PATH:-}"
    export PKG_CONFIG_PATH
fi
pkg-config --exists libssh2 || { echo 'Install libssh2 development files and pkg-config.' >&2; exit 1; }
mkdir -p build
case "$(uname -s)" in
    Darwin)
        OPENUS_PLATFORM_CFLAGS=""
        OPENUS_PLATFORM_LIBS="-lsqlite3 -framework Security -framework CoreFoundation -framework Cocoa -framework WebKit"
        OPENUS_NATIVE_SOURCE="build/native_mac.o"
        OPENUS_OUTPUT="build/Openus.app/Contents/MacOS/Openus"
        mkdir -p build/Openus.app/Contents/MacOS build/Openus.app/Contents/Resources
        ${CXX:-c++} -std=c++17 -Wall -Wextra -fobjc-arc -fblocks \
            -c desktop/native_mac.mm -o build/native_mac.o
        ;;
    Linux)
        pkg-config --exists sqlite3 libsecret-1 gtk+-3.0 webkit2gtk-4.1 || {
            echo 'Install libsqlite3-dev libsecret-1-dev libgtk-3-dev libwebkit2gtk-4.1-dev.' >&2
            exit 1
        }
        OPENUS_PLATFORM_CFLAGS="$(pkg-config --cflags sqlite3 libsecret-1 gtk+-3.0 webkit2gtk-4.1)"
        OPENUS_PLATFORM_LIBS="$(pkg-config --libs sqlite3 libsecret-1 gtk+-3.0 webkit2gtk-4.1) -ldl"
        OPENUS_NATIVE_SOURCE="desktop/native_linux.cpp"
        OPENUS_OUTPUT="build/openus"
        ;;
    *) echo 'Supported platforms: macOS and Linux.' >&2; exit 1 ;;
esac
# Intentional word splitting for compiler/linker flags returned by pkg-config.
${CXX:-c++} -std=c++17 -O2 -Wall -Wextra -Wpedantic -pthread \
    -DASIO_STANDALONE -DCROW_ENFORCE_WS_SPEC "-DOPENUS_UI_DIR=\"$PWD/ui\"" \
    -Ibackend -Idesktop \
    -isystem .deps/crow/include -isystem .deps/asio/asio/include \
    -isystem .deps/json/single_include -isystem .deps/webview/core/include \
    $(pkg-config --cflags libssh2) $OPENUS_PLATFORM_CFLAGS \
    desktop/main.cpp desktop/cli.cpp desktop/paths.cpp desktop/window.cpp desktop/backend_process.cpp \
    backend/server.cpp backend/common.cpp backend/known_hosts.cpp backend/session.cpp \
    backend/ssh_client.cpp backend/host_os.cpp backend/sftp.cpp backend/profile_store.cpp backend/secrets.cpp \
    $OPENUS_NATIVE_SOURCE $(pkg-config --libs libssh2) $OPENUS_PLATFORM_LIBS -o "$OPENUS_OUTPUT"
case "$(uname -s)" in
    Darwin)
        cp desktop/Info.plist.in build/Openus.app/Contents/Info.plist
        cp -R ui/. build/Openus.app/Contents/Resources/ui/
        python3 scripts/prepare-icon.py macos assets/app-icon.png build/Openus.app/Contents/Resources/Openus.icns
        ln -sf Openus.app/Contents/MacOS/Openus build/openus
        echo 'Built build/Openus.app. Open it in Finder, or run ./build/openus'
        ;;
    Linux)
        mkdir -p build/ui
        cp -R ui/. build/ui/
        python3 scripts/prepare-icon.py linux assets/app-icon.png build/openus.png
        OPENUS_DESKTOP_ICON=utilities-terminal
        if [ -f build/openus.png ]; then OPENUS_DESKTOP_ICON=openus; fi
        sed "s/@OPENUS_DESKTOP_ICON@/$OPENUS_DESKTOP_ICON/" desktop/openus.desktop.in > build/openus.desktop
        echo 'Built build/openus. Run: ./build/openus'
        ;;
esac

cmake_minimum_required(VERSION 3.20)
project(openus VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 17)
endif()
include(GNUInstallDirs)
find_package(Threads REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(PkgConfig REQUIRED)
find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
pkg_check_modules(SSH2 REQUIRED IMPORTED_TARGET libssh2)
foreach(header crow/include/crow.h asio/asio/include/asio.hpp json/single_include/nlohmann/json.hpp webview/core/include/webview/webview.h)
    if(NOT EXISTS "${CMAKE_SOURCE_DIR}/.deps/${header}")
        message(FATAL_ERROR "Run python3 scripts/fetch-deps.py first")
    endif()
endforeach()
add_executable(openus
    desktop/main.cpp desktop/cli.cpp desktop/paths.cpp
    desktop/window.cpp desktop/backend_process.cpp
    backend/server.cpp backend/common.cpp backend/known_hosts.cpp
    backend/session.cpp backend/ssh_client.cpp backend/host_os.cpp backend/sftp.cpp
    backend/profile_store.cpp backend/secrets.cpp
)
target_include_directories(openus PRIVATE backend desktop)
target_include_directories(openus SYSTEM PRIVATE
    .deps/crow/include .deps/asio/asio/include
    .deps/json/single_include .deps/webview/core/include
)
target_compile_definitions(openus PRIVATE
    ASIO_STANDALONE CROW_ENFORCE_WS_SPEC OPENUS_UI_DIR="${CMAKE_SOURCE_DIR}/ui"
)
target_compile_options(openus PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(openus PRIVATE PkgConfig::SSH2 Threads::Threads SQLite::SQLite3 ${CMAKE_DL_LIBS})
if(APPLE)
    target_sources(openus PRIVATE desktop/native_mac.mm)
    set_source_files_properties(desktop/native_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc;-fblocks")
    target_link_libraries(openus PRIVATE
        "-framework Security" "-framework CoreFoundation" "-framework Cocoa" "-framework WebKit"
    )
    set_target_properties(openus PROPERTIES
        MACOSX_BUNDLE TRUE OUTPUT_NAME Openus
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/desktop/Info.plist.in"
    )
    add_custom_target(openus_assets ALL
        DEPENDS openus
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/ui" "$<TARGET_BUNDLE_DIR:openus>/Contents/Resources/ui"
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/scripts/prepare-icon.py" macos "${CMAKE_SOURCE_DIR}/assets/app-icon.png" "$<TARGET_BUNDLE_DIR:openus>/Contents/Resources/Openus.icns"
        COMMAND ${CMAKE_COMMAND} -E create_symlink "$<TARGET_FILE:openus>" "${CMAKE_CURRENT_BINARY_DIR}/openus"
    )
    install(TARGETS openus BUNDLE DESTINATION .)
else()
    pkg_check_modules(DESKTOP REQUIRED IMPORTED_TARGET libsecret-1 gtk+-3.0 webkit2gtk-4.1)
    target_sources(openus PRIVATE desktop/native_linux.cpp)
    target_link_libraries(openus PRIVATE PkgConfig::DESKTOP)
    add_custom_target(openus_assets ALL
        DEPENDS openus
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/ui" "$<TARGET_FILE_DIR:openus>/ui"
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/scripts/prepare-icon.py" linux "${CMAKE_SOURCE_DIR}/assets/app-icon.png" "$<TARGET_FILE_DIR:openus>/openus.png"
    )
    set(OPENUS_DESKTOP_ICON utilities-terminal)
    if(EXISTS "${CMAKE_SOURCE_DIR}/assets/app-icon.png")
        set(OPENUS_DESKTOP_ICON openus)
        install(FILES "${CMAKE_CURRENT_BINARY_DIR}/openus.png" DESTINATION ${CMAKE_INSTALL_DATADIR}/pixmaps)
    endif()
    configure_file(desktop/openus.desktop.in openus.desktop @ONLY)
    install(TARGETS openus RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(DIRECTORY ui/ DESTINATION ${CMAKE_INSTALL_DATADIR}/openus/ui)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/openus.desktop" DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
endif()

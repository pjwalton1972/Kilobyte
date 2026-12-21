# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# RetroBeeb Server: an Econet server for Linux and the Raspberry Pi, macOS
# and Windows (a menu bar / tray app on those two).
#   cmake -S server -B build-server -DCMAKE_BUILD_TYPE=Release && cmake --build build-server
# Windows from Linux: add -DCMAKE_TOOLCHAIN_FILE=desktop/cmake/mingw-w64.cmake
cmake_minimum_required(VERSION 3.16)
project(RetroBeebServer C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
set(SERVER_VERSION "0.4.0" CACHE STRING "The server's version")

set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../app/src/main/cpp)

# The admin page, built into the program.
set(PANEL ${CMAKE_CURRENT_SOURCE_DIR}/src/panel.html)
set(PANEL_CPP ${CMAKE_CURRENT_BINARY_DIR}/panel_html.cpp)
add_custom_command(
    OUTPUT ${PANEL_CPP}
    COMMAND ${CMAKE_COMMAND} -DIN=${PANEL} -DOUT=${PANEL_CPP} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake
    DEPENDS ${PANEL} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake)

if(APPLE)
    enable_language(OBJCXX)
endif()
if(WIN32)
    enable_language(RC)
    # no system zlib to find on Windows: build it in
    include(FetchContent)
    set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(zlib GIT_REPOSITORY https://github.com/madler/zlib.git GIT_TAG v1.3.1 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(zlib)
    target_include_directories(zlibstatic PUBLIC ${zlib_SOURCE_DIR} ${zlib_BINARY_DIR})
    add_library(ZLIB::ZLIB ALIAS zlibstatic)
else()
    find_package(ZLIB REQUIRED)
endif()
find_package(Threads REQUIRED)

add_executable(retrobeeb-server
    src/main.cpp src/platform.cpp src/level3.cpp src/mdfsbox.cpp src/enet.cpp src/hub.cpp src/wire.cpp src/http.cpp ${PANEL_CPP}
    ${CORE}/machines/bbc/bbc.cpp ${CORE}/machines/pc486/ide.cpp
    ${CORE}/core/m6502.cpp ${CORE}/core/via6522.cpp ${CORE}/core/tube.cpp ${CORE}/core/arm2.cpp ${CORE}/core/ns32016.cpp ${CORE}/core/torchz80.cpp ${CORE}/core/i8088.cpp ${CORE}/core/teletext.cpp ${CORE}/core/ttxservice.cpp ${CORE}/core/uef.cpp
    ${CORE}/core/printer.cpp ${CORE}/core/printer_pcl.cpp ${CORE}/core/livedisc.cpp ${CORE}/core/greaseweazle.cpp ${CORE}/core/fluxcodec.cpp ${CORE}/core/econet.cpp ${CORE}/core/econetfs.cpp ${CORE}/core/z80.cpp)
target_compile_definitions(retrobeeb-server PRIVATE SERVER_VERSION="${SERVER_VERSION}")
target_link_libraries(retrobeeb-server PRIVATE ZLIB::ZLIB Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(retrobeeb-server PRIVATE -Wall -Wno-unused-function)
endif()
if(WIN32)
    # a tray app (no console window), with RetroBeeb's icon; nothing to install beside it
    target_sources(retrobeeb-server PRIVATE src/tray_win.cpp src/server.rc)
    set_target_properties(retrobeeb-server PROPERTIES WIN32_EXECUTABLE TRUE OUTPUT_NAME "RetroBeeb Server")
    target_compile_definitions(retrobeeb-server PRIVATE _WIN32_WINNT=0x0601 WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(retrobeeb-server PRIVATE ws2_32 shell32 ole32)
    if(MINGW)
        target_link_options(retrobeeb-server PRIVATE -static -static-libgcc -static-libstdc++)
        # localtime_r for the emulated clocks (core/hosttime.h), in every file
        target_compile_options(retrobeeb-server PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-include ${CORE}/core/hosttime.h>)
    endif()
elseif(APPLE)
    # a menu bar app: server/packaging/make-mac.sh puts it in RetroBeeb Server.app
    target_sources(retrobeeb-server PRIVATE src/tray_mac.mm)
    set_source_files_properties(src/tray_mac.mm PROPERTIES COMPILE_FLAGS -fobjc-arc)
    target_link_libraries(retrobeeb-server PRIVATE "-framework Cocoa")
endif()
install(TARGETS retrobeeb-server RUNTIME DESTINATION bin)

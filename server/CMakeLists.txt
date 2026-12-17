# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# RetroBeeb Server: an Econet server for Linux and the Raspberry Pi.
#   cmake -S server -B build-server -DCMAKE_BUILD_TYPE=Release && cmake --build build-server
cmake_minimum_required(VERSION 3.16)
project(RetroBeebServer CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
set(SERVER_VERSION "0.3.0" CACHE STRING "The server's version")

set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../app/src/main/cpp)

# The admin page, built into the program.
set(PANEL ${CMAKE_CURRENT_SOURCE_DIR}/src/panel.html)
set(PANEL_CPP ${CMAKE_CURRENT_BINARY_DIR}/panel_html.cpp)
add_custom_command(
    OUTPUT ${PANEL_CPP}
    COMMAND ${CMAKE_COMMAND} -DIN=${PANEL} -DOUT=${PANEL_CPP} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake
    DEPENDS ${PANEL} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake)

find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

add_executable(retrobeeb-server
    src/main.cpp src/level3.cpp src/mdfsbox.cpp src/enet.cpp src/hub.cpp src/wire.cpp src/http.cpp ${PANEL_CPP}
    ${CORE}/machines/bbc/bbc.cpp ${CORE}/machines/pc486/ide.cpp
    ${CORE}/core/m6502.cpp ${CORE}/core/via6522.cpp ${CORE}/core/tube.cpp ${CORE}/core/arm2.cpp ${CORE}/core/ns32016.cpp ${CORE}/core/torchz80.cpp ${CORE}/core/i8088.cpp ${CORE}/core/teletext.cpp ${CORE}/core/ttxservice.cpp ${CORE}/core/uef.cpp
    ${CORE}/core/econet.cpp ${CORE}/core/econetfs.cpp ${CORE}/core/z80.cpp)
target_compile_definitions(retrobeeb-server PRIVATE SERVER_VERSION="${SERVER_VERSION}")
target_link_libraries(retrobeeb-server PRIVATE ZLIB::ZLIB Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(retrobeeb-server PRIVATE -Wall -Wno-unused-function)
endif()
install(TARGETS retrobeeb-server RUNTIME DESTINATION bin)

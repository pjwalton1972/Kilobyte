cmake_minimum_required(VERSION 3.22.1)
project(kilobyteduo C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(${CMAKE_CURRENT_LIST_DIR}/sources.cmake)

add_library(kilobyteduo SHARED
    jni_bridge.cpp
    ${KILOBYTE_CORE_SOURCES}
)


target_include_directories(kilobyteduo PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_compile_options(kilobyteduo PRIVATE -O2 -Wall)
target_link_libraries(kilobyteduo z)

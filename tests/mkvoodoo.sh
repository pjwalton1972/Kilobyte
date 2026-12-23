#!/bin/sh
# Builds the Voodoo card's tests: mkvoodoo.sh OUTPUT [compiler flags]. CXX picks the compiler.
C=$(dirname "$0")/../app/src/main/cpp/machines/pc486
O=$1; shift
${CXX:-g++} -std=c++17 -O2 -Wall -I"$C" "$@" "$(dirname "$0")/voodootest.cpp" "$C/voodoo.cpp" "$C/voodoo_raster.cpp" -lpthread -o "$O"

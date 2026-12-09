#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Checks core/media.cpp against the Android app's BlankDisks.kt and
# DiskCatalog.kt: every blank disk byte for byte, and the directory each
# reads from the disk images given (and from the blanks themselves).
# Usage: KOTLIN_LIB=.../kotlinc/lib tools/mediaparity/run.sh disk images...
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$HERE/../..
SRC=$ROOT/app/src/main/java/uk/kilobyteduo
K=${KOTLIN_LIB:-$HOME/tools/kotlinc/lib}
W=$(mktemp -d)
cp $SRC/KeyboardLayout.kt $SRC/Machines.kt $SRC/Typist.kt $SRC/BlankDisks.kt $SRC/DiskCatalog.kt $HERE/Parity.kt $W/
sed 's/System.loadLibrary("kilobyteduo")/Unit/' $SRC/NativeMachine.kt > $W/NativeMachine.kt
java -Xmx2g -cp $K/kotlin-compiler.jar:$K/kotlin-stdlib.jar:$K/kotlin-script-runtime.jar:$K/kotlin-reflect.jar:$K/trove4j.jar:$K/kotlinx-coroutines-core-jvm.jar:$K/annotations-13.0.jar \
  org.jetbrains.kotlin.cli.jvm.K2JVMCompiler -nowarn -no-stdlib -cp $K/kotlin-stdlib.jar -d $W/classes \
  $ROOT/tools/keyboard-preview/stubs/*.kt $ROOT/tools/keyboard-preview/stubs/ann/*.kt $W/*.kt
c++ -std=c++17 -O1 -I$ROOT/app/src/main/cpp $HERE/parity.cpp $ROOT/app/src/main/cpp/core/media.cpp -o $W/parity
mkdir $W/k $W/c
java -cp $W/classes:$K/kotlin-stdlib.jar uk.kilobyteduo.ParityKt $W/k "$@"
$W/parity $W/c $(grep -a ^kind $W/k/report.txt | awk '{print "fam:" $2}' | uniq) "$@"
cp $W/k/*.bin $W/ 2>/dev/null; mkdir $W/kb $W/cb
java -cp $W/classes:$K/kotlin-stdlib.jar uk.kilobyteduo.ParityKt $W/kb $W/k/*.bin
$W/parity $W/cb $W/k/*.bin
fail=0
diff -a $W/k/report.txt $W/c/report.txt || fail=1
diff -a <(grep -av ^kind $W/kb/report.txt) $W/cb/report.txt || fail=1
for f in $W/k/*.bin; do cmp -s $f $W/c/$(basename $f) || { echo "differs: $(basename $f)"; fail=1; }; done
[ $fail = 0 ] && echo "media.cpp matches the Kotlin ($(ls $W/k/*.bin | wc -l) blanks, $(grep -ac '^cat' $W/k/report.txt) directories)"
rm -rf $W
exit $fail

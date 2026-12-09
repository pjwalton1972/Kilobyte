#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Renders every computer's on-screen keyboard to PNGs (one per model and size),
# using the app's own KeyboardView/KeyboardLayout code on the desktop JVM.
# Needs a Kotlin compiler: set KOTLIN_LIB to the kotlinc "lib" folder.
# Usage: tools/keyboard-preview/build.sh [width=1240] [outdir=/tmp/kbprev/out]
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/../../app/src/main/java/uk/kilobyteduo
K=${KOTLIN_LIB:-$HOME/tools/kotlinc/package/lib}
W=$(mktemp -d)
cp $SRC/KeyboardLayout.kt $SRC/KeyboardView.kt $SRC/Machines.kt $HERE/Preview.kt $W/
sed 's/System.loadLibrary("kilobyteduo")/Unit/' $SRC/NativeMachine.kt > $W/NativeMachine.kt
java -Xmx2g -cp $K/kotlin-compiler.jar:$K/kotlin-stdlib.jar:$K/kotlin-script-runtime.jar:$K/kotlin-reflect.jar:$K/trove4j.jar:$K/kotlinx-coroutines-core-jvm.jar:$K/annotations-13.0.jar \
  org.jetbrains.kotlin.cli.jvm.K2JVMCompiler -nowarn -no-stdlib -cp $K/kotlin-stdlib.jar -d $W/classes \
  $HERE/stubs/*.kt $HERE/stubs/ann/*.kt $W/*.kt
java -Djava.awt.headless=true -cp $W/classes:$K/kotlin-stdlib.jar uk.kilobyteduo.PreviewKt ${1:-1240} ${2:-/tmp/kbprev/out}
rm -rf $W

#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Regenerates desktop/src/gen/*.h from the Android app's Kotlin (computers,
# models, ROM lists, file types, keyboard and joystick keys) and from the
# ROM tables in MainActivity.kt. Run after changing those files.
# Needs a Kotlin compiler: set KOTLIN_LIB to the kotlinc "lib" folder.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$HERE/../..
SRC=$ROOT/app/src/main/java/uk/kilobyteduo
STUBS=$ROOT/tools/keyboard-preview/stubs
K=${KOTLIN_LIB:-$HOME/tools/kotlinc/lib}
W=$(mktemp -d)
cp $SRC/Product.kt $SRC/KeyboardLayout.kt $SRC/Machines.kt $SRC/Typist.kt $HERE/Export.kt $W/
sed 's/System.loadLibrary("kilobyteduo")/Unit/' $SRC/NativeMachine.kt > $W/NativeMachine.kt
java -Xmx2g -cp $K/kotlin-compiler.jar:$K/kotlin-stdlib.jar:$K/kotlin-script-runtime.jar:$K/kotlin-reflect.jar:$K/trove4j.jar:$K/kotlinx-coroutines-core-jvm.jar:$K/annotations-13.0.jar \
  org.jetbrains.kotlin.cli.jvm.K2JVMCompiler -nowarn -no-stdlib -cp $K/kotlin-stdlib.jar -d $W/classes \
  $STUBS/*.kt $STUBS/ann/*.kt $W/*.kt
java -Djava.awt.headless=true -cp $W/classes:$K/kotlin-stdlib.jar uk.kilobyteduo.ExportKt $ROOT/desktop/src/gen/profiles_gen.h
python3 $HERE/roms.py $SRC/MainActivity.kt $ROOT/desktop/src/gen/roms_gen.h
rm -rf $W

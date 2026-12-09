cmake_minimum_required(VERSION 3.22.1)
project(kilobyteduo C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(kilobyteduo SHARED
    jni_bridge.cpp
    core/z80.cpp
    core/tape.cpp
    core/ay8912.cpp
    core/fdc765.cpp
    core/m6502.cpp
    core/uef.cpp
    core/m6809.cpp
    core/cia6526.cpp
    core/sid6581.cpp
    core/gcr.cpp
    core/via6522.cpp
    machines/spectrum/spectrum.cpp
    machines/spectrum/betadisk.cpp
    machines/spectrum/interface1.cpp
    machines/cpc/cpc.cpp
    machines/c64/c64.cpp
    machines/c64/drive1541.cpp
    machines/c64/cartridge.cpp
    machines/vic20/vic20.cpp
    machines/bbc/bbc.cpp
    machines/apple2/apple2.cpp
    machines/zx81/zx81.cpp
    machines/atari/atari.cpp
    machines/electron/electron.cpp
    machines/oric/oric.cpp
    machines/dragon/dragon.cpp
    machines/trs80/trs80.cpp
    core/i8088.cpp
    machines/pc/pc.cpp
    machines/pc/pcdisk.cpp
    core/m68000.cpp
    core/arm2.cpp
    core/w65c816.cpp
    machines/atarist/atarist.cpp
    machines/mac/mac.cpp
    machines/amiga/amiga.cpp
    machines/msx/msx.cpp
    machines/atom/atom.cpp
    machines/plus4/plus4.cpp
    machines/c128/c128.cpp
    machines/c128/vdc8563.cpp
    machines/victor9k/victor9k.cpp
    machines/max80/max80.cpp
    machines/apricot/apricot.cpp
    machines/plexus/plexus.cpp
    machines/archimedes/archimedes.cpp
    machines/apple2gs/apple2gs.cpp
    machines/lisa/lisa.cpp
    machines/ti99/ti99.cpp
    machines/pet/pet.cpp
    machines/pet/cbmdos.cpp
    machines/rainbow/rainbow.cpp
    machines/rainbow/sectordisk.cpp
    machines/ql/ql.cpp
    core/i386.cpp
    core/i386_pm.cpp
    core/i387.cpp
    machines/pc486/pc486.cpp
    machines/pc486/ide.cpp
    machines/pc486/vga.cpp
    machines/pc486/sb16.cpp
    machines/pc486/opl3.cpp
    machines/pc486/pc486_state.cpp
    core/netstack.cpp
    core/econet.cpp
    core/econetfs.cpp
    core/econetaun.cpp
    core/tms9900.cpp
    core/sn76489.cpp
    core/i8089.cpp
    core/mcs48.cpp
    core/acia6551.cpp
    core/v9938.cpp
    third_party/xdms/dms_mem.c
    third_party/xdms/crc_csum.c
    third_party/xdms/getbits.c
    third_party/xdms/maketbl.c
    third_party/xdms/tables.c
    third_party/xdms/u_deep.c
    third_party/xdms/u_heavy.c
    third_party/xdms/u_init.c
    third_party/xdms/u_medium.c
    third_party/xdms/u_quick.c
    third_party/xdms/u_rle.c
)

target_compile_options(kilobyteduo PRIVATE -O2 -Wall)
target_link_libraries(kilobyteduo z)

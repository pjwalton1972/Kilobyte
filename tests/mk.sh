# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
C=../app/src/main/cpp
g++ -O2 -std=c++17 -o bbctest bbctest.cpp $C/machines/bbc/bbc.cpp $C/core/m6502.cpp $C/core/via6522.cpp $C/core/tube.cpp $C/core/arm2.cpp $C/core/ns32016.cpp $C/core/z80.cpp $C/core/torchz80.cpp $C/core/i8088.cpp $C/core/teletext.cpp $C/core/ttxservice.cpp \
  $C/core/uef.cpp $C/core/econet.cpp $C/core/econetaun.cpp $C/core/econetfs.cpp $C/machines/pc486/ide.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp $C/core/greaseweazle.cpp $C/core/fluxcodec.cpp $C/core/livedisc.cpp -lz -lpthread
g++ -O2 -std=c++17 -o fakegw fakegw.cpp $C/core/fluxcodec.cpp $C/core/amigamfm.cpp
g++ -O2 -std=c++17 -o rmtest rmtest.cpp $C/machines/rm/rm380z.cpp $C/machines/rm/rm480z.cpp $C/machines/rm/nimbus.cpp $C/core/z80.cpp $C/core/i8088.cpp $C/core/mcs51.cpp $C/core/ay8912.cpp $C/core/via6522.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -DHAVE_KAYPRO -DHAVE_OSBEXEC -o cpmtest cpmtest.cpp $C/machines/cpm/osborne1.cpp $C/machines/cpm/osbexec.cpp $C/machines/cpm/kaypro.cpp $C/machines/rainbow/sectordisk.cpp $C/core/z80.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o pctest pctest.cpp $C/machines/pc/pc.cpp $C/machines/pc/pcdisk.cpp $C/machines/pc486/vga.cpp $C/core/i8088.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o pcwtest pcwtest.cpp $C/machines/pcw/pcw.cpp $C/core/mcs48.cpp $C/machines/rainbow/sectordisk.cpp $C/core/fdc765.cpp $C/core/z80.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o lynxtest lynxtest.cpp $C/machines/lynx/lynx.cpp $C/core/z80.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o s100test s100test.cpp $C/machines/s100/s100.cpp $C/core/i8080.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o acornsystest acornsystest.cpp $C/machines/acornsys/acornsys.cpp $C/core/m6502.cpp $C/core/via6522.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o i8080test i8080test.cpp $C/core/i8080.cpp
g++ -O2 -std=c++17 -o c900test c900test.cpp $C/machines/c900/c900.cpp $C/core/z8000.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o m20test m20test.cpp $C/machines/m20/m20.cpp $C/core/z8000.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -I$C/core -o z8001test z8001test.cpp $C/core/z8000.cpp
g++ -O2 -std=c++17 -o triplextest triplextest.cpp $C/machines/triplex/triplex.cpp $C/machines/triplex/manta.cpp $C/core/hd6303.cpp $C/core/m68000.cpp $C/core/netstack.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz -lpthread
g++ -O2 -std=c++17 -o sorctest sorctest.cpp $C/machines/sorcerer/sorcerer.cpp $C/core/z80.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o soltest soltest.cpp $C/machines/s100/sol20.cpp $C/core/i8080.cpp -lz $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o nbtest nbtest.cpp $C/machines/newbrain/newbrain.cpp $C/core/z80.cpp $C/core/fdc765.cpp $C/machines/rainbow/sectordisk.cpp -lz $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -I$C/machines/pc486 -I$C/core -I$C -o pc486test pc486test.cpp $C/machines/pc486/*.cpp $C/core/i386.cpp $C/core/i386_pm.cpp $C/core/i387.cpp $C/core/x86jit.cpp $C/core/i586.cpp $C/core/i587.cpp $C/core/f80.cpp $C/core/mmx.cpp $C/core/netstack.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz -lpthread

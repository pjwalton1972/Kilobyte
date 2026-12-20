# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
C=../app/src/main/cpp
g++ -O2 -std=c++17 -o bbctest bbctest.cpp $C/machines/bbc/bbc.cpp $C/core/m6502.cpp $C/core/via6522.cpp $C/core/tube.cpp $C/core/arm2.cpp $C/core/ns32016.cpp $C/core/z80.cpp $C/core/torchz80.cpp $C/core/i8088.cpp $C/core/teletext.cpp $C/core/ttxservice.cpp \
  $C/core/uef.cpp $C/core/econet.cpp $C/core/econetaun.cpp $C/core/econetfs.cpp $C/machines/pc486/ide.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp $C/core/greaseweazle.cpp $C/core/fluxcodec.cpp $C/core/livedisc.cpp -lz -lpthread
g++ -O2 -std=c++17 -o rmtest rmtest.cpp $C/machines/rm/rm380z.cpp $C/machines/rm/rm480z.cpp $C/machines/rm/nimbus.cpp $C/core/z80.cpp $C/core/i8088.cpp $C/core/mcs51.cpp $C/core/ay8912.cpp $C/core/via6522.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -DHAVE_KAYPRO -DHAVE_OSBEXEC -o cpmtest cpmtest.cpp $C/machines/cpm/osborne1.cpp $C/machines/cpm/osbexec.cpp $C/machines/cpm/kaypro.cpp $C/machines/rainbow/sectordisk.cpp $C/core/z80.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o pctest pctest.cpp $C/machines/pc/pc.cpp $C/machines/pc/pcdisk.cpp $C/machines/pc486/vga.cpp $C/core/i8088.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o pcwtest pcwtest.cpp $C/machines/pcw/pcw.cpp $C/core/mcs48.cpp $C/machines/rainbow/sectordisk.cpp $C/core/fdc765.cpp $C/core/z80.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o lynxtest lynxtest.cpp $C/machines/lynx/lynx.cpp $C/core/z80.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o s100test s100test.cpp $C/machines/s100/s100.cpp $C/core/i8080.cpp $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o i8080test i8080test.cpp $C/core/i8080.cpp
g++ -O2 -std=c++17 -o soltest soltest.cpp $C/machines/s100/sol20.cpp $C/core/i8080.cpp -lz $C/core/printer.cpp $C/core/printer_pcl.cpp -lz
g++ -O2 -std=c++17 -o nbtest nbtest.cpp $C/machines/newbrain/newbrain.cpp $C/core/z80.cpp $C/core/fdc765.cpp $C/machines/rainbow/sectordisk.cpp -lz $C/core/printer.cpp $C/core/printer_pcl.cpp -lz

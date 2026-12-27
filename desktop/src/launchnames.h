// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The names front-ends have for computers, beside our own (letters and digits
// only), for --machine: as MainActivity.kt's handleLaunch has them.
#pragma once
struct LaunchName { const char* name; const char* family; };
static const LaunchName LAUNCH_NAMES[] = {
    {"zxspectrum", "spectrum"}, {"zx", "spectrum"}, {"amstradcpc", "cpc"}, {"amstrad", "cpc"},
    {"commodore64", "c64"}, {"vic", "vic20"}, {"bbcmicro", "bbc"}, {"beeb", "bbc"}, {"appleii", "apple2"},
    {"apple", "apple2"}, {"sinclairzx81", "zx81"}, {"ts1000", "zx81"}, {"atari", "atari800"},
    {"atari800xl", "atari800"}, {"atarixl", "atari800"}, {"atari8bit", "atari800"}, {"a800", "atari800"},
    {"acornelectron", "electron"}, {"elk", "electron"}, {"atmos", "oric"}, {"oricatmos", "oric"}, {"oric1", "oric"},
    {"dragon32", "dragon"}, {"dragon64", "dragon"}, {"dragon3264", "dragon"}, {"coco2", "coco"}, {"coco3", "coco"},
    {"trs80coco", "coco"}, {"colorcomputer", "coco"}, {"tandycoco", "coco"}, {"trs80model1", "trs80"},
    {"trs80model3", "trs80"}, {"ibmpc", "pc"}, {"dos", "pc"}, {"msdos", "pc"}, {"pcxt", "pc"}, {"ibmxt", "pc"},
    {"tandy", "pc"}, {"tandy1000", "pc"}, {"pcdos", "pc"}, {"486", "pc486"}, {"pentiumpc", "pentium"},
    {"pentium233", "pentium"}, {"586", "pentium"}, {"amstradpc", "pc1512"}, {"amstradpc1512", "pc1512"},
    {"1512", "pc1512"}, {"amstradpc1640", "pc1640"}, {"1640", "pc1640"}, {"pcw8256", "pcw"}, {"pcw8512", "pcw"},
    {"8256", "pcw"}, {"8512", "pcw"}, {"amstradpcw", "pcw"}, {"camputers", "lynx"}, {"camputerslynx", "lynx"},
    {"lynx48", "lynx"}, {"lynx96", "lynx"}, {"lynx128", "lynx"}, {"grundy", "newbrain"},
    {"grundynewbrain", "newbrain"}, {"altair8800", "altair"}, {"imsai", "altair"}, {"imsai8080", "altair"},
    {"s100", "altair"}, {"mits", "altair"}, {"sol", "sol20"}, {"proctec", "sol20"},
    {"processortechnology", "sol20"}, {"exidy", "sorcerer"}, {"exidysorcerer", "sorcerer"}, {"st", "atarist"},
    {"ataristf", "atarist"}, {"atari520st", "atarist"}, {"atari1040st", "atarist"}, {"tos", "atarist"},
    {"imacg3", "imac"}, {"powermac", "imac"}, {"macppc", "imac"}, {"macintosh", "mac"}, {"macplus", "mac"},
    {"mac512", "mac"}, {"mac512k", "mac"}, {"mac512ke", "mac"}, {"macos", "mac"}, {"classicmac", "mac"},
    {"amiga500", "amiga"}, {"a500", "amiga"}, {"amiga500plus", "amiga"}, {"a500plus", "amiga"},
    {"amigaocs", "amiga"}, {"msx1", "msx"}, {"msx2", "msx"}, {"acornatom", "atom"}, {"acornsystem", "acornsys"},
    {"system3", "acornsys"}, {"system5", "acornsys"}, {"c16", "plus4"}, {"commodore16", "plus4"}, {"c264", "plus4"},
    {"commodore128", "c128"}, {"victor", "victor9k"}, {"victor9000", "victor9k"}, {"sirius", "victor9k"},
    {"sirius1", "victor9k"}, {"lobo", "max80"}, {"lobomax80", "max80"}, {"apricotpc", "apricot"},
    {"apricotxi", "apricot"}, {"act", "apricot"}, {"plexusp20", "plexus"}, {"p20", "plexus"},
    {"commodore900", "c900"}, {"olivetti", "m20"}, {"olivettim20", "m20"}, {"torch", "triplex"},
    {"torchtriplex", "triplex"}, {"xxx", "triplex"}, {"arc", "archimedes"}, {"a3000", "archimedes"},
    {"acornarchimedes", "archimedes"}, {"riscos", "archimedes"}, {"appleiigs", "apple2gs"}, {"iigs", "apple2gs"},
    {"gs", "apple2gs"}, {"a2gs", "apple2gs"}, {"applelisa", "lisa"}, {"lisa2", "lisa"}, {"ti994a", "ti99"},
    {"ti994", "ti99"}, {"cbm", "pet"}, {"pet2001", "pet"}, {"pet4032", "pet"}, {"cbm8032", "pet"},
    {"superpet", "pet"}, {"rainbow100", "rainbow"}, {"dec", "rainbow"}, {"pc100", "rainbow"}, {"sinclairql", "ql"},
    {"qdos", "ql"}, {"380z", "rm380z"}, {"rml380z", "rm380z"}, {"480z", "rm480z"}, {"link480z", "rm480z"},
    {"rml480z", "rm480z"}, {"rmnimbus", "nimbus"}, {"pc186", "nimbus"}, {"osborne", "osborne1"},
    {"osb1", "osborne1"}, {"occ1", "osborne1"}, {"osborneexec", "osbexec"}, {"executive", "osbexec"},
    {"osborneexecutive", "osbexec"}, {"kaypro2", "kaypro"}, {"kayproii", "kaypro"}, {"kpro", "kaypro"},
};

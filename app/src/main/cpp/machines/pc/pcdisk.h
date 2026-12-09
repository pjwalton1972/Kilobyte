// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Making and reading FAT12/FAT16 disk images for the PC: FreeDOS-bootable hard
// disks (MBR + one partition) and floppies built from a set of files, and
// listing the files on an existing image.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace pcdisk {

struct File {
    std::string path;              // "GAME/GAME.EXE"; directories are made as needed
    std::vector<uint8_t> data;
};

// A FAT12 floppy of a standard size (163840 ... 1474560 bytes). If the files
// include KERNEL.SYS the FreeDOS boot sector is used, so it boots.
std::vector<uint8_t> makeFloppy(size_t bytes, const std::vector<File>& files, const std::string& label, std::string& err);

// A hard disk image: MBR and one active FAT16 partition filling it (16 heads,
// 63 sectors a track). sizeMB from 10 to 500.
std::vector<uint8_t> makeHardDisk(int sizeMB, const std::vector<File>& files, const std::string& label, std::string& err);

// The files on a FAT12/16 image (a floppy, or a hard disk's first FAT partition).
// Returns false if it isn't a FAT disk.
bool listFiles(const std::vector<uint8_t>& image, std::vector<File>& out, bool withData);

// MS-DOS style 8.3 name for a long one ("My Game.exe" -> "MYGAME.EXE"); unique within taken.
std::string shortName(const std::string& name, std::vector<std::string>& taken);

}

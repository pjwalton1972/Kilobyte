// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The things on the virtual Econet besides the computer on the screen: the
// built-in file server, AUN (Econet over UDP), Amcom's E-Net file server (a
// second BBC running WFS) and SJ Research's MDFS box. Shared by the Android
// app (through jni_bridge) and the desktop version.
#pragma once
#include "machine.h"
#include <cstdint>
#include <string>
#include <vector>

namespace netsvc {

// The built-in file server (station 254), serving a folder; "" switches it off.
void econetServe(const std::string& folder);

// AUN: port 0 stops it. hosts: lines of "station host[:port]".
bool aun(int port, int local, int fs, const std::string& hosts);

// The E-Net server: roms = the BBC's ROM set, wfs = the WFS ROM, hd = its
// Winchester. 0 = running, 1 = the disc can't be opened.
int enetStart(const std::vector<uint8_t>& roms, const std::vector<uint8_t>& wfs, const std::string& hd, int station);
void enetStop();
bool enetRunning();
void enetSetConsole(bool on);       // its screen and keyboard instead of the BBC's
bool enetConsoleShowing();
void enetFlush();

// The MDFS box: rom = its boot ROM, disc = its system floppy, hd = a SCSI hard
// disc image or "", settings = where its clock chip's memory is kept or "",
// printer = where its printer output goes or "". utility = SJ's menu on the
// serial port. 0 = running, 1 = floppy unreadable, 2 = ROM too short, 3 = hard
// disc unreadable.
int mdfsStart(const std::vector<uint8_t>& rom, const std::string& disc, const std::string& printer,
              const std::string& hd, const std::string& settings, bool utility);
void mdfsStop();
bool mdfsRunning();
// Type into its serial port and get what it has sent since; false if it isn't running.
bool mdfsTerminal(const std::string& typed, std::string& out);
void mdfsFlush();

// One frame of the computer on the screen, with the servers kept in step (the
// E-Net server's console replaces the picture when it's showing).
int runFrame(Machine* m, uint32_t* pixels, size_t pixelCount, int16_t* audio, int maxSamples);
// A key for the computer on the screen (or the E-Net console when showing).
void setKey(Machine* m, int key, bool down);

}  // namespace netsvc

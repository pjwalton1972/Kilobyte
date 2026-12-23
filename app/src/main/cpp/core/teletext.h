// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Acorn's Teletext Adapter (ANE01) on the BBC's 1 MHz bus at &FC10-&FC13,
// and the broadcasts it receives.
//
// The adapter has four tuner presets (channels). In each TV field, during
// the 17 lines of the vertical blanking interval that carry teletext (the
// DEW signal), it captures up to 16 packets of 42 bytes into its own row
// memory, and interrupts at the end; the ATS ROM reads them out and builds
// pages from them.
//
//   &FC10  read: status      write: control (bits 0-1 channel, 2 teletext
//                            enable, 3 interrupt enable, 4 AFC, 5 spare)
//   &FC11  write: row (0-15), and back to the row's first byte
//   &FC12  read/write: the next byte of the row (64 to a row; the first is
//          the framing byte &27, then the packet's 42)
//   &FC13  read or write: clears INT, DOR and FIELD_SYNC
//
// Status: bits 0-3 the adapter's links, 4 FIELD_SYNC (a field has begun), 5 DEW
// (teletext lines now), 6 DOR (the last field's data wasn't read in time),
// 7 INT (the field's packets are in).
//
// The broadcasts: each channel takes its packets from a capture file (T42:
// packets of 42 bytes one after another, 16 to a field; or BeebEm's .dat
// captures, 860 bytes a field) or, live, from a packet server over TCP
// (42-byte packets, 32 to a frame of two fields, a packet starting with 0 is
// an empty line), which is how BeebEm takes them too.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace teletext {

constexpr int CHANNELS = 4, PACKETS = 16, PACKET = 42;

// A capture file for one channel (or all four with ch = -1): T42, or BeebEm's
// .dat when dat is set. Empty data takes the channel's file away.
void setFile(int ch, const uint8_t* data, size_t len, bool dat);
// A packet server: channel n connects to host:basePort+n. "" disconnects.
void setServer(const std::string& host, int basePort);
// A service's pages on a channel, from the .tti files in a folder (and its
// folders), with its vbit.conf's header if there is one; "" takes it away.
// Returns the number of pages read.
int setService(int ch, const std::string& folder, const std::string& name);
// There is a signal on the channel (a file, or a server connected).
bool tuned(int ch);
// Once a field: reads what the servers have sent.
void poll(bool evenField);
// The packets on a channel this field; present[i] when line i carries one.
void field(int ch, bool evenField, uint8_t pk[PACKETS][PACKET], bool present[PACKETS]);
// Back to the start of the capture files.
void rewind();

}  // namespace teletext

class TeletextAdapter {
public:
    bool fitted = false;
    void reset();
    uint8_t read(int reg);
    void write(int reg, uint8_t v);
    void tick(int cycles);                 // 2 MHz cycles
    int untilEvent() const { return timer; }       // cycles until tick() next does something
    bool irq() const { return fitted && ints && (status & 0x80); }
    void save(std::vector<uint8_t>& out) const;
    size_t load(const uint8_t* p, size_t n);   // bytes taken, 0 if too short

private:
    enum State : uint8_t { FIELD, FIELD_SYNC, DEW };
    uint8_t status = 0x0F, control = 0;
    bool ints = false, enable = false;
    uint8_t channel = 0, row = 0, col = 0;
    uint8_t rows[16][64] = {};
    State state = FIELD;
    int timer = 128;
    bool even = true;
};

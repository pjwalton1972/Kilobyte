// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A teletext service broadcast from its pages: the .tti files that VBIT2's
// services (NMS Ceefax, Teefax and the rest) are made of, sent as a TV
// station would, a field of packets at a time, for the Teletext Adapter.
//
// Each page goes out as Ceefax sent them: a header (row 0) with the time,
// the rows, its Fastext links (packet 27), then the magazine's page FF to
// close it. A page with subpages (a carousel) shows each in turn for its
// cycle time (CT). The header's words come from the service's vbit.conf
// (header_template, with VBIT2's %%# page, %%a day, %d date, %%b month,
// %H:%M/%S time), else the service's name.
#pragma once
#include <array>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace teletext {

struct TtiPage {
    int num = 0, sub = 0, seconds = 8;          // num: 0x100-0x8FF
    std::vector<std::string> rows;               // rows 1-24, 40 bytes or fewer (codes 0-31 the controls)
    std::array<int, 6> links{};                  // Fastext: red, green, yellow, cyan, (unused), index
};

// The pages in a .tti file (a page and its subpages), or none.
std::vector<TtiPage> parseTti(const std::string& text);
// vbit.conf's header_template, or "".
std::string headerTemplate(const std::string& vbitConf);

class PageService {
public:
    // Pages from any number of .tti files; the header template (32
    // characters, or "" for the name and the date and time).
    void set(std::vector<TtiPage> pages, const std::string& header, const std::string& name);
    bool empty() const { return pages.empty(); }
    // The next field's 16 packets (present[i] when line i carries one).
    void field(uint8_t pk[16][42], bool present[16]);
private:
    std::vector<TtiPage> pages;                 // sorted by page, then subpage
    std::string headerText, name;
    struct Slot { bool used = false, isHeader = false; int page = 0; std::array<uint8_t, 42> p{}; };
    std::vector<Slot> seq;
    size_t at = 0;
    void rebuild(std::time_t now);
    void fillHeader(std::array<uint8_t, 42>& p, int page, const std::tm& t) const;
};

}  // namespace teletext

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The teletext services VBIT2 offers (NMS Ceefax and its regions, Teefax,
// Oracle and the rest), fetched from their authors' own servers into a
// folder each, for the Teletext Adapter's channels (core/ttxservice).
#pragma once
#include <string>
#include <vector>

struct TtxService { const char* name; const char* kind; const char* url; const char* path; };
extern const std::vector<TtxService> TTX_SERVICES;
const TtxService* ttxService(const std::string& path);

// Brings a service's pages in root/<path> up to date (on a worker thread).
// Returns false, with why, when it couldn't; changed when anything did.
bool ttxUpdate(const std::string& root, const TtxService& s, bool& changed, std::string& why);

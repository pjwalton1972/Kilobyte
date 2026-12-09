// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
#include "machine.h"
#include <cstdint>
#include <vector>

// A new machine of this MachineId, given its ROM files joined together in the
// order the front end's profile lists them; nullptr for an unknown id.
Machine* createMachine(int id, const std::vector<uint8_t>& roms);

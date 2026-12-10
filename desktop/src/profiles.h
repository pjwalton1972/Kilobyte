// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The computers (generated from the Android app's Kotlin) and lookups on them.
#pragma once
#include "gen/profiles_gen.h"
#include "gen/roms_gen.h"
#include "platform.h"
#include <cstring>
#include <string>

inline const GenProfile* findProfile(const std::string& family) {
    for (const GenProfile* p = GEN_PROFILES; p->family; p++) if (family == p->family) return hiddenFamily(p->family) ? nullptr : p;
    return nullptr;
}
inline const GenModel* findModel(const GenProfile* p, int id) {
    for (const GenModel* m = p->models; m->name; m++) if (m->id == id) return m;
    return nullptr;
}
inline int defaultModel(const GenProfile* p) { return p->models[0].id; }
inline const GenKey* findKey(const GenProfile* p, int model, int androidKey) {
    for (const GenKey* k = p->keys; k->androidKey != -1; k++) if (k->model == model && k->androidKey == androidKey) return k;
    return nullptr;
}
inline const GenTypeKey* findTypeKey(const GenProfile* p, int model, int ch) {
    for (const GenTypeKey* k = p->typing; k->ch != -1; k++) if (k->model == model && k->ch == ch) return k;
    return nullptr;
}
inline const GenModelLayout* findLayouts(const GenProfile* p, int model) {
    for (const GenModelLayout* l = p->layouts; l->compact || l->full || l->model; l++) if (l->model == model) return l;
    return nullptr;
}
inline int romSize(const std::string& name) {
    for (const GenRomSize* r = GEN_ROM_SIZES; r->name; r++) if (name == r->name) return r->size;
    return 0;
}
inline const char* freeRom(const std::string& name) {
    for (const GenFreeRom* r = GEN_FREE_ROMS; r->name; r++) if (name == r->name) return r->replacement;
    return nullptr;
}
inline bool optionalRom(const std::string& name) {
    for (const char* const* r = GEN_OPTIONAL_ROMS; *r; r++) if (name == *r) return true;
    return false;
}
inline bool hasFileType(const GenProfile* p, const std::string& ext) {
    for (const char* const* t = p->fileTypes; *t; t++) if (ext == *t) return true;
    return false;
}

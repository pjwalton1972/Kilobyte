// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Makes a machine from its id and its ROM files (shared by Android and desktop).
#include "factory.h"
#include "machines/spectrum/spectrum.h"
#include "machines/cpc/cpc.h"
#include "machines/c64/c64.h"
#include "machines/vic20/vic20.h"
#include "machines/bbc/bbc.h"
#include "machines/apple2/apple2.h"
#include "machines/zx81/zx81.h"
#include "machines/atari/atari.h"
#include "machines/electron/electron.h"
#include "machines/oric/oric.h"
#include "machines/dragon/dragon.h"
#include "machines/trs80/trs80.h"
#include "machines/pc/pc.h"
#include "machines/atarist/atarist.h"
#include "machines/mac/mac.h"
#include "machines/amiga/amiga.h"
#include "machines/msx/msx.h"
#include "machines/atom/atom.h"
#include "machines/acornsys/acornsys.h"
#include "machines/sorcerer/sorcerer.h"
#include "machines/triplex/triplex.h"
#include "machines/m20/m20.h"
#include "machines/c900/c900.h"
#include "machines/plus4/plus4.h"
#include "machines/c128/c128.h"
#include "machines/victor9k/victor9k.h"
#include "machines/max80/max80.h"
#include "machines/apricot/apricot.h"
#include "machines/plexus/plexus.h"
#include "machines/archimedes/archimedes.h"
#include "machines/apple2gs/apple2gs.h"
#include "machines/lisa/lisa.h"
#include "machines/ti99/ti99.h"
#include "machines/pet/pet.h"
#include "machines/rainbow/rainbow.h"
#include "machines/ql/ql.h"
#include "machines/pc/pcdisk.h"
#ifndef KB_RETROBEEB            // (sources.cmake leaves their files out of it)
#include "machines/pc486/pc486.h"
#include "machines/imac/imac.h"
#endif
#include "machines/rm/rm380z.h"
#include "machines/rm/rm480z.h"
#include "machines/cpm/osborne1.h"
#include "machines/cpm/osbexec.h"
#include "machines/cpm/kaypro.h"
#include "machines/pcw/pcw.h"
#include "machines/lynx/lynx.h"
#include "machines/newbrain/newbrain.h"
#include "machines/s100/s100.h"
#include "machines/s100/sol20.h"
#include "machines/rm/nimbus.h"

Machine* createMachine(int id, const std::vector<uint8_t>& r) {
    Machine* m = nullptr;
    switch (id) {
        case MACHINE_SPECTRUM: m = new Spectrum(r.data(), r.size(), Spectrum::MODEL_128K); break;
        case MACHINE_CPC: m = new Cpc(r.data(), r.size(), Cpc::MODEL_6128); break;
        case MACHINE_C64: m = new C64(r.data(), r.size()); break;
        case MACHINE_VIC20: m = new Vic20(r.data(), r.size()); break;
        case MACHINE_BBC: m = new Bbc(r.data(), r.size()); break;
        case MACHINE_APPLE2: m = new Apple2(r.data(), r.size()); break;
        case MACHINE_ZX81: m = new Zx81(r.data(), r.size()); break;
        case MACHINE_ATARI: m = new Atari(r.data(), r.size()); break;
        case MACHINE_ELECTRON: m = new Electron(r.data(), r.size()); break;
        case MACHINE_ORIC: m = new Oric(r.data(), r.size()); break;
        case MACHINE_DRAGON: m = new Dragon(r.data(), r.size()); break;
        case MACHINE_COCO: m = new Dragon(r.data(), r.size(), true); break;
        case MACHINE_TRS80: m = new Trs80(r.data(), r.size()); break;
        case MACHINE_PC: m = new Pc(r.data(), r.size()); break;
        case MACHINE_PC1512: m = new Pc(r.data(), r.size(), 1512); break;
        case MACHINE_PCW: m = new Pcw(r.data(), r.size()); break;
        case MACHINE_LYNX: m = new Lynx(r.data(), r.size()); break;
        case MACHINE_NEWBRAIN: m = new NewBrain(r.data(), r.size()); break;
        case MACHINE_ALTAIR: m = new S100(); break;
        case MACHINE_C900: m = new C900(r.data(), r.size()); break;
        case MACHINE_M20: m = new M20(r.data(), r.size()); break;
        case MACHINE_TRIPLEX: m = new Triplex(r.data(), r.size()); break;
        case MACHINE_SORCERER: m = new Sorcerer(r.data(), r.size()); break;
        case MACHINE_SOL20: m = new Sol20(r.data(), r.size()); break;
        case MACHINE_PC1640: m = new Pc(r.data(), r.size(), 1640); break;
        case MACHINE_ATARIST: m = new AtariST(r.data(), r.size()); break;
        case MACHINE_MAC: m = new Mac(r.data(), r.size()); break;
        case MACHINE_AMIGA: m = new Amiga(r.data(), r.size()); break;
        case MACHINE_MSX: m = new Msx(r.data(), r.size()); break;
        case MACHINE_ACORNSYS: m = new AcornSystem(r.data(), r.size()); break;
        case MACHINE_ATOM: m = new Atom(r.data(), r.size()); break;
        case MACHINE_PLUS4: m = new Plus4(r.data(), r.size()); break;
        case MACHINE_C128: m = new C128(r.data(), r.size()); break;
        case MACHINE_VICTOR9K: m = new Victor9k(r.data(), r.size()); break;
        case MACHINE_MAX80: m = new Max80(r.data(), r.size()); break;
        case MACHINE_APRICOT: m = new Apricot(r.data(), r.size()); break;
        case MACHINE_PLEXUS: m = new Plexus(r.data(), r.size()); break;
        case MACHINE_ARCHIMEDES: m = new Archimedes(r.data(), r.size()); break;
        case MACHINE_APPLE2GS: m = new AppleIIgs(r.data(), r.size()); break;
        case MACHINE_LISA: m = new Lisa(r.data(), r.size()); break;
        case MACHINE_TI99: m = new Ti99(r.data(), r.size()); break;
        case MACHINE_PET: m = new Pet(r.data(), r.size()); break;
        case MACHINE_RAINBOW: m = new Rainbow(r.data(), r.size()); break;
        case MACHINE_QL: m = new Ql(r.data(), r.size()); break;
#ifndef KB_RETROBEEB
        case MACHINE_PC486: m = new Pc486(r.data(), r.size()); break;
        case MACHINE_PENTIUM: m = new Pc486(r.data(), r.size(), Pc486::BOARD_P5); break;
        case MACHINE_IMAC: m = new IMac(r.data(), r.size()); break;
#endif
        case MACHINE_RM380Z: m = new Rm380z(r.data(), r.size()); break;
        case MACHINE_RM480Z: m = new Rm480z(r.data(), r.size()); break;
        case MACHINE_NIMBUS: m = new Nimbus(r.data(), r.size()); break;
        case MACHINE_OSBORNE1: m = new Osborne1(r.data(), r.size()); break;
        case MACHINE_OSBEXEC: m = new OsborneExec(r.data(), r.size()); break;
        case MACHINE_KAYPRO: m = new KayproII(r.data(), r.size()); break;
        default: break;
    }
    return m;
}

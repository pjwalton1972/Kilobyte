// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// JNI glue between Kotlin (uk.kilobyteduo.NativeMachine) and the C++ machines.
#include <jni.h>
#include <cstdio>
#include <memory>
#include <mutex>
#include <cstring>
#include <string>
#include <vector>
#include "core/machine.h"
#include "machines/spectrum/spectrum.h"
#include "machines/cpc/cpc.h"
#include "machines/c64/c64.h"
#include "machines/vic20/vic20.h"
#include "machines/bbc/bbc.h"
#include "core/econetfs.h"
#include "core/econetaun.h"
#include "machines/mdfs/mdfs.h"
#include "machines/apple2/apple2.h"
#include "machines/zx81/zx81.h"
#include "machines/atari/atari.h"
#include "machines/electron/electron.h"
#include "machines/oric/oric.h"
#include "machines/dragon/dragon.h"
#include "machines/trs80/trs80.h"
#include <zlib.h>
#include "machines/pc/pc.h"
#include "machines/atarist/atarist.h"
#include "machines/mac/mac.h"
#include "machines/amiga/amiga.h"
#include "machines/msx/msx.h"
#include "machines/atom/atom.h"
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
#include "machines/pc486/pc486.h"

static Machine* M(jlong h) { return reinterpret_cast<Machine*>(h); }

extern "C" {

JNIEXPORT jlong JNICALL
Java_uk_kilobyteduo_NativeMachine_nCreate(JNIEnv* env, jclass, jint id, jbyteArray rom) {
    jsize n = env->GetArrayLength(rom);
    std::vector<uint8_t> r(n);
    env->GetByteArrayRegion(rom, 0, n, reinterpret_cast<jbyte*>(r.data()));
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
        case MACHINE_ATARIST: m = new AtariST(r.data(), r.size()); break;
        case MACHINE_MAC: m = new Mac(r.data(), r.size()); break;
        case MACHINE_AMIGA: m = new Amiga(r.data(), r.size()); break;
        case MACHINE_MSX: m = new Msx(r.data(), r.size()); break;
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
        case MACHINE_PC486: m = new Pc486(r.data(), r.size()); break;
        default: break;
    }
    return reinterpret_cast<jlong>(m);
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nDestroy(JNIEnv*, jclass, jlong h) { delete M(h); }

JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nWidth(JNIEnv*, jclass, jlong h) { return M(h)->width(); }

JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nHeight(JNIEnv*, jclass, jlong h) { return M(h)->height(); }

JNIEXPORT jdouble JNICALL
Java_uk_kilobyteduo_NativeMachine_nFrameRate(JNIEnv*, jclass, jlong h) { return M(h)->frameRate(); }

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nReset(JNIEnv*, jclass, jlong h) { M(h)->reset(); }

// Amcom's E-Net file server: a second BBC Micro running WFS from its own
// Winchester, on the same virtual Econet, run frame by frame alongside the
// computer on the screen. Its screen and keyboard can be swapped in (the
// server's console, where *REPORT shows the network).
static std::mutex enetLock;
static std::unique_ptr<Bbc> enetServer;
static bool enetConsole = false;
static std::vector<uint32_t> enetPixels(Bbc::W * Bbc::H);
static std::vector<int16_t> enetAudio(4096);

// SJ Research's MDFS file server: the Z80 box itself, running SJ's own
// software from its system floppy, on the same virtual Econet (it keeps
// time with the computer on the screen).
static std::unique_ptr<Mdfs> mdfsServer;
static std::string mdfsDisc, mdfsHd, mdfsSettings, mdfsSerialOut;
static FILE* mdfsPrinter = nullptr;
static uint8_t mdfsSaved[Mdfs::NV_SIZE];

static void mdfsFlush() {
    if (!mdfsServer) return;
    if (!mdfsHd.empty()) mdfsServer->hd.flushFile(mdfsHd);
    uint8_t nv[Mdfs::NV_SIZE];
    mdfsServer->getSettings(nv);
    if (!mdfsSettings.empty() && memcmp(nv, mdfsSaved, sizeof nv) != 0) {
        FILE* f = fopen(mdfsSettings.c_str(), "wb");
        if (f) { if (fwrite(nv, 1, sizeof nv, f) == sizeof nv) memcpy(mdfsSaved, nv, sizeof nv); fclose(f); }
    }
    if (!mdfsServer->floppy[0].dirty) return;
    std::string tmp = mdfsDisc + ".writing";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return;
    auto& d = mdfsServer->floppy[0].data;
    bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
    ok = fclose(f) == 0 && ok;
    if (ok && rename(tmp.c_str(), mdfsDisc.c_str()) == 0) mdfsServer->floppy[0].dirty = false;
    else remove(tmp.c_str());
}

JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nRunFrame(JNIEnv* env, jclass, jlong h, jintArray pixels, jshortArray audio) {
    jint* px = env->GetIntArrayElements(pixels, nullptr);
    jshort* au = env->GetShortArrayElements(audio, nullptr);
    int n = M(h)->runFrame(reinterpret_cast<uint32_t*>(px), au, env->GetArrayLength(audio));
    {
        std::lock_guard<std::mutex> g(enetLock);
        if (mdfsServer) {
            double fps = M(h)->frameRate();
            mdfsServer->runSlice(long(Mdfs::HZ / (fps > 1 ? fps : 50)));
        }
        if (enetServer) {
            enetServer->runFrame(enetPixels.data(), enetAudio.data(), int(enetAudio.size()));
            if (enetConsole && dynamic_cast<Bbc*>(M(h)) && env->GetArrayLength(pixels) >= jsize(enetPixels.size()))
                memcpy(px, enetPixels.data(), enetPixels.size() * sizeof(uint32_t));
        }
    }
    env->ReleaseShortArrayElements(audio, au, 0);
    env->ReleaseIntArrayElements(pixels, px, 0);
    return n;
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nSetKey(JNIEnv*, jclass, jlong h, jint key, jboolean down) {
    {
        std::lock_guard<std::mutex> g(enetLock);
        if (enetServer && enetConsole && dynamic_cast<Bbc*>(M(h))) { enetServer->setKey(key, down); return; }
    }
    M(h)->setKey(key, down);
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nSetJoystick(JNIEnv*, jclass, jlong h, jint bits) {
    M(h)->setJoystick((uint8_t)bits);
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nSetMouse(JNIEnv*, jclass, jlong h, jint dx, jint dy, jint buttons) {
    M(h)->setMouse(dx, dy, buttons);
}

JNIEXPORT jboolean JNICALL
Java_uk_kilobyteduo_NativeMachine_nHasMouse(JNIEnv*, jclass, jlong h) {
    return M(h)->hasMouse();
}

JNIEXPORT jstring JNICALL
Java_uk_kilobyteduo_NativeMachine_nLoad(JNIEnv* env, jclass, jlong h, jbyteArray data, jstring ext, jboolean autoStart) {
    jsize n = env->GetArrayLength(data);
    std::vector<uint8_t> d(n);
    env->GetByteArrayRegion(data, 0, n, reinterpret_cast<jbyte*>(d.data()));
    const char* e = env->GetStringUTFChars(ext, nullptr);
    std::string err, sext(e);
    env->ReleaseStringUTFChars(ext, e);
    bool ok = M(h)->load(d.data(), d.size(), sext, autoStart, err);
    return ok ? nullptr : env->NewStringUTF(err.c_str());
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nTapePlay(JNIEnv*, jclass, jlong h, jboolean play) { M(h)->tapePlay(play); }

JNIEXPORT jboolean JNICALL
Java_uk_kilobyteduo_NativeMachine_nTapePlaying(JNIEnv*, jclass, jlong h) { return M(h)->tapePlaying(); }

JNIEXPORT jboolean JNICALL
Java_uk_kilobyteduo_NativeMachine_nTapeLoaded(JNIEnv*, jclass, jlong h) { return M(h)->tapeLoaded(); }

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nTapeRewind(JNIEnv*, jclass, jlong h) { M(h)->tapeRewind(); }

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nTapeEject(JNIEnv*, jclass, jlong h) { M(h)->tapeEject(); }

JNIEXPORT jbyteArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nSaveState(JNIEnv* env, jclass, jlong h) {
    std::vector<uint8_t> raw = M(h)->saveState();
    // Compressed: "KZ", the original size (4 bytes, little-endian), then zlib data.
    uLongf clen = compressBound(raw.size());
    std::vector<uint8_t> s(6 + clen);
    if (compress2(s.data() + 6, &clen, raw.data(), raw.size(), 1) == Z_OK) {
        s[0] = 'K'; s[1] = 'Z';
        for (int i = 0; i < 4; i++) s[2 + i] = uint8_t(raw.size() >> (8 * i));
        s.resize(6 + clen);
    } else {
        s = std::move(raw);
    }
    jbyteArray a = env->NewByteArray((jsize)s.size());
    env->SetByteArrayRegion(a, 0, (jsize)s.size(), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}

JNIEXPORT jboolean JNICALL
Java_uk_kilobyteduo_NativeMachine_nLoadState(JNIEnv* env, jclass, jlong h, jbyteArray data) {
    jsize n = env->GetArrayLength(data);
    std::vector<uint8_t> d(n);
    env->GetByteArrayRegion(data, 0, n, reinterpret_cast<jbyte*>(d.data()));
    if (n > 6 && d[0] == 'K' && d[1] == 'Z') {
        uLongf len = d[2] | (d[3] << 8) | (d[4] << 16) | (uLongf(d[5]) << 24);
        std::vector<uint8_t> raw(len);
        if (uncompress(raw.data(), &len, d.data() + 6, d.size() - 6) != Z_OK) return false;
        raw.resize(len);
        return M(h)->loadState(raw.data(), raw.size());
    }
    return M(h)->loadState(d.data(), d.size());
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nSetOption(JNIEnv*, jclass, jlong h, jint id, jint value) {
    M(h)->setOption(id, value);
}

JNIEXPORT jstring JNICALL
Java_uk_kilobyteduo_NativeMachine_nKeyboardDisplay(JNIEnv* env, jclass, jlong h) {
    std::string t = M(h)->keyboardDisplay();
    for (auto& c : t) if (uint8_t(c) < 0x20 || uint8_t(c) > 0x7E) c = ' ';
    return env->NewStringUTF(t.c_str());
}

JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nGetOption(JNIEnv*, jclass, jlong h, jint id) {
    return M(h)->getOption(id);
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nDiskEject(JNIEnv*, jclass, jlong h) { M(h)->diskEject(); }

JNIEXPORT jdouble JNICALL
Java_uk_kilobyteduo_NativeMachine_nPixelAspect(JNIEnv*, jclass, jlong h) { return M(h)->pixelAspect(); }

JNIEXPORT jintArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nDisplayArea(JNIEnv* env, jclass, jlong h) {
    int r[4];
    M(h)->displayArea(r);
    jintArray a = env->NewIntArray(4);
    env->SetIntArrayRegion(a, 0, 4, r);
    return a;
}

JNIEXPORT jbyteArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nDiskImage(JNIEnv* env, jclass, jlong h) {
    std::vector<uint8_t> s = M(h)->diskImage();
    jbyteArray a = env->NewByteArray((jsize)s.size());
    env->SetByteArrayRegion(a, 0, (jsize)s.size(), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nTapeImage(JNIEnv* env, jclass, jlong h) {
    std::vector<uint8_t> s = M(h)->tapeImage();
    jbyteArray a = env->NewByteArray((jsize)s.size());
    env->SetByteArrayRegion(a, 0, (jsize)s.size(), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}

extern "C" JNIEXPORT jstring JNICALL
Java_uk_kilobyteduo_NativeMachine_nTapeImageExt(JNIEnv* env, jclass, jlong h) {
    return env->NewStringUTF(M(h)->tapeImageExt().c_str());
}

// ---- WiFi modem: swap bytes with the machine's serial port once a frame
extern "C" JNIEXPORT jbyteArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nSerialExchange(JNIEnv* env, jclass, jlong h, jbyteArray in, jboolean enabled, jboolean carrier) {
    SerialLink& s = M(h)->serial;
    s.enabled = enabled;
    s.carrier = carrier;
    if (!enabled) { s.toHost.clear(); s.toMachine.clear(); }
    if (in) {
        jsize n = env->GetArrayLength(in);
        if (n > 0) {
            std::vector<uint8_t> b(static_cast<size_t>(n));
            env->GetByteArrayRegion(in, 0, n, reinterpret_cast<jbyte*>(b.data()));
            if (enabled) s.toMachine.insert(s.toMachine.end(), b.begin(), b.end());
        }
    }
    std::vector<uint8_t> out(s.toHost.begin(), s.toHost.end());
    s.toHost.clear();
    jbyteArray a = env->NewByteArray((jsize)out.size());
    env->SetByteArrayRegion(a, 0, (jsize)out.size(), reinterpret_cast<const jbyte*>(out.data()));
    return a;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_uk_kilobyteduo_NativeMachine_nHasSerialPort(JNIEnv*, jclass, jlong h) { return M(h)->hasSerialPort(); }

// ---- PC: hard disks

static jbyteArray toJava(JNIEnv* env, const std::vector<uint8_t>& s) {
    jbyteArray a = env->NewByteArray((jsize)s.size());
    env->SetByteArrayRegion(a, 0, (jsize)s.size(), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}

static std::vector<uint8_t> fromJava(JNIEnv* env, jbyteArray a) {
    if (!a) return {};
    jsize n = env->GetArrayLength(a);
    std::vector<uint8_t> v(n);
    env->GetByteArrayRegion(a, 0, n, reinterpret_cast<jbyte*>(v.data()));
    return v;
}

JNIEXPORT jbyteArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nPcTakeHardDisk(JNIEnv* env, jclass, jlong h) {
    return toJava(env, M(h)->takeHardDisk());
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nPcRemoveHardDisk(JNIEnv*, jclass, jlong h) {
    M(h)->removeHardDisk();
}

static std::string fromJavaString(JNIEnv* env, jstring s) {
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string r(c ? c : "");
    if (c) env->ReleaseStringUTFChars(s, c);
    return r;
}

JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nAttachHardDiskFile(JNIEnv* env, jclass, jlong h, jstring path) {
    return M(h)->attachHardDiskFile(fromJavaString(env, path));
}

// A CD image in the CD-ROM drive: null when done, else why not.
JNIEXPORT jstring JNICALL
Java_uk_kilobyteduo_NativeMachine_nAttachCdFile(JNIEnv* env, jclass, jlong h, jstring path) {
    std::string err;
    int r = M(h)->attachCdFile(fromJavaString(env, path), err);
    if (r == 0) return nullptr;
    if (r < 0) err = "This computer has no CD-ROM drive";
    return env->NewStringUTF(err.c_str());
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nEjectCd(JNIEnv*, jclass, jlong h) { M(h)->ejectCd(); }

// A FreeDOS (or blank) hard disk image written straight to a file: 0 = done.
JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nPcMakeHardDiskFile(JNIEnv* env, jclass, jstring path, jint sizeMB, jbyteArray freedosImg,
                                                      jstring config, jstring autoexec) {
    std::string p = fromJavaString(env, path);
    std::vector<uint8_t> fd = freedosImg ? fromJava(env, freedosImg) : std::vector<uint8_t>();
    FILE* f = fopen(p.c_str(), "wb");
    if (!f) return 1;
    if (fd.empty()) {
        // Blank: no partitions, for an operating system's own setup to prepare.
        bool ok = fseek(f, long(sizeMB) * 1024 * 1024 - 1, SEEK_SET) == 0 && fputc(0, f) != EOF;
        fclose(f);
        return ok ? 0 : 1;
    }
    std::vector<pcdisk::File> files, sys;
    pcdisk::listFiles(fd, sys, true);
    for (auto& s : sys) if (s.path != "AUTOEXEC.BAT" && s.path != "CONFIG.SYS") files.push_back(std::move(s));
    auto add = [&](const char* name, jstring js) {
        if (!js) return;
        std::string s = fromJavaString(env, js);
        files.push_back({name, std::vector<uint8_t>(s.begin(), s.end())});
    };
    add("CONFIG.SYS", config);
    add("AUTOEXEC.BAT", autoexec);
    std::string err;
    std::vector<uint8_t> img = pcdisk::makeHardDisk(sizeMB, files, "KILOBYTE", err);
    bool ok = !img.empty() && fwrite(img.data(), 1, img.size(), f) == img.size();
    fclose(f);
    return ok ? 0 : 1;
}

// The built-in Econet file server (station 254), serving a folder; null switches it off.
JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nEconetServe(JNIEnv* env, jclass, jstring path) {
    static EconetFileServer fs;
    std::string p = path ? fromJavaString(env, path) : "";
    if (p != fs.folder()) fs.serve(p);
}

// Start the E-Net server (roms: the BBC's ROM set; wfs: the WFS ROM; hd: its
// Winchester), or stop it (roms null). Returns 0, or 1 if the disc can't be opened.
JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nEnetServer(JNIEnv* env, jclass, jbyteArray roms, jbyteArray wfs, jstring hd, jint station) {
    std::lock_guard<std::mutex> g(enetLock);
    if (enetServer) { enetServer->flushHardDiskFile(""); enetServer.reset(); }
    enetConsole = false;
    if (!roms) return 0;
    std::vector<uint8_t> r(size_t(env->GetArrayLength(roms))), w(size_t(env->GetArrayLength(wfs)));
    env->GetByteArrayRegion(roms, 0, jsize(r.size()), reinterpret_cast<jbyte*>(r.data()));
    env->GetByteArrayRegion(wfs, 0, jsize(w.size()), reinterpret_cast<jbyte*>(w.data()));
    std::unique_ptr<Bbc> b(new Bbc(r.data(), r.size()));
    b->setOption(OPT_ECONET, station);
    if (b->attachHardDiskFile(fromJavaString(env, hd)) != 0) return 1;
    std::string err;
    b->load(w.data(), w.size(), "rom", true, err);
    // Select WFS, open the network to the stations, and show the network log.
    b->typeLater("*WFS\r*NETON\r*REPORT\r", 100);
    enetServer = std::move(b);
    return 0;
}

// Start the SJ MDFS server (rom: its 8K boot ROM; disc: its 800K system
// floppy; hd: a hard disc image on its SCSI bus, or null; settings: where
// the clock chip's memory is kept), or stop it (rom null). The server's
// printer output (its system messages) goes to printer, if given. utility
// starts it with the key turned to utility mode (SJ's menu on the serial
// port; see nMdfsTerminal).
// Returns 0, 1 if the floppy can't be read, 2 if the ROM is too short,
// 3 if the hard disc can't be read.
JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nMdfsServer(JNIEnv* env, jclass, jbyteArray rom, jstring disc, jstring printer,
                                              jstring hd, jstring settings, jboolean utility) {
    std::lock_guard<std::mutex> g(enetLock);
    if (mdfsServer) { mdfsFlush(); mdfsServer.reset(); }
    if (mdfsPrinter) { fclose(mdfsPrinter); mdfsPrinter = nullptr; }
    mdfsSerialOut.clear();
    if (!rom) return 0;
    std::vector<uint8_t> r(size_t(env->GetArrayLength(rom)));
    env->GetByteArrayRegion(rom, 0, jsize(r.size()), reinterpret_cast<jbyte*>(r.data()));
    std::unique_ptr<Mdfs> m(new Mdfs());
    if (!m->loadRom(r.data(), r.size())) return 2;
    mdfsDisc = fromJavaString(env, disc);
    FILE* f = fopen(mdfsDisc.c_str(), "rb");
    if (!f) return 1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 4 * 1024 * 1024) { fclose(f); return 1; }
    m->floppy[0].data.resize(size_t(n));
    bool ok = fread(m->floppy[0].data.data(), 1, size_t(n), f) == size_t(n);
    fclose(f);
    if (!ok) return 1;
    mdfsHd = hd ? fromJavaString(env, hd) : std::string();
    if (!mdfsHd.empty() && m->hd.attachFile(mdfsHd) != 0) return 3;
    mdfsSettings = settings ? fromJavaString(env, settings) : std::string();
    bool keep = false;
    if (!mdfsSettings.empty()) {
        FILE* s = fopen(mdfsSettings.c_str(), "rb");
        if (s) { keep = fread(mdfsSaved, 1, sizeof mdfsSaved, s) == sizeof mdfsSaved; fclose(s); }
        if (keep) m->setSettings(mdfsSaved);
    }
    if (printer) {
        mdfsPrinter = fopen(fromJavaString(env, printer).c_str(), "ab");
        m->parallel = [](uint8_t v) {
            if (!mdfsPrinter) return;
            fputc(v == 0x0D ? '\n' : v, mdfsPrinter);
            if (v == 0x0D) fflush(mdfsPrinter);
        };
    }
    m->sio.txByte = [](int ch, uint8_t v) {
        v &= 0x7F;
        if (ch == 1 && mdfsSerialOut.size() < 65536 && (v >= 0x20 || v == 0x08 || v == 0x0A || v == 0x0C || v == 0x0D)) mdfsSerialOut.push_back(char(v));
    };
    m->powerOn(utility, keep);
    m->attachNet(true);
    mdfsServer = std::move(m);
    return 0;
}

// The MDFS box's serial port: type text into it, and get back what it has
// sent since the last call (null if the box isn't running).
JNIEXPORT jstring JNICALL
Java_uk_kilobyteduo_NativeMachine_nMdfsTerminal(JNIEnv* env, jclass, jstring typed) {
    std::lock_guard<std::mutex> g(enetLock);
    if (!mdfsServer) return nullptr;
    if (typed) for (char c : fromJavaString(env, typed)) mdfsServer->sio.rxQueue[1].push_back(uint8_t(c == '\n' ? '\r' : c));
    std::string out;
    out.swap(mdfsSerialOut);
    return env->NewStringUTF(out.c_str());
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nMdfsFlush(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> g(enetLock);
    mdfsFlush();
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nEnetConsole(JNIEnv*, jclass, jboolean on) {
    std::lock_guard<std::mutex> g(enetLock);
    enetConsole = on && enetServer;
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nEnetFlush(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> g(enetLock);
    if (enetServer) enetServer->flushHardDiskFile("");
}

// The AUN (Econet over UDP) link: port 0 stops it. hosts: lines of "station host[:port]".
JNIEXPORT jboolean JNICALL
Java_uk_kilobyteduo_NativeMachine_nEconetAun(JNIEnv* env, jclass, jint port, jint local, jint fs, jstring hosts) {
    static EconetAun aun;
    if (port <= 0) { aun.stop(); return JNI_TRUE; }
    std::vector<EconetAun::Host> list;
    std::string text = hosts ? fromJavaString(env, hosts) : "";
    size_t p = 0;
    while (p < text.size()) {
        size_t e = text.find_first_of("\n;", p);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(p, e - p);
        p = e + 1;
        for (auto& c : line) if (c == '=' || c == '\t' || c == ',') c = ' ';
        int st = 0, hp = 32768; char h[128] = {0};
        if (sscanf(line.c_str(), "%d %127s", &st, h) != 2 || st < 1 || st > 254) continue;
        std::string host = h;
        size_t c = host.rfind(':');
        if (c != std::string::npos) { hp = atoi(host.c_str() + c + 1); host.resize(c); }
        list.push_back({uint8_t(st), host, uint16_t(hp)});
    }
    return aun.start(uint16_t(port), uint8_t(local), uint8_t(fs), list) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nArcMakeHardDisc(JNIEnv* env, jclass, jstring path, jint megabytes, jstring name) {
    std::vector<uint8_t> d = Archimedes::makeHardDisc(megabytes, fromJavaString(env, name));
    FILE* f = fopen(fromJavaString(env, path).c_str(), "wb");
    if (!f) return 1;
    bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
    if (fclose(f) != 0) ok = false;
    return ok ? 0 : 1;
}

JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nAmigaMakeHardDisk(JNIEnv* env, jclass, jstring path, jint megabytes, jstring name) {
    std::vector<uint8_t> d = Amiga::makeHardDisk(megabytes, fromJavaString(env, name));
    FILE* f = fopen(fromJavaString(env, path).c_str(), "wb");
    if (!f) return 1;
    bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
    if (fclose(f) != 0) ok = false;
    return ok ? 0 : 1;
}

JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nGsMakeHardDisk(JNIEnv* env, jclass, jstring path, jint megabytes, jstring name) {
    std::vector<uint8_t> d = AppleIIgs::makeHardDisk(megabytes, fromJavaString(env, name));
    FILE* f = fopen(fromJavaString(env, path).c_str(), "wb");
    if (!f) return 1;
    bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
    if (fclose(f) != 0) ok = false;
    return ok ? 0 : 1;
}

JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nLisaMakeHardDisk(JNIEnv* env, jclass, jstring path, jint blocks) {
    std::vector<uint8_t> d = Lisa::makeHardDisk(blocks);
    FILE* f = fopen(fromJavaString(env, path).c_str(), "wb");
    if (!f) return 1;
    bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
    if (fclose(f) != 0) ok = false;
    return ok ? 0 : 1;
}

// A blank formatted PET disk: 0 = .D64 (4040), 1 = .D80 (8050), 2 = .D82 (8250).
JNIEXPORT jbyteArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nPetMakeDisk(JNIEnv* env, jclass, jint kind, jstring name) {
    std::vector<uint8_t> d = Pet::makeDisk(kind, fromJavaString(env, name));
    jbyteArray a = env->NewByteArray((jsize)d.size());
    env->SetByteArrayRegion(a, 0, (jsize)d.size(), (const jbyte*)d.data());
    return a;
}

JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nFlushHardDiskFile(JNIEnv* env, jclass, jlong h, jstring path) {
    return M(h)->flushHardDiskFile(fromJavaString(env, path));
}

// A FAT16 hard disk image: FreeDOS's system files (from its boot floppy) when
// given, then the files named, and AUTOEXEC.BAT. Returns null on error.
JNIEXPORT jbyteArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nPcMakeHardDisk(JNIEnv* env, jclass, jint sizeMB, jbyteArray freedosImg,
                                                  jobjectArray names, jobjectArray datas, jstring autoexec) {
    std::vector<pcdisk::File> files;
    std::vector<uint8_t> fd = fromJava(env, freedosImg);
    if (!fd.empty()) {
        std::vector<pcdisk::File> sys;
        pcdisk::listFiles(fd, sys, true);
        for (auto& f : sys) if (f.path != "AUTOEXEC.BAT") files.push_back(std::move(f));
    }
    jsize n = names ? env->GetArrayLength(names) : 0;
    for (jsize i = 0; i < n; i++) {
        auto js = (jstring) env->GetObjectArrayElement(names, i);
        const char* c = env->GetStringUTFChars(js, nullptr);
        pcdisk::File f;
        f.path = c;
        env->ReleaseStringUTFChars(js, c);
        auto jb = (jbyteArray) env->GetObjectArrayElement(datas, i);
        f.data = fromJava(env, jb);
        env->DeleteLocalRef(js);
        env->DeleteLocalRef(jb);
        files.push_back(std::move(f));
    }
    if (autoexec) {
        const char* c = env->GetStringUTFChars(autoexec, nullptr);
        std::string s(c);
        env->ReleaseStringUTFChars(autoexec, c);
        files.push_back({"AUTOEXEC.BAT", std::vector<uint8_t>(s.begin(), s.end())});
    }
    std::string err;
    std::vector<uint8_t> img = pcdisk::makeHardDisk(sizeMB, files, "KILOBYTE", err);
    if (img.empty()) return nullptr;
    return toJava(env, img);
}

}  // extern "C"

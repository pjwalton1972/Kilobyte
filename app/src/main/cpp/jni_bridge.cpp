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
#include "core/factory.h"
#include "core/netservices.h"
#include "core/teletext.h"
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

static Machine* M(jlong h) { return reinterpret_cast<Machine*>(h); }

extern "C" {

JNIEXPORT jlong JNICALL
Java_uk_kilobyteduo_NativeMachine_nCreate(JNIEnv* env, jclass, jint id, jbyteArray rom) {
    jsize n = env->GetArrayLength(rom);
    std::vector<uint8_t> r(n);
    env->GetByteArrayRegion(rom, 0, n, reinterpret_cast<jbyte*>(r.data()));
    Machine* m = createMachine(id, r);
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

JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nRunFrame(JNIEnv* env, jclass, jlong h, jintArray pixels, jshortArray audio) {
    jint* px = env->GetIntArrayElements(pixels, nullptr);
    jshort* au = env->GetShortArrayElements(audio, nullptr);
    int n = netsvc::runFrame(M(h), reinterpret_cast<uint32_t*>(px), size_t(env->GetArrayLength(pixels)), au, env->GetArrayLength(audio));
    env->ReleaseShortArrayElements(audio, au, 0);
    env->ReleaseIntArrayElements(pixels, px, 0);
    return n;
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nSetKey(JNIEnv*, jclass, jlong h, jint key, jboolean down) {
    netsvc::setKey(M(h), key, down);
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

// Drives B/DF1: and on (drive 0 is the one nLoad/nDiskImage use).
JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nFloppyDrives(JNIEnv*, jclass, jlong h) { return M(h)->floppyDrives(); }

JNIEXPORT jstring JNICALL
Java_uk_kilobyteduo_NativeMachine_nDriveLoad(JNIEnv* env, jclass, jlong h, jint d, jbyteArray data, jstring ext) {
    jsize n = env->GetArrayLength(data);
    std::vector<uint8_t> b(n);
    env->GetByteArrayRegion(data, 0, n, reinterpret_cast<jbyte*>(b.data()));
    const char* e = env->GetStringUTFChars(ext, nullptr);
    std::string err, sext(e);
    env->ReleaseStringUTFChars(ext, e);
    return M(h)->driveLoad(d, b.data(), b.size(), sext, err) ? nullptr : env->NewStringUTF(err.c_str());
}

JNIEXPORT jbyteArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nDriveImage(JNIEnv* env, jclass, jlong h, jint d) {
    std::vector<uint8_t> s = M(h)->driveImage(d);
    jbyteArray a = env->NewByteArray((jsize)s.size());
    env->SetByteArrayRegion(a, 0, (jsize)s.size(), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}

JNIEXPORT jboolean JNICALL
Java_uk_kilobyteduo_NativeMachine_nDriveLoaded(JNIEnv*, jclass, jlong h, jint d) { return M(h)->driveLoaded(d); }

JNIEXPORT jboolean JNICALL
Java_uk_kilobyteduo_NativeMachine_nDriveModified(JNIEnv*, jclass, jlong h, jint d) { return M(h)->driveModified(d); }

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nDriveEject(JNIEnv*, jclass, jlong h, jint d) { M(h)->driveEject(d); }

JNIEXPORT jbyteArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nMax80BlankDisk(JNIEnv* env, jclass) {
    std::vector<uint8_t> s = Max80::blankImd();
    jbyteArray a = env->NewByteArray((jsize)s.size());
    env->SetByteArrayRegion(a, 0, (jsize)s.size(), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}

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

// ---- the printer: what the machine has printed, as a PDF or text
extern "C" JNIEXPORT jboolean JNICALL
Java_uk_kilobyteduo_NativeMachine_nHasPrinter(JNIEnv*, jclass, jlong h) { return M(h)->hasPrinter(); }

extern "C" JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nPrinterPages(JNIEnv*, jclass, jlong h) { return M(h)->printer.used() ? M(h)->printer.pageCount() : 0; }

extern "C" JNIEXPORT jbyteArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nPrinterPdf(JNIEnv* env, jclass, jlong h) {
    std::vector<uint8_t> s = M(h)->printer.pdf();
    jbyteArray a = env->NewByteArray((jsize)s.size());
    env->SetByteArrayRegion(a, 0, (jsize)s.size(), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nPrinterText(JNIEnv* env, jclass, jlong h) {
    std::string s = M(h)->printer.text();
    jbyteArray a = env->NewByteArray((jsize)s.size());
    env->SetByteArrayRegion(a, 0, (jsize)s.size(), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}

extern "C" JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nPrinterClear(JNIEnv*, jclass, jlong h) { M(h)->printer.clear(); }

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

JNIEXPORT jbyteArray JNICALL
Java_uk_kilobyteduo_NativeMachine_nNonVolatile(JNIEnv* env, jclass, jlong h) {
    return toJava(env, M(h)->nonVolatile());
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nSetNonVolatile(JNIEnv* env, jclass, jlong h, jbyteArray data) {
    std::vector<uint8_t> v = fromJava(env, data);
    M(h)->setNonVolatile(v.data(), v.size());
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
        bool ok = ftruncate64(fileno(f), int64_t(sizeMB) << 20) == 0;      // (it takes room only as it fills)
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
    netsvc::econetServe(path ? fromJavaString(env, path) : "");
}

// Start the E-Net server (roms: the BBC's ROM set; wfs: the WFS ROM; hd: its
// Winchester), or stop it (roms null). Returns 0, or 1 if the disc can't be opened.
JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nEnetServer(JNIEnv* env, jclass, jbyteArray roms, jbyteArray wfs, jstring hd, jint station) {
    if (!roms) { netsvc::enetStop(); return 0; }
    return netsvc::enetStart(fromJava(env, roms), fromJava(env, wfs), fromJavaString(env, hd), station);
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
    if (!rom) { netsvc::mdfsStop(); return 0; }
    return netsvc::mdfsStart(fromJava(env, rom), fromJavaString(env, disc), printer ? fromJavaString(env, printer) : "",
        hd ? fromJavaString(env, hd) : "", settings ? fromJavaString(env, settings) : "", utility);
}

// The MDFS box's serial port: type text into it, and get back what it has
// sent since the last call (null if the box isn't running).
JNIEXPORT jstring JNICALL
Java_uk_kilobyteduo_NativeMachine_nMdfsTerminal(JNIEnv* env, jclass, jstring typed) {
    std::string out;
    if (!netsvc::mdfsTerminal(typed ? fromJavaString(env, typed) : "", out)) return nullptr;
    return env->NewStringUTF(out.c_str());
}

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nMdfsFlush(JNIEnv*, jclass) { netsvc::mdfsFlush(); }

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nEnetConsole(JNIEnv*, jclass, jboolean on) { netsvc::enetSetConsole(on); }

JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nEnetFlush(JNIEnv*, jclass) { netsvc::enetFlush(); }

// The Teletext Adapter's packet server: channel n on host:port+n; "" disconnects.
JNIEXPORT void JNICALL
Java_uk_kilobyteduo_NativeMachine_nTeletextServer(JNIEnv* env, jclass, jstring host, jint port) {
    teletext::setServer(host ? fromJavaString(env, host) : "", port);
}

// A teletext service's pages on a channel (a folder of .tti files); null takes them away.
JNIEXPORT jint JNICALL
Java_uk_kilobyteduo_NativeMachine_nTeletextService(JNIEnv* env, jclass, jint ch, jstring folder, jstring name) {
    return teletext::setService(ch, folder ? fromJavaString(env, folder) : "", name ? fromJavaString(env, name) : "");
}

// The AUN (Econet over UDP) link: port 0 stops it. hosts: lines of "station host[:port]".
JNIEXPORT jboolean JNICALL
Java_uk_kilobyteduo_NativeMachine_nEconetAun(JNIEnv* env, jclass, jint port, jint local, jint fs, jstring hosts) {
    return netsvc::aun(port, local, fs, hosts ? fromJavaString(env, hosts) : "") ? JNI_TRUE : JNI_FALSE;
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
Java_uk_kilobyteduo_NativeMachine_nAmigaMakeHardDisk(JNIEnv* env, jclass, jstring path, jint megabytes, jstring name, jboolean oldFs) {
    std::vector<uint8_t> d = Amiga::makeHardDisk(megabytes, fromJavaString(env, name), oldFs);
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

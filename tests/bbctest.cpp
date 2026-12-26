// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// bbctest: script runner for the BBC Micro.  args: commands
//   file F | insert F | discout F | insert1 F | discout1 F | hd F | hdflush | screen | run N | type TEXT | key K N | shot F | joy B N | peek A | status
#include "../app/src/main/cpp/machines/bbc/bbc.h"
#include "../app/src/main/cpp/core/econetfs.h"
#include "../app/src/main/cpp/core/econetaun.h"
#include <cstdio>
#include <unistd.h>
#include <cstring>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Bbc::W * Bbc::H]; static int16_t au[4096];
static long energy = 0;
int main(int argc, char** argv) {
    std::string R = "roms/";
    std::vector<uint8_t> r;
    for (const char* n : {"bbc-os12.rom", "bbc-basic2.rom", "bbc-dfs226.rom", "bbc-teletext.rom", "bbcmaster-mos320.rom", "bbcmaster-mos320.cmos", "bbc-adfs130.rom", "bbc-dnfs.rom", "bbcmaster-anfs425.rom", "amcom-enet614b.rom", "amcom-enet623m.rom", "bbc-tube6502.rom", "bbcbplus-mos200.rom", "bbcmc-mos510.rom", "bbc-pandora200.rom", "bbcabc-mos200.rom", "bbc-tubez80.rom", "bbctorch-cccp102.rom", "bbctorch-mcp121abl.rom", "bbctorch-mcp121abw.rom", "bbctorch-mcp122abm.rom", "bbc-znos101.rom", "bbc-m512bios.rom", "bbc-ats30.rom", "bbc-dfs8271.rom", "bbc-tube65c102.rom", "bbc-armeval101.rom"}) {
        static const std::pair<const char*, size_t> SIZES[] = {{"bbc-tube6502", 0x800}, {"bplus", 0x4000}, {"bbcmc", 0x10000}, {"pandora", 0x8000}, {"bbcabc", 0x4000}, {"tubez80", 0x1000}, {"cccp", 0x2000}, {"mcp", 0x4000}, {"znos", 0x2000}, {"m512", 0x4000}, {"ats30", 0x4000}, {"dfs8271", 0x4000}, {"65c102", 0x1000}, {"armeval", 0x4000}};
        FILE* t = fopen((R + n).c_str(), "rb");
        if (!t) { for (auto& s : SIZES) if (strstr(n, s.first)) { r.insert(r.end(), s.second, 0); break; } continue; }
        fclose(t);
        auto x = rd(R + n); r.insert(r.end(), x.begin(), x.end());
    }
    Bbc m(r.data(), r.size());
    bool hashing = false; uint64_t hash = 1469598103934665603ull;      // "hash": every picture and sample from here on; again, print it
    auto runN = [&](int n) { for (int f = 0; f < n; f++) { int s = m.runFrame(px, au, 4096); for (int j = 0; j < s; j++) energy += au[j] < 0 ? -au[j] : au[j]; if (hashing) { for (auto v : px) hash = (hash ^ (v & 0xFFFFFF)) * 1099511628211ull; for (int j = 0; j < s; j++) hash = (hash ^ uint16_t(au[j])) * 1099511628211ull; } } };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "file" || cmd == "insert") { auto f = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); for (auto& ch : ext) ch = tolower(ch); if (!m.load(f.data(), f.size(), ext, cmd == "file", err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "tapeout") { auto t = m.tapeImage(); printf("tape %zu modified %d\n", t.size(), m.getOption(OPT_TAPE_MODIFIED)); FILE* f = fopen(argv[++i], "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); }
        else if (cmd == "keys") {
            // A Typist plan: "a+b:gap,c:gap,..." pressed as the app does it.
            std::string plan = argv[++i]; size_t p = 0;
            while (p < plan.size()) {
                size_t e = plan.find(',', p); if (e == std::string::npos) e = plan.size();
                std::string st = plan.substr(p, e - p); p = e + 1;
                size_t c = st.find(':'); int gap = atoi(st.substr(c + 1).c_str()); st = st.substr(0, c);
                std::vector<int> ks; size_t q = 0;
                while (q <= st.size()) { size_t pl = st.find('+', q); if (pl == std::string::npos) pl = st.size(); ks.push_back(atoi(st.substr(q, pl - q).c_str())); q = pl + 1; }
                for (int k : ks) { m.setKey(k, true); runN(1); }
                runN(2);
                for (int j = int(ks.size()) - 1; j >= 0; j--) m.setKey(ks[j], false);
                runN(gap + 1);
            }
        }
        else if (cmd == "econet") m.setOption(OPT_ECONET, atoi(argv[++i]));
        else if (cmd == "tube") { m.setOption(OPT_SECOND_PROCESSOR, atoi(argv[++i])); printf("tube %d\n", m.getOption(OPT_SECOND_PROCESSOR)); }
        else if (cmd == "state") { auto s = m.saveState(); m.setOption(OPT_SECOND_PROCESSOR, 0); printf("state %zu bytes, reload %d, tube %d\n", s.size(), (int)m.loadState(s.data(), s.size()), m.getOption(OPT_SECOND_PROCESSOR)); }
        else if (cmd == "ppeek") { int a = (int)strtol(argv[++i], nullptr, 16); printf("parasite %06X = %02X (pc %06X)\n", a, m.tube.peek(uint32_t(a)), m.tube.pcForTest()); }
        else if (cmd == "pdump") { int a = (int)strtol(argv[++i], nullptr, 16), n = (int)strtol(argv[++i], nullptr, 16); FILE* o = fopen(argv[++i], "wb"); for (int q = 0; q < n; q++) fputc(m.tube.peek(uint32_t(a + q)), o); fclose(o); }
#ifdef NS_TRACE
        else if (cmd == "nsring") nsRingDump(argv[++i]);
#endif
        else if (cmd == "z80") { auto& z = m.tube.z80ForTest(); printf("z80 pc=%04X sp=%04X af=%02X%02X bc=%04X de=%04X hl=%04X i=%02X im=%d iff=%d halt=%d rom=%d\n", z.PC, z.SP, z.A, z.F, z.BC, z.DE, z.HL, z.I, z.im, z.iff1, z.halted, m.tube.romInForTest()); }
        else if (cmd == "ns") { auto& c = m.tube.nsForTest(); printf("pc=%06X psr=%03X sp0=%06X sp1=%06X fp=%06X sb=%06X mod=%04X intbase=%06X cfg=%X wait=%d\n", c.pc, c.psr, c.sp[0], c.sp[1], c.fp, c.sb, c.mod, c.intbase, c.cfg, c.waiting); for (int q = 0; q < 8; q++) printf("R%d=%08X ", q, c.R[q]); printf("\n"); }
        else if (cmd == "enet") m.setOption(OPT_ECONET_ROM, atoi(argv[++i]));
        else if (cmd == "fs") { static EconetFileServer fs; fs.serve(argv[++i]); }
        else if (cmd == "aun") {   // aun PORT LOCAL station=host:port
            static EconetAun aun; int port = atoi(argv[++i]), loc = atoi(argv[++i]); int st, p; char h[64];
            std::vector<EconetAun::Host> hosts; if (sscanf(argv[++i], "%d=%63[^:]:%d", &st, h, &p) == 3) hosts.push_back({uint8_t(st), h, uint16_t(p)});
            printf("aun %d\n", aun.start(uint16_t(port), uint8_t(loc), 0, hosts));
        }
        else if (cmd == "realtime") { int n = atoi(argv[++i]); for (int f = 0; f < n; f++) { runN(1); usleep(20000); } }
        else if (cmd == "nettrace") Econet::net().trace = true;
        else if (cmd == "hd") { int rc = m.attachHardDiskFile(argv[++i]); printf("hd attach %d\n", rc); }
        else if (cmd == "hdflush") printf("hd flush %d modified-before\n", m.flushHardDiskFile(""));
        else if (cmd == "screen") {   // MODE 7 text (from the CRTC's start address)
            const uint8_t* c6 = m.crtcForTest();
            int st = ((((c6[12] & 0x3F) ^ 0x20) + 0x74) << 8 | c6[13]) & 0xFFFF;
            for (int y = 0; y < 25; y++) { char ln[41]; for (int x = 0; x < 40; x++) { int ad = st + y * 40 + x; if (ad >= 0x8000) ad -= 0x400; int c = m.peek(ad) & 0x7F; ln[x] = c >= 32 && c < 127 ? c : ' '; } ln[40] = 0; std::string t(ln); t.erase(t.find_last_not_of(' ') + 1); if (!t.empty()) printf("|%s\n", t.c_str()); }
        }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "gwlog") LiveDisc::setLogFile(argv[++i]);
        else if (cmd == "gw") { std::string port = argv[++i], err; bool ok = m.liveDiscConnect(port, 1, 0, true, err); printf("gw connect %d %s | %s\n", ok, err.c_str(), m.liveDiscStatus().c_str()); }
        else if (cmd == "shell") { if (system(argv[++i])) {} }
        else if (cmd == "mfmformat") {    // an ADFS track (16 x 256, MFM) as a format program sends it to the 1770
            int t = atoi(argv[++i]);
            std::vector<uint8_t> b(60, 0x4E);
            for (int r = 0; r < 16; r++) {
                b.insert(b.end(), 12, 0x00); b.insert(b.end(), 3, 0xF5); b.push_back(0xFE);
                b.insert(b.end(), {uint8_t(t), 0, uint8_t(r), 1}); b.push_back(0xF7);
                b.insert(b.end(), 22, 0x4E); b.insert(b.end(), 12, 0x00); b.insert(b.end(), 3, 0xF5); b.push_back(0xFB);
                for (int k = 0; k < 256; k++) b.push_back(uint8_t(r * 16 + k));
                b.push_back(0xF7); b.insert(b.end(), 30, 0x4E);
            }
            b.resize(6250, 0x4E);
            m.formatForTest(b, t, 0, false);
            printf("mfmformat %d: status %02X\n", t, m.fdcStatusForTest());
        }
        else if (cmd == "gwstat") printf("gw: %s\n", m.liveDiscStatus().c_str());
        else if (cmd == "gwoff") { m.liveDiscDisconnect(); printf("gw disconnected\n"); }
        else if (cmd == "teletext") m.setOption(OPT_TELETEXT, atoi(argv[++i]));
        else if (cmd == "swram") { m.setOption(OPT_SIDEWAYS_RAM, atoi(argv[++i])); printf("swram %d\n", m.getOption(OPT_SIDEWAYS_RAM)); }
        else if (cmd == "i8271") { m.setOption(OPT_FDC_8271, atoi(argv[++i])); printf("8271 %d\n", m.getOption(OPT_FDC_8271)); }
        else if (cmd == "m5000") { m.setOption(OPT_MUSIC5000, atoi(argv[++i])); printf("m5000 %d\n", m.getOption(OPT_MUSIC5000)); }
        else if (cmd == "wav") { static FILE* w = nullptr; std::string f = argv[++i]; int n = atoi(argv[++i]); w = fopen(f.c_str(), "wb"); std::vector<int16_t> all; for (int k = 0; k < n; k++) { int s = m.runFrame(px, au, 4096); all.insert(all.end(), au, au + s); } uint32_t sz = all.size() * 2; fwrite("RIFF", 1, 4, w); uint32_t t = 36 + sz; fwrite(&t, 4, 1, w); fwrite("WAVEfmt ", 1, 8, w); uint32_t h[4] = {16, 0x00010001, 44100, 88200}; fwrite(h, 4, 4, w); uint32_t h2 = 0x00100002; fwrite(&h2, 4, 1, w); fwrite("data", 1, 4, w); fwrite(&sz, 4, 1, w); fwrite(all.data(), 2, all.size(), w); fclose(w); }
        else if (cmd == "armregs") { const ARM2& c = m.tube.armForTest(); for (int q = 0; q < 15; q++) printf("r%d=%08X ", q, c.r[q]); printf("pc=%08X psr=%08X irq=%d fiq=%d\n", c.pc, c.psr, c.irqLine, c.fiqLine); }
        else if (cmd == "socket") m.setOption(OPT_ROM_SOCKET, atoi(argv[++i]));
        else if (cmd == "ttxserver") { std::string h = argv[++i]; teletext::setServer(h, atoi(argv[++i])); }
        else if (cmd == "ttxservice") { std::string d = argv[++i]; printf("service: %d pages\n", teletext::setService(0, d, "TEST")); }
        else if (cmd == "model") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_b.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", Bbc::W, Bbc::H); for (int q = 0; q < Bbc::W * Bbc::H; q++) { fputc((px[q] >> 16) & 255, o); fputc((px[q] >> 8) & 255, o); fputc(px[q] & 255, o); } fclose(o); std::string c = "python3 -c \"from PIL import Image; im=Image.open('/tmp/_b.ppm'); im.resize((768,544)).save('" + f + "')\""; if (system(c.c_str())) {} }
        else if (cmd == "serial") { m.serial.enabled = true; m.serial.carrier = true; }
        else if (cmd == "rx") { std::string t = argv[++i]; for (auto& ch : t) if (ch == '|') ch = 13; for (char ch : t) m.serial.toMachine.push_back(uint8_t(ch)); }
        else if (cmd == "tx") { printf("tx: '"); for (auto b : m.serial.toHost) printf("%c", b >= 32 && b < 127 ? b : '.'); printf("'\n"); m.serial.toHost.clear(); }
        else if (cmd == "reset") m.reset();
        else if (cmd == "eeprom") { for (int k = 0; k < 128; k++) printf("0x%02X,%s", m.eepromForTest()[k], (k & 15) == 15 ? "\n" : " "); }
        else if (cmd == "brk") { m.setKey(0x80, true); m.setKey(0x80, false); }
        else if (cmd == "key") { int kk = strtol(argv[++i], 0, 0); m.setKey(kk, true); runN(atoi(argv[++i])); m.setKey(kk, false); }
        else if (cmd == "ctrl") { int kk = strtol(argv[++i], 0, 0); m.setKey(0x01, true); runN(3); m.setKey(kk, true); runN(4); m.setKey(kk, false); runN(3); m.setKey(0x01, false); runN(4); }   // CTRL and a key
        else if (cmd == "joy") { int b = atoi(argv[++i]); m.setJoystick(b); runN(atoi(argv[++i])); m.setJoystick(0); }
        else if (cmd == "type") { std::string t = argv[++i]; for (auto& ch : t) if (ch == '|') ch = 13; m.typeForTest(t); runN(t.size() * 5 + 10); }
        else if (cmd == "poke") { int a = strtol(argv[++i], 0, 0); m.poke(uint16_t(a), uint8_t(strtol(argv[++i], 0, 0))); }
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 16; q++) printf("%02X ", m.peek(a + q)); printf("\n"); }
        else if (cmd == "shot") {
            FILE* f = fopen(argv[++i], "wb"); fprintf(f, "P6 %d %d 255\n", Bbc::W, Bbc::H);
            for (int q = 0; q < Bbc::W * Bbc::H; q++) { uint8_t b[3] = {uint8_t(px[q] >> 16), uint8_t(px[q] >> 8), uint8_t(px[q])}; fwrite(b, 1, 3, f); }
            fclose(f);
        }
        else if (cmd == "hash") { if (hashing) printf("hash %016llx cycles %llu\n", (unsigned long long)hash, (unsigned long long)m.cyclesForTest()); hashing = true; }
        else if (cmd == "insert1") { auto f = rd(argv[++i]); std::string err, x(argv[i]); if (!m.driveLoad(1, f.data(), f.size(), x.substr(x.rfind('.') + 1), err)) printf("drive 1: %s\n", err.c_str()); }
        else if (cmd == "discout1") { auto d = m.driveImage(1); printf("drive 1 %zu modified %d\n", d.size(), m.driveModified(1)); if (FILE* f = fopen(argv[++i], "wb")) { fwrite(d.data(), 1, d.size(), f); fclose(f); } }
        else if (cmd == "discout") { auto d = m.diskImage(); printf("disc %zu\n", d.size()); if (FILE* f = fopen(argv[++i], "wb")) { fwrite(d.data(), 1, d.size(), f); fclose(f); } }
        else if (cmd == "printout") { printf("%s\n", m.printer.text().c_str()); }
        else if (cmd == "status") {
            const uint8_t* c = m.crtcForTest();
            printf("pc=%04X ula=%02X crtc=", m.pcForTest(), m.ulaForTest()); for (int q = 0; q < 16; q++) printf("%02X ", c[q]);
            printf("audio=%ld busy=%d leds=%d\n", energy, m.getOption(OPT_DRIVE_BUSY), m.getOption(OPT_LEDS)); energy = 0; }
    }
}

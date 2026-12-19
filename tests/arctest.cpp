// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// arctest: disk F | run N | key K | type TEXT | mouse DX DY B | png F | regs | trace N | prn
#include "../app/src/main/cpp/machines/archimedes/archimedes.h"
#include "../app/src/main/cpp/core/econetfs.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <cstring>
#include <cctype>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Archimedes::W * Archimedes::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    auto r = rd("roms/riscos311.rom");
    auto c = rd("roms/archimedes-cmos.bin"); r.insert(r.end(), c.begin(), c.end());
    static Archimedes m(r.data(), r.size());
    long loud = 0;
    auto runN = [&](int n) { for (int i = 0; i < n; i++) { int k = m.runFrame(px, au, 4096); for (int q = 0; q < k; q++) if (abs(au[q]) > 200) loud++; } };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "disk") { auto d = rd(argv[++i]); std::string err; if (!m.load(d.data(), d.size(), "adf", false, err)) printf("disk err %s\n", err.c_str()); }
        else if (cmd == "run") { auto t0 = std::chrono::steady_clock::now(); int n = atoi(argv[++i]); runN(n); double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); fprintf(stderr, "%d frames in %.2fs (%.0f%%)\n", n, s, n / 50.0 / s * 100); }
        else if (cmd == "key") { int k = strtol(argv[++i], 0, 0); m.setKey(k, true); runN(5); m.setKey(k, false); runN(5); }
        else if (cmd == "mouse") { int dx = atoi(argv[++i]), dy = atoi(argv[++i]), b = atoi(argv[++i]); m.setMouse(dx, dy, b); runN(3); }
        else if (cmd == "type") {
            // letters, digits, space, return (|), a few symbols; ~ = shift for the next key
            static const char* row1 = "1234567890";
            std::string t = argv[++i]; bool sh = false;
            for (char ch : t) {
                int k = -1;
                if (ch == '~') { sh = true; continue; }
                const char* qw = "QWERTYUIOP"; const char* as = "ASDFGHJKL"; const char* zx = "ZXCVBNM";
                char u = toupper(ch);
                if (const char* q = strchr(row1, ch)) k = 0x11 + int(q - row1);
                else if (const char* q = strchr(qw, u)) k = 0x27 + int(q - qw);
                else if (const char* q = strchr(as, u)) k = 0x3C + int(q - as);
                else if (const char* q = strchr(zx, u)) k = 0x4E + int(q - zx);
                else if (ch == ' ') k = 0x5F; else if (ch == '|') k = 0x47; else if (ch == '.') k = 0x56; else if (ch == ',') k = 0x55;
                else if (ch == '*') { sh = true; k = 0x18; } else if (ch == '"') { sh = true; k = 0x12; } else if (ch == ';') k = 0x45; else if (ch == ':') { sh = true; k = 0x45; } else if (ch == '+') { sh = true; k = 0x1C; } else if (ch == '$') { sh = true; k = 0x14; } else if (ch == '=') k = 0x1C; else if (ch == '-') k = 0x1B; else if (ch == '/') k = 0x57;
                if (k < 0) continue;
                bool shifted = sh || (ch >= 'A' && ch <= 'Z');
                if (shifted) { m.setKey(0x4C, true); runN(2); }
                m.setKey(k, true); runN(3); m.setKey(k, false); runN(3);
                if (shifted) { m.setKey(0x4C, false); runN(2); }
                sh = false;
            }
        }
        else if (cmd == "wav") { FILE* o = fopen(argv[++i], "wb"); int n = atoi(argv[++i]); for (int f = 0; f < n; f++) { int k = m.runFrame(px, au, 4096); fwrite(au, 2, k, o); } fclose(o); }
        else if (cmd == "state") { auto st = m.saveState(); printf("state %zu reload %d\n", st.size(), m.loadState(st.data(), st.size())); }
        else if (cmd == "dsk") { auto d = m.diskImage(); FILE* o = fopen(argv[++i], "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("modified %d\n", m.getOption(OPT_DISK_MODIFIED)); }
        else if (cmd == "newhd") { auto d = Archimedes::makeHardDisc(atoi(argv[++i]), "HardDisc4"); FILE* o = fopen("/tmp/arc_hd.hdf", "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("attach %d (%zu bytes)\n", m.attachHardDiskFile("/tmp/arc_hd.hdf"), d.size()); }
        else if (cmd == "hd") printf("attach %d\n", m.attachHardDiskFile(argv[++i]));
        else if (cmd == "hdflush") printf("flush %d\n", m.flushHardDiskFile(argv[++i]));
        else if (cmd == "econet") m.setOption(OPT_ECONET, atoi(argv[++i]));
        else if (cmd == "fs") { static EconetFileServer fs; fs.serve(argv[++i]); }
        else if (cmd == "nettrace") Econet::net().trace = true;
        else if (cmd == "regs") printf("%s\n", m.debugInfo().c_str());
        else if (cmd == "loud") printf("loud samples %ld\n", loud);
        else if (cmd == "trace") { int n = atoi(argv[++i]); auto& p = m.cpuForTest(); for (int k = 0; k < n; k++) { printf("%08X %08X R0=%08X R1=%08X R13=%08X\n", p.pc, p.psr, p.r[0], p.r[1], p.r[13]); m.stepForTest(); } }
        else if (cmd == "until") { uint32_t a = strtoul(argv[++i], 0, 16); auto& p = m.cpuForTest(); long k = 0; while (p.pc != a && k < 200000000) { m.stepForTest(); k++; } printf("after %ld: ", k); for (int q = 0; q < 15; q++) printf("R%d=%08X ", q, p.r[q]); printf("psr=%08X\n", p.psr); }
        else if (cmd == "histuntil") { uint32_t a = strtoul(argv[++i], 0, 16); auto& p = m.cpuForTest(); uint32_t h[64] = {}; int hp = 0; long k = 0; while (!(a & 0x80000000u ? (p.pc >= (a & 0x7FFFFFFF) && p.pc < (a & 0x7FFFFFFF) + 0x400000) : p.pc == a) && k < 200000000) { h[hp++ & 63] = p.pc; m.stepForTest(); k++; } for (int q = 0; q < 64; q++) printf("%08X ", h[(hp + q) & 63]); printf("\n"); }
        else if (cmd == "mem") { uint32_t a = strtoul(argv[++i], 0, 16); int n = atoi(argv[++i]); for (int q = 0; q < n; q++) { printf("%08X ", m.read32(a + q * 4)); if (q % 8 == 7) printf("\n"); } printf("\n"); }
        else if (cmd == "prn") printf("printed: [%s]\n", m.printer.text().c_str());
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_r.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", Archimedes::W, Archimedes::H); for (int k = 0; k < Archimedes::W * Archimedes::H; k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); std::string cc = "python3 -c \"from PIL import Image; im=Image.open('/tmp/_r.ppm'); im.save('" + f + "')\""; if (system(cc.c_str())) {} }
    }
}

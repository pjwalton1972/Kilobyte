// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Epson-compatible printer (see printer.h). The codes follow Epson's FX
// series and ESC/P manuals.
#include "printer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <zlib.h>

void Printer::reset() {
    x = 0; y = 0; lineSpacing = 12; pageLen = 0; leftMargin = 0; rightMargin = 0;
    pitch = 10; bold = italic = under = wide = wideLine = script = superScript = false;
    pendingCR = false; uk = false; tabs.clear();
    esc.clear(); needBytes = 0; gfxCols = 0; gfxCol.clear(); untilNul = false;
    pcl = false; pclReset();
}

void Printer::clear() {
    pages.clear(); cur = Page(); plain.clear(); strikeLine.clear();
    y = 0; x = leftMargin;
    needleTop = needleY;                     // a needle printer's new paper starts where the head is
}

double Printer::charW() const {
    double w = 72.0 / (pitch == 17 ? 17.14 : pitch);
    return wide || wideLine ? w * 2 : w;
}

void Printer::plainNewline() {
    while (!plain.empty() && plain.back() == ' ') plain.pop_back();
    plain += '\n';
}

void Printer::newPage() {
    if (pageStarted()) { pages.push_back(std::move(cur)); cur = Page(); }
    y = 0;
}

void Printer::lineFeed(double by) {
    y += by;
    wideLine = false;
    if (y >= formLen() - 0.01) {
        newPage();
        if (!plain.empty() && plain.back() != '\f') plain += '\f';
    }
}

void Printer::dot(double px, double py, double w, double h) {
    if (cur.dots.empty()) cur.dots.assign(size_t(DOT_W + 7) / 8 * DOT_H, 0);
    int x0 = int((LEFT + px) * 240 / 72), x1 = int((LEFT + px + w) * 240 / 72 + 0.5);
    int y0 = int((TOP + py) * 3 + 0.5), y1 = std::max(y0 + 1, int((TOP + py + h) * 3 + 0.5));   // (216 dpi: 3 rows a point)
    const size_t stride = size_t(DOT_W + 7) / 8;
    for (int yy = std::max(y0, 0); yy < std::min(y1, DOT_H); yy++)
        for (int xx = std::max(x0, 0); xx < std::min(std::max(x1, x0 + 2), DOT_W); xx++)
            cur.dots[size_t(yy) * stride + size_t(xx / 8)] |= uint8_t(0x80 >> (xx & 7));
}

void Printer::printChar(uint8_t c) {
    bool ital = italic;
    if (c >= 0xA0) { c = uint8_t(c - 0x80); ital = true; }        // Epson's italic half
    if (c < 0x20 || c == 0x7F) return;
    double w = charW();
    double right = rightMargin > 0 ? rightMargin : 8 * 72.0;      // an 80-column printer's 8 inches
    if (x + w > right + 0.01) { carriageReturn(); plainNewline(); lineFeed(lineSpacing); }
    uint8_t ch = c;
    if (uk && c == '#') ch = 0xA3;                                 // the UK set's pound sign
    int font = (bold ? 1 : 0) | (ital ? 2 : 0);
    double size = (72.0 / (pitch == 17 ? 17.14 : pitch)) / 0.6;   // Courier is 0.6 em wide
    int raise = script ? (superScript ? 1 : -1) : 0;
    if (script) size *= 0.66;
    Run* r = cur.runs.empty() ? nullptr : &cur.runs.back();
    if (r && r->y == y && r->font == font && r->adv == w && r->size == size && r->raise == raise && r->under == under &&
        std::fabs(r->x + r->adv * double(r->s.size()) - x) < 0.01)
        r->s += char(ch);
    else cur.runs.push_back({x, y, w, size, font, raise, under, std::string(1, char(ch))});
    plain += ch == 0xA3 ? std::string("\xC2\xA3") : std::string(1, char(ch));
    x += w;
}

void Printer::needle(double px, double py, double w, double h) {
    while (py - needleTop >= formLen()) { cur.fed = true; newPage(); needleTop += formLen(); }
    cur.fed = true;
    needleY = py;
    dot(px, py - needleTop, w, h);
}

void Printer::strike(double px, double py, uint8_t c) {
    while (py - needleTop >= formLen()) { cur.fed = true; newPage(); needleTop += formLen(); }
    cur.fed = true;
    double ly = py - needleTop;
    // the plain text a line at a time, in order across the page (a daisywheel
    // prints alternate lines right to left)
    if (!strikeLine.empty() && std::fabs(ly - strikeY) > 1) { plain += strikeLineText() + "\n"; strikeLine.clear(); }
    strikeY = ly;
    strikeLine.push_back({px, char(c)});
    needleY = py;
    const double w = 7.2;                                          // 10 to the inch
    cur.runs.push_back({px, ly, w, 12.0, 0, 0, false, std::string(1, char(c))});
}

std::string Printer::strikeLineText() const {
    auto l = strikeLine;
    std::stable_sort(l.begin(), l.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::string s;
    double at = 0, last = -100;
    for (auto& [x, ch] : l) {
        if (std::fabs(x - last) < 0.5) continue;                  // struck again (bold) or overprinted
        while (at + 3.6 < x) { s += ' '; at += 7.2; }
        s += ch; at = x + 7.2; last = x;
    }
    return s;
}

void Printer::rasterRow(const uint8_t* dots, int n, double width) {
    double w = width / n;
    cur.fed = true;
    for (int i = 0; i < n; i++) if (dots[i]) dot(i * w, y, w, w);
    y += w;
    if (y >= formLen() - 0.01) newPage();
}

// how many bytes (after ESC) a sequence takes, once its first few are known; 0 = not yet known
int Printer::escapeLength(const std::vector<uint8_t>& e) const {
    switch (e[0]) {
        case '-': case 'W': case '3': case 'A': case 'J': case 'N': case 'l': case 'Q': case 'R': case 't': case 'x':
        case 'S': case 'U': case 's': case 'p': case 'k': case 'r': case 'j': case 'I': case 'i': case '!': case '/':
        case '%': case 'a': case 'w': case 'q': case 'h': case 'm': case 'X': case 'E' + 0x80:
            return 2;
        case 'C': return e.size() < 2 ? 0 : e[1] == 0 ? 3 : 2;
        case '$': case '\\': case '?': case 'e': case 'f': case 'c': case 'K': case 'L': case 'Y': case 'Z': return 3;
        case '*': case '^': case ':': return 4;
        case '(': return e.size() < 4 ? 0 : 4 + (e[2] | e[3] << 8);
        case '&': return e.size() < 4 ? 0 : 4 + std::max(0, e[3] - e[2] + 1) * 12;
    }
    return 1;
}

void Printer::doEscape() {
    const std::vector<uint8_t>& e = esc;
    auto startGfx = [&](int cols, double dpi, int bytes) {
        gfxCols = cols; gfxStep = 72.0 / dpi; gfxBytesPerCol = bytes; gfxCol.clear();
    };
    switch (e[0]) {
        case '@': reset(); break;
        case 'E': case 'G': bold = true; break;
        case 'F': case 'H': bold = false; break;
        case '4': italic = true; break;
        case '5': italic = false; break;
        case '-': under = e[1] & 1; break;
        case 'W': wide = e[1] & 1; break;
        case 'M': pitch = 12; break;
        case 'P': pitch = 10; break;
        case 'g': pitch = 15; break;
        case '!':
            pitch = e[1] & 4 ? 17 : e[1] & 1 ? 12 : 10;
            bold = e[1] & 0x18; wide = e[1] & 0x20; italic = e[1] & 0x40; under = e[1] & 0x80;
            break;
        case 'S': script = true; superScript = (e[1] & 1) == 0; break;
        case 'T': script = false; break;
        case '0': lineSpacing = 9; break;
        case '1': lineSpacing = 7; break;
        case '2': lineSpacing = 12; break;
        case '3': lineSpacing = e[1] / 3.0; break;
        case 'A': lineSpacing = e[1]; break;
        case 'J': lineFeed(e[1] / 3.0); break;
        case 'j': y = std::max(0.0, y - e[1] / 3.0); break;
        case 'C': pageLen = e[1] == 0 ? e[2] * 72.0 : e[1] * lineSpacing; break;
        case 'l': leftMargin = e[1] * charW(); if (x < leftMargin) x = leftMargin; break;
        case 'Q': rightMargin = e[1] * charW(); break;
        case 'R': uk = e[1] == 3; break;
        case '$': x = leftMargin + (e[1] | e[2] << 8) * 1.2; break;
        case '\\': x = std::max(leftMargin, x + int16_t(e[1] | e[2] << 8) * 0.6); break;
        case 'D': {
            tabs.clear();
            for (size_t i = 1; i < e.size() && e[i]; i++) tabs.push_back(e[i] * charW());
            break;
        }
        case 'K': startGfx(e[1] | e[2] << 8, 60, 1); break;
        case 'L': case 'Y': startGfx(e[1] | e[2] << 8, 120, 1); break;
        case 'Z': startGfx(e[1] | e[2] << 8, 240, 1); break;
        case '^': startGfx(e[2] | e[3] << 8, e[1] ? 120 : 60, 2); break;
        case '*': {
            static const double dpi8[8] = {60, 120, 120, 240, 80, 72, 90, 144};
            int m = e[1], n = e[2] | e[3] << 8;
            if (m < 8) startGfx(n, dpi8[m], 1);
            else if (m >= 32) startGfx(n, m == 32 ? 60 : m == 33 ? 120 : m == 38 ? 90 : m == 39 ? 180 : 360, 3);
            else startGfx(n, 60, 1);
            break;
        }
    }
}

void Printer::put(uint8_t b) {
    if (tap) tap(b);
    if (pcl) { pclPut(b); return; }
    // bit-image data
    if (gfxCols > 0) {
        gfxCol.push_back(b);
        if (int(gfxCol.size()) < gfxBytesPerCol) return;
        double w = std::max(gfxStep, 72.0 / 120);
        if (gfxBytesPerCol == 3) {
            for (int p = 0; p < 24; p++)
                if (gfxCol[size_t(p / 8)] & (0x80 >> (p % 8))) dot(x, y + p * (72.0 / 180), w);
        } else {
            for (int p = 0; p < 8; p++) if (gfxCol[0] & (0x80 >> p)) dot(x, y + p, w);
            if (gfxBytesPerCol == 2 && (gfxCol[1] & 0x80)) dot(x, y + 8, w);
        }
        gfxCol.clear();
        x += gfxStep;
        gfxCols--;
        return;
    }
    // escape sequences
    if (!esc.empty() || needBytes < 0) {
        esc.push_back(b);
        if (esc.size() == 1) {
            if (b == 'D' || b == 'B' || b == 'b') { untilNul = true; return; }
        }
        if (untilNul) {
            if (b == 0 && esc.size() > 1) { doEscape(); esc.clear(); untilNul = false; needBytes = 0; }
            else if (esc.size() > 64) { esc.clear(); untilNul = false; needBytes = 0; }
            return;
        }
        // PCL, not ESC/P: ESC & or ESC * then a lower case letter, ESC ( or ESC ) then s or a digit
        if (esc.size() == 2) {
            uint8_t a = esc[0], c = esc[1];
            bool lower = c >= 'a' && c <= 'z';
            if (((a == '&' || a == '*') && lower) || ((a == '(' || a == ')') && (c == 's' || (c >= '0' && c <= '9')))) {
                std::vector<uint8_t> e = esc;
                esc.clear(); needBytes = 0;
                pclStartFrom(e);
                return;
            }
        }
        int n = escapeLength(esc);
        if (n > 0 && int(esc.size()) >= n) { doEscape(); esc.clear(); needBytes = 0; }
        return;
    }
    if (b == 0x1B) { needBytes = -1; esc.clear(); return; }
    needBytes = 0;
    uint8_t c = b >= 0x80 && b < 0xA0 ? uint8_t(b - 0x80) : b;   // 80h-9Fh: the control codes again
    if (pendingCR && c != 0x0A) {
        pendingCR = false;
        if (autoLineFeed) { plainNewline(); lineFeed(lineSpacing); }
    }
    switch (c) {
        case 0x0D: carriageReturn(); pendingCR = true; return;
        case 0x0A: pendingCR = false; carriageReturn(); plainNewline(); lineFeed(lineSpacing); return;
        case 0x0B: carriageReturn(); plainNewline(); lineFeed(lineSpacing); return;
        case 0x0C:
            carriageReturn();
            if (pageStarted()) { newPage(); plain += '\f'; }
            else y = 0;
            return;
        case 0x08: x = std::max(leftMargin, x - charW()); return;
        case 0x09: {
            double next = -1;
            for (double t : tabs) if (t > x + 0.01) { next = t; break; }
            if (next < 0 && tabs.empty()) next = (std::floor((x + 0.01) / (8 * charW())) + 1) * 8 * charW();
            if (next < 0) return;
            while (x + 0.01 < next) { plain += ' '; x += charW(); }
            x = next;
            return;
        }
        case 0x0E: wideLine = true; return;
        case 0x14: wideLine = false; wide = false; return;
        case 0x0F: pitch = 17; return;
        case 0x12: pitch = 10; return;
        case 0x18: return;                                         // CAN (the line buffer: nothing to clear here)
        case 0x07: case 0x11: case 0x13: case 0x00: case 0x7F: return;
    }
    printChar(b);
}

// ---------------------------------------------------------------- PDF

static void deflateInto(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
    uLongf n = compressBound(uLong(in.size()));
    out.resize(n);
    if (compress2(out.data(), &n, in.data(), uLong(in.size()), 6) != Z_OK) { out = in; return; }
    out.resize(n);
}

std::vector<uint8_t> Printer::pdf() const {
    std::vector<const Page*> all;
    for (auto& p : pages) all.push_back(&p);
    if (pageStarted() || all.empty()) all.push_back(&cur);

    std::string out = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    std::vector<size_t> offsets;
    auto obj = [&](const std::string& body) { offsets.push_back(out.size()); out += std::to_string(offsets.size()) + " 0 obj\n" + body + "\nendobj\n"; return int(offsets.size()); };
    auto streamObj = [&](const std::string& dict, const std::vector<uint8_t>& raw) {
        std::vector<uint8_t> z;
        deflateInto(raw, z);
        offsets.push_back(out.size());
        out += std::to_string(offsets.size()) + " 0 obj\n<<" + dict + " /Filter /FlateDecode /Length " + std::to_string(z.size()) + ">>\nstream\n";
        out.append(reinterpret_cast<const char*>(z.data()), z.size());
        out += "\nendstream\nendobj\n";
        return int(offsets.size());
    };
    // 1 catalog, 2 pages (written last, numbers known), 3-6 the fonts
    obj("<< /Type /Catalog /Pages 2 0 R >>");
    offsets.push_back(0);                                       // (2: filled in below)
    const char* fonts[4] = {"Courier", "Courier-Bold", "Courier-Oblique", "Courier-BoldOblique"};
    for (auto f : fonts) obj(std::string("<< /Type /Font /Subtype /Type1 /BaseFont /") + f + " /Encoding /WinAnsiEncoding >>");

    char num[64];
    auto fmt = [&](double v) { snprintf(num, sizeof num, "%.2f", v); return std::string(num); };
    std::vector<int> kids;
    for (const Page* p : all) {
        std::string c;
        int img = 0;
        if (!p->dots.empty()) {
            img = streamObj(" /Type /XObject /Subtype /Image /Width " + std::to_string(DOT_W) + " /Height " + std::to_string(DOT_H) +
                            " /ImageMask true /Decode [1 0] /BitsPerComponent 1", p->dots);
            c += "q " + fmt(DOT_W * 72.0 / 240) + " 0 0 " + fmt(DOT_H / 3.0) + " 0 " + fmt(PAGE_H - DOT_H / 3.0) + " cm /Im0 Do Q\n";
        }
        c += "0 g\n";
        for (const Run& r : p->runs) {
            double base = PAGE_H - (TOP + r.y + 7) + (r.raise > 0 ? 3.5 : r.raise < 0 ? -1.5 : 0);
            double scale = r.adv / (0.6 * r.size) * 100;
            std::string s;
            for (unsigned char ch : r.s) {
                if (ch == '(' || ch == ')' || ch == '\\') { s += '\\'; s += char(ch); }
                else if (ch >= 0x80) { snprintf(num, sizeof num, "\\%03o", ch); s += num; }
                else s += char(ch);
            }
            c += "BT /F" + std::to_string(r.font) + " " + fmt(r.size) + " Tf " + fmt(scale) + " Tz 1 0 0 1 " + fmt(LEFT + r.x) + " " + fmt(base) + " Tm (" + s + ") Tj ET\n";
            if (r.under) {
                double ux = LEFT + r.x, uy = base - 1.6;
                c += "0.6 w " + fmt(ux) + " " + fmt(uy) + " m " + fmt(ux + r.adv * double(r.s.size())) + " " + fmt(uy) + " l S\n";
            }
        }
        int content = streamObj("", std::vector<uint8_t>(c.begin(), c.end()));
        std::string res = "/Font << /F0 3 0 R /F1 4 0 R /F2 5 0 R /F3 6 0 R >>";
        if (img) res += " /XObject << /Im0 " + std::to_string(img) + " 0 R >>";
        kids.push_back(obj("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + fmt(PAGE_W) + " " + fmt(PAGE_H) + "] /Resources << " + res +
                           " >> /Contents " + std::to_string(content) + " 0 R >>"));
    }
    // the page tree, as object 2
    std::string k;
    for (int id : kids) k += std::to_string(id) + " 0 R ";
    std::string pagesObj = "2 0 obj\n<< /Type /Pages /Kids [" + k + "] /Count " + std::to_string(kids.size()) + " >>\nendobj\n";
    offsets[1] = out.size();
    out += pagesObj;
    size_t xref = out.size();
    out += "xref\n0 " + std::to_string(offsets.size() + 1) + "\n0000000000 65535 f \n";
    for (size_t o : offsets) { snprintf(num, sizeof num, "%010zu 00000 n \n", o); out += num; }
    out += "trailer\n<< /Size " + std::to_string(offsets.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return std::vector<uint8_t>(out.begin(), out.end());
}

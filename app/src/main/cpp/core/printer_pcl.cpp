// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// HP PCL for the printer (see printer.h): enough of PCL 3/5 for what DeskJet
// and LaserJet drivers send. Text in Courier at the set pitch and point size,
// cursor positioning (rows and columns, decipoints, dots), margins, line
// spacing, underline, bold and italic, rules, and raster graphics with
// compression modes 0-3. Font downloads and other data are read and skipped.
#include "printer.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

void Printer::pclReset() {
    pState = P_TEXT; pInd = pGroup = 0; pVal.clear(); pData = 0;
    pTop = 36; pVmi = 12; pHmi = 7.2; pSize = 12; pLeftMargin = 0;
    pRes = 75; pRasterX = 0; pComp = 0; pWeight = 0; pStyle = 0;
    pUnder = false; pRaster = false;
    pRow.clear(); pSeed.clear(); pStack.clear();
    px = PCL_LEFT + pLeftMargin;
    py = pTop + pVmi * 0.75;
}

// The Epson side saw a PCL sequence start: switch over and read it from there.
void Printer::pclStartFrom(const std::vector<uint8_t>& e) {
    if (!pcl) {
        pcl = true;
        pclReset();
        bold = italic = under = false;
        pLastPlainY = -1;
    }
    pclPut(0x1B);
    for (uint8_t b : e) pclPut(b);
}

void Printer::pclNewPage() {
    if (pageStarted()) {
        newPage();
        if (!plain.empty() && plain.back() != '\f') plain += '\f';
    }
    px = PCL_LEFT + pLeftMargin;
    py = pTop + pVmi * 0.75;
    pLastPlainY = -1;
}

void Printer::pclChar(uint8_t c) {
    if (c < 0x20) return;
    if (py > PAGE_H - 12) pclNewPage();                       // past the bottom: the next sheet
    // the plain text: a new line when the baseline moves, spaces for gaps
    if (pLastPlainY >= 0 && std::fabs(py - pLastPlainY) > 1) {
        plainNewline();
        if (py - pLastPlainY > pVmi * 1.5) plain += '\n';
        pPlainX = PCL_LEFT + pLeftMargin;
    }
    if (pLastPlainY < 0) pPlainX = PCL_LEFT + pLeftMargin;
    while (pPlainX + pHmi * 0.5 < px) { plain += ' '; pPlainX += pHmi; }
    pLastPlainY = py;
    int font = (pWeight > 0 ? 1 : 0) | (pStyle & 1 ? 2 : 0);
    double rx = px - LEFT, ry = py - TOP - 7 * pSize / 12;
    if (c != ' ') {
        Run* r = cur.runs.empty() ? nullptr : &cur.runs.back();
        if (r && r->y == ry && r->font == font && r->adv == pHmi && r->size == pSize && r->under == pUnder && r->raise == 0 &&
            std::fabs(r->x + r->adv * double(r->s.size()) - rx) < 0.01)
            r->s += char(c);
        else cur.runs.push_back({rx, ry, pHmi, pSize, font, 0, pUnder, std::string(1, char(c))});
    }
    plain += char(c);
    pPlainX = px + pHmi;
    px += pHmi;
}

void Printer::pclRasterRow() {
    double d = 72.0 / pRes;
    for (size_t i = 0; i < pRow.size(); i++) {
        uint8_t b = pRow[i];
        if (!b) continue;
        for (int k = 0; k < 8; k++)
            if (b & (0x80 >> k)) {
                // runs of dots as one rectangle
                int n = 1;
                while (k + n < 8 && (b & (0x80 >> (k + n)))) n++;
                double x0 = pRasterX + (double(i) * 8 + k) * d;
                if (py - TOP >= 0) dot(x0 - LEFT, py - TOP, n * d, d);
                k += n - 1;
            }
    }
    py += d;
}

// A parameterised command: indicator pInd, group pGroup, parameter param (upper case), value v.
void Printer::pclCommand(uint8_t param, double v, bool rel) {
    int n = int(v);
    auto at = [&](double& c, double origin, double amount) { c = rel ? c + amount : origin + amount; };
    switch (pInd) {
        case '&':
            switch (pGroup) {
                case 'l':
                    if (param == 'D' && v > 0) pVmi = 72.0 / v;                    // lines an inch
                    else if (param == 'C') pVmi = v * 72.0 / 48;                    // VMI, 1/48 inch
                    else if (param == 'E') { pTop = v * pVmi; py = pTop + pVmi * 0.75; }   // top margin, in lines
                    else if (param == 'A' || param == 'H' || param == 'O' || param == 'L' || param == 'F') {}
                    break;
                case 'a':
                    if (param == 'R') at(py, pTop + pVmi * 0.75, v * pVmi);          // row
                    else if (param == 'C') at(px, PCL_LEFT, v * pHmi);              // column
                    else if (param == 'H') at(px, PCL_LEFT, v / 10);                // decipoints
                    else if (param == 'V') at(py, pTop, v / 10);
                    else if (param == 'L') pLeftMargin = v * pHmi;                  // left margin, columns
                    break;
                case 'k':
                    if (param == 'H' && v > 0) pHmi = v * 72.0 / 120;               // HMI, 1/120 inch
                    else if (param == 'S') pHmi = n == 2 ? 72.0 / 16.67 : n == 4 ? 72.0 / 12 : 7.2;
                    break;
                case 'd':
                    if (param == 'D') pUnder = true;
                    else if (param == '@') pUnder = false;
                    break;
                case 'f':
                    if (param == 'S') {
                        if (n == 0 && pStack.size() < 20) pStack.push_back({px, py});
                        else if (n == 1 && !pStack.empty()) { px = pStack.back().first; py = pStack.back().second; pStack.pop_back(); }
                    }
                    break;
                case 'p':
                    if (param == 'X') { pData = n; pDataKind = D_TEXT; }           // transparent print data
                    break;
            }
            break;
        case '*':
            switch (pGroup) {
                case 'p':
                    if (param == 'X') at(px, PCL_LEFT, v * 72.0 / 300);             // dots (300 to the inch)
                    else if (param == 'Y') at(py, pTop, v * 72.0 / 300);
                    break;
                case 't':
                    if (param == 'R' && v > 0) pRes = v;                            // raster resolution
                    break;
                case 'r':
                    if (param == 'A') { pRaster = true; pRasterX = n == 1 ? px : PCL_LEFT + pLeftMargin; pSeed.clear(); }
                    else if (param == 'B' || param == 'C') { pRaster = false; pSeed.clear(); }
                    break;
                case 'b':
                    if (param == 'M') pComp = n;
                    else if (param == 'Y') { py += v * 72.0 / pRes; pSeed.clear(); }
                    else if (param == 'W' || param == 'V') {
                        if (!pRaster) { pRaster = true; pRasterX = PCL_LEFT + pLeftMargin; }
                        pData = n; pDataKind = D_RASTER; pRow.clear();
                        if (n == 0) { pRow = pComp == 3 ? pSeed : std::vector<uint8_t>(); pclRasterRow(); }
                    }
                    break;
                case 'c': {
                    // rules: a filled rectangle at the cursor
                    static double ruleW = 0, ruleH = 0;
                    if (param == 'A') ruleW = v * 72.0 / 300;
                    else if (param == 'B') ruleH = v * 72.0 / 300;
                    else if (param == 'H') ruleW = v / 10;
                    else if (param == 'V') ruleH = v / 10;
                    else if (param == 'P' && (n == 0 || n == 2) && ruleW > 0 && ruleH > 0) dot(px - LEFT, py - TOP, ruleW, ruleH);
                    else if (param == 'W') { pData = n; pDataKind = D_SKIP; }
                    break;
                }
                default:
                    if (param == 'W') { pData = n; pDataKind = D_SKIP; }
                    break;
            }
            break;
        case '(': case ')':
            if (pGroup == 's') {
                if (param == 'H' && v > 0) pHmi = 72.0 / v;                         // pitch, characters an inch
                else if (param == 'V' && v > 0) pSize = v;                          // point size
                else if (param == 'B') pWeight = n;
                else if (param == 'S') pStyle = n;
                else if (param == 'W') { pData = n; pDataKind = D_SKIP; }           // font header or character data
            }
            break;
    }
    (void)rel;
}

void Printer::pclPut(uint8_t b) {
    // data that follows a command
    if (pState == P_DATA) {
        if (pDataKind == D_RASTER) pRow.push_back(b);
        else if (pDataKind == D_TEXT) pclChar(b);
        if (--pData > 0) return;
        if (pDataKind == D_RASTER) {
            // decompress the row
            std::vector<uint8_t> raw = pRow, row;
            if (pComp == 1) {                                                       // run length: count, byte
                for (size_t i = 0; i + 1 < raw.size(); i += 2) row.insert(row.end(), size_t(raw[i]) + 1, raw[i + 1]);
            } else if (pComp == 2) {                                                // TIFF PackBits
                for (size_t i = 0; i < raw.size();) {
                    int8_t c = int8_t(raw[i++]);
                    if (c >= 0) { for (int k = 0; k <= c && i < raw.size(); k++) row.push_back(raw[i++]); }
                    else if (c != -128 && i < raw.size()) { row.insert(row.end(), size_t(1 - c), raw[i++]); }
                }
            } else if (pComp == 3) {                                                // delta row against the last
                row = pSeed;
                size_t pos = 0;
                for (size_t i = 0; i < raw.size();) {
                    uint8_t cmd = raw[i++];
                    int count = (cmd >> 5) + 1, off = cmd & 31;
                    if (off == 31) { while (i < raw.size()) { off += raw[i]; if (raw[i++] != 255) break; } }
                    pos += size_t(off);
                    for (int k = 0; k < count && i < raw.size(); k++, pos++) {
                        if (row.size() <= pos) row.resize(pos + 1, 0);
                        row[pos] = raw[i++];
                    }
                }
            } else row = raw;
            pSeed = row;
            pRow = row;
            pclRasterRow();
        }
        pState = pDataEnds ? P_TEXT : P_VALUE;
        return;
    }
    switch (pState) {
        case P_TEXT:
            if (b == 0x1B) { pState = P_ESC; return; }
            switch (b) {
                case 0x0D: px = PCL_LEFT + pLeftMargin; return;
                case 0x0A: py += pVmi; if (py > PAGE_H - 12) pclNewPage(); return;
                case 0x0C: pclNewPage(); return;
                case 0x08: px = std::max(PCL_LEFT + pLeftMargin, px - pHmi); return;
                case 0x09: { double t = 8 * pHmi; px = PCL_LEFT + pLeftMargin + (std::floor((px - PCL_LEFT - pLeftMargin) / t + 0.01) + 1) * t; return; }
                case 0x0E: case 0x0F: case 0x00: return;
            }
            pclChar(b);
            return;
        case P_ESC:
            if (b >= 0x21 && b <= 0x2F) { pInd = b; pGroup = 0; pVal.clear(); pState = P_GROUP; return; }
            pState = P_TEXT;
            switch (b) {
                case 'E': pclNewPage(); pclReset(); return;                        // reset
                case '9': pLeftMargin = 0; return;                                 // clear margins
                case '=': py += pVmi / 2; return;                                  // half line feed
            }
            return;
        case P_GROUP:
            if (b >= 0x60 && b <= 0x7E) { pGroup = b; pState = P_VALUE; return; }
            pGroup = 0; pState = P_VALUE;                                          // no group (ESC ( 10U)
            [[fallthrough]];
        case P_VALUE:
            if ((b >= '0' && b <= '9') || b == '.' || b == '+' || b == '-') { pVal += char(b); return; }
            if ((b >= 0x60 && b <= 0x7E) || (b >= 0x40 && b <= 0x5E)) {
                bool last = b < 0x60;
                uint8_t param = last ? b : uint8_t(b - 0x20);
                bool rel = !pVal.empty() && (pVal[0] == '+' || pVal[0] == '-');
                double v = pVal.empty() ? 0 : atof(pVal.c_str());
                pVal.clear();
                pData = 0;
                pclCommand(param, v, rel);
                if (pData > 0) { pDataEnds = last; pState = P_DATA; return; }
                pState = last ? P_TEXT : P_VALUE;
                return;
            }
            pState = P_TEXT;                                                       // not PCL after all
            return;
        default: pState = P_TEXT; return;
    }
}

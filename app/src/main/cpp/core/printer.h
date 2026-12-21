// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The printer every computer's printer port can feed: an Epson-compatible dot
// matrix printer (FX-80 and the common ESC/P codes) on A4 paper. It also
// understands HP's PCL (a DeskJet or LaserJet driver's output): the first PCL
// sequence it sees (ESC & l..., ESC * p..., ESC ( s... and the like) switches it
// over until it's reset.
//
// What's printed becomes pages: text in Courier as the printer's pitch and
// styles set it (pica, elite, condensed, double width, bold, italic, underline,
// super- and subscript), and bit-image graphics as dots. The pages come out as
// a PDF (to save, or to print through the device's own printing), and the text
// alone as plain text.
//
// Machines call put() with each byte their printer port sends; the frontends
// look at used(), pdf(), text() and clear() (tearing the paper off).
#pragma once
#include <cstdint>
#include <string>
#include <functional>
#include <vector>

class Printer {
public:
    Printer() { reset(); }
    void put(uint8_t b);
    // A raster printer's row of dots (the ZX Printer's 256): n dots across the
    // given width in points, each a square; the paper then moves up one dot.
    void rasterRow(const uint8_t* dots, int n, double width);
    // A needle printer driven dot by dot: a dot at x (points from the left
    // margin) and y (points down the paper since it went in), w x h points.
    void needle(double x, double y, double w, double h);
    void paperFeed() { cur.fed = true; }
    // A daisywheel strikes character c with the carriage x points from the
    // left margin and the paper y points in since it was loaded.
    void strike(double x, double y, uint8_t c);
    // Something has been printed since the last clear().
    bool used() const { return !pages.empty() || pageStarted() || !plain.empty(); }
    int pageCount() const { return int(pages.size()) + (pageStarted() ? 1 : 0); }
    std::vector<uint8_t> pdf() const;
    std::string text() const { return strikeLine.empty() ? plain : plain + strikeLineText() + "\n"; }
    // Tear the paper off: forget the printout (the printer keeps its settings).
    void clear();
    // Switched off and on: the settings back to how the DIP switches set them.
    void reset();
    // A carriage return alone also feeds a line (the printer's auto line feed switch).
    bool autoLineFeed = true;
    // Given every byte put() gets, as sent (the RetroBeeb Server keeps a file of them).
    std::function<void(uint8_t)> tap;

private:
    // Positions in points (1/72 inch) from the top left of the page.
    static constexpr double PAGE_W = 595.28, PAGE_H = 841.89;   // A4
    static constexpr double LEFT = 12.0, TOP = 18.0;             // where the print head starts
    struct Run { double x, y, adv, size; int font, raise; bool under; std::string s; };
    struct Page {
        std::vector<Run> runs;
        std::vector<uint8_t> dots;          // graphics, 240 x 216 dpi, one bit a dot (empty if none)
        bool fed = false;                   // a raster printer has printed on it (blank or not)
    };
    static constexpr int DOT_W = 1985, DOT_H = 2526;            // A4 at 240 x 216 dpi

    std::vector<Page> pages;                 // finished pages
    Page cur;                                // the page in the printer
    std::string plain;

    double x = 0, y = 0;                     // the head, from LEFT and TOP
    double needleTop = 0, needleY = 0;       // needle(): where on the paper this page starts, the last dot
    double strikeY = 0;                      // strike(): the line being struck, for the plain text
    std::vector<std::pair<double, char>> strikeLine;
    std::string strikeLineText() const;
    double lineSpacing = 12, pageLen = 0;    // 1/6 inch; the form's length (0: the paper's)
    double leftMargin = 0, rightMargin = 0;  // in points
    int pitch = 10;                          // characters an inch: 10, 12, 15 or 17 (condensed)
    bool bold = false, italic = false, under = false, wide = false, wideLine = false, script = false, superScript = false;
    bool pendingCR = false, uk = false;
    std::vector<double> tabs;                // horizontal tab stops (points)

    // escape sequences being read
    std::vector<uint8_t> esc;
    int needBytes = 0;                       // bytes the current sequence still wants
    int gfxCols = 0, gfxBytesPerCol = 1;     // bit-image data still to come
    double gfxStep = 1.2;                    // points a column
    std::vector<uint8_t> gfxCol;
    bool untilNul = false;

    bool pageStarted() const { return !cur.runs.empty() || !cur.dots.empty() || cur.fed; }
    double charW() const;
    double formLen() const { return pageLen > 0 ? pageLen : PAGE_H - TOP; }
    void printChar(uint8_t c);
    void lineFeed(double by);
    void newPage();
    void carriageReturn() { x = leftMargin; }
    void doEscape();
    int escapeLength(const std::vector<uint8_t>& e) const;
    void dot(double px, double py, double w, double h = 1.0);
    void plainNewline();

    // ---- PCL (printer_pcl.cpp)
    bool pcl = false;
    enum PclState { P_TEXT, P_ESC, P_GROUP, P_VALUE, P_DATA } pState = P_TEXT;
    uint8_t pInd = 0, pGroup = 0;            // the sequence's parameterised character and group
    std::string pVal;                        // the value being read
    int pData = 0;                           // data bytes still to come
    enum { D_SKIP, D_RASTER, D_TEXT } pDataKind = D_SKIP;
    bool pDataEnds = true;                   // the sequence ended with the data's command
    std::vector<uint8_t> pRow, pSeed;        // a raster row being read; the last row (delta compression)
    double px = 0, py = 0;                   // the cursor: points from the paper's left edge, baseline from its top
    double pTop = 36, pVmi = 12, pHmi = 7.2, pSize = 12, pLeftMargin = 0;
    double pRes = 75, pRasterX = 0;          // raster graphics: dots an inch, where rows start
    int pComp = 0, pWeight = 0, pStyle = 0;
    bool pUnder = false, pRaster = false;
    double pLastPlainY = -1, pPlainX = 0;
    std::vector<std::pair<double, double>> pStack;
    static constexpr double PCL_LEFT = 18;   // the logical page starts a quarter inch in
    void pclReset();
    void pclPut(uint8_t b);
    void pclCommand(uint8_t param, double v, bool rel);
    void pclChar(uint8_t c);
    void pclRasterRow();
    void pclNewPage();
    void pclStartFrom(const std::vector<uint8_t>& escSoFar);
};

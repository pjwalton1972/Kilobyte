// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Kilobyte for desktop computers: the same emulated machines as the Android
// app, in an SDL3 window with a Dear ImGui menu bar.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include "core/background.h"
#include "platform.h"
#include "launchnames.h"
#include "library.h"
#include "imgui.h"
#include "filebrowser.h"
#include "imgui_impl_sdl3.h"
#include "imgui_internal.h"
#include "imgui_impl_sdlrenderer3.h"

#include "core/factory.h"
#include "core/greaseweazle.h"
#include "core/livedisc.h"
#include "core/machine.h"
#include "core/media.h"
#include "core/netservices.h"
#include "core/teletext.h"
#include "machines/max80/max80.h"
#include "machines/pet/pet.h"
#include "detect.h"
#ifdef KB_RETROBEEB
#include "../products/retrobeeb/icon_gen.h"
#else
#include "gen/icon_gen.h"
#endif
#include "harddisk.h"
#include "keymap.h"
#include "menu.h"
#include "modem.h"
#include "profiles.h"
#include "ttxservices.h"
#include "zipread.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <atomic>
#include <deque>
#include <functional>
#include <cstdio>
#include <ctime>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifndef KILOBYTE_VERSION
#define KILOBYTE_VERSION "dev"
#endif

namespace {

using Bytes = std::vector<uint8_t>;

const std::set<std::string> WRITABLE_DISKS = {"adl", "nsi", "svh", "dsk", "vdk", "d64", "d80", "d82", "40t", "atd", "ssd", "dsd", "do", "po", "woz",
    "atr", "img", "ima", "vfd", "flp", "st", "image", "dc42", "diskcopy", "dc", "adf", "imd", "2mg", "2img", "trd", "mdv", "mdr"};
const std::set<std::string> TAPE_TYPES = {"tap", "tzx", "pzx", "csw", "cdt", "cas", "uef", "atm", "p", "81", "p81", "t64"};
// What a ZIP can hold to swap between (disks, tapes, cartridges)
const std::set<std::string> MEDIA = {"tape", "snp", "adl", "nsi", "svh", "raw", "tap", "tzx", "cdt", "dsk", "prg", "t64", "d64", "nib", "g64", "ssd", "dsd", "uef", "atm", "40t",
    "atd", "do", "po", "woz", "atr", "cas", "img", "ima", "vfd", "flp", "st", "msa", "image", "dc42", "diskcopy", "dc", "adf", "adz", "dms",
    "imd", "dmk", "2mg", "2img", "hdv", "d80", "d82", "td0", "pzx", "csw", "trd", "scl", "mdv", "mdr"};
// The monitor colours (Android's Monitor in Looks.kt): each pixel's brightness
// in the phosphor's colour, lifted a little so dim mono colours reach full.
const struct MonitorColour { const char* key; const char* label; float r, g, b; } MONITORS[] = {
    {"ORIGINAL", "As the Computer Makes It", 0, 0, 0},
    {"GREEN", "Green Phosphor", 0.30f, 1.00f, 0.42f},
    {"AMBER", "Amber Phosphor", 1.00f, 0.66f, 0.05f},
    {"WHITE", "White", 0.95f, 0.97f, 1.00f},
    {"PAPER", "Paper White (Warm)", 1.00f, 0.95f, 0.84f},
    {"BLUE", "Blue-White", 0.72f, 0.86f, 1.00f},
};

const std::set<std::string> HARD_DISKS = {"hdd", "vhd", "hdf", "hda", "hd"};

// The app's own shortcuts: Cmd on a Mac, Ctrl+Shift elsewhere (plain Ctrl
// belongs to the emulated keyboard).
#ifdef KB_MACOS
[[maybe_unused]] bool isAccel(SDL_Keymod mod) { return (mod & SDL_KMOD_GUI) != 0; }
const char* ACCEL_NAME = "Cmd+";
#else
bool isAccel(SDL_Keymod mod) { return (mod & SDL_KMOD_CTRL) && (mod & SDL_KMOD_SHIFT); }
const char* ACCEL_NAME = "Ctrl+Shift+";
#endif

std::string lower(std::string s) { for (auto& c : s) c = char(tolower(uint8_t(c))); return s; }
std::string extOf(const std::string& name) {
    size_t dot = name.find_last_of('.'), slash = name.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    return lower(name.substr(dot + 1));
}
std::string baseName(const std::string& p) { size_t s = p.find_last_of("/\\"); return s == std::string::npos ? p : p.substr(s + 1); }

bool readFile(const std::string& path, Bytes& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}
bool writeFileAtomic(const std::string& path, const Bytes& data) {
    std::string tmp = path + ".writing";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) return false;
        f.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        if (!f) return false;
    }
    if (!kbReplaceFile(tmp, path)) { SDL_RemovePath(tmp.c_str()); return false; }
    return true;
}

// key=value settings kept in the user's preferences folder.
struct Settings {
    std::string path;
    std::map<std::string, std::string> v;
    void load() {
        std::ifstream f(path);
        std::string line;
        while (std::getline(f, line)) { size_t e = line.find('='); if (e != std::string::npos) v[line.substr(0, e)] = line.substr(e + 1); }
    }
    void save() const {
        std::ofstream f(path);
        for (auto& [k, x] : v) f << k << '=' << x << '\n';
    }
    std::string get(const std::string& k, const std::string& d = "") const { auto i = v.find(k); return i == v.end() ? d : i->second; }
    int geti(const std::string& k, int d) const { auto i = v.find(k); return i == v.end() ? d : atoi(i->second.c_str()); }
    void set(const std::string& k, const std::string& x) { v[k] = x; save(); }
    void seti(const std::string& k, int x) { set(k, std::to_string(x)); }
};

// A file dialog's answer arrives on another thread: hand it to the main loop.
struct DialogResult {
    std::mutex lock;
    std::vector<std::pair<int, std::string>> ready;   // (purpose, path)
    void put(int purpose, const char* path) { std::lock_guard<std::mutex> g(lock); ready.emplace_back(purpose, path); }
    std::vector<std::pair<int, std::string>> take() { std::lock_guard<std::mutex> g(lock); auto r = std::move(ready); ready.clear(); return r; }
};
// How the app's own parts look (Android's AppLook): menus, windows, the games library.
struct AppLook { const char* label; bool light; unsigned bg, accent, text, dim, panel, button; };
static const AppLook LOOKS[] = {
    {"Dark", false, 0},
    {"Light", true, 0xF4F2EE, 0x1F5FCC, 0x1D1C1A, 0x5A5751, 0xE4E1DA, 0xFFFFFF},
    {"Midnight Blue", false, 0x101A33, 0x7FB2FF, 0xE3EAFF, 0x9CAAD0, 0x0B1226, 0x22386A},
    {"Home Computer Beige", true, 0xE6DCC6, 0x8A4B14, 0x2B2118, 0x5E4E3C, 0xD3C7AC, 0xEFE7D4},
    {"Green Screen", false, 0x071207, 0x57FF7A, 0x57FF7A, 0x2FB04A, 0x040A04, 0x0E2A12},
    {"Amber Screen", false, 0x140C02, 0xFFB000, 0xFFB000, 0xB87C00, 0x0C0701, 0x2E1D04},
    {"BBC Micro", true, 0xECE4D2, 0xC23B22, 0x1E1A16, 0x5E554A, 0xD9CFB8, 0xF6F1E6},
};

static void applyLook(int i) {
    ImGuiStyle& st = ImGui::GetStyle();
    const AppLook& L = LOOKS[(i >= 0 && i < int(sizeof LOOKS / sizeof *LOOKS)) ? i : 0];
    if (L.light) ImGui::StyleColorsLight(); else ImGui::StyleColorsDark();
    if (!L.bg) return;   // ImGui's own dark style
    auto c = [](unsigned rgb, float a = 1) { return ImVec4(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f, a); };
    auto mix = [](ImVec4 a, ImVec4 b, float t) { return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1); };
    ImVec4 bg = c(L.bg), ac = c(L.accent), tx = c(L.text), pn = c(L.panel), bt = c(L.button);
    ImVec4* k = st.Colors;
    k[ImGuiCol_Text] = tx;
    k[ImGuiCol_TextDisabled] = c(L.dim);
    k[ImGuiCol_WindowBg] = k[ImGuiCol_PopupBg] = bg;
    k[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    k[ImGuiCol_MenuBarBg] = pn;
    k[ImGuiCol_Border] = k[ImGuiCol_Separator] = mix(bg, tx, 0.22f);
    k[ImGuiCol_FrameBg] = mix(bg, tx, 0.08f);
    k[ImGuiCol_FrameBgHovered] = mix(bg, tx, 0.16f);
    k[ImGuiCol_FrameBgActive] = mix(bg, ac, 0.3f);
    k[ImGuiCol_TitleBg] = k[ImGuiCol_TitleBgCollapsed] = pn;
    k[ImGuiCol_TitleBgActive] = mix(pn, ac, 0.3f);
    k[ImGuiCol_Button] = bt;
    k[ImGuiCol_ButtonHovered] = mix(bt, ac, 0.45f);
    k[ImGuiCol_ButtonActive] = ac;
    k[ImGuiCol_Header] = c(L.accent, 0.30f);
    k[ImGuiCol_HeaderHovered] = c(L.accent, 0.50f);
    k[ImGuiCol_HeaderActive] = c(L.accent, 0.70f);
    k[ImGuiCol_CheckMark] = k[ImGuiCol_SliderGrab] = k[ImGuiCol_SliderGrabActive] = ac;
    k[ImGuiCol_ScrollbarBg] = bg;
    k[ImGuiCol_ScrollbarGrab] = mix(bg, tx, 0.25f);
    k[ImGuiCol_ScrollbarGrabHovered] = mix(bg, tx, 0.35f);
    k[ImGuiCol_ScrollbarGrabActive] = ac;
    k[ImGuiCol_TextSelectedBg] = c(L.accent, 0.35f);
    k[ImGuiCol_Tab] = mix(pn, bt, 0.5f);
    k[ImGuiCol_TabHovered] = mix(bt, ac, 0.45f);
    k[ImGuiCol_TabSelected] = bt;
    k[ImGuiCol_ResizeGrip] = c(L.accent, 0.25f);
    k[ImGuiCol_ResizeGripHovered] = c(L.accent, 0.6f);
    k[ImGuiCol_ResizeGripActive] = ac;
    k[ImGuiCol_NavCursor] = ac;
}

// The on-screen keyboard's colours (Android's KeyStyle): each computer's own, or one style for all.
struct KeyStyle { const char* label; unsigned caseColor, key, label_, special, specialLabel, function, functionLabel, keyword, symbol, brand, brandAccent; };
static const KeyStyle KEY_STYLES[] = {
    {"The Computer's Own"},
    {"Dark", 0xFF151518, 0xFF2C2C33, 0xFFFFFFFF, 0xFF40404A, 0xFFFFFFFF, 0xFF2E4672, 0xFFFFFFFF, 0xFFB9BDC7, 0xFFFF9A6C, 0xFFE6E6EA, 0xFF9DA3B0},
    {"Light", 0xFFD9DBDF, 0xFFFFFFFF, 0xFF202124, 0xFFC2C5CB, 0xFF202124, 0xFFB7CBEA, 0xFF13233F, 0xFF5F6368, 0xFFC5221F, 0xFF202124, 0xFF5F6368},
    {"Green Screen", 0xFF020702, 0xFF0A1A0C, 0xFF57FF7A, 0xFF10301A, 0xFF57FF7A, 0xFF164524, 0xFFA8FFB8, 0xFF2FB04A, 0xFF9CFFB0, 0xFF57FF7A, 0xFF2FB04A},
    {"Amber Screen", 0xFF080400, 0xFF1C1103, 0xFFFFB000, 0xFF332006, 0xFFFFB000, 0xFF4A2E08, 0xFFFFD27A, 0xFFB87C00, 0xFFFFD27A, 0xFFFFB000, 0xFFB87C00},
};

enum { DLG_OPEN = 1, DLG_ROM = 2, DLG_HD = 3, DLG_CD = 4, DLG_MDFS_ROM = 5, DLG_MDFS_DISC = 6, DLG_MDFS_HD = 7, DLG_ENET_HD = 8, DLG_DRIVE = 20 /* + drive number */, DLG_SIDEWAYS = 30, DLG_ECONET_ZIP = 31, DLG_LASERDISC = 32, DLG_INSERT = 33 };

class App {
public:
    bool init();
    void run();
    void shutdown();
    void openPath(const std::string& path);
    void launch(int argc, char** argv);

private:
    // for front-ends (docs/frontends.md)
    bool padQuits = false;
    uint64_t mouseMovedAt = 0;          // full screen: the pointer goes when it's left alone
    uint64_t padQuitAt = 0;             // when Select and Start have been held long enough
    SDL_Keycode quitKey = 0;
    SDL_Keymod quitMods = 0;
    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    SDL_Texture* tex = nullptr;
    SDL_Texture *glowTex = nullptr, *scanTex = nullptr, *maskTex = nullptr;
    std::vector<uint32_t> shown, previous, glowPixels;     // the frame after the effects; the last one; the glow
    int monitorIndex();
    // BBC sideways ROMs: the user's own, in sockets 13 down (Master: 3 down)
    std::string sidewaysDir() { std::string d = prefDir + "sideways/"; SDL_CreateDirectory(d.c_str()); return d; }
    std::vector<std::string> sidewaysRoms();
    void applySidewaysRoms();
    void addSidewaysRom(const std::string& path);
    std::string socketName(int s);
    void installEconetZip(const std::string& path);
    // resuming the last game: its file and the computer's state when the app closed
    std::string gamePath;
    int playFrames = 0;                 // frames since the game was loaded
    bool saveScreen(const std::string& path);
    void saveSession();
    // Battery-backed settings (the PC1512's NVR), kept per computer between runs.
    std::string nonVolatilePath() { std::string d = prefDir + "nvram/"; SDL_CreateDirectory(d.c_str()); return d + prof->family + ".bin"; }
    void saveNonVolatile() { if (m && prof) { Bytes d = m->nonVolatile(); if (!d.empty()) writeFileAtomic(nonVolatilePath(), d); } }
    void loadNonVolatile() { Bytes d; if (m && prof && readFile(nonVolatilePath(), d)) m->setNonVolatile(d.data(), d.size()); }
    void resumeSession();
    // the PC's turbo switch: the processor's speed for each model (0 = its own)
    int turboKhz() { return settings.geti("cpuKhz_pc_" + std::to_string(model), 0); }
    void applyTurbo() { int k = turboKhz(); if (m->getOption(OPT_CPU_KHZ) != (k ? k : 4772)) m->setOption(OPT_CPU_KHZ, k); }
    // the computers with an IDE hard disk and a CD-ROM drive: the 486, the Pentium and the iMac
    bool idePc() const { return prof && (std::string(prof->family) == "pc486" || std::string(prof->family) == "pentium" || std::string(prof->family) == "imac"); }
    std::string cdKey() const { return "cd_" + std::string(prof->family); }
    // the Pentium's processor, which choosing the model puts back to 233 MHz
    void applyPentiumClock() { if (std::string(prof->family) == "imac") m->setOption(OPT_CPU_KHZ, settings.geti("imacMhz", 400) * 1000); else m->setOption(OPT_CPU_KHZ, settings.geti("pentiumMhz", 233) * 1000); }
    int texW = 0, texH = 0;
    SDL_AudioStream* audio = nullptr;
    SDL_Gamepad* pad = nullptr;
    Settings settings;
    std::string prefDir, userRomDir, bundleDir;

    Machine* m = nullptr;
    const GenProfile* prof = nullptr;
    int model = 0;
    std::vector<uint32_t> pixels;
    int16_t samples[8192];
    bool paused = false, fastForward = false, quit = false;
    uint64_t lastTick = 0;
    double frameDebt = 0;

    // media
    std::string diskPath, diskExt, hardDiskPath;
    Bytes lastDisk;
    uint64_t lastWriteCheck = 0;
    std::vector<std::string> recent;
    std::string tapePath;               // the tape file SAVEs go into (empty: a new one)
    Bytes lastTape;
    uint64_t lastTapeCheck = 0;
    Bytes loadedDisk;                   // the disk as it was opened (for its directory)
    std::vector<std::pair<std::string, Bytes>> mediaSet;    // everything in the ZIP last opened
    bool showCatalog = false;
    media::Catalog catalog;
    void writeBackTape(bool force);
    std::pair<DialogResult*, int> driveDialog[4] = {{&dialogs, 0}, {&dialogs, 1}, {&dialogs, 2}, {&dialogs, 3}};
    std::string drivePath[4];           // drives B, C... (index 1 up): their files, written back as they change
    Bytes driveLast[4];
    void insertInDrive(int d, const std::string& path);
    void putInDrive(int d, const std::string& name, const Bytes& data, const std::string& path);
    // choosing one of several disks in a ZIP: for opening (drive -1) or for drive B / DF1:
    struct ZipChoice { std::string title, zipPath; int drive = -1; std::vector<std::pair<std::string, Bytes>> files; };
    ZipChoice zipChoice;
    bool showZipChoice = false;
    void newDiskInDrive(int d);
    void newDiskInDrive(int d, const media::BlankKind& k);
    std::string driveName(int d);
    void ejectDrive(int d);
    void newBlankTape();
    void printoutAction(int what);       // 0 print, 1 save a PDF, 2 save text
    void insertNewDisk(const std::string& ext, const std::function<Bytes(int)>& make, const std::string& message, bool eject = true, const char* stem = "Blank");
    void showDiskContents();
    void swapMedia(size_t i);
    void insertMedia(const std::string& path);
    bool putIn(const std::string& name, const Bytes& data, const std::string& path);

    // input
    std::map<SDL_Scancode, std::vector<int>> held;
    // Acorn's computers have their symbols in other places than a PC or Mac keyboard's: these are the keys that
    // are down as what's printed on them (keyAsPrinted), with SHIFT as that needs it, not as it's held.
    std::set<SDL_Scancode> printedHeld;
    bool keysAsPrinted() { std::string f = prof ? prof->family : ""; return (f == "bbc" || f == "electron" || f == "atom") && !settings.geti("acornKeyPlaces", 0); }
    bool keyAsPrinted(const SDL_KeyboardEvent& k);
    uint8_t joyBits = 0;
    std::vector<int> joyKeysDown;
    bool mouseCaptured = false;
    float mouseDx = 0, mouseDy = 0;
    int mouseButtons = 0;
    // A trackpad's tap is down and up again at once, too quick for the computer to see: each change of the
    // buttons waits its turn, so that every one lasts a few frames.
    std::vector<int> buttonChanges;
    int buttonAge = 0;
    void buttonChange(int bit, bool down);
    // The Amiga's menus are only there while the right button's held, so a tap of it holds it until the next.
    bool menuHeld = false, menuTold = false;
    int swallowUp = 0;                  // a button whose release says nothing: its press let the menu go
    uint64_t rightDownAt = 0;
    void mouseButton(int bit, bool down, uint64_t when);
    // controller buttons (A B X Y L1 R1 L2 R2 L3 R3 Start Select), each with an action
    int padMouseButtons = 0;            // mouse buttons held on the controller
    bool padHeld[12] = {};
    int stickMouse = -1;                // the stick moves the mouse (-1: the computer's default)
    bool showButtons = false;
    std::string padAction(int b);
    void padButton(int b, bool down);
    std::string actionLabel(const std::string& a);
    std::vector<std::string> allActions();

    // typing text into the machine, as a person would (Typist on Android)
    struct TypeStep { std::vector<int> keys; int gap = 0; };
    std::deque<TypeStep> typeQueue;
    TypeStep typeNow;
    bool typeActive = false;
    int typeFrame = 0;
    bool showType = false;
    char typeBuf[8192] = "";
    void startTyping(const std::string& text);
    void stopTyping();
    void typeStep();

    // the WiFi modem on the serial port
    Modem modem;
    bool modemOn = false;
    bool showModemHelp = false, showAddEntry = false;
    char entryName[64] = "", entryHost[128] = "";
    int entryPort = 23;
    void loadPhonebook();
    void savePhonebook();
    void serialExchange();

    // Econet: the module, the built-in file server, AUN, the E-Net and MDFS servers
    bool mdfsUtility = false;
    std::string enetRunning, mdfsRunningKey;
    bool showTtx = false;
    char ttxServer[256] = "";
    bool showAun = false, showMdfsTerm = false, showEnetNew = false;
    char aunHosts[2048] = "";
    int aunPort = 32768;
    char enetPass[8] = "PASS";
    int enetNewMb = 20;
    std::string mdfsTermText;
    bool hasEconet() const { std::string f = prof ? prof->family : ""; return f == "bbc" || f == "atom" || f == "archimedes"; }
    int station() { return hasEconet() ? settings.geti("econet_" + std::string(prof->family), 0) : 0; }
    bool enetOn();
    bool mdfsOn();
    void applyEconet();
    void applyTeletext();
    // Teletext services (VBIT2's) on the adapter's channels: fetched into
    // prefDir/teletext/, brought up to date every ten minutes while tuned.
    std::string ttxRoot() { std::string d = prefDir + "teletext/"; SDL_CreateDirectory(d.c_str()); return d; }
    std::atomic<bool> ttxBusy{false};
    Uint64 ttxNext = 0;
    void ttxRefresh();
    void ttxLoad(int ch, const TtxService* t, bool again);
    std::string ttxLoaded[4];
    void startMdfs(bool utility);
    void newEnetDisk(int mb, const std::string& pass);
    void newMdfsHd(int mb);
    void pickFile(int purpose, const char* title = nullptr);
    std::vector<MenuNode> econetMenu();

    // UI
    bool showRoms = false, showAbout = false, showLicences = false, showMissing = false, showMenu = true;
    bool showGames = false;
    GameLibrary library;
    std::vector<std::string> missing;
    int downloading = 0;                // free ROM downloads still going
    std::string downloadFailed;
    std::vector<std::string> freeDownloads(const std::vector<std::string>& names);
    void downloadFree(std::vector<std::string> files, bool useOpenRoms);
    std::string licenceText, toastText;
    uint64_t toastUntil = 0;
    std::string pendingRomName;
    DialogResult dialogs;

    void toast(const std::string& s) { toastText = s; toastUntil = SDL_GetTicks() + 3500; }
    Bytes romFile(const std::string& name, bool& found);
    Bytes romsFor(const GenProfile* p);
    std::vector<std::string> missingNow();      // the missing ROMs this model uses
    void switchTo(const GenProfile* p, int mdl);
    void restart() { if (prof) { const GenProfile* p = prof; prof = nullptr; switchTo(p, model); } }
    void applyOptions();
    void installIncludedDiscs();
    MenuNode greaseweazleMenu();
    int gwCopied = -1;                  // tracks of a real disk copied to an .ADF so far (-1: not copying)
    void copyRealDisk();
#ifdef KB_RETROBEEB
    MenuNode laserDiscMenu();
#endif
    void openData(const std::string& name, const Bytes& data, const std::string& sourcePath);
    void writeBackDisk(bool force);
    void flushHardDisk();
    bool hdWhole = false;               // the machine holds the whole disk (written back with takeHardDisk)
    uint64_t lastHdFlush = 0;
    std::string documentsDir(const std::string& sub);
    bool attachHardDisk(const std::string& path, bool reset);
    void attachRememberedMedia();
    void removeHardDisk();
    // Each Amiga has its own disk: one's Workbench is no use to another.
    std::string hdKey() const { std::string f = prof->family; return "hd_" + f + (f == "amiga" && model != 1200 ? std::to_string(model) : ""); }
    std::string hdHint() {
        if (m->getOption(OPT_HD_UNREADABLE) > 0) return "this Kickstart can't read some or all of it, as it needs a newer file system";
        const HardDiskKind* k = hardDiskKind(prof->family, model);
        return k ? k->hint : "";
    }
    void newHardDisk(const HardDiskNew& n);
    bool insertCd(const std::string& path);
    Bytes asset(const std::string& name) { if (name.compare(0, 6, "disks/") == 0) { Bytes d; readFile(bundleDir + name, d); return d; } bool f; Bytes b = romFile(name, f); return f ? b : Bytes(); }
    void runFrames();
    void runOne(bool withAudio);
    void handleEvent(const SDL_Event& e);
    void keyEvent(const SDL_KeyboardEvent& k, bool down);
    void releaseKeys();
    void updateJoystick();
    void setMouseCapture(bool on);
    bool shortcut(const SDL_KeyboardEvent& k);
    void drawMenu();
    std::vector<MenuNode> buildMenus();
    void openLicences();
    void drawWindows();
    void drawScreen(float top);

    // on-screen keyboard
    float kbHeight = 0;                 // height it takes at the bottom of the window
    uint64_t kbPressedAt = 0;
    // the toolbar above the keyboard (Android's control panel), and the trackpad for mouse computers
    void drawToolbar();
    void drawTrackpad(float y0, float h);
    // On a touch screen (iPhone and iPad), as on Android: no menu bar or toolbar. The
    // menus are in a panel swiped in from the right-hand edge, and a slim row above the
    // keys has the battery and a switch between the keyboards and the trackpad.
    bool touchUi() { static const bool t = KB_TOUCH || SDL_getenv("KILOBYTE_TOUCHUI"); return t; }
    void drawSwitchRow();
    void drawSheet();
    bool sheetGesture(const SDL_Event& e);   // true: the event was the swipe, not for the game
    void openSheet(bool open);
    // Played with a controller alone (kbPadUi): + opens the panel, - the
    // keyboard. While the panel or a window is up the controller works that,
    // and while the keyboard has it the d-pad moves over the keys.
    bool padInUi = false;                    // the controller has the panel or a window (last frame)
    bool kbPad = false;                      // ...or the on-screen keyboard
    int kbCursor = -1, kbPadHeld = -1;       // the key the d-pad is on; the button holding a key down
    float kbCursorX = 0;                     // where it is across the keyboard, for up and down
    uint64_t kbMoveAt = 0;
    int kbMoveDir = -1;
    std::vector<std::pair<int, int>> kbPadPresses;    // {button, Android key (-1: the one under the cursor)}
    bool sheetLand = false;                  // put the d-pad on the panel's first row
    std::string sheetLandOn;                 // ...or on this one
    float uiScale = 1;
    void setUiScale(float k);
    // (720 lines in the hand, 1080 in the dock)
    std::vector<float> kbLook;          // the on-screen keyboard as last drawn: what it depended on, and its shapes
    int kbDrawnAt = 0;
    std::vector<ImDrawVert> kbVtx;
    std::vector<ImDrawIdx> kbIdx;
    // The computer emulated on a processor of its own while the last picture is
    // drawn (see alongside): the picture being drawn is `front`.
    bool parallel = false, helperQuit = false;
    int framesRun = 0;
    bool inStep = true;                 // pictures wait for the screen's refresh (see run)
    double frameNs = 0;                 // how long a frame of the computer takes, lately
    std::vector<uint32_t> front;
    SDL_Thread* helper = nullptr;
    SDL_Semaphore *helperGo = nullptr, *helperDone = nullptr;
    void startHelper();
    void stopHelper();
    float stickRest = 0;                // (see stickMoved)
    bool stickSeen = false;
    float stickMoved(float y, bool ui);
    uint64_t speedNs = 0;               // (see logSpeed)
    int speedFrames = 0;
    void logSpeed();
    float screenScale() { int w = 0, h = 0; SDL_GetWindowSize(win, &w, &h); return h >= 1000 ? 2.4f : h < 600 ? 1.25f : 1.6f; }
    bool windowOpen();
    void closeWindows();
    void padNavigate();
    bool padEvent(const SDL_GamepadButtonEvent& e);   // true: it was for the panel, a window or the keyboard
    bool sheetOpen = false, sheetWasPaused = false, sheetShown = false;
    int sheetTab = 0;
    std::vector<std::string> sheetPath;      // the submenus opened, by label
    std::vector<MenuNode> sheetMenus;        // the panel's menus, and when they were made (0: make them again)
    uint64_t sheetMenusAt = 0;
    float sheetSlide = 0, sheetDrag = 0;     // 0..1 shown; how far this touch has moved
    bool edgeTouch = false, rowTouch = false;
    float edgeX = 0, edgeY = 0;
    float switchRowTop = 0, switchRowH = 0;
    bool toolbarShown() { return prof && settings.geti("toolbar", KB_TOUCH) != 0; }
    // A mouse: the machine's own, or one plugged in (the BBC's trackball for Domesday)
    bool machineMouse() const { return prof && (prof->hasMouse || (m && m->hasMouse())); }
    bool trackpadWanted() { return prof && machineMouse() && settings.geti("trackpad_" + std::string(prof->family), 0); }
    bool trackpadShown = false;
    int trackButtons = 0, trackClick = 0;
    bool trackTouch = false;
    float trackMoved = 0;
    uint64_t trackStart = 0;
    float insetL = 0, insetT = 0, insetR = 0, insetB = 0;  // the window's unsafe edges (iPhone notch, home indicator)
    void updateInsets() {
        SDL_Rect sa;
        int ww, wh;
        SDL_GetWindowSize(win, &ww, &wh);
        if (!SDL_GetWindowSafeArea(win, &sa) || sa.w <= 0) { insetL = insetT = insetR = insetB = 0; return; }
        insetL = float(sa.x); insetT = float(sa.y);
        insetR = float(ww - sa.x - sa.w); insetB = float(wh - sa.y - sa.h);
    }
    // touch as the mouse (iPad, iPhone): drag to move it, tap to click
    bool touching = false;
    uint64_t touchStart = 0;
    float touchMoved = 0;
    int clickFrames = 0;
    bool backgrounded = false;
    int kbPressed = -1;                 // key index held by the mouse / a finger
    std::vector<int> kbHeldCodes;
    std::set<int> kbLatched, kbLocked;  // modifier keys tapped (latched) or tapped twice (locked)
    bool keyboardShown();
    const GenLayout* keyboardLayout();
    void drawKeyboard(float top);
    void kbRelease();
    void showOpenDialog();
    void saveState(), loadState();
    int joystickType() const { return settings.geti("joy_" + std::string(prof->family), 0); }
    std::string stateFile() const { return prefDir + "states/" + prof->family + ".state"; }
    void addRecent(const std::string& path);
};

// ------------------------------------------------------------------ ROMs

// The user's own copy, else the one built into the app, else a free
// replacement; a missing ROM becomes zeros of its usual size.
// A ROM file of another size than its place is made to fit, so the ROMs after
// it stay where they belong: a smaller one that divides the size is repeated
// (an 8K DFS in a 16K socket), anything else is padded or cut.
static Bytes fitRom(const std::string& name, Bytes b) {
    size_t size = size_t(romSize(name));
    if (!size || b.empty() || b.size() == size) return b;
    if (b.size() < size && size % b.size() == 0) { Bytes r(size); for (size_t i = 0; i < size; i++) r[i] = b[i % b.size()]; return r; }
    b.resize(size, 0);
    return b;
}

Bytes App::romFile(const std::string& name, bool& found) {
    Bytes b;
    found = true;
    if (readFile(userRomDir + name, b)) return fitRom(name, b);
    // the C64's free Open ROMs, when chosen over the built-in Commodore ones
    bool openRoms = settings.geti("c64FreeRoms", 0) && (name == "c64-basic.rom" || name == "c64-kernal.rom" || name == "c64-chargen.rom");
    if (openRoms && freeRom(name) && (readFile(userRomDir + freeRom(name), b) || readFile(bundleDir + "roms/" + freeRom(name), b))) return b;
    if (readFile(bundleDir + "roms/" + name, b)) return b;
    if (const char* f = freeRom(name)) {
        if (readFile(userRomDir + f, b) || readFile(bundleDir + "roms/" + f, b)) return b;
    }
    found = false;
    return Bytes(size_t(romSize(name)), 0);
}

// The free ROMs the iPad and iPhone app leaves out (GPL and LGPL), fetched
// from the public repository into the ROMs folder when wanted.
static const char* const DOWNLOADABLE[] = {"emutos-192uk.img", "ql-minerva.rom", "openroms-basic.rom", "openroms-kernal.rom",
                                           "openroms-chargen.rom", "seabios.bin", "openbios-ppc.elf", "imac-video.ndrv", "vgabios-stdvga.bin", "vgabios-cirrus.bin", "pc-freedos.img", nullptr};
static const char* const DOWNLOAD_BASE = "https://github.com/pjwalton1972/Kilobyte/raw/main/app/src/main/assets/roms/";
static bool downloadable(const std::string& name) {
    if (!KB_TOUCH) return false;
    for (const char* const* d = DOWNLOADABLE; *d; d++) if (name == *d) return true;
    return false;
}

// The free files that would stand in for these missing ROMs.
std::vector<std::string> App::freeDownloads(const std::vector<std::string>& names) {
    std::vector<std::string> out;
    auto add = [&](const std::string& f) {
        if (downloadable(f) && std::find(out.begin(), out.end(), f) == out.end() && !SDL_GetPathInfo((userRomDir + f).c_str(), nullptr)) out.push_back(f);
    };
    for (auto& n : names) {
        add(n);
        if (const char* f = freeRom(n)) add(f);
        if (n.rfind("c64-", 0) == 0 && n != "c64-1541.rom") { add("openroms-basic.rom"); add("openroms-kernal.rom"); add("openroms-chargen.rom"); }
    }
    return out;
}

void App::downloadFree(std::vector<std::string> files, bool useOpenRoms) {
    if (files.empty() || downloading) return;
    downloading = int(files.size());
    downloadFailed.clear();
    toast("Downloading " + std::to_string(files.size()) + " free ROM file" + (files.size() == 1 ? "" : "s") + "...");
    for (auto& f : files) {
        kbDownload(DOWNLOAD_BASE + f, userRomDir + f, [this, f, useOpenRoms](bool ok, const std::string& err) {
            if (!ok) downloadFailed = f + ": " + err;
            if (--downloading > 0) return;
            if (!downloadFailed.empty()) { toast("Couldn't download " + downloadFailed); return; }
            if (useOpenRoms) settings.seti("c64FreeRoms", 1);
            toast("Free ROMs downloaded");
            restart();
        });
    }
}

// ROMs only some models use: missing ones matter only on those models.
static bool romUsedBy(const std::string& fam, int mdl, const std::string& name) {
    if (fam == "spectrum" && (name == "spectrum-pentagon.rom" || name == "spectrum-trdos.rom")) return mdl == 5;   // Pentagon 128
    if (fam == "bbc") {
        // what each model needs to start; the rest (Teletext, ADFS, networks,
        // second processors, other models') only once that's chosen
        static const char* modelB[] = {"bbc-os12.rom", "bbc-basic2.rom", "bbc-dfs226.rom", nullptr};
        static const char* bplus[] = {"bbcbplus-mos200.rom", "bbc-basic2.rom", "bbc-dfs226.rom", nullptr};
        static const char* master[] = {"bbcmaster-mos320.rom", nullptr};
        static const char* compact[] = {"bbcmc-mos510.rom", nullptr};
        static const char* torch[] = {"bbc-os12.rom", "bbc-basic2.rom", "bbc-dfs226.rom", "bbctorch-cccp102.rom", "bbctorch-mcp121abw.rom", nullptr};
        static const char* acw[] = {"bbc-pandora200.rom", "bbcabc-mos200.rom", nullptr};
        const char** need = mdl == 3 || mdl == 4 ? bplus : mdl == 128 ? master : mdl == 129 ? compact : mdl == 6 ? torch : mdl == 5 ? acw : modelB;
        for (const char** n = need; *n; n++) if (name == *n) return true;
        return false;
    }
    return true;
}

std::vector<std::string> App::missingNow() {
    std::vector<std::string> out;
    if (prof) for (auto& r : missing) if (romUsedBy(prof->family, model, r)) out.push_back(r);
    return out;
}

Bytes App::romsFor(const GenProfile* p) {
    Bytes all;
    missing.clear();
    for (const char* const* r = p->roms; *r; r++) {
        bool found;
        Bytes b = romFile(*r, found);
        if (!found && !optionalRom(*r)) missing.push_back(*r);
        all.insert(all.end(), b.begin(), b.end());
    }
    if (std::string(p->family) == "apple2") {         // the //c ROM, when the user has one
        Bytes c;
        if (readFile(userRomDir + "apple2c.rom", c)) all.insert(all.end(), c.begin(), c.end());
    }
    return all;
}

// ------------------------------------------------------------------ machines

void App::applyOptions() {
    std::string fam = prof->family;
    if (prof->hasTvStandard) m->setOption(OPT_VIDEO, settings.geti("ntsc_" + fam, 0));
    m->setOption(OPT_FAST_LOAD, settings.geti("fastLoad", 1));
    m->setOption(OPT_AUTO_TAPE, 1);
    m->setOption(OPT_JOY_PORT, settings.geti("joyPort", 2));
    m->setOption(OPT_TRUE_DRIVE, settings.geti("trueDrive", 1));
    if (fam == "amiga") m->setOption(OPT_SECOND_DRIVE, settings.geti("amigaDf1", 1));
    if (fam == "bbc") m->setOption(OPT_SECOND_PROCESSOR, settings.geti("bbcCopro", settings.geti("bbcTube", 0)));
    if (fam == "bbc") m->setOption(OPT_SIDEWAYS_RAM, settings.geti("bbcSidewaysRam", 0));
    if (fam == "pentium") { m->setOption(OPT_VOODOO, settings.geti("pentiumVoodoo", 1)); m->setOption(OPT_RAM_MB, settings.geti("pentiumRam", 64)); }
    if (fam == "imac") m->setOption(OPT_RAM_MB, settings.geti("imacRam", 128));
    if (fam == "altair") m->setOption(OPT_VDM1, settings.geti("altairVdm1", 0));
    if (fam == "electron") { m->setOption(OPT_ELK_ADFS, settings.geti("elkAdfs", 0)); m->setOption(OPT_ELK_DFS, settings.geti("elkDfs", 0)); }
    if (fam == "bbc") m->setOption(OPT_FDC_8271, settings.geti("bbc8271", 0));
    if (fam == "bbc") m->setOption(OPT_MUSIC5000, settings.geti("bbcMusic5000", 0));
    if (fam == "bbc") { m->setOption(OPT_TELETEXT, settings.geti("bbcTeletext", 0)); applyTeletext(); }
}

// The Teletext Adapter's live source: a packet server, channel n on port+n.
void App::applyTeletext() {
    // Each channel's service, from the pages here (they're brought up to date by ttxRefresh).
    bool on = settings.geti("bbcTeletext", 0), any = false;
    for (int ch = 0; ch < 4; ch++) {
        const TtxService* t = on ? ttxService(settings.get("teletextChannel" + std::to_string(ch))) : nullptr;
        ttxLoad(ch, t, false);
        any = any || t;
    }
    if (any) ttxNext = 0;                         // (fetch now)
    std::string s = settings.get("teletextServer");
    if (!settings.geti("bbcTeletext", 0) || s.empty()) { teletext::setServer("", 0); return; }
    size_t c = s.rfind(':');
    int port = c != std::string::npos ? atoi(s.c_str() + c + 1) : 19761;
    teletext::setServer(c != std::string::npos ? s.substr(0, c) : s, port > 0 ? port : 19761);
}

// A service is thousands of small files, which take a Vita several seconds to
// read: so not while anything waits, nor again if they're here already.
void App::ttxLoad(int ch, const TtxService* t, bool again) {
    std::string path = t ? t->path : "";
    if (path == ttxLoaded[ch] && !again) return;
    ttxLoaded[ch] = path;
    if (!t) { teletext::setService(ch, "", ""); return; }
    std::string folder = ttxRoot() + path, name = t->name;
    if (!background::run([ch, folder, name] { teletext::setService(ch, folder, name); })) teletext::setService(ch, folder, name);
}

void App::ttxRefresh() {
    if (ttxBusy) return;
    std::vector<const TtxService*> want;
    for (int ch = 0; ch < 4; ch++)
        if (const TtxService* t = ttxService(settings.get("teletextChannel" + std::to_string(ch))))
            if (std::find(want.begin(), want.end(), t) == want.end()) want.push_back(t);
    if (want.empty()) return;
    ttxBusy = true;
    std::string root = ttxRoot();
    background::run([this, want, root] {
        std::vector<std::string> changed, failed;
        for (auto* t : want) {
            bool ch = false;
            std::string why;
            if (!ttxUpdate(root, *t, ch, why)) failed.push_back(std::string(t->name) + " (" + why + ")");
            else if (ch) changed.push_back(t->path);
        }
        kbRunOnMainThread([this, changed, failed, root] {
            ttxBusy = false;
            if (!settings.geti("bbcTeletext", 0)) return;
            for (int ch = 0; ch < 4; ch++) {
                const TtxService* t = ttxService(settings.get("teletextChannel" + std::to_string(ch)));
                if (t && std::find(changed.begin(), changed.end(), t->path) != changed.end())
                    ttxLoad(ch, t, true);
            }
            if (!failed.empty()) {
                std::string m = "Teletext: couldn't fetch ";
                for (size_t i = 0; i < failed.size(); i++) m += (i ? ", " : "") + failed[i];
                toast(m);
            }
        });
    });
}

// What to do, from the command line: a file to open, and what a front-end wants. (docs/frontends.md)
void App::launch(int argc, char** argv) {
    std::string file, machine, mdl, wrong;
    int full = -1;
    bool named = false;                 // after "--": a file, whatever it looks like
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (named || a.empty() || a[0] != '-') { if (!a.empty() && file.empty()) file = a; continue; }
        if (a == "--") { named = true; continue; }
        if (a.compare(0, 4, "-psn") == 0) continue;                             // (an old macOS adds it)
        if (a.compare(0, 3, "-NS") == 0 || a.compare(0, 6, "-Apple") == 0) { i++; continue; }
        std::string value;
        bool given = false;
        size_t eq = a.find('=');
        if (eq != std::string::npos) { value = a.substr(eq + 1); a.erase(eq); given = true; }
        if (a.compare(0, 2, "--") == 0) a.erase(0, 1);
        auto take = [&] { if (!given && i + 1 < argc) { value = argv[++i]; given = true; } return given && !value.empty(); };
        if (a == "-f" || a == "-fullscreen") full = 1;
        else if (a == "-windowed") full = 0;
        else if (a == "-frontend") { if (full < 0) full = 1; padQuits = true; }
        else if (a == "-pad-quit") padQuits = true;
        else if (a == "-machine" || a == "-system") { if (take()) machine = value; else wrong = "--machine needs a computer's name"; }
        else if (a == "-model") { if (take()) mdl = value; else wrong = "--model needs a model"; }
        else if (a == "-quit-key") {
            if (!take()) { wrong = "--quit-key needs a key's name"; continue; }
            std::string k = value;
            quitMods = 0;
            for (size_t p; (p = k.find('+')) != std::string::npos && p + 1 < k.size() && p; k.erase(0, p + 1)) {
                const std::string w = lower(k.substr(0, p));
                quitMods |= w == "ctrl" || w == "control" ? SDL_KMOD_CTRL : w == "alt" || w == "option" ? SDL_KMOD_ALT : w == "shift" ? SDL_KMOD_SHIFT : w == "cmd" || w == "win" || w == "gui" ? SDL_KMOD_GUI : 0;
            }
            if (lower(k) == "esc") k = "Escape";
            quitKey = SDL_GetKeyFromName(k.c_str());
            if (!quitKey) wrong = "There's no key called " + value;
        }
        else wrong = "Unknown option: " + std::string(argv[i]);
    }
    const GenProfile* p = nullptr;
    if (!machine.empty()) {
        std::string k;
        for (char c : lower(machine)) if (isalnum(uint8_t(c))) k += c;
        const char* fam = k.c_str();
        for (auto& n : LAUNCH_NAMES) if (k == n.name) fam = n.family;
        p = findProfile(fam);
        if (!p) wrong = "There's no computer called " + machine + " here";
    }
    if (p || !mdl.empty()) {
        if (!p) p = prof;
        int want = p == prof ? model : settings.geti("model_" + std::string(p->family), defaultModel(p));
        if (!mdl.empty()) {                                     // its number, or its name or part of it
            const GenModel* found = nullptr;
            if (mdl.find_first_not_of("0123456789") == std::string::npos) found = findModel(p, atoi(mdl.c_str()));
            for (int exact = 1; exact >= 0 && !found; exact--)
                for (const GenModel* q = p->models; q->name; q++)              // (the shortest: "Master" is the Master 128, not the Compact)
                    if ((exact ? lower(q->name) == lower(mdl) : lower(q->name).find(lower(mdl)) != std::string::npos) &&
                        (!found || strlen(q->name) < strlen(found->name))) found = q;
            if (found) want = found->id;
            else wrong = std::string(p->familyName) + " has no model " + mdl;
        }
        if (p != prof || want != model) switchTo(p, want);
    }
    if (full >= 0) SDL_SetWindowFullscreen(win, full);
    if (!file.empty()) openPath(file);
    if (!wrong.empty()) { SDL_Log("%s", wrong.c_str()); toast(wrong); }
}

void App::switchTo(const GenProfile* p, int mdl) {
    if (!findModel(p, mdl)) mdl = defaultModel(p);
    bool changed = p != prof || mdl != model;
    stopTyping();
    kbRelease();
    releaseKeys();
    writeBackDisk(true);
    for (int d = 1; d < 4; d++) { drivePath[d].clear(); driveLast[d].clear(); }
    writeBackTape(true);
    tapePath.clear();
    lastTape.clear();
    loadedDisk.clear();
    if (p != prof) {
        mediaSet.clear();
        gamePath.clear();
        stickMouse = -1;
        for (bool& h : padHeld) h = false;
        padMouseButtons = 0;
        flushHardDisk();
        saveNonVolatile();
        delete m;
        m = createMachine(p->nativeId, romsFor(p));
        prof = p;
        loadNonVolatile();
        hardDiskPath.clear();
        hdWhole = false;
        settings.set("family", p->family);
        applyOptions();
        applySidewaysRoms();
        { std::vector<std::string> keep = missing; applyEconet(); missing = keep; }
        setMouseCapture(false);
    } else {
        m->tapeEject();
        m->diskEject();
    }
    diskPath.clear();
    lastDisk.clear();
    bool hdBefore = hardDiskKind(p->family, model) != nullptr && prof == p;
    if (hdBefore && model != mdl) { flushHardDisk(); hardDiskPath.clear(); }
    bool fresh = hardDiskPath.empty();
    model = mdl;
    if (changed) showMissing = !missingNow().empty();
    m->setOption(OPT_MODEL, mdl);
    if (std::string(p->family) == "pc") applyTurbo();
    if (std::string(p->family) == "pentium" || std::string(p->family) == "imac") applyPentiumClock();
    if (fresh) attachRememberedMedia();
    if (std::string(p->family) == "max80" && !m->getOption(OPT_DISK_LOADED)) {
        // its boot ROM has no font of its own: the screen stays blank until a disk boots
        toast("The MAX-80 starts from a floppy: File > Open... an .IMD or .DMK disk (LDOS, CP/M...)");
        toastUntil = SDL_GetTicks() + 10000;
    }
    settings.seti("model_" + std::string(p->family), mdl);
    std::string title = std::string(APP_NAME " - ") + findModel(p, mdl)->name;
    SDL_SetWindowTitle(win, title.c_str());
    frameDebt = 0;
    if (audio) SDL_ClearAudioStream(audio);
}

// Write a changed disk back into the file it came from, as a real drive would.
void App::writeBackDisk(bool force) {
    if (!m) return;
    uint64_t now = SDL_GetTicks();
    if (!force && now - lastWriteCheck < 3000) return;
    lastWriteCheck = now;
    for (int d = 1; d < std::min(4, m->floppyDrives()); d++) {
        if (drivePath[d].empty() || !m->driveModified(d)) continue;
        Bytes img = m->driveImage(d);
        if (img.empty() || img == driveLast[d]) continue;
        if (writeFileAtomic(drivePath[d], img)) driveLast[d] = std::move(img);
        else { toast("Couldn't save to " + baseName(drivePath[d])); drivePath[d].clear(); }
    }
    if (diskPath.empty()) return;
    if (!m->getOption(OPT_DISK_MODIFIED)) return;
    Bytes img = m->diskImage();
    if (img.empty() || img == lastDisk) return;
    if (writeFileAtomic(diskPath, img)) lastDisk = std::move(img);
    else { toast("Couldn't save to " + baseName(diskPath)); diskPath.clear(); }
}

// What's SAVEd to tape goes into the tape file that's in, or a new one in
// this computer's Documents folder, as on Android.
void App::writeBackTape(bool force) {
    if (!m) return;
    uint64_t now = SDL_GetTicks();
    if (!force && now - lastTapeCheck < 3000) return;
    lastTapeCheck = now;
    if (!m->getOption(OPT_TAPE_MODIFIED)) return;
    Bytes img = m->tapeImage();
    std::string ext = m->tapeImageExt();
    if (img.empty() || ext.empty() || img == lastTape) return;
    if (tapePath.size() <= ext.size() || extOf(tapePath) != ext) {
        std::string dir = documentsDir(prof->familyName), path;
        int n = 1;
        do path = dir + "Saved tape " + std::to_string(n++) + "." + ext; while (SDL_GetPathInfo(path.c_str(), nullptr));
        tapePath = path;
        toast("Saving to " + baseName(path));
    }
    if (writeFileAtomic(tapePath, img)) lastTape = std::move(img);
    else { toast("Couldn't save the tape to " + baseName(tapePath)); tapePath.clear(); }
}

// Take the tape out: the next SAVE starts a new tape file.
// The printout: printed through the system (iOS) or opened in the PDF viewer to print,
// or saved in the computer's folder under Printouts.
void App::printoutAction(int what) {
    if (!m || !m->printer.used()) return;
    char stamp[32];
    time_t now = time(nullptr);
    strftime(stamp, sizeof stamp, "%Y-%m-%d %H%M%S", localtime(&now));
    std::string name = std::string(prof->familyName) + " printout " + stamp;
    std::string dir = documentsDir(prof->familyName) + "Printouts/";
    SDL_CreateDirectory(dir.c_str());
    std::string path = dir + name + (what == 2 ? ".txt" : ".pdf");
    Bytes data;
    if (what == 2) { std::string t = m->printer.text(); data.assign(t.begin(), t.end()); }
    else data = m->printer.pdf();
    if (!writeFileAtomic(path, data)) { toast("Couldn't save the printout"); return; }
    if (what == 0 && !kbPadUi()) kbPrintPdf(path, name);
    else toast("Saved " + baseName(path) + " in Printouts");
}

void App::newBlankTape() {
    writeBackTape(true);
    m->tapeEject();
    tapePath.clear();
    lastTape.clear();
    toast("Blank tape in: SAVE now makes a new tape file");
}

// A new disk (or cartridge) file, BlankN.ext in this computer's Documents
// folder, put in the drive and written back as it's used.
static const char* const CPM_BBC = "disks/cpm22-bbcz80.dsd";
static const char* const CPM_CPC = "disks/cpm22-cpc.dsk";
static const char* const CPM_PCW = "disks/cpm22-pcw.dsk";
static const char* const CPM_PLUS3 = "disks/cpm22-plus3.dsk";
static const char* const CPM_ALTAIR = "disks/cpm22-altair.dsk";
static const char* const CPM_KAYPRO = "disks/cpm22-kaypro.imd";
static const char* const CPM_OSBORNE1 = "disks/cpm22-osborne1.imd";
static const char* const CPM_SORCERER = "disks/cpm22-sorcerer.dsk";
static bool isCpm(const media::BlankKind& k) { return k.asset.compare(0, 9, "disks/cpm") == 0; }    // our CP/M system discs
void App::insertNewDisk(const std::string& ext, const std::function<Bytes(int)>& make, const std::string& message, bool eject, const char* stem) {
    std::string dir = documentsDir(prof->familyName), path;
    int n = 1;
    for (;; n++) { path = dir + stem + std::to_string(n) + "." + ext; if (!SDL_GetPathInfo(path.c_str(), nullptr)) break; }
    Bytes bytes = make(n);
    if (bytes.empty() || !writeFileAtomic(path, bytes)) { toast("Couldn't make " + baseName(path)); return; }
    writeBackDisk(true);
    writeBackTape(true);
    if (eject) m->diskEject();
    std::string err;
    if (!m->load(bytes.data(), bytes.size(), ext, false, err)) { toast(err.empty() ? "Couldn't use " + baseName(path) : err); return; }
    diskPath = path;
    diskExt = ext;
    lastDisk = bytes;
    loadedDisk = std::move(bytes);
    toast(baseName(path) + (message.empty() ? " is in the drive" : ": " + message));
}

// The files go into the file server's folder; Acorn file types and addresses,
// which SparkFS and the like keep in each entry's "ARC0" extra field, go into
// .inf files beside them, as on Android.
void App::installEconetZip(const std::string& path) {
    Bytes zip;
    std::vector<ZipEntry> files;
    if (!readFile(path, zip) || !readZip(zip, files)) { toast("Couldn't unpack " + baseName(path)); return; }
    std::string dest = documentsDir("Econet");
    int count = 0;
    for (auto& e : files) {
        std::string name = e.name;
        while (!name.empty() && name.back() == '/') name.pop_back();
        if (name.empty() || name.rfind("__MACOSX", 0) == 0 || ("/" + name + "/").find("/../") != std::string::npos) continue;
        std::string out = dest + name;
        size_t slash = out.find_last_of('/');
        SDL_CreateDirectory(out.substr(0, slash).c_str());
        if (!writeFileAtomic(out, e.data)) continue;
        count++;
        const Bytes& x = e.extra;
        for (size_t i = 0; i + 4 <= x.size();) {
            unsigned id = x[i] | x[i + 1] << 8, len = x[i + 2] | x[i + 3] << 8;
            if (id == 0x4341 && len >= 12 && i + 16 <= x.size() && memcmp(&x[i + 4], "ARC0", 4) == 0) {
                auto w = [&](size_t at) { return unsigned(x[at] | x[at + 1] << 8 | x[at + 2] << 16 | unsigned(x[at + 3]) << 24); };
                std::string acorn = out.substr(slash + 1);
                for (auto& c : acorn) if (c == '.') c = '/';
                char inf[160];
                snprintf(inf, sizeof inf, "%s %08X %08X %08X\n", acorn.c_str(), w(i + 8), w(i + 12), unsigned(e.data.size()));
                writeFileAtomic(out + ".inf", Bytes(inf, inf + strlen(inf)));
            }
            i += 4 + len;
        }
    }
    toast("Copied " + std::to_string(count) + " files into the file server");
}

// When the app closes with a game in, its state is kept, and File > Resume
// puts the computer back exactly where it was.
void App::saveSession() {
    saveNonVolatile();
    if (!m || gamePath.empty()) return;
    Bytes s = m->saveState();
    if (s.empty()) return;
    s.insert(s.begin(), uint8_t(model >> 8));
    s.insert(s.begin(), uint8_t(model));
    if (!writeFileAtomic(prefDir + "session.state", s)) return;
    settings.set("sessionFamily", prof->family);
    settings.set("sessionPath", gamePath);
}

void App::resumeSession() {
    Bytes s;
    const GenProfile* p = findProfile(settings.get("sessionFamily").c_str());
    std::string path = settings.get("sessionPath");
    if (!p || path.empty() || !readFile(prefDir + "session.state", s) || s.size() < 2) { toast("Nothing to resume"); return; }
    switchTo(p, s[0] | s[1] << 8);
    openPath(path);
    if (prof == p && m->loadState(s.data() + 2, s.size() - 2)) toast("Resumed " + baseName(path));
    else toast("Couldn't resume " + baseName(path));
}

std::vector<std::string> App::sidewaysRoms() {
    std::vector<std::string> out;
    std::string dir = sidewaysDir();
    SDL_EnumerateDirectory(dir.c_str(), [](void* ud, const char*, const char* name) -> SDL_EnumerationResult {
        if (name[0] != '.') static_cast<std::vector<std::string>*>(ud)->push_back(name);
        return SDL_ENUM_CONTINUE;
    }, &out);
    std::sort(out.begin(), out.end());
    return out;
}

// The banks that are RAM on the BBC as it is now.
static bool ramBank(Machine* m, int model, int s) {
    if (model == 128 || model == 129) return s >= 4 && s <= 7;
    if (model == 4) return s == 0 || s == 1 || s == 12 || s == 13;
    return m->getOption(OPT_SIDEWAYS_RAM) == 1 && s >= 4 && s <= 7;
}

std::string App::socketName(int s) {
    if (s < 0) return "the highest free socket";
    if (ramBank(m, model, s)) return "sideways RAM bank " + std::to_string(s);
    bool master = model == 128 || model == 129;
    const char* what = master ? (s >= 9 ? " (the Master's own ROMs)" : s == 8 ? " (the network ROM)" : "")
        : s == 15 ? " (BASIC)" : s == 14 ? " (the DFS)" : s == 13 ? " (ADFS, with a hard disc)" : s == 12 ? " (the network ROM, with Econet)" : "";
    return "socket " + std::to_string(s) + what;
}

// The ones switched on: those given a socket first (a RAM bank takes the ROM's
// image), the rest in the highest free sockets; then start again so the OS finds them.
void App::applySidewaysRoms() {
    if (std::string(prof->family) != "bbc") return;
    auto roms = sidewaysRoms();
    bool any = false;
    for (int pass = 0; pass < 2; pass++)
        for (auto& r : roms) {
            int sock = settings.geti("swSock_" + r, -1);
            if (!settings.geti("swOn_" + r, 1) || (sock >= 0) != (pass == 0)) continue;
            Bytes b;
            std::string err;
            m->setOption(OPT_ROM_SOCKET, sock);
            if (readFile(sidewaysDir() + r, b) && !m->load(b.data(), b.size(), "rom", false, err)) toast(r.substr(4) + ": " + err);
            any = true;
        }
    if (any) m->reset();
}

void App::addSidewaysRom(const std::string& path) {
    Bytes b;
    if (!readFile(path, b)) { toast("Couldn't read " + baseName(path)); return; }
    if (b.size() != 8192 && b.size() != 16384) { toast(baseName(path) + " isn't an 8K or 16K ROM"); return; }
    int n = 0;
    for (auto& r : sidewaysRoms()) n = std::max(n, atoi(r.c_str()) + 1);
    char pre[16];
    snprintf(pre, sizeof pre, "%03d-", n);
    if (!writeFileAtomic(sidewaysDir() + pre + baseName(path), b)) { toast("Couldn't keep " + baseName(path)); return; }
    restart();
    toast("The BBC restarted with " + std::to_string(sidewaysRoms().size()) + " sideways ROM(s)");
}

// Drive B and on: a disk file put in, written back where it came from.
void App::insertInDrive(int d, const std::string& path) {
    Bytes data;
    if (!readFile(path, data)) { toast("Couldn't read " + baseName(path)); return; }
    if (extOf(path) != "zip") { putInDrive(d, baseName(path), data, path); return; }
    std::vector<ZipEntry> files;
    if (!readZip(data, files)) { toast(baseName(path) + " isn't a ZIP this can read"); return; }
    std::vector<std::pair<std::string, Bytes>> disks;      // this computer's disks in it
    for (auto& e : files) {
        std::string x = extOf(e.name);
        const char* fam = MEDIA.count(x) && !TAPE_TYPES.count(x) ? detectFamily(x, e.data, prof->family) : nullptr;
        if (fam && std::string(fam) == prof->family) disks.push_back({baseName(e.name), e.data});
    }
    std::sort(disks.begin(), disks.end(), [](auto& a, auto& b) { return a.first < b.first; });
    if (disks.empty()) { toast("No " + std::string(prof->familyName) + " disk in " + baseName(path)); return; }
    if (disks.size() == 1) { putInDrive(d, disks[0].first, disks[0].second, ""); return; }
    zipChoice = {"Put in " + driveName(d) + " from " + baseName(path) + ":", path, d, std::move(disks)};
    showZipChoice = true;
}

// path: the file it's written back to ("" for a disk from a ZIP)
void App::putInDrive(int d, const std::string& name, const Bytes& data, const std::string& path) {
    writeBackDisk(true);
    std::string err, ext = extOf(name);
    if (!m->driveLoad(d, data.data(), data.size(), ext, err)) { toast(err.empty() ? "Couldn't use " + name : err); return; }
    drivePath[d] = !path.empty() && WRITABLE_DISKS.count(ext) ? path : "";
    driveLast[d] = data;
    toast(name + " is in " + driveName(d));
}

std::string App::driveName(int d) {
    if (std::string(prof->family) == "amiga") return "DF" + std::to_string(d) + ":";
    if (std::string(prof->family) == "bbc") return "drive " + std::to_string(d);       // (its other side is drive 3)
    return std::string("drive ") + char('A' + d);
}

// One of this computer's blank disks in a further drive.
void App::newDiskInDrive(int d, const media::BlankKind& k) {
    std::string dir = documentsDir(prof->familyName), path, stem = isCpm(k) ? "CPM" : "Blank";
    int n = 1;
    do path = dir + stem + std::to_string(n++) + "." + k.ext; while (SDL_GetPathInfo(path.c_str(), nullptr));
    Bytes b;
    if (k.asset.empty()) b = media::makeBlank(k.id, "BLANK" + std::to_string(n - 1)); else readFile(bundleDir + k.asset, b);
    if (b.empty() || !writeFileAtomic(path, b)) { toast("Couldn't make " + baseName(path)); return; }
    insertInDrive(d, path);
}

void App::newDiskInDrive(int d) {
    bool amiga = std::string(prof->family) == "amiga";
    std::string dir = documentsDir(prof->familyName), path, ext = amiga ? "adf" : "imd";
    int n = 1;
    do path = dir + "Blank" + std::to_string(n++) + "." + ext; while (SDL_GetPathInfo(path.c_str(), nullptr));
    Bytes b = amiga ? Bytes(901120) : Max80::blankImd();
    if (!writeFileAtomic(path, b)) { toast("Couldn't make " + baseName(path)); return; }
    insertInDrive(d, path);
    toast(baseName(path) + " is in " + driveName(d) + (amiga ? ". Format it from the Workbench" : ": format it (LDOS: FORMAT :" + std::to_string(d) + ")"));
}

void App::ejectDrive(int d) {
    writeBackDisk(true);
    m->driveEject(d);
    drivePath[d].clear();
    driveLast[d].clear();
}

// The disk's directory (as it is now, else as it was opened); picking a
// program types what loads and runs it.
void App::showDiskContents() {
    Bytes now = m->diskImage();
    media::Catalog c;
    bool ok = !now.empty() && media::readCatalog(prof->family, model, now, c);
    if (!ok && !loadedDisk.empty()) ok = media::readCatalog(prof->family, model, loadedDisk, c);
    if (!ok) { toast(APP_NAME " can't read the directory of this kind of disk"); return; }
    if (c.entries.empty()) { toast("The disk " + c.title + (c.title.empty() ? "" : " ") + "is empty"); return; }
    catalog = std::move(c);
    showCatalog = true;
}

// Put another disk or tape from the same ZIP in.
void App::swapMedia(size_t i) {
    if (i < mediaSet.size()) putIn(mediaSet[i].first, mediaSet[i].second, "");
}

// A disk (in the first drive) or tape put in with the computer left running, as a program that asks for
// its next disk needs. path: the file it's written back to ("" for one from a ZIP).
bool App::putIn(const std::string& name, const Bytes& data, const std::string& path) {
    std::string ext = extOf(name);
    const bool tape = TAPE_TYPES.count(ext);
    if (!MEDIA.count(ext) || ext == "prg") { toast(name + " isn't a disk or tape: use Open"); return false; }
    const char* fam = detectFamily(ext, data, prof->family);
    if (!fam || std::string(fam) != prof->family) { toast(name + " is for a different computer"); return false; }
    writeBackDisk(true);
    writeBackTape(true);
    std::string err;
    if (!m->load(data.data(), data.size(), ext, false, err)) { toast(err.empty() ? "Couldn't load " + name : err); return false; }
    if (tape) { tapePath = path; lastTape.clear(); }
    else {
        diskPath = WRITABLE_DISKS.count(ext) ? path : "";
        diskExt = ext;
        lastDisk.clear();
        loadedDisk = data;
    }
    toast("Inserted " + name);
    return true;
}

void App::insertMedia(const std::string& path) {
    Bytes data;
    if (!readFile(path, data)) { toast("Couldn't read " + baseName(path)); return; }
    if (extOf(path) != "zip") { if (putIn(baseName(path), data, path)) mediaSet.clear(); return; }
    std::vector<ZipEntry> files;
    if (!readZip(data, files)) { toast(baseName(path) + " isn't a ZIP this can read"); return; }
    std::vector<std::pair<std::string, Bytes>> set;        // this computer's disks and tapes in it
    for (auto& e : files) {
        std::string n = baseName(e.name), x = extOf(n);
        const char* fam = !n.empty() && n[0] != '.' && x != "prg" && MEDIA.count(x) ? detectFamily(x, e.data, prof->family) : nullptr;
        if (fam && std::string(fam) == prof->family) set.push_back({n, e.data});
    }
    std::sort(set.begin(), set.end(), [](auto& a, auto& b) { return a.first < b.first; });
    if (set.empty()) { toast("No " + std::string(prof->familyName) + " disk or tape in " + baseName(path)); return; }
    mediaSet = set;
    if (set.size() == 1) { putIn(set[0].first, set[0].second, ""); return; }
    zipChoice = {"Insert from " + baseName(path) + ":", path, 0, std::move(set)};
    showZipChoice = true;
}

// Write the hard disk's changes back to its file.
void App::flushHardDisk() {
    if (!m || hardDiskPath.empty()) return;
    if (!hdWhole) { if (m->flushHardDiskFile(hardDiskPath) > 0) toast("Couldn't save the hard disk"); return; }
    if (!m->getOption(OPT_HD_MODIFIED)) return;
    Bytes img = m->takeHardDisk();
    if (!img.empty() && !writeFileAtomic(hardDiskPath, img)) toast("Couldn't save the hard disk");
}

// Kilobyte's own folder in Documents, for new disk images.
// The discs (and the odd ROM) that come with the app, in its discs folder:
// copied once into "Included discs" in the BBC's games folder, where the
// library shows them; files already there are left alone (a disc written
// to keeps its changes).
void App::installIncludedDiscs() {
    if (settings.get("includedDiscs") == KILOBYTE_VERSION) return;
    std::vector<std::string> names;
    std::string src = bundleDir + "discs/";
    SDL_EnumerateDirectory(src.c_str(), [](void* ud, const char*, const char* name) -> SDL_EnumerationResult {
        if (name[0] != '.') static_cast<std::vector<std::string>*>(ud)->push_back(name);
        return SDL_ENUM_CONTINUE;
    }, &names);
    if (names.empty()) return;
    std::string dir = library.folderFor("bbc");
    if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') dir += "/";
    dir += "Included discs/";
    SDL_CreateDirectory(dir.c_str());
    int n = 0;
    for (auto& name : names) {
        Bytes b;
        if (SDL_GetPathInfo((dir + name).c_str(), nullptr)) continue;
        if (readFile(src + name, b) && writeFileAtomic(dir + name, b)) n++;
    }
    settings.set("includedDiscs", KILOBYTE_VERSION);
    if (n) toast(std::to_string(n) + " included disc" + (n == 1 ? "" : "s") + " put in " + dir);
}

std::string App::documentsDir(const std::string& sub) {
    const char* d = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
#if defined(KB_IOS) || defined(KB_CONSOLE)
    std::string dir = std::string(d ? d : prefDir.c_str()) + sub + "/";
#else
    std::string dir = std::string(d ? d : prefDir.c_str()) + APP_NAME "/" + sub + "/";
#endif
    SDL_CreateDirectory(dir.c_str());
    return dir;
}

// Put a hard disk image in this computer's drive: read and written in place
// where the machine can, else held whole and written back as it changes.
bool App::attachHardDisk(const std::string& path, bool reset) {
    flushHardDisk();
    hardDiskPath.clear();
    hdWhole = false;
    int r = m->attachHardDiskFile(path);
    if (r < 0) {
        Bytes d;
        std::string err;
        if (!readFile(path, d) || !m->load(d.data(), d.size(), "hdd", false, err)) { toast("Couldn't use " + baseName(path)); return false; }
        hdWhole = true;
        reset = true;
    } else if (r != 0) { toast("Couldn't open " + baseName(path)); return false; }
    hardDiskPath = path;
    settings.set(hdKey(), path);
    if (reset) m->reset();
    return true;
}

void App::removeHardDisk() {
    flushHardDisk();
    m->removeHardDisk();
    hardDiskPath.clear();
    hdWhole = false;
    settings.set(hdKey(), "-");
    m->reset();
    toast("Hard disk removed");
}

void App::newHardDisk(const HardDiskNew& n) {
    std::string dir = documentsDir(prof->familyName);
    std::string base = std::string(prof->family) == "bbc" ? "Winchester" : "Hard disk", path;
    int i = 1;
    do path = dir + base + " " + std::to_string(i++) + "." + n.ext; while (SDL_GetPathInfo(path.c_str(), nullptr));
    std::string err, name = "HardDisk" + std::to_string(i - 1);
    if (!n.make(path, name, [this](const std::string& a) { return asset(a); }, err)) {
        SDL_RemovePath(path.c_str());
        toast(err.empty() ? "Couldn't make the disk (is there room?)" : err);
        return;
    }
    if (idePc()) m->setOption(OPT_BOOT_CD, n.bootsFromCd ? 1 : 0);
    if (attachHardDisk(path, true)) {
        const HardDiskKind* k = hardDiskKind(prof->family, model);
        toast("Made " + baseName(path) + (k && !k->hint.empty() ? ": " + k->hint : ""));
    }
}

bool App::insertCd(const std::string& path) {
    std::string err;
    if (m->attachCdFile(path, err) != 0) { toast("Couldn't use the CD: " + err); return false; }
    settings.set(cdKey(), path);
    if (hardDiskPath.empty()) {        // nothing to start from but the CD
        m->setOption(OPT_BOOT_CD, 1);
        m->reset();
        toast(baseName(path) + " is in: starting from it");
    } else toast(baseName(path) + " is in the CD-ROM drive");
    return true;
}

// After starting a computer: the hard disk and CD it had last time. The
// Lisa's first start gets a copy of the Office System's ProFile.
void App::attachRememberedMedia() {
    std::string fam = prof->family;
    if (!hardDiskKind(fam, model)) return;
    std::string hd = settings.get(hdKey());
    if (fam == "lisa" && hd.empty()) {
        Bytes office = asset("lisa-office.dc42");
        if (!office.empty()) {
            std::string p = documentsDir("Lisa") + "LisaOffice.dc42";
            if (SDL_GetPathInfo(p.c_str(), nullptr) || writeFileAtomic(p, office)) hd = p;
        }
    }
    if (!hd.empty() && hd != "-" && SDL_GetPathInfo(hd.c_str(), nullptr)) attachHardDisk(hd, false);
    if (idePc()) {
        std::string cd = settings.get(cdKey());
        std::string err;
        if (!cd.empty() && SDL_GetPathInfo(cd.c_str(), nullptr)) m->attachCdFile(cd, err);
    }
}

// The computer's picture as a BMP (border trimmed as the View setting has it).
bool App::saveScreen(const std::string& path) {
    if (!m || pixels.empty()) return false;
    int area[4] = {0, 0, m->width(), m->height()};
    if (!settings.geti("border", 1)) m->displayArea(area);
    if (area[2] <= 0 || area[3] <= 0) { area[0] = area[1] = 0; area[2] = m->width(); area[3] = m->height(); }
    bool ok = false;
    if (SDL_Surface* sfc = SDL_CreateSurfaceFrom(m->width(), m->height(), SDL_PIXELFORMAT_ARGB8888, pixels.data(), m->width() * 4)) {
        SDL_Surface* part = SDL_CreateSurface(area[2], area[3], SDL_PIXELFORMAT_RGB24);
        SDL_Rect r = {area[0], area[1], area[2], area[3]};
        SDL_BlitSurface(sfc, &r, part, nullptr);
        ok = SDL_SaveBMP(part, path.c_str());
        SDL_DestroySurface(part);
        SDL_DestroySurface(sfc);
    }
    library.picturesChanged();
    return ok;
}

void App::addRecent(const std::string& path) {
    library.markPlayed(path);
    playFrames = 0;
    recent.erase(std::remove(recent.begin(), recent.end(), path), recent.end());
    recent.insert(recent.begin(), path);
    if (recent.size() > 10) recent.resize(10);
    std::string all;
    for (auto& r : recent) all += r + "\x1f";
    settings.set("recent", all);
}

void App::openPath(const std::string& path) {
    std::string ext = extOf(path);
    // CDs and hard disks are used where they are.
    if (ext == "iso" || ext == "cue" || ext == "toast" || ext == "cdr") {
        const char* taker = ext == "toast" || ext == "cdr" ? "imac" : "pc486";
        const GenProfile* pc = idePc() ? prof : findProfile(taker);
        if (!pc) { toast("Unsupported file type: ." + ext); return; }      // (RetroBeeb)
        if (prof != pc) switchTo(pc, settings.geti("model_" + std::string(taker), defaultModel(pc)));
        if (insertCd(path)) addRecent(path);
        return;
    }
    {
        Bytes head;
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        uint64_t size = f ? uint64_t(f.tellg()) : 0;
        static const std::set<std::string> alwaysHd = {"hdd", "vhd", "hdf", "hda", "hd", "dat", "hdv"};
        if (f && (alwaysHd.count(ext) || size > 2949120)) {
            f.seekg(0);
            head.resize(size_t(std::min<uint64_t>(size, 1 << 20)));
            f.read(reinterpret_cast<char*>(head.data()), std::streamsize(head.size()));
            const char* fam = detectFamily(ext, head, prof ? prof->family : "");
            if (ext == "dat") fam = "bbc";
            const GenProfile* p = fam ? findProfile(fam) : nullptr;
            int mdl = p ? (p == prof ? model : settings.geti("model_" + std::string(fam), defaultModel(p))) : 0;
            if (p && p != prof && std::string(fam) == "amiga") mdl = settings.geti("model_amiga", 1200);
            const HardDiskKind* k = p ? hardDiskKind(fam, mdl) : nullptr;
            if (k && std::find(k->exts.begin(), k->exts.end(), ext) != k->exts.end()) {
                if (p != prof || mdl != model) switchTo(p, mdl);
                if (attachHardDisk(path, std::string(fam) != "bbc" && std::string(fam) != "archimedes")) {
                    toast(baseName(path) + " is the hard disk" + (hdHint().empty() ? "" : ": " + hdHint()));
                    addRecent(path);
                }
                return;
            }
        }
    }
    Bytes data;
    if (!readFile(path, data)) { toast("Couldn't read " + baseName(path)); return; }
    if (ext == "zip") {
        std::vector<ZipEntry> files;
        if (!readZip(data, files)) { toast(baseName(path) + " isn't a ZIP this can read"); return; }
        // a Sol-20 tape with the ENT files it names: the computer takes the whole ZIP
        bool svt = false, ent = false;
        for (auto& e : files) { std::string x = extOf(baseName(e.name)); if (x == "svt") svt = true; else if (x == "ent") ent = true; }
        if (svt && ent) {
            std::string stem = baseName(path); size_t dot = stem.rfind('.'); if (dot != std::string::npos) stem.erase(dot);
            openData(stem + ".svz", data, path);
            mediaSet.clear();
            return;
        }
        // a NewBrain tape kept as its files and their order (_dir.txt): the computer takes the whole ZIP
        bool nbDir = false, nbFiles = false;
        for (auto& e : files) { std::string n = baseName(e.name); for (auto& ch : n) ch = char(tolower(uint8_t(ch))); if (n == "_dir.txt") nbDir = true; else if (extOf(n) == "bas" || extOf(n) == "dat") nbFiles = true; }
        if (nbDir && nbFiles) {
            std::string stem = baseName(path); size_t dot = stem.rfind('.'); if (dot != std::string::npos) stem.erase(dot);
            openData(stem + ".nbt", data, path);
            mediaSet.clear();
            return;
        }
        std::vector<std::pair<std::string, Bytes>> set;
        for (auto& e : files) {
            std::string n = baseName(e.name);
            if (!n.empty() && n[0] != '.' && MEDIA.count(extOf(n))) set.push_back({n, e.data});
        }
        std::sort(set.begin(), set.end(), [](auto& a, auto& b) {
            std::string x = a.first, y = b.first;
            for (auto& ch : x) ch = char(tolower(uint8_t(ch)));
            for (auto& ch : y) ch = char(tolower(uint8_t(ch)));
            return x < y;
        });
        // several disks or tapes: ask which to start with, as on Android
        std::vector<std::pair<std::string, Bytes>> usable;
        for (auto& [n, d] : set) if (detectFamily(extOf(n), d, prof ? prof->family : "")) usable.push_back({n, d});
        if (usable.size() > 1) {
            mediaSet = std::move(set);
            zipChoice = {baseName(path) + " has " + std::to_string(usable.size()) + " disks and tapes. Start with:", path, -1, std::move(usable)};
            showZipChoice = true;
            return;
        }
        for (auto& e : files) {
            std::string x = extOf(e.name);
            if (x.empty() || x == "txt" || x == "nfo" || x == "diz") continue;
            if (detectFamily(x, e.data, prof ? prof->family : "")) { openData(e.name, e.data, ""); mediaSet = std::move(set); gamePath = path; addRecent(path); return; }
        }
        toast("Nothing in " + baseName(path) + " that a computer here can use");
        return;
    }
    openData(baseName(path), data, path);
    mediaSet.clear();
    gamePath = path;
    addRecent(path);
}

void App::openData(const std::string& name, const Bytes& data, const std::string& sourcePath) {
    std::string ext = extOf(name);
    const char* fam = detectFamily(ext, data, prof ? prof->family : "");
    if (!fam) { toast("Unsupported file type: ." + ext); return; }
    const GenProfile* p = findProfile(fam);
    if (!p) { toast("Unsupported file type: ." + ext); return; }
    int want = settings.geti("model_" + std::string(fam), defaultModel(p));
    if (std::string(fam) == "pcw" && isPcw9512Disk(data)) want = 9512;          // only the 9512 starts its discs
    if (p != prof || (std::string(fam) == "pcw" && want == 9512 && model != 9512)) switchTo(p, want);
    else writeBackDisk(true);
    std::string err;
    if (!m->load(data.data(), data.size(), ext, true, err)) { toast(err.empty() ? "Couldn't load " + name : err); return; }
    if (ext == "t42") { settings.seti("bbcTeletext", 1); toast(name + " is on the Teletext Adapter's channels: *TELETEXT"); return; }
    if (WRITABLE_DISKS.count(ext) && !sourcePath.empty()) { diskPath = sourcePath; diskExt = ext; lastDisk.clear(); }
    if (TAPE_TYPES.count(ext)) { tapePath = sourcePath; lastTape.clear(); }
    else loadedDisk = data;
    toast(name);
}

void App::saveState() {
    if (!m) return;
    SDL_CreateDirectory((prefDir + "states").c_str());
    Bytes s = m->saveState();
    s.insert(s.begin(), uint8_t(model >> 8));
    s.insert(s.begin(), uint8_t(model));
    toast(writeFileAtomic(stateFile(), s) ? "State saved" : "Couldn't save the state");
}

void App::loadState() {
    Bytes s;
    if (!readFile(stateFile(), s) || s.size() < 2) { toast("No saved state for this computer"); return; }
    int mdl = s[0] | s[1] << 8;
    if (mdl != model) switchTo(prof, mdl);
    toast(m->loadState(s.data() + 2, s.size() - 2) ? "State loaded" : "That state couldn't be loaded");
}

// ------------------------------------------------------------------ running

// Plan the keys for each character from the machine's keyboard (the
// generated table, made by the Android app's Typist). Characters it has no
// key for are left out.
void App::startTyping(const std::string& text) {
    stopTyping();
    int missingChars = 0;
    for (size_t i = 0; i < text.size(); i++) {
        unsigned char c = uint8_t(text[i]);
        if (c == '\r') { if (i + 1 < text.size() && text[i + 1] == '\n') continue; c = '\n'; }
        if (c >= 0x80) { missingChars++; while (i + 1 < text.size() && (uint8_t(text[i + 1]) & 0xC0) == 0x80) i++; continue; }
        const GenTypeKey* k = findTypeKey(prof, model, c);
        if (!k) { missingChars++; continue; }
        typeQueue.push_back({std::vector<int>(k->codes, k->codes + k->count), k->gap});
    }
    if (missingChars) toast(std::to_string(missingChars) + " character" + (missingChars == 1 ? "" : "s") + " this keyboard can't type left out");
}

void App::stopTyping() {
    if (typeActive && m) for (int k : typeNow.keys) netsvc::setKey(m, k, false);
    typeActive = false;
    typeQueue.clear();
}

// One frame of typing: keys down one a frame (shift first), held, released
// together, then the pause.
void App::typeStep() {
    const int HOLD = 2;
    if (!typeActive) {
        if (typeQueue.empty()) return;
        typeNow = std::move(typeQueue.front());
        typeQueue.pop_front();
        typeActive = true;
        typeFrame = 0;
    }
    int n = int(typeNow.keys.size()), hold = n + HOLD;
    if (typeFrame < n) netsvc::setKey(m, typeNow.keys[size_t(typeFrame)], true);
    else if (typeFrame == hold) for (int i = n - 1; i >= 0; i--) netsvc::setKey(m, typeNow.keys[size_t(i)], false);
    else if (typeFrame >= hold + typeNow.gap) { typeActive = false; return; }
    typeFrame++;
}

void App::runOne(bool withAudio) {
    typeStep();
    int w = m->width(), h = m->height();
    if (size_t(w) * size_t(h) != pixels.size()) pixels.assign(size_t(w) * size_t(h), 0xFF000000u);
    if (++buttonAge >= 3 && !buttonChanges.empty()) {
        mouseButtons = buttonChanges.front();
        buttonChanges.erase(buttonChanges.begin());
        buttonAge = 0;
    }
#ifdef KB_IOS
    if (touching && !(mouseButtons & 1) && touchMoved < 10 && SDL_GetTicks() - touchStart > 450) mouseButtons |= 1;
    if (clickFrames > 0 && --clickFrames == 0) mouseButtons &= ~1;
    if (machineMouse() && (mouseDx != 0 || mouseDy != 0 || touching || clickFrames >= 0 || padMouseButtons || stickMouse > 0 || trackpadShown)) {
        if (clickFrames == 0 && !touching) clickFrames = -1;  // send the button's release once
#else
    if (machineMouse() && (mouseDx != 0 || mouseDy != 0 || mouseCaptured || padMouseButtons || stickMouse > 0 || trackpadShown)) {
#endif
        m->setMouse(int(mouseDx), int(mouseDy), mouseButtons | padMouseButtons | trackButtons);
        mouseDx -= int(mouseDx); mouseDy -= int(mouseDy);
    }
    uint64_t began = SDL_GetTicksNS();
    int n = netsvc::runFrame(m, pixels.data(), pixels.size(), samples, int(sizeof samples / sizeof samples[0]));
    uint64_t took = SDL_GetTicksNS() - began;
    speedNs += took;
    frameNs += (double(took) - frameNs) / 16;
    speedFrames++;
    framesRun++;
    serialExchange();
    // twenty minutes into a game, its screen becomes its picture (if it has none yet), as on Android
    if (++playFrames == 60000 && !gamePath.empty() && !SDL_GetPathInfo(library.shotPath(gamePath).c_str(), nullptr)) saveScreen(library.shotPath(gamePath));
    if (withAudio && audio && n > 0) SDL_PutAudioStreamData(audio, samples, n * int(sizeof(int16_t)));
    // the picture can change size with the video mode (486 and Pentium PCs)
    if (m->width() != w || m->height() != h) pixels.assign(size_t(m->width()) * size_t(m->height()), 0xFF000000u);
}

// Swap the serial port's bytes with the modem, once a frame.
void App::serialExchange() {
    SerialLink& sl = m->serial;
    sl.enabled = modemOn;
    sl.carrier = modemOn && modem.carrier();
    if (!modemOn) { sl.toHost.clear(); sl.toMachine.clear(); return; }
    std::vector<uint8_t> out(sl.toHost.begin(), sl.toHost.end());
    sl.toHost.clear();
    std::vector<uint8_t> in = modem.exchange(out);
    sl.toMachine.insert(sl.toMachine.end(), in.begin(), in.end());
}

void App::loadPhonebook() {
    static const char* DEFAULT = "Particles! BBS (Commodore)|particlesbbs.dyndns.org|6400\x1f"
        "Cottonwood BBS (C64)|cottonwoodbbs.dyndns.org|6502\x1f"
        "The Oasis BBS (C64)|oasisbbs.hopto.org|6400\x1f"
        "Taco Pronto (PETSCII 40 columns)|tacopronto.bbs.io|2064\x1f"
        "Beebs (BBC Micro)|beebs.ddns.net|6502\x1f"
        "Dark Realms (vintage, ANSI)|bbs.darkrealms.ca|23\x1f"
        "Magnum BBS (UK)|magnumbbs.net|23";
    modem.phonebook.clear();
    std::stringstream ss(settings.get("phonebook", DEFAULT));
    for (std::string e; std::getline(ss, e, '\x1f');) {
        size_t a = e.find('|'), b = e.rfind('|');
        if (a == std::string::npos || a == b) continue;
        modem.phonebook.push_back({e.substr(0, a), e.substr(a + 1, b - a - 1), atoi(e.c_str() + b + 1)});
    }
}

void App::savePhonebook() {
    std::string all;
    for (auto& e : modem.phonebook) all += (all.empty() ? "" : "\x1f") + e.name + "|" + e.host + "|" + std::to_string(e.port);
    settings.set("phonebook", all);
}

// ------------------------------------------------------------------ Econet

bool App::enetOn() {
    std::string d = settings.get("enetDisk");
    return prof && std::string(prof->family) == "bbc" && station() && settings.geti("enetServer", 0) &&
        !d.empty() && SDL_GetPathInfo(d.c_str(), nullptr);
}

bool App::mdfsOn() {
    std::string d = settings.get("mdfsDisc");
    return settings.geti("mdfsServer", 0) && SDL_GetPathInfo((userRomDir + "sj-mdfs103.rom").c_str(), nullptr) &&
        !d.empty() && SDL_GetPathInfo(d.c_str(), nullptr);
}

// Start, keep or stop everything on the network to match the settings (as the
// Android app's applyEconet).
void App::applyEconet() {
    int st = station();
    // The file servers (the built-in one, E-Net, MDFS) are the RetroBeeb Server
    // app's job now: stations reach one over AUN.
    netsvc::enetStop();
    netsvc::mdfsStop();
    netsvc::econetServe("");
    enetRunning.clear();
    mdfsRunningKey.clear();
    if (st && settings.geti("aunOn", 0)) {
        if (!netsvc::aun(settings.geti("aunPort", 32768), st, 0, settings.get("aunHosts")))
            toast("UDP port " + std::to_string(settings.geti("aunPort", 32768)) + " is in use (by BeebEm, perhaps): choose another in File Server and Other Stations");
    } else netsvc::aun(0, 0, 0, "");
    if (!hasEconet() || !m) return;
    if (std::string(prof->family) == "bbc") m->setOption(OPT_ECONET_ROM, settings.geti("bbcEconetRom", 0));
    m->setOption(OPT_ECONET, st);
}

void App::startMdfs(bool utility) {
    mdfsUtility = utility;
    mdfsRunningKey = "-";          // start it again
    settings.seti("mdfsServer", 1);
    settings.seti("enetServer", 0);
    if (prof && std::string(prof->family) == "bbc") settings.seti("bbcEconetRom", 0);
    if (hasEconet() && !station()) settings.seti("econet_" + std::string(prof->family), 1);
    applyEconet();
    if (!mdfsRunningKey.empty() && !utility) toast("MDFS server starting (about 20 seconds): then *NET and *I AM <user> <password>");
}

// A blank E-Net server Winchester with the manager (user 00) and a password.
void App::newEnetDisk(int mb, const std::string& passIn) {
    std::string pass = passIn;
    for (auto& c : pass) c = char(toupper(uint8_t(c)));
    pass = (pass + "    ").substr(0, 4);
    std::string dir = documentsDir("BBC Micro"), path;
    int n = 1;
    do path = dir + "E-Net server " + std::to_string(n++) + ".dat"; while (SDL_GetPathInfo(path.c_str(), nullptr));
    auto hex = [](const char* h) { Bytes b; for (size_t i = 0; h[i] && h[i + 1]; i += 2) b.push_back(uint8_t(std::stoi(std::string(h + i, 2), nullptr, 16))); return b; };
    Bytes root = hex("09000000000000085553455253202020202020202020200000400000000000ff");
    Bytes users = hex("2020202000204000555345525320202000000000080000200920202020202020");
    memcpy(users.data(), pass.data(), 4);
    users[0x0B] |= 0x80;                                  // the manager's privilege
    int secs = mb * 4096 / 132 * 132;
    Bytes head(9 * 256);
    memcpy(&head[0x20], root.data(), root.size());
    memcpy(&head[8 * 256], users.data(), users.size());
    FILE* f = fopen(path.c_str(), "wb");
    bool ok = f && fwrite(head.data(), 1, head.size(), f) == head.size() && fseek(f, long(secs) * 256 - 1, SEEK_SET) == 0 && fputc(0, f) != EOF;
    if (f && fclose(f) != 0) ok = false;
    if (!ok) { SDL_RemovePath(path.c_str()); toast("Couldn't make the disc"); return; }
    settings.set("enetDisk", path);
    settings.seti("enetServer", 1);
    settings.seti("mdfsServer", 0);
    if (!settings.geti("bbcEconetRom", 0)) settings.seti("bbcEconetRom", 1);
    if (!station()) settings.seti("econet_bbc", 1);
    applyEconet();
    toast("E-Net server running (station 254): *NET, then *I AM 00 " + pass);
}

void App::newMdfsHd(int mb) {
    std::string disc = settings.get("mdfsDisc");
    std::string dir = disc.substr(0, disc.find_last_of("/\\") + 1), path = dir + "MDFS hard disc " + std::to_string(mb) + " MB.img";
    for (int n = 2; SDL_GetPathInfo(path.c_str(), nullptr); n++) path = dir + "MDFS hard disc " + std::to_string(mb) + " MB (" + std::to_string(n) + ").img";
    FILE* f = fopen(path.c_str(), "wb");
    bool ok = f && fseek(f, long(mb) * 1048576 - 1, SEEK_SET) == 0 && fputc(0, f) != EOF;
    if (f && fclose(f) != 0) ok = false;
    if (!ok) { SDL_RemovePath(path.c_str()); toast("Couldn't make the hard disc"); return; }
    settings.set("mdfsHd", path);
    startMdfs(true);
    mdfsTermText = "To format it: F, then E (the hard disc), Y, Y (another SCSI disc), interleave 1, space, then a name. Then B boots the file server.\n\n";
    showMdfsTerm = true;
}

void App::pickFile(int purpose, const char*) {
    struct Ctx { DialogResult* d; int purpose; };
    auto* c = new Ctx{&dialogs, purpose};
    kbShowOpenFileDialog([](void* ud, const char* const* list, int) {
        auto* c = static_cast<Ctx*>(ud);
        if (list && list[0]) c->d->put(c->purpose, list[0]);
        delete c;
    }, c, win, nullptr, 0, nullptr, false);
}

std::vector<MenuNode> App::econetMenu() {
    using N = MenuNode;
    std::vector<N> e;
    std::string fam = prof->family;
    int st = station();
    std::string how = fam == "archimedes" ? "type *Net then *I am <name>" : fam == "atom" ? "it needs the Atom NFS ROM (ROM files: atom-nfs.rom)" : "type *NET then *I AM <name>";
    e.push_back(N::item("Econet Module Fitted", [this, fam, st, how] {
        settings.seti("econet_" + fam, st ? 0 : 1);
        applyEconet();
        toast(st ? "Econet module taken out" : "Econet station 1: " + how);
    }, 0, st != 0));
    std::vector<N> nums;
    for (int n : {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 20, 32, 50, 100, 101, 127, 200, 253})
        nums.push_back(N::item("Station " + std::to_string(n), [this, fam, n] { settings.seti("econet_" + fam, n); applyEconet(); }, 0, st == n));
    e.push_back(N::sub("Station Number", nums));
    e.push_back(N::sep());
    bool aun = settings.geti("aunOn", 0);
    e.push_back(N::item("Connect over the Internet (AUN, UDP port " + std::to_string(settings.geti("aunPort", 32768)) + ")", [this, aun] { settings.seti("aunOn", !aun); applyEconet(); }, 0, aun));
    e.push_back(N::item("File Server and Other Stations (AUN)...", [this] {
        std::string h = settings.get("aunHosts");
        for (auto& c : h) if (c == ';') c = '\n';
        snprintf(aunHosts, sizeof aunHosts, "%s", h.c_str());
        aunPort = settings.geti("aunPort", 32768);
        showAun = true;
    }));
    if (fam == "bbc") {
        e.push_back(N::sep());
        int rom = settings.geti("bbcEconetRom", 0);
        e.push_back(N::sub("Network ROM", {
            N::item("Acorn NFS / ANFS", [this] { settings.seti("bbcEconetRom", 0); applyEconet(); }, 0, rom == 0),
            N::item("Amcom E-Net Client", [this] { settings.seti("bbcEconetRom", 1); applyEconet(); }, 0, rom == 1)}));
    }
    // (File servers are the RetroBeeb Server's job now: connect to one over AUN.)
    return e;
}

void App::runFrames() {
    uint64_t now = SDL_GetTicksNS();
    double elapsed = lastTick ? double(now - lastTick) / 1e9 : 0;
    lastTick = now;
    if (!m || paused) return;
    updateJoystick();
    double fps = m->frameRate();
    bool turbo = fastForward || typeActive || !typeQueue.empty() || (settings.geti("fastLoad", 1) && m->tapePlaying());
    if (turbo) {
        // flat out for most of a display frame, without sound
        if (audio) SDL_ClearAudioStream(audio);
        uint64_t until = now + 12000000;
        do runOne(false); while (SDL_GetTicksNS() < until);
        frameDebt = 0;
        return;
    }
    if (audio) {
        // keep about three frames of sound queued: the sound card sets the pace
        int perFrame = int(Machine::SAMPLE_RATE / fps) * 2;
        int guard = 0;
#ifdef KB_VITA
        // One frame to a picture is enough to keep up, 60 pictures to 50
        // frames; a second only to catch up after a hitch. A computer that's
        // too slow for that anyway is drawn as often as it can be.
        const int MOST = frameNs > 18000000 ? 1 : 2;
#else
        const int MOST = 6;
#endif
        while (SDL_GetAudioStreamQueued(audio) < perFrame * 3 && guard++ < MOST) runOne(true);
    } else {
        frameDebt = std::min(frameDebt + elapsed * fps, 4.0);
        while (frameDebt >= 1) { runOne(false); frameDebt -= 1; }
    }
}

// ------------------------------------------------------------------ input

void App::releaseKeys() {
    if (m) {
        for (auto& [sc, codes] : held) for (int c : codes) netsvc::setKey(m, c, false);
        for (int c : joyKeysDown) netsvc::setKey(m, c, false);
        m->setJoystick(0);
    }
    held.clear();
    printedHeld.clear();
    joyKeysDown.clear();
    joyBits = 0;
}

// A digit or a symbol: the machine's own key for it, with or without its SHIFT. False if it isn't one (then the
// key goes by its place, as they all do without this).
bool App::keyAsPrinted(const SDL_KeyboardEvent& k) {
    if (!keysAsPrinted() || (k.mod & SDL_KMOD_CTRL) || (k.scancode >= SDL_SCANCODE_KP_DIVIDE && k.scancode <= SDL_SCANCODE_KP_PERIOD)) return false;
    SDL_Keycode c = SDL_GetKeyFromScancode(k.scancode, SDL_Keymod(k.mod & (SDL_KMOD_SHIFT | SDL_KMOD_ALT | SDL_KMOD_MODE)), false);
    const GenTypeKey* shifted = findTypeKey(prof, model, '!');
    if (!shifted || shifted->count != 2) return false;
    const int shift = shifted->codes[0];
    if (c <= ' ' || c == 127 || c >= 0x10000 || (c < 127 && isalpha(int(c)))) return false;      // letters, and keys like RETURN
    const bool pound = c == 0xA3, electron = std::string(prof->family) == "electron";
    int key = -1; bool withShift = true;
    if (electron) {      // SHIFT with the cursor keys and COPY
        static const std::pair<int, int> EXTRA[] = {{0xA3, 9}, {'_', 5}, {'^', 4}, {'|', 0}, {'[', 1}};
        for (auto [ch, code] : EXTRA) if (int(c) == ch) key = code;
    }
    if (key < 0 && (c < 127 || (pound && std::string(prof->family) == "bbc")))
        if (const GenTypeKey* t = findTypeKey(prof, model, pound ? '_' : int(c))) { key = t->codes[t->count - 1]; withShift = pound || t->count > 1; }     // (the BBC's pound sign is SHIFT and _)
    if (key < 0) return true;            // one it hasn't got: nothing, rather than another
    netsvc::setKey(m, shift, withShift);
    netsvc::setKey(m, key, true);
    held[k.scancode] = {key};
    printedHeld.insert(k.scancode);
    return true;
}

void App::keyEvent(const SDL_KeyboardEvent& k, bool down) {
    if (!m) return;
    if (!down) {
        auto it = held.find(k.scancode);
        if (it != held.end()) { for (int c : it->second) netsvc::setKey(m, c, false); held.erase(it); }
        // the last of the keys that had their own idea of SHIFT is up: it's as it's held again
        if (printedHeld.erase(k.scancode) && printedHeld.empty())
            if (const GenTypeKey* sh = findTypeKey(prof, model, '!'); sh && sh->count == 2) netsvc::setKey(m, sh->codes[0], held.count(SDL_SCANCODE_LSHIFT) || held.count(SDL_SCANCODE_RSHIFT));
        return;
    }
    if (k.repeat || held.count(k.scancode)) return;
#ifdef KB_MACOS
    // Cmd with a key is the Mac's (menu shortcuts), not the emulated keyboard's
    // (unless the mouse is captured: then the game gets them, Apple key combinations and all)
    if ((k.mod & SDL_KMOD_GUI) && k.key != SDLK_LGUI && k.key != SDLK_RGUI && !mouseCaptured) return;
#endif
    if (keyAsPrinted(k)) return;
    int ak = androidKeyFor(k.key, k.scancode);
    if (ak < 0) return;
    const GenKey* g = findKey(prof, model, ak);
    if (!g) return;
    std::vector<int> codes(g->codes, g->codes + g->count);
    for (int c : codes) netsvc::setKey(m, c, true);
    held[k.scancode] = codes;
}

#ifdef KB_SWITCH
const char* const PAD_NAMES[12] = {"A", "B", "X", "Y", "L", "R", "ZL", "ZR", "Left Stick (Click)", "Right Stick (Click)", "+", "-"};
#elif defined(KB_VITA)
const char* const PAD_NAMES[12] = {"Cross", "Circle", "Square", "Triangle", "L", "R", "L2", "R2", "L3 (Stick Click)", "R3 (Stick Click)", "START", "SELECT"};
#else
const char* const PAD_NAMES[12] = {"A", "B", "X", "Y", "L1", "R1", "L2", "R2", "L3 (Stick Click)", "R3 (Stick Click)", "Start", "Select"};
#endif
const char* const FIXED_ACTIONS[][2] = {
    {"fire", "Joystick Fire"}, {"menu", "Pause"}, {"save", "Save State"}, {"load", "Load State"}, {"ff", "Fast Forward (Hold)"},
    {"mouseL", "Mouse Left Button"}, {"mouseR", "Mouse Right Button"}, {"mouseM", "Mouse Middle Button"},
    {"mouse", "Stick Moves Mouse / Joystick"}, {"kbd", "Show/Hide Keyboard"}, {"layout", "Switch Keyboard Layout"},
    {"tape", "Play/Stop Tape"}, {"none", "Nothing"}};

// Each computer's own choice for a button, else the Android app's default.
std::string App::padAction(int b) {
    std::string k = "btn_" + std::string(prof->family) + "_" + std::to_string(b);
    std::string v = settings.get(k);
    return v.empty() ? prof->padDefaults[b] : v;
}

std::vector<std::string> App::allActions() {
    std::vector<std::string> out;
    for (auto& f : FIXED_ACTIONS) out.push_back(f[0]);
    if (const GenLayout* l = keyboardLayout())
        for (const GenKeyDef* k = l->keys; k->row >= 0; k++)
            if (k->code > -1000) {
                std::string a = "key:" + std::to_string(k->code);
                if (std::find(out.begin(), out.end(), a) == out.end()) out.push_back(a);
            }
    return out;
}

std::string App::actionLabel(const std::string& a) {
    for (auto& f : FIXED_ACTIONS) if (a == f[0]) return f[1];
    if (a.rfind("key:", 0) == 0) {
        int code = atoi(a.c_str() + 4);
        if (const GenLayout* l = keyboardLayout())
            for (const GenKeyDef* k = l->keys; k->row >= 0; k++)
                if (k->code == code) {
                    std::string lab = k->label;
                    for (auto& c : lab) if (c == '\n') c = ' ';
                    return "Key " + (lab.empty() ? std::string("SPACE") : lab);
                }
        for (const GenKeyName* n = prof->keyNames; n && n->code >= 0; n++) if (n->code == code) return std::string("Key ") + n->name;
    }
    return "Nothing";
}

void App::padButton(int b, bool down) {
    if (!m || b < 0 || b >= 12 || padHeld[b] == down) return;
    padHeld[b] = down;
    std::string a = padAction(b);
    if (a.rfind("key:", 0) == 0) { netsvc::setKey(m, atoi(a.c_str() + 4), down); return; }
    if (a == "ff") { fastForward = down; return; }
    int mb = a == "mouseL" ? 1 : a == "mouseR" ? 2 : a == "mouseM" ? 4 : 0;
    if (mb) { padMouseButtons = down ? padMouseButtons | mb : padMouseButtons & ~mb; return; }
    if (!down) return;
    if (a == "menu") { paused = !paused; toast(paused ? "Paused" : "Running"); }
    else if (a == "save") saveState();
    else if (a == "load") loadState();
    else if (a == "mouse") {
        bool now = stickMouse < 0 ? prof->stickMouseByDefault : stickMouse > 0;
        stickMouse = now ? 0 : 1;
        toast(stickMouse ? "The stick moves the mouse" : "The stick is the joystick");
    } else if (a == "kbd") settings.seti("osk", keyboardShown() ? 0 : 1);
    else if (a == "layout") { kbRelease(); std::string k = "oskFull_" + std::string(prof->family); settings.seti(k, !settings.geti(k, 1)); }
    else if (a == "tape" && m->tapeLoaded()) m->tapePlay(!m->tapePlaying());
}

// The gamepad: d-pad or left stick and A/B as the joystick, through the
// machine's own port or the keys of the chosen joystick interface.
void App::updateJoystick() {
    uint8_t bits = 0;
    if (pad && !padInUi && !kbPad) {
        const int dz = 12000;
        int x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || x > dz) bits |= JOY_RIGHT;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || x < -dz) bits |= JOY_LEFT;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || y > dz) bits |= JOY_DOWN;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP) || y < -dz) bits |= JOY_UP;
        for (int b = 0; b < 12; b++) if (padHeld[b] && padAction(b) == "fire") bits |= JOY_FIRE;
        bool asMouse = machineMouse() && (stickMouse < 0 ? prof->stickMouseByDefault : stickMouse > 0);
        if (asMouse) {
            // the stick (or d-pad) moves the pointer, faster the further it's pushed
            float fx = std::abs(x) > dz ? float(x) / 32767.0f : 0, fy = std::abs(y) > dz ? float(y) / 32767.0f : 0;
            if (bits & JOY_RIGHT && !fx) fx = 0.6f;
            if (bits & JOY_LEFT && !fx) fx = -0.6f;
            if (bits & JOY_DOWN && !fy) fy = 0.6f;
            if (bits & JOY_UP && !fy) fy = -0.6f;
            mouseDx += fx * 6; mouseDy += fy * 6;
            bits &= JOY_FIRE;
        }
    }
    if (bits == joyBits) return;
    joyBits = bits;
    const GenJoy* types = prof->joysticks;
    int n = 0;
    while (types[n].label) n++;
    int t = std::min(joystickType(), n - 1);
    std::vector<int> want;
    if (n > 0 && t >= 0) for (int b = 0; b < 5; b++) if (bits & (1 << b))
        for (int i = 0; i < types[t].bits[b].count; i++) want.push_back(types[t].bits[b].codes[i]);
    bool keyBased = false;
    if (n > 0 && t >= 0) for (int b = 0; b < 5; b++) if (types[t].bits[b].count) keyBased = true;
    if (keyBased) {
        for (int c : joyKeysDown) if (std::find(want.begin(), want.end(), c) == want.end()) netsvc::setKey(m, c, false);
        for (int c : want) if (std::find(joyKeysDown.begin(), joyKeysDown.end(), c) == joyKeysDown.end()) netsvc::setKey(m, c, true);
        joyKeysDown = want;
        m->setJoystick(0);
    } else m->setJoystick(bits);
}

void App::buttonChange(int bit, bool down) {
    const int was = buttonChanges.empty() ? mouseButtons : buttonChanges.back();
    const int now = down ? was | bit : was & ~bit;
    if (now != was) buttonChanges.push_back(now);
}

void App::mouseButton(int bit, bool down, uint64_t when) {
    if (!bit) return;
    if (!down && (swallowUp & bit)) { swallowUp &= ~bit; return; }
    if (down && menuHeld) { menuHeld = false; swallowUp |= bit; buttonChange(2, false); return; }     // chooses what's under the pointer
    if (bit == 2 && std::string(prof->family) == "amiga" && settings.geti("amigaMenuTap", 1)) {
        if (down) rightDownAt = when;
        else if (when - rightDownAt < 60000000ull) {                 // a tap: a button on a real mouse takes longer
            menuHeld = true;
            if (!menuTold) toast("Right button held for the menus: tap again to choose");
            menuTold = true;
            return;
        }
    }
    buttonChange(bit, down);
}

void App::setMouseCapture(bool on) {
    if (on && (!prof || !machineMouse())) return;
    mouseCaptured = on;
    SDL_SetWindowRelativeMouseMode(win, on);
#ifdef KB_MACOS
    macMenuShortcuts(!on);      // while playing, Cmd combinations go to the computer
    if (on) toast("Mouse captured: press Ctrl+Option to release it");
#else
    if (on) toast("Mouse captured: press Ctrl+Alt to release it");
#endif
    mouseButtons = 0;
    buttonChanges.clear();
    menuHeld = false; swallowUp = 0;
}

void App::handleEvent(const SDL_Event& e) {
    ImGuiIO& io = ImGui::GetIO();
    switch (e.type) {
        case SDL_EVENT_QUIT: quit = true; break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: quit = true; break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: releaseKeys(); break;
        case SDL_EVENT_WILL_ENTER_BACKGROUND:
        case SDL_EVENT_TERMINATING:
            releaseKeys();
            if (m) { writeBackDisk(true); writeBackTape(true); flushHardDisk(); saveSession(); }
            settings.save();
            break;
        case SDL_EVENT_DID_ENTER_BACKGROUND: paused = true; backgrounded = true; break;
        case SDL_EVENT_DID_ENTER_FOREGROUND: if (backgrounded) { paused = false; backgrounded = false; } break;
        case SDL_EVENT_DROP_FILE: if (e.drop.data) openPath(e.drop.data); break;
        case SDL_EVENT_KEY_DOWN:
            // Ctrl and Option (Alt) together let go of a captured mouse, as in
            // virtual machine apps: neither key is taken from the computer.
            if (mouseCaptured && (e.key.mod & SDL_KMOD_CTRL) && (e.key.mod & SDL_KMOD_ALT) &&
                (e.key.key == SDLK_LCTRL || e.key.key == SDLK_RCTRL || e.key.key == SDLK_LALT || e.key.key == SDLK_RALT)) {
                keyEvent(e.key, true);
                setMouseCapture(false);
                break;
            }
            if (quitKey && e.key.key == quitKey) {
                auto has = [](SDL_Keymod all, SDL_Keymod which) { return (all & which) != 0; };
                bool same = true;
                for (SDL_Keymod k : {SDL_KMOD_CTRL, SDL_KMOD_ALT, SDL_KMOD_SHIFT, SDL_KMOD_GUI}) same = same && has(e.key.mod, k) == has(quitMods, k);
                if (same) { quit = true; break; }
            }
            if (shortcut(e.key)) break;
            if (!io.WantCaptureKeyboard || mouseCaptured) keyEvent(e.key, true);
            break;
        case SDL_EVENT_KEY_UP: keyEvent(e.key, false); break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            if (kbPadUi() && padEvent(e.gbutton)) break;
#ifdef KB_SWITCH
            // Nintendo's A is on the right and its X at the top
            static const int order[] = {SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_WEST,
#else
            static const int order[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
#endif
                SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, -1, -1,
                SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK};
            for (int b = 0; b < 12; b++) if (order[b] == e.gbutton.button) padButton(b, e.gbutton.down);
            break;
        }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (padInUi || kbPad) break;
            if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) padButton(6, e.gaxis.value > 16000);
            if (e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) padButton(7, e.gaxis.value > 16000);
            break;
        case SDL_EVENT_GAMEPAD_ADDED: if (!pad) pad = SDL_OpenGamepad(e.gdevice.which); break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (pad && SDL_GetGamepadID(pad) == e.gdevice.which) { SDL_CloseGamepad(pad); pad = nullptr; }
            break;
        case SDL_EVENT_MOUSE_MOTION:
            mouseMovedAt = SDL_GetTicks();
            if (mouseCaptured) { mouseDx += e.motion.xrel; mouseDy += e.motion.yrel; }
#ifdef KB_IOS
            if (touching) {
                mouseDx += e.motion.xrel; mouseDy += e.motion.yrel;
                touchMoved += std::fabs(e.motion.xrel) + std::fabs(e.motion.yrel);
            }
#endif
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
#ifdef KB_IOS
            // a finger on the picture: drag moves the pointer, a tap clicks,
            // and a press held still holds the button down (to drag things)
            if (down && !io.WantCaptureMouse && prof && machineMouse() && e.button.y < io.DisplaySize.y - kbHeight) {
                touching = true; touchStart = SDL_GetTicks(); touchMoved = 0;
                break;
            }
            if (!down && touching) {
                touching = false;
                if (mouseButtons & 1) { mouseButtons &= ~1; clickFrames = 0; }
                else if (touchMoved < 10 && SDL_GetTicks() - touchStart < 300) { mouseButtons |= 1; clickFrames = 4; }
                break;
            }
            break;
#endif
            if (mouseCaptured) {
                int bit = e.button.button == SDL_BUTTON_LEFT ? 1 : e.button.button == SDL_BUTTON_RIGHT ? 2 : 0;
                mouseButton(bit, down, e.button.timestamp);
            } else if (down && !io.WantCaptureMouse && prof && machineMouse() && e.button.button == SDL_BUTTON_LEFT &&
                       e.button.y < io.DisplaySize.y - kbHeight) setMouseCapture(true);
            break;
        }
        default: break;
    }
}

// ------------------------------------------------------------------ UI

void App::showOpenDialog() {
    static std::string pattern;
    if (pattern.empty()) {
        std::set<std::string> all = {"zip"};
        for (const GenProfile* p = GEN_PROFILES; p->family; p++) for (const char* const* t = p->fileTypes; *t; t++) all.insert(*t);
        for (auto& t : all) pattern += (pattern.empty() ? "" : ";") + t;
    }
    static SDL_DialogFileFilter filters[2];
    filters[0] = {"Tapes, disks, cartridges and snapshots", pattern.c_str()};
    filters[1] = {"All files", "*"};
    std::string dir = settings.get("openDir");
    kbShowOpenFileDialog([](void* ud, const char* const* list, int) {
        if (list && list[0]) static_cast<DialogResult*>(ud)->put(DLG_OPEN, list[0]);
    }, &dialogs, win, filters, 2, dir.empty() ? nullptr : dir.c_str(), false);
}

void App::openLicences() {
    Bytes t;
    readFile(bundleDir + "licenses/NOTICES.txt", t);
    licenceText.assign(t.begin(), t.end());
    for (const char* f : {"GPL-3.0.txt", "GPL-2.0.txt", "LGPL-3.0.txt"}) {
        Bytes x;
        if (readFile(bundleDir + "licenses/" + f, x)) licenceText += "\n\n============================================================\n" + std::string(x.begin(), x.end());
    }
    showLicences = true;
}

// Everything in the menus, built from the current state each time.
#ifdef KB_RETROBEEB
// RetroBeeb's menu bar: the same items as Kilobyte's, grouped for Acorn's computers.
// File keeps opening and states; the drives, tapes and hard disc go to Media;
// the computer and its running to Machine; the add-ons (Econet among them) to
// Expansions; the ROM files to Help.
static std::vector<MenuNode> retrobeebMenus(std::vector<MenuNode> in) {
    using N = MenuNode;
    auto starts = [](const std::string& l, std::initializer_list<const char*> ps) {
        for (const char* p : ps) if (l.rfind(p, 0) == 0) return true;
        return false;
    };
    // (no separators at either end or two together)
    auto tidy = [](std::vector<N> v) {
        std::vector<N> o;
        for (auto& n : v) {
            if (n.separator && (o.empty() || o.back().separator)) continue;
            o.push_back(std::move(n));
        }
        while (!o.empty() && o.back().separator) o.pop_back();
        return o;
    };
    std::vector<N> file, media, machine, exp, help, others;
    for (auto& top : in) {
        if (top.label == "File") {
            for (auto& n : top.children) {
                if (n.separator) { file.push_back(n); media.push_back(n); continue; }
                if (starts(n.label, {"Open", "Use This Screen", "Resume", "Save State", "Load State"})) file.push_back(n);
                else media.push_back(n);
            }
        } else if (top.label == "Computer") {
            for (auto& n : top.children) {
                if (n.separator) { machine.push_back(n); continue; }
                if (starts(n.label, {"Second Processor", "Sideways ROMs", "Sideways RAM", "Disc Interface", "Plus 3", "Music 5000", "Teletext Adapter", "WiFi Modem", "Econet"})) exp.push_back(n);
                else if (starts(n.label, {"ROM Files"})) help.push_back(n);
                else machine.push_back(n);
            }
        } else others.push_back(top);
    }
    std::vector<N> out;
    out.push_back(N::sub("File", tidy(file)));
    for (auto& o : others) if (o.label == "Edit") out.push_back(o);
    if (!tidy(media).empty()) out.push_back(N::sub("Media", tidy(media)));
    out.push_back(N::sub("Machine", tidy(machine)));
    if (!exp.empty()) out.push_back(N::sub("Expansions", tidy(exp)));
    for (auto& o : others) if (o.label != "Edit") out.push_back(o);
    if (!help.empty()) out.push_back(N::sub("Help", tidy(help)));
    return out;
}
#endif

// A real disc drive through a Greaseweazle, in place of drive 0's image (or the Amiga's DF1:'s).
MenuNode App::greaseweazleMenu() {
    using N = MenuNode;
    std::vector<N> g;
    bool on = m->liveDiscConnected();
    const bool amiga = std::string(prof->family) == "amiga";
    const int at = amiga && m->floppyDrives() > 1 && settings.geti("gwAmigaDrive", 0) ? 1 : 0;
    std::string bus = settings.get("gwDrive"), port = settings.get("gwPort");
    if (bus.empty()) bus = "A";
    bool forty = settings.get("gwTracks") == "40";
    std::string st = m->liveDiscStatus();
    if (!st.empty()) g.push_back(N::item(st, nullptr, 0, false, false));
    if (!on) {
        g.push_back(N::item(at ? "Connect as DF1:" : amiga ? "Connect as DF0:" : "Connect", [this, bus, port, forty, amiga, at] {
            int b = (bus == "A" || bus == "B") ? 1 : 2;
            int u = bus == "A" ? 0 : bus == "B" ? 1 : atoi(bus.c_str());
            std::string err;
            if (amiga) writeBackDisk(true);
            if (m->liveDiscConnect(port, b, u, amiga || !forty, err, at)) {
                drivePath[at].clear();
                driveLast[at].clear();
                if (amiga && !at) { diskPath.clear(); loadedDisk.clear(); }
                toast("Greaseweazle: " + m->liveDiscStatus());
            } else toast("Greaseweazle: " + err);
        }));
    } else {
        g.push_back(N::item("Disc Changed (Read It Again)", [this] { m->liveDiscReread(); toast("The disc will be read again"); }));
        if (amiga && gwCopied < 0) g.push_back(N::item("Copy the Disk to an .ADF File", [this] {
            if (m->liveDiscCopy(true)) { gwCopied = 0; toast("Copying the disk: carry on, or wait"); }
            else toast("There's no disk in the drive");
        }));
        if (gwCopied >= 0) g.push_back(N::item("Stop Copying (" + std::to_string(gwCopied) + " of 160 tracks done)", [this] { m->liveDiscCopy(false); gwCopied = -1; toast("Copying stopped"); }));
        g.push_back(N::item("Disconnect", [this] { m->liveDiscDisconnect(); toast("Greaseweazle disconnected"); }));
    }
    g.push_back(N::sep());
    std::vector<N> d;
    for (const char* x : {"A", "B", "0", "1", "2", "3"}) {
        std::string lab = std::string(x) == "A" ? "Drive A (PC cable, after the twist)" : std::string(x) == "B" ? "Drive B (PC cable, before the twist)"
                                                 : std::string("Shugart Drive ") + x;
        d.push_back(N::item(lab, [this, x] { settings.set("gwDrive", x); }, 0, bus == x, !on));
    }
    g.push_back(N::sub("Drive", d));
    if (amiga && m->floppyDrives() > 1) g.push_back(N::sub("Use It As", {
        N::item("DF0:", [this] { settings.set("gwAmigaDrive", "0"); }, 0, !at, !on),
        N::item("DF1:", [this] { settings.set("gwAmigaDrive", "1"); }, 0, at == 1, !on),
    }));
    if (!amiga) g.push_back(N::sub("Drive Type", {
        N::item("80 Track (40-track discs double-stepped)", [this] { settings.set("gwTracks", "80"); }, 0, !forty, !on),
        N::item("40 Track", [this] { settings.set("gwTracks", "40"); }, 0, forty, !on),
    }));
    std::vector<N> p;
    p.push_back(N::item("Find It", [this] { settings.set("gwPort", ""); }, 0, port.empty(), !on));
    for (auto& c : Greaseweazle::candidatePorts())
        p.push_back(N::item(c, [this, c] { settings.set("gwPort", c); }, 0, port == c, !on));
    g.push_back(N::sub("Port", p));
    g.push_back(N::sep());
    g.push_back(N::item("Show Log", [] {
        std::string f = LiveDisc::logFile();
        std::string u;
        for (char c : f) { if (c == ' ') u += "%20"; else u += c; }
        if (!f.empty()) SDL_OpenURL(("file://" + u).c_str());
    }));
    g.push_back(N::item("Clear Log", [this] {
        std::string f = LiveDisc::logFile();
        if (!f.empty()) { remove(f.c_str()); toast("Greaseweazle log cleared"); }
    }));
    return N::sub("Greaseweazle", g);
}

// The disk in the real drive has been read, or some more of it.
void App::copyRealDisk() {
    if (gwCopied < 0) return;
    Bytes adf;
    int bad = 0;
    const int n = m->liveDiscConnected() ? m->liveDiscCopied(adf, bad) : -1;
    if (n < 0) { gwCopied = -1; toast("The disk wasn't copied: the drive stopped, or the disk came out"); return; }
    if (n < 160) {
        if (n / 40 > gwCopied / 40) toast("Copying the disk: " + std::to_string(n / 2) + " of 80 cylinders");
        gwCopied = n;
        return;
    }
    m->liveDiscCopy(false);
    gwCopied = -1;
    const std::string dir = documentsDir(prof->familyName);
    std::string path;
    for (int i = 1;; i++) { path = dir + "Disk" + std::to_string(i) + ".adf"; if (!SDL_GetPathInfo(path.c_str(), nullptr)) break; }
    if (!writeFileAtomic(path, adf)) { toast("Couldn't make " + baseName(path)); return; }
    toast("Copied to " + path + (bad ? ". " + std::to_string(bad) + " of its 1760 sectors couldn't be read" : ""));
}

#ifdef KB_RETROBEEB
// The Domesday system's LaserVision player (a Master with the VFS ROM): a disc
// side is a BeebSCSI LUN image, with its .dsc and .ucd beside it.
MenuNode App::laserDiscMenu() {
    using N = MenuNode;
    std::vector<N> g;
    std::string st = m->laserDiscStatus();
    if (!st.empty()) g.push_back(N::item(st, nullptr, 0, false, false));
    g.push_back(N::item("Insert Disc Side...", [this] {
        static SDL_DialogFileFilter f[] = {{"LaserVision disc images (BeebSCSI LUN)", "dat;DAT;img;IMG"}, {"All files", "*"}};
        kbShowOpenFileDialog([](void* ud, const char* const* list, int) {
            if (list && list[0]) static_cast<DialogResult*>(ud)->put(DLG_LASERDISC, list[0]);
        }, &dialogs, win, f, 2, nullptr, false);
    }));
    if (!st.empty()) g.push_back(N::item("Eject", [this] { m->laserDiscEject(); toast("LaserDisc ejected"); }));
    std::string last = settings.get("lvDisc");
    if (st.empty() && !last.empty())
        g.push_back(N::item("Insert " + baseName(last), [this, last] {
            std::string err;
            if (m->laserDiscInsert(last, err)) toast("LaserDisc: " + m->laserDiscStatus()); else toast(err);
        }));
    if (!last.empty()) {
        g.push_back(N::sep());
        g.push_back(N::item("Show Log", [last] {
            size_t sl = last.find_last_of("/\\");
            std::string f = (sl == std::string::npos ? std::string() : last.substr(0, sl + 1)) + "laserdisc.log", u;
            for (char c : f) { if (c == ' ') u += "%20"; else u += c; }
            SDL_OpenURL(("file://" + u).c_str());
        }));
    }
    return N::sub("LaserDisc (Domesday)", g);
}
#endif

std::vector<MenuNode> App::buildMenus() {
    using N = MenuNode;
    std::vector<N> menus;

    std::vector<N> file;
    // as on Android, Open is the games library (with "Other File..." in it for files anywhere)
    file.push_back(N::item("Open...", [this] { showGames = true; }, 'o'));
    file.push_back(N::item("Use This Screen as the Game's Picture", [this] {
        if (saveScreen(library.shotPath(gamePath))) toast("Picture saved for " + baseName(gamePath));
    }, 0, false, !gamePath.empty()));
    std::vector<N> rec;
    for (auto& r : recent) rec.push_back(N::item(baseName(r), [this, r] { openPath(r); }));
    file.push_back(N::sub("Open Recent", rec, !rec.empty()));
    {
        std::string sp = settings.get("sessionPath");
        if (!sp.empty() && sp != gamePath && SDL_GetPathInfo((prefDir + "session.state").c_str(), nullptr))
            file.push_back(N::item("Resume " + baseName(sp), [this] { resumeSession(); }));
    }
    file.push_back(N::sep());
    bool tape = m && m->tapeLoaded();
    file.push_back(N::item(m && m->tapePlaying() ? "Stop Tape" : "Play Tape", [this] { m->tapePlay(!m->tapePlaying()); }, 0, false, tape));
    file.push_back(N::item("Rewind Tape", [this] { m->tapeRewind(); }, 0, false, tape));
    file.push_back(N::item("Eject Tape", [this] { writeBackTape(true); m->tapeEject(); tapePath.clear(); lastTape.clear(); }, 0, false, tape));
    bool disk = m && m->getOption(OPT_DISK_LOADED);
    // (Open starts the computer again with what's opened; this leaves it running.)
    file.push_back(N::item("Insert Disk or Tape (No Restart)...", [this] {
        std::string dir = settings.get("openDir");
        kbShowOpenFileDialog([](void* ud, const char* const* list, int) {
            if (list && list[0]) static_cast<DialogResult*>(ud)->put(DLG_INSERT, list[0]);
        }, &dialogs, win, nullptr, 0, dir.empty() ? nullptr : dir.c_str(), false);
    }, 0, false, m != nullptr));
    file.push_back(N::item("What's on the Disk...", [this] { showDiskContents(); }, 0, false, disk));
    file.push_back(N::item("Eject Disk", [this] { writeBackDisk(true); m->diskEject(); diskPath.clear(); loadedDisk.clear(); }, 0, false, disk));
    if (mediaSet.size() > 1) {
        std::vector<N> sw;
        for (size_t i = 0; i < mediaSet.size(); i++) sw.push_back(N::item(mediaSet[i].first, [this, i] { swapMedia(i); }));
        file.push_back(N::sub("Swap Disk / Tape", sw));
    }
    if (prof && m) {
        std::string fam = prof->family;
        std::vector<N> nd;
        if (fam == "pet") {
            static const char* labels[] = {"8050 (.D80, 500K)", "8250 (.D82, 1 MB)", "4040 / 2031 (.D64, 170K)"};
            static const int kinds[] = {1, 2, 0};
            for (int i = 0; i < 3; i++) {
                int kind = kinds[i];
                nd.push_back(N::item(labels[i], [this, kind] {
                    static const char* exts[] = {"d64", "d80", "d82"};
                    insertNewDisk(exts[kind], [kind](int n) { return Pet::makeDisk(kind, "BLANK" + std::to_string(n)); }, "");
                }));
            }
        }
        for (const media::BlankKind& k : media::blankKinds(fam)) {
            if (!k.asset.empty()) { Bytes b; if (!readFile(bundleDir + k.asset, b)) continue; }
            nd.push_back(N::item(k.label, [this, k] {
                if (k.asset == CPM_CPC && model != 6128) switchTo(prof, 6128);        // (the 464 has no disc drive)
                if (k.asset == CPM_PCW && model == 9512) switchTo(prof, 8256);        // (the 9512 can't start an 8256's discs)
                if (k.asset == CPM_PLUS3 && model != 3) switchTo(prof, 3);            // (the one with a disk drive)
                insertNewDisk(k.ext, [this, k](int n) {
                    if (k.asset.empty()) return media::makeBlank(k.id, "BLANK" + std::to_string(n));
                    Bytes b;
                    readFile(bundleDir + k.asset, b);
                    return b;
                }, k.hint, true, isCpm(k) ? "CPM" : "Blank");
                if ((k.asset == CPM_CPC || k.asset == CPM_PCW || k.asset == CPM_PLUS3 || k.asset == CPM_ALTAIR || k.asset == CPM_KAYPRO || k.asset == CPM_OSBORNE1 || k.asset == CPM_SORCERER) && m && !diskPath.empty()) {       // (as opening it does: a reset, and |CPM on the CPC)
                    std::string err;
                    m->load(lastDisk.data(), lastDisk.size(), k.ext, true, err);
                }
                if (k.asset != CPM_BBC || !m || diskPath.empty()) return;
                // CP/M's computer is the Z80: fitting it resets the BBC, which starts the disc
                if (m->getOption(OPT_FDC_8271) > 0) toast("CP/M needs the 1770 disc interface: turn the 8271 off, then choose the Z80 Second Processor");
                else if (m->getOption(OPT_SECOND_PROCESSOR) < 0) toast("CP/M needs a BBC B, B+ or Master with the Z80 Second Processor");
                else { settings.seti("bbcCopro", 3); m->setOption(OPT_SECOND_PROCESSOR, 3); }
            }));
        }
        if (fam == "max80")
            nd.push_back(N::item("Unformatted (.IMD)", [this] {
                insertNewDisk("imd", [](int) { return Max80::blankImd(); }, "in drive A: format it from the other drive");
            }));
        if (fam == "rainbow")
            nd.push_back(N::item("RX50 (.IMG, 400K)", [this] {
                insertNewDisk("img", [](int) { return Bytes(409600, 0xE5); }, "in drive A: format it with FORMAT A:");
            }));
        if (!nd.empty()) file.push_back(N::sub("New Blank Disk", nd));
#if !defined(KB_IOS) && !defined(KB_CONSOLE)      // no USB serial for it on an iPhone, iPad or console
        if (fam == "amiga" || (fam == "bbc" && std::string(APP_NAME) == "RetroBeeb")) file.push_back(greaseweazleMenu());
#endif
#ifdef KB_RETROBEEB
        if (fam == "bbc") file.push_back(laserDiscMenu());
#endif
        for (int d = 1; d < std::min(4, m->floppyDrives()); d++) {
            std::vector<N> dm;
            bool in = m->driveLoaded(d);
            dm.push_back(N::item(in ? (drivePath[d].empty() ? std::string("A disk") : baseName(drivePath[d])) : "Empty", nullptr, 0, false, false));
            dm.push_back(N::sep());
            dm.push_back(N::item("Insert Disk...", [this, d] {
                std::string dir = settings.get("openDir");
                kbShowOpenFileDialog([](void* ud, const char* const* list, int) {
                    auto* r = static_cast<std::pair<DialogResult*, int>*>(ud);
                    if (list && list[0]) r->first->put(DLG_DRIVE + r->second, list[0]);
                }, &driveDialog[d], win, nullptr, 0, dir.empty() ? nullptr : dir.c_str(), false);
            }));
            if (fam == "max80" || fam == "amiga") dm.push_back(N::item("New Blank Disk", [this, d] { newDiskInDrive(d); }));
            else {
                std::vector<N> nk;
                for (const media::BlankKind& k : media::blankKinds(fam)) {
                    if (!k.asset.empty()) { Bytes b; if (!readFile(bundleDir + k.asset, b)) continue; }
                    nk.push_back(N::item(k.label, [this, d, k] { newDiskInDrive(d, k); }));
                }
                if (!nk.empty()) dm.push_back(N::sub("New Blank Disk", nk));
            }
            bool zipSep = false;
            for (size_t i = 0; i < mediaSet.size(); i++) {
                std::string x = extOf(mediaSet[i].first);
                if (TAPE_TYPES.count(x)) continue;
                const char* f = detectFamily(x, mediaSet[i].second, prof->family);
                if (!f || std::string(f) != fam) continue;
                if (!zipSep) { dm.push_back(N::sep()); zipSep = true; }
                dm.push_back(N::item(mediaSet[i].first, [this, d, i] { if (i < mediaSet.size()) putInDrive(d, mediaSet[i].first, mediaSet[i].second, ""); }));
            }
            dm.push_back(N::item("Eject", [this, d] { ejectDrive(d); }, 0, false, in));
            std::string label = driveName(d);
            label[0] = char(toupper(uint8_t(label[0])));
            file.push_back(N::sub(fam == "amiga" ? "Drive " + label : label, dm));
        }
        if (fam == "ql")
            file.push_back(N::item("New Blank Cartridge", [this] {
                insertNewDisk("mdv", [](int) { return Bytes(174930, 0); }, "in MDV1: format it with FORMAT mdv1_name");
            }));
        if (fam == "spectrum")
            file.push_back(N::item("New Blank Microdrive Cartridge", [this] {
                if (model != 16 && model != 48 && model != 128 && model != 2) switchTo(prof, 48);
                insertNewDisk("mdr", [](int) {
                    Bytes b(180 * 543 + 1, 0xFF);      // 180 unformatted blocks, then the write-protect flag
                    b.back() = 0;
                    return b;
                }, "in Microdrive 1. In 48K BASIC: FORMAT \"m\";1;\"name\"", false);
            }));
        bool tapes = false;
        for (const char* const* t = prof->fileTypes; t && *t; t++) if (TAPE_TYPES.count(*t)) tapes = true;
        if (tapes) file.push_back(N::item("New Blank Tape", [this] { newBlankTape(); }));
    }
    if (prof && m) {
        if (const HardDiskKind* k = hardDiskKind(prof->family, model)) {
            std::vector<N> hd;
            hd.push_back(N::item(hardDiskPath.empty() ? "No disk" : baseName(hardDiskPath), nullptr, 0, false, false));
            hd.push_back(N::sep());
            std::vector<N> made;
            for (auto& n : k->news) made.push_back(N::item(n.label, [this, &n] { newHardDisk(n); }));
            if (!made.empty()) hd.push_back(N::sub("New Hard Disk", made));
            hd.push_back(N::item("Use a Disk Image...", [this] {
                kbShowOpenFileDialog([](void* ud, const char* const* list, int) {
                    if (list && list[0]) static_cast<DialogResult*>(ud)->put(DLG_HD, list[0]);
                }, &dialogs, win, nullptr, 0, nullptr, false);
            }));
            hd.push_back(N::item("Remove Hard Disk", [this] { removeHardDisk(); }, 0, false, !hardDiskPath.empty()));
            file.push_back(N::sep());
            file.push_back(N::sub(k->drive, hd));
        }
        if (idePc()) {
            std::vector<N> cd;
            std::string cur = settings.get(cdKey());
            cd.push_back(N::item(cur.empty() ? "Empty" : baseName(cur), nullptr, 0, false, false));
            cd.push_back(N::sep());
            cd.push_back(N::item("Insert CD...", [this] {
                static SDL_DialogFileFilter f[] = {{"CD images", "iso;cue;toast;cdr"}};
                kbShowOpenFileDialog([](void* ud, const char* const* list, int) {
                    if (list && list[0]) static_cast<DialogResult*>(ud)->put(DLG_CD, list[0]);
                }, &dialogs, win, f, 1, nullptr, false);
            }));
            cd.push_back(N::item("Eject CD", [this] { m->ejectCd(); settings.set(cdKey(), ""); }, 0, false, !cur.empty()));
            bool boot = m->getOption(OPT_BOOT_CD);
            cd.push_back(N::item("Start from the CD", [this, boot] { m->setOption(OPT_BOOT_CD, !boot); m->reset(); }, 0, boot));
            file.push_back(N::sub("CD-ROM Drive", cd));
        }
    }
    if (m && m->hasPrinter()) {
        // the printer: what the computer has printed
        std::vector<N> pr;
        int pages = m->printer.used() ? m->printer.pageCount() : 0;
        bool any = pages > 0;
        pr.push_back(N::item(any ? (pages == 1 ? std::string("1 page printed") : std::to_string(pages) + " pages printed") : "Nothing printed yet",
                             nullptr, 0, false, false));
        pr.push_back(N::item(KB_TOUCH ? "Print..." : "Print (opens the PDF)...", [this] { printoutAction(0); }, 0, false, any));
        pr.push_back(N::item("Save as PDF", [this] { printoutAction(1); }, 0, false, any));
        pr.push_back(N::item("Save as Text", [this] { printoutAction(2); }, 0, false, any));
        pr.push_back(N::item("Tear Off (Start a New Printout)", [this] { m->printer.clear(); toast("New paper in the printer"); }, 0, false, any));
        file.push_back(N::sub("Printer", pr));
    }
    file.push_back(N::sep());
    file.push_back(N::item("Save State", [this] { saveState(); }, 's'));
    file.push_back(N::item("Load State", [this] { loadState(); }, 'l'));
    menus.push_back(N::sub("File", file));

    std::vector<N> edit;
    edit.push_back(N::item("Paste", [this] {
        if (char* t = SDL_GetClipboardText()) { if (*t) startTyping(t); SDL_free(t); }
    }, 'v', false, m && SDL_HasClipboardText()));
    edit.push_back(N::item("Type Text...", [this] { showType = true; }));
    edit.push_back(N::item("Stop Typing", [this] { stopTyping(); }, 0, false, typeActive || !typeQueue.empty()));
    menus.push_back(N::sub("Edit", edit));

    std::vector<N> comp;
    for (const GenMaker* mk = GEN_MAKERS; mk->name; mk++) {
        std::vector<N> models;
        for (const GenMakerEntry* e = mk->machines; e->family; e++) {
            const GenProfile* p = findProfile(e->family);
            const GenModel* md = p ? findModel(p, e->model) : nullptr;
            if (!md) continue;
            if (std::string(e->family) == "bbc" && e->model == 6) {     // the Torch: only with its ROMs
                bool a = false, b = false;
                romFile("bbctorch-cccp102.rom", a);
                romFile("bbctorch-mcp121abw.rom", b);
                if (!a || !b) continue;
            }
            bool again = false;          // each computer once
            for (auto& x : models) if (x.label == md->name) again = true;
            if (again) continue;
            int id = e->model;
            N n = N::item(md->name, [this, p, id] { switchTo(p, id); }, 0, p == prof && id == model);
            n.tooltip = md->description;
            models.push_back(n);
        }
        if (!models.empty()) comp.push_back(N::sub(mk->name, models));
    }
    comp.push_back(N::sep());
    comp.push_back(N::item("Reset", [this] { if (m) { m->reset(); toast("Reset"); } }, 'r'));
    // (the touch screen's panel pauses while it's open: the tick is the computer's own setting)
    comp.push_back(N::item("Pause", [this] { if (sheetOpen) sheetWasPaused = !sheetWasPaused; else paused = !paused; }, 'p',
                           sheetOpen ? sheetWasPaused : paused));
    comp.push_back(N::item("Fast Forward", [this] { fastForward = !fastForward; }, 0, fastForward));
    comp.push_back(N::sep());
    if (prof) {
        std::vector<N> joys;
        for (int i = 0; prof->joysticks[i].label; i++)
            joys.push_back(N::item(prof->joysticks[i].label, [this, i] { releaseKeys(); settings.seti("joy_" + std::string(prof->family), i); }, 0, joystickType() == i));
        if (!joys.empty()) comp.push_back(N::sub("Joystick", joys));
        comp.push_back(N::item("Controller Buttons...", [this] { showButtons = true; }));
        if (std::string f = prof->family; f == "bbc" || f == "electron" || f == "atom") {
            bool places = settings.geti("acornKeyPlaces", 0);
            comp.push_back(N::sub("PC or Mac Keyboard", {
                N::item("Symbols as Printed on It", [this] { releaseKeys(); settings.seti("acornKeyPlaces", 0); }, 0, !places),
                N::item(std::string("Symbols Where the ") + prof->familyName + " Has Them (Games)", [this] { releaseKeys(); settings.seti("acornKeyPlaces", 1); }, 0, places),
            }));
        }
        if (std::string(prof->family) == "c64") {
            bool freeRoms = settings.geti("c64FreeRoms", 0);
            comp.push_back(N::sub("C64 ROMs", {
                N::item("Built-in Commodore ROMs", [this] { settings.seti("c64FreeRoms", 0); restart(); toast("Using the built-in Commodore ROMs"); }, 0, !freeRoms),
                N::item("Free Open ROMs (MEGA65 Project)", [this] {
                    std::vector<std::string> f = freeDownloads({"c64-basic.rom", "c64-kernal.rom", "c64-chargen.rom"});
                    if (!f.empty()) { downloadFree(f, true); return; }      // iPad and iPhone: fetched first
                    settings.seti("c64FreeRoms", 1); restart(); toast("Using the free Open ROMs");
                }, 0, freeRoms),
                N::sep(),
                N::item("Your Own (JiffyDOS, a 1541 ROM...)", [this] { showRoms = true; }),
            }));
        }
        if (std::string(prof->family) == "bbc") {
            std::vector<N> sw;
            sw.push_back(N::item("Add a ROM...", [this] {
                static SDL_DialogFileFilter f[] = {{"Sideways ROMs (8K or 16K)", "rom;bin;ROM;BIN"}, {"All files", "*"}};
                kbShowOpenFileDialog([](void* ud, const char* const* list, int) {
                    for (int i = 0; list && list[i]; i++) static_cast<DialogResult*>(ud)->put(DLG_SIDEWAYS, list[i]);
                }, &dialogs, win, f, 2, nullptr, true);
            }));
            auto roms = sidewaysRoms();
            if (!roms.empty()) sw.push_back(N::sep());
            int on = 0;
            for (auto& r : roms) {
                bool rOn = settings.geti("swOn_" + r, 1);
                int sock = settings.geti("swSock_" + r, -1);
                on += rOn;
                std::vector<N> o;
                o.push_back(N::item("Fitted", [this, r, rOn] {
                    settings.seti("swOn_" + r, !rOn);
                    restart();
                    toast(r.substr(4) + (rOn ? " turned off" : " turned on"));
                }, 0, rOn));
                std::vector<N> so;
                for (int k = -1; k < 16; k++) {
                    int s = k < 0 ? -1 : 15 - k;
                    std::string label = s < 0 ? "Automatic: the Highest Free" : socketName(s);
                    if (s >= 0) label[0] = char(toupper(label[0]));
                    so.push_back(N::item(label, [this, r, s] {
                        settings.seti("swSock_" + r, s);
                        restart();
                        toast(r.substr(4) + ": " + socketName(s));
                    }, 0, sock == s));
                }
                o.push_back(N::sub("Socket", so));
                o.push_back(N::sep());
                o.push_back(N::item("Remove", [this, r] {
                    SDL_RemovePath((sidewaysDir() + r).c_str());
                    settings.seti("swOn_" + r, 1); settings.seti("swSock_" + r, -1);
                    restart();
                    toast("Removed " + r.substr(4));
                }));
                sw.push_back(N::sub(r.substr(4) + (rOn ? ": " + socketName(sock) : std::string(": off")), o));
            }
            comp.push_back(N::sub("Sideways ROMs (" + std::to_string(on) + " on)", sw));
            if (m->getOption(OPT_MUSIC5000) >= 0) {
                bool on = settings.geti("bbcMusic5000", 0);
                comp.push_back(N::item("Music 5000", [this, on] {
                    settings.seti("bbcMusic5000", !on);
                    m->setOption(OPT_MUSIC5000, !on);
                    toast(!on ? "Music 5000 fitted on the 1 MHz bus" : "Music 5000 removed");
                }, 0, on));
            }
            if (m->getOption(OPT_FDC_8271) >= 0) {
                bool on = settings.geti("bbc8271", 0);
                comp.push_back(N::item("Disc Interface: 8271 (the Original)", [this, on] {
                    settings.seti("bbc8271", !on);
                    writeBackDisk(true);
                    m->setOption(OPT_FDC_8271, !on);
                    toast(!on ? "The original 8271 disc interface, with Acorn's DFS for it (reset)" : "The 1770 disc interface, with DFS 2.26 (reset)");
                }, 0, on));
            }
            if (m->getOption(OPT_SIDEWAYS_RAM) >= 0) {
                bool ram = settings.geti("bbcSidewaysRam", 0);
                comp.push_back(N::item("Sideways RAM (64K, Banks 4-7)", [this, ram] {
                    settings.seti("bbcSidewaysRam", !ram);
                    restart();
                    toast(!ram ? "Sideways RAM fitted: 64K in banks 4-7 (*SRLOAD with DFS 2.26)" : "Sideways RAM removed");
                }, 0, ram));
            }
        }
        if (std::string(prof->family) == "electron") {
            static const char* const ADFS[] = {"Acorn ADFS 1.00", "PRES ADFS 1.13", "PRES ADFS 1.15"};
            static const char* const DFS[] = {"ACP 1770 DFS 2.10", "ACP Advanced 1770 DFS 2.00"};
            auto pick = [&](const char* title, const char* key, int opt, const char* const* names, int n) {
                if (m->getOption(opt) < 0) return;
                int cur = m->getOption(opt);
                std::vector<N> o;
                for (int i = 0; i < n; i++)
                    o.push_back(N::item(names[i], [this, key, opt, names, i] {
                        settings.seti(key, i);
                        writeBackDisk(true);
                        m->setOption(opt, i);
                        toast(std::string(names[i]) + " (reset)");
                    }, 0, cur == i));
                comp.push_back(N::sub(title, o));
            };
            pick("Plus 3 ADFS", "elkAdfs", OPT_ELK_ADFS, ADFS, 3);
            pick("Plus 3 DFS", "elkDfs", OPT_ELK_DFS, DFS, 2);
        }
        if (std::string(prof->family) == "altair") {
            bool on = settings.geti("altairVdm1", 0);
            comp.push_back(N::item("VDM-1 Display (at CC00h)", [this, on] {
                settings.seti("altairVdm1", !on);
                m->setOption(OPT_VDM1, !on);
                toast(!on ? "The VDM-1's screen shows in place of the terminal: its 1K at CC00h" : "The terminal again");
            }, 0, on));
        }
        const bool imac = std::string(prof->family) == "imac";
        if (imac || std::string(prof->family) == "pentium") {
            // each needs a restart, as on a real one
            auto pick = [&](const char* title, const char* key, int def, const char* unit, std::vector<int> values) {
                std::vector<N> o;
                int cur = settings.geti(key, def);
                for (int v : values)
                    o.push_back(N::item(std::to_string(v) + unit, [this, key = std::string(key), v] {
                        flushHardDisk();
                        settings.seti(key, v);
                        applyOptions();
                        applyPentiumClock();
                        m->reset();
                    }, 0, cur == v));
                comp.push_back(N::sub(title, o));
            };
            if (imac) {
                pick("Processor Speed", "imacMhz", 400, " MHz", {600, 500, 400, 350, 333, 266, 233});
                pick("Memory", "imacRam", 128, " MB", {64, 128, 256, 512});
            } else {
            pick("Processor Speed", "pentiumMhz", 233, " MHz", {233, 200, 166, 150, 133, 120, 100, 90, 75});
            pick("Memory", "pentiumRam", 64, " MB", {16, 32, 64, 128, 256});
            }
            if (!imac && m->getOption(OPT_VOODOO) >= 0) {
                bool on = settings.geti("pentiumVoodoo", 1);
                comp.push_back(N::item("3dfx Voodoo Card", [this, on] { settings.seti("pentiumVoodoo", !on); applyOptions(); m->reset(); }, 0, on));
            }
        }
        if (std::string(prof->family) == "pc") {
            // only the processor speeds up: the timer, sound and screen keep their real speed
            std::vector<N> sp;
            std::vector<int> speeds = model == 2 ? std::vector<int>{0, 7160, 10000} : std::vector<int>{0, 8000, 10000};
            int cur = turboKhz();
            for (int k : speeds) {
                char label[64];
                if (k == 0) snprintf(label, sizeof label, "Off (4.77 MHz)");
                else if (k % 1000) snprintf(label, sizeof label, "%.2f MHz%s", k / 1000.0, k == 7160 ? " (the SX's Own Fast Mode)" : "");
                else snprintf(label, sizeof label, "%d MHz", k / 1000);
                sp.push_back(N::item(label, [this, k] { settings.seti("cpuKhz_pc_" + std::to_string(model), k); applyTurbo(); }, 0, cur == k));
            }
            comp.push_back(N::sub("Turbo", sp));
        }
        if (std::string(prof->family) == "bbc" && m->getOption(OPT_SECOND_PROCESSOR) >= 0) {
            static const char* const NAMES[] = {"None", "6502 Second Processor", "32016 Second Processor", "Z80 Second Processor", "Torch Z80 Communicator", "80186 Second Processor", "Master Turbo (65C102, 4 MHz)", "ARM Second Processor"};
            int have = m->getOption(OPT_SECOND_PROCESSORS), now = m->getOption(OPT_SECOND_PROCESSOR);
            std::vector<N> cp;
            for (int k = 0; k < 8; k++) {
                if (k && !(have & (1 << (k - 1)))) continue;
                cp.push_back(N::item(NAMES[k], [this, k] {
                    settings.seti("bbcCopro", k);
                    writeBackDisk(true);
                    m->setOption(OPT_SECOND_PROCESSOR, k);
                    toast(k ? std::string(NAMES[k]) + " (reset)" : std::string("No second processor (reset)"));
                }, 0, now == k));
            }
            comp.push_back(N::sub("Second Processor", cp));
        }
        if (std::string(prof->family) == "bbc" && m->getOption(OPT_TELETEXT) >= 0) {
            bool on = settings.geti("bbcTeletext", 0);
            std::vector<N> tt;
            tt.push_back(N::item("Adapter Fitted", [this, on] {
                settings.seti("bbcTeletext", !on);
                writeBackDisk(true);
                m->setOption(OPT_TELETEXT, !on);
                applyTeletext();
                toast(!on ? "Teletext Adapter fitted (reset): choose a service for a channel, then *TELETEXT" : "Teletext Adapter removed (reset)");
            }, 0, on));
            for (int ch = 0; ch < 4; ch++) {
                std::string key = "teletextChannel" + std::to_string(ch), now = settings.get(key);
                std::vector<N> pick;
                pick.push_back(N::item("Off (a capture file or the server)", [this, key] { settings.set(key, ""); applyTeletext(); }, 0, now.empty()));
                for (auto& t : TTX_SERVICES)
                    pick.push_back(N::item(t.name, [this, key, &t, ch] {
                        settings.set(key, t.path);
                        applyTeletext();
                        toast(std::string("Fetching ") + t.name + "... then *TELETEXT (channel " + std::to_string(ch + 1) + ")");
                    }, 0, now == t.path));
                const TtxService* cur = ttxService(now);
                tt.push_back(N::sub("Channel " + std::to_string(ch + 1) + ": " + (cur ? cur->name : "off"), pick, on));
            }
            tt.push_back(N::item("Packet Server...", [this] {
                snprintf(ttxServer, sizeof ttxServer, "%s", settings.get("teletextServer").c_str());
                showTtx = true;
            }));
            comp.push_back(N::sub("Teletext Adapter", tt));
        }
        if (std::string(prof->family) == "amiga") {
            bool on = settings.geti("amigaDf1", 1);
            comp.push_back(N::item("External Drive DF1:", [this, on] {
                settings.seti("amigaDf1", !on);
                writeBackDisk(true);
                m->setOption(OPT_SECOND_DRIVE, !on);
                drivePath[1].clear(); driveLast[1].clear();
                m->reset();
                toast(on ? "DF1: unplugged (reset)" : "DF1: plugged in (reset)");
            }, 0, on));
        }
        if (std::string(prof->family) == "c64" || std::string(prof->family) == "vic20") {
            bool real = settings.geti("trueDrive", 1);
            auto set = [this](bool on) {
                settings.seti("trueDrive", on);
                m->setOption(OPT_TRUE_DRIVE, on);
                toast(on ? "Using the real 1541" : "Using the fast virtual drive");
            };
            comp.push_back(N::sub("Disk Drive", {
                N::item("Real 1541 (protected disks, fast loaders)", [set] { set(true); }, 0, real),
                N::item("Fast Virtual Drive (instant loading)", [set] { set(false); }, 0, !real),
            }));
        }
        if (std::string(prof->family) == "c64") {
            std::vector<N> ports;
            for (int port = 1; port <= 2; port++)
                ports.push_back(N::item(port == 1 ? "Port 1" : "Port 2", [this, port] { settings.seti("joyPort", port); m->setOption(OPT_JOY_PORT, port); }, 0, settings.geti("joyPort", 2) == port));
            comp.push_back(N::sub("Joystick Port", ports));
        }
        if (prof->hasTvStandard) {
            bool ntsc = settings.geti("ntsc_" + std::string(prof->family), 0);
            comp.push_back(N::item("NTSC (60 Hz)", [this, ntsc] { settings.seti("ntsc_" + std::string(prof->family), !ntsc); m->setOption(OPT_VIDEO, !ntsc); }, 0, ntsc));
        }
        if (machineMouse() && !KB_TOUCH) {
            comp.push_back(N::item("Capture Mouse", [this] { setMouseCapture(true); }, 0, mouseCaptured, !mouseCaptured));
            N rel = N::item(
#ifdef KB_MACOS
                "Release Mouse (Ctrl+Option)",
#else
                "Release Mouse (Ctrl+Alt)",
#endif
                [this] { setMouseCapture(false); }, 0, false, mouseCaptured);
            comp.push_back(rel);
            if (std::string(prof->family) == "amiga") {
                const bool tap = settings.geti("amigaMenuTap", 1);
                comp.push_back(N::item("Right Tap Holds Menus Open", [this, tap] { settings.seti("amigaMenuTap", !tap); }, 0, tap));
            }
        }
    }
    std::vector<N> mo;
    mo.push_back(N::item("Modem On", [this] {
        modemOn = !modemOn;
        settings.seti("modem", modemOn);
        if (!modemOn) modem.hangUp();
        else if (m && !m->hasSerialPort()) toast(std::string(prof->familyName) + ": no serial port for the modem yet");
    }, 0, modemOn));
    if (modemOn) {
        std::vector<N> dial, remove;
        for (size_t i = 0; i < modem.phonebook.size(); i++) {
            auto e = modem.phonebook[i];
            dial.push_back(N::item(e.name, [this, e] { modem.dial(e.host, e.port); toast("Dialling " + e.name); }));
            remove.push_back(N::item(e.name, [this, i] { modem.phonebook.erase(modem.phonebook.begin() + long(i)); savePhonebook(); }));
        }
        mo.push_back(N::sub("Dial", dial, !dial.empty()));
        mo.push_back(N::item("Hang Up", [this] { modem.hangUp(); }, 0, false, modem.carrier()));
        mo.push_back(N::sep());
        mo.push_back(N::item("Add to the Phonebook...", [this] { showAddEntry = true; }));
        mo.push_back(N::sub("Remove from the Phonebook", remove, !remove.empty()));
    }
    mo.push_back(N::sep());
    mo.push_back(N::item("How to Use It", [this] { showModemHelp = true; }));
    comp.push_back(N::sub("WiFi Modem", mo));
    if (hasEconet()) comp.push_back(N::sub("Econet", econetMenu()));
    bool fast = settings.geti("fastLoad", 1);
    comp.push_back(N::item("Fast Loading", [this, fast] { settings.seti("fastLoad", !fast); if (m) m->setOption(OPT_FAST_LOAD, !fast); }, 0, fast));
    comp.push_back(N::item("ROM Files...", [this] { showRoms = true; }));
#ifdef KB_RETROBEEB
    menus.push_back(N::sub("Computer", comp));
#else
    // the computer that's running has a menu of its own: what follows the makers' names
    {
        auto makers = std::find_if(comp.begin(), comp.end(), [](const N& n) { return n.separator; });
        std::vector<N> own(makers == comp.end() ? makers : makers + 1, comp.end());
        comp.erase(makers, comp.end());
        menus.push_back(N::sub("Computer", comp));
        menus.push_back(N::sub("Machine", own));
    }
#endif

    std::vector<N> view;
    bool fs = SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN;
    N full = N::item(fs ? "Exit Full Screen" : "Enter Full Screen", [this, fs] { SDL_SetWindowFullscreen(win, !fs); }, 'f');
#ifdef KB_MACOS
    full.ctrl = true;
#endif
    if (!KB_TOUCH) view.push_back(full);
    bool smooth = settings.geti("smooth", 0), border = settings.geti("border", 1);
    {
        int sc = settings.geti("scale", 1);
        view.push_back(N::sub("Screen Size", {
            N::item("Sharp (Whole Multiples)", [this] { settings.seti("scale", 0); }, 0, sc == 0),
            N::item("Fit the Window", [this] { settings.seti("scale", 1); }, 0, sc == 1),
            N::item("Stretch", [this] { settings.seti("scale", 2); }, 0, sc == 2),
        }));
    }
    view.push_back(N::item("Smooth Scaling", [this, smooth] { settings.seti("smooth", !smooth); }, 0, smooth));
    {
        std::vector<N> fx;
        auto toggle = [&](const char* label, const char* key) {
            bool on = settings.geti(key, 0);
            std::string k = key;
            fx.push_back(N::item(label, [this, k, on] { settings.seti(k, !on); }, 0, on));
        };
        fx.push_back(N::item("Classic CRT", [this] { for (const char* k : {"scanlines", "shadowMask", "glow", "curvedScreen"}) settings.seti(k, 1); }));
        fx.push_back(N::item("Clean Picture", [this] { for (const char* k : {"scanlines", "shadowMask", "glow", "curvedScreen"}) settings.seti(k, 0); }));
        fx.push_back(N::sep());
        toggle("Scanlines", "scanlines");
        toggle("Shadow Mask", "shadowMask");
        toggle("Glow", "glow");
        toggle("Curved Screen", "curvedScreen");
        if (prof) {
            std::string bk = "blend_" + std::string(prof->family);
            bool on = settings.geti(bk, std::string(prof->family) == "vic20");
            fx.push_back(N::sep());
            N b = N::item("Flicker Reduction", [this, bk, on] { settings.seti(bk, !on); }, 0, on);
            b.tooltip = "Mixes each frame with the one before, so characters that are erased and redrawn don't blink";
            fx.push_back(b);
        }
        view.push_back(N::sub("Screen Effects", fx));
    }
    if (prof) {
        std::vector<N> mons;
        int cur = monitorIndex();
        for (int i = 0; i < int(sizeof MONITORS / sizeof MONITORS[0]); i++) {
            std::string key = MONITORS[i].key;
            mons.push_back(N::item(MONITORS[i].label, [this, key] { settings.set("monitor_" + std::string(prof->family), key); }, 0, i == cur));
        }
        view.push_back(N::sub(std::string("Monitor Colour (") + prof->familyName + ")", mons));
    }
    view.push_back(N::item("Show Border", [this, border] { settings.seti("border", !border); }, 0, border));
    int osk = settings.geti("osk", kbPadUi() ? 0 : 2);        // (with a controller: until - is pressed)
    std::vector<N> kb;
    kb.push_back(N::item("Automatic (when there's no keyboard)", [this] { kbRelease(); settings.seti("osk", 2); }, 0, osk == 2));
    kb.push_back(N::item("Always", [this] { settings.seti("osk", 1); }, 0, osk == 1));
    kb.push_back(N::item("Never", [this] { kbRelease(); settings.seti("osk", 0); }, 0, osk == 0));
    const GenModelLayout* ml = prof ? findLayouts(prof, model) : nullptr;
    if (ml && ml->compact && ml->full) {
        kb.push_back(N::sep());
        bool full = settings.geti("oskFull_" + std::string(prof->family), 1);
        kb.push_back(N::item("Full-Size Layout", [this, full] { kbRelease(); settings.seti("oskFull_" + std::string(prof->family), !full); }, 0, full));
    }
    kb.push_back(N::sep());
    int ks = settings.geti("keyStyle", 0);
    for (int i = 0; i < int(sizeof KEY_STYLES / sizeof *KEY_STYLES); i++)
        kb.push_back(N::item(std::string(KEY_STYLES[i].label) + (i == 0 ? "" : " Keys"), [this, i] { settings.seti("keyStyle", i); }, 0, ks == i));
    view.push_back(N::sub("On-Screen Keyboard", kb));
    bool tb = settings.geti("toolbar", KB_TOUCH);
    view.push_back(N::item("Toolbar", [this, tb] { settings.seti("toolbar", !tb); }, 0, tb));
    std::vector<N> looks;
    int look = settings.geti("appLook", APP_FIRST_LOOK);
    for (int i = 0; i < int(sizeof LOOKS / sizeof *LOOKS); i++)
        looks.push_back(N::item(LOOKS[i].label, [this, i] { settings.seti("appLook", i); applyLook(i); }, 0, look == i));
    view.push_back(N::sub("App Look", looks));
    menus.push_back(N::sub("View", view));
#ifdef KB_RETROBEEB
    menus = retrobeebMenus(std::move(menus));
#endif
    return menus;
}

static void drawNodes(const std::vector<MenuNode>& nodes, const char* accel) {
    for (const MenuNode& n : nodes) {
        if (n.separator) { ImGui::Separator(); continue; }
        if (!n.children.empty() || (!n.action && n.label.size())) {
            if (ImGui::BeginMenu(n.label.c_str(), n.enabled && !n.children.empty())) { drawNodes(n.children, accel); ImGui::EndMenu(); }
            continue;
        }
        std::string key;
        if (n.key) key = std::string(accel) + (n.key == '\x1b' ? std::string("Esc") : std::string(1, char(toupper(n.key))));
        if (ImGui::MenuItem(n.label.c_str(), key.empty() ? nullptr : key.c_str(), n.checked, n.enabled) && n.action) n.action();
        if (!n.tooltip.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", n.tooltip.c_str());
    }
}

void App::drawMenu() {
#ifdef KB_IOS
    // below the status bar and clear of the notch
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(insetL, insetT));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x - insetL - insetR, ImGui::GetFrameHeight()));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    bool open = ImGui::Begin("##menubar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::PopStyleVar(3);
    if (!open || !ImGui::BeginMenuBar()) { ImGui::End(); return; }
#else
    if (!ImGui::BeginMainMenuBar()) return;
#endif
    if (ImGui::BeginMenu(APP_NAME)) {
        if (ImGui::MenuItem("About " APP_NAME)) showAbout = true;
        if (ImGui::MenuItem("Open-source licences")) openLicences();
#ifndef KB_IOS
        ImGui::Separator();
        if (ImGui::MenuItem("Quit", (std::string(ACCEL_NAME) + "Q").c_str())) quit = true;
#endif
        ImGui::EndMenu();
    }
    drawNodes(buildMenus(), ACCEL_NAME);
    if (prof) {
        std::string status = findModel(prof, model)->name;
        if (paused) status += "  (paused)";
        float w = ImGui::CalcTextSize(status.c_str()).x;
        float at = ImGui::GetWindowWidth() - w - ImGui::GetStyle().ItemSpacing.x * 2;
        ImGui::SameLine();
        if (ImGui::GetCursorPosX() < at) {           // only where it fits (not on a phone held upright)
            ImGui::SameLine(at);
            ImGui::TextDisabled("%s", status.c_str());
        }
    }
#ifdef KB_IOS
    ImGui::EndMenuBar();
    ImGui::End();
#else
    ImGui::EndMainMenuBar();
#endif
}

// Ctrl+Shift shortcuts (not on a Mac, where the menu bar has them).
bool App::shortcut(const SDL_KeyboardEvent& k) {
#ifdef KB_MACOS
    (void)k;
    return false;
#else
    if (!isAccel(k.mod)) return false;
    if (k.key == SDLK_Q) { quit = true; return true; }
    std::function<bool(const std::vector<MenuNode>&)> find = [&](const std::vector<MenuNode>& nodes) {
        for (const MenuNode& n : nodes) {
            if (!n.children.empty() && find(n.children)) return true;
            if (n.key && n.enabled && n.action && SDL_Keycode(n.key) == k.key) { n.action(); return true; }
        }
        return false;
    };
    return find(buildMenus());
#endif
}

void App::drawWindows() {
    if (showGames && prof) {
        ImGuiIO& io = ImGui::GetIO();
        float top = insetT + (kbPadUi() ? 0 : ImGui::GetFrameHeight());
        library.area[0] = insetL; library.area[1] = top;
        library.area[2] = io.DisplaySize.x - insetL - insetR; library.area[3] = io.DisplaySize.y - top - insetB;
        library.draw(&showGames, prof->family, prof->familyName, prof->fileTypes);
    }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 centre(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f);

    if (showMissing) { ImGui::OpenPopup("ROM files needed"); showMissing = false; }
    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("ROM files needed", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s needs these ROM files, which aren't included:", prof->familyName);
        std::vector<std::string> needed = missingNow();
        for (auto& r : needed) ImGui::BulletText("%s", r.c_str());
        std::vector<std::string> free = freeDownloads(needed);
        if (!free.empty()) {
            ImGui::Spacing();
            ImGui::TextWrapped("Free replacements can be downloaded from Kilobyte's public repository on GitHub:");
            for (auto& f : free) ImGui::BulletText("%s", f.c_str());
            bool c64 = std::string(prof->family) == "c64";
            if (ImGui::Button(downloading ? "Downloading..." : "Download them")) { downloadFree(free, c64); ImGui::CloseCurrentPopup(); }
            ImGui::Spacing();
        }
#ifdef KB_RETROBEEB
        ImGui::Text("Add your own copies under Help > ROM Files.");
#else
#ifdef KB_RETROBEEB
        ImGui::Text("Add your own copies under Help > ROM Files.");
#else
        ImGui::Text("Add your own copies under %s > ROM Files.", touchUi() && prof ? prof->familyName : "Machine");
#endif
#endif
        if (ImGui::Button("ROM files...")) { showRoms = true; ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Later")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (showZipChoice) { ImGui::OpenPopup("Choose a disk###zipchoice"); showZipChoice = false; }
    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Choose a disk###zipchoice", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(zipChoice.title.c_str());
        ImGui::Separator();
        int picked = -1;
        for (size_t i = 0; i < zipChoice.files.size(); i++)
            if (ImGui::Selectable(zipChoice.files[i].first.c_str())) picked = int(i);
        ImGui::Separator();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        if (picked >= 0) {
            auto& [n, data] = zipChoice.files[size_t(picked)];
            if (zipChoice.drive < 0) {
                auto keep = mediaSet;
                openData(n, data, "");
                mediaSet = std::move(keep);
                gamePath = zipChoice.zipPath;
                addRecent(zipChoice.zipPath);
            } else if (m && zipChoice.drive == 0) putIn(n, data, "");
            else if (m) putInDrive(zipChoice.drive, n, data, "");
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (showButtons && prof && m) {
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        std::string title = std::string("Controller Buttons (") + prof->familyName + ")###buttons";
        if (ImGui::Begin(title.c_str(), &showButtons, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextDisabled("The d-pad and left stick are the joystick. Each computer keeps its own buttons.");
            if (kbPadUi()) ImGui::TextDisabled(PAD_MENU " is always the menu, and " PAD_KEYS " the keyboard.");
            static std::vector<std::string> acts;
            if (ImGui::IsWindowAppearing() || acts.empty()) acts = allActions();
            if (ImGui::BeginTable("btns", 2, ImGuiTableFlags_SizingFixedFit)) {
                for (int b = 0; b < (kbPadUi() ? 10 : 12); b++) {       // (+ and - are the menu and the keyboard)
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(PAD_NAMES[b]);
                    ImGui::TableNextColumn();
                    std::string cur = padAction(b);
                    ImGui::PushID(b);
                    ImGui::SetNextItemWidth(280);
                    if (ImGui::BeginCombo("##a", actionLabel(cur).c_str(), ImGuiComboFlags_HeightLarge)) {
                        for (auto& a : acts) {
                            bool sel = a == cur;
                            if (ImGui::Selectable(actionLabel(a).c_str(), sel)) {
                                if (padHeld[b]) padButton(b, false);
                                settings.set("btn_" + std::string(prof->family) + "_" + std::to_string(b), a);
                            }
                            if (sel) ImGui::SetItemDefaultFocus();
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            if (ImGui::Button("Restore Defaults")) {
                for (int b = 0; b < 12; b++) { if (padHeld[b]) padButton(b, false); settings.set("btn_" + std::string(prof->family) + "_" + std::to_string(b), ""); }
                toast("Buttons restored to defaults");
            }
        }
        ImGui::End();
    }

    if (showCatalog && prof && m) {
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(460, 420), ImGuiCond_Appearing);
        std::string title = (catalog.title.empty() ? std::string("Disk") : catalog.title) + "###catalog";
        if (ImGui::Begin(title.c_str(), &showCatalog)) {
            ImGui::TextDisabled("Pick a program to type what loads and runs it.");
            if (ImGui::BeginTable("files", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp)) {
                for (size_t i = 0; i < catalog.entries.size(); i++) {
                    const media::Entry& e = catalog.entries[i];
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::PushID(int(i));
                    if (!e.runnable) ImGui::BeginDisabled();
                    if (ImGui::Selectable(e.name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) {
                        std::string shown = e.command;
                        while (!shown.empty() && shown.back() == '\n') shown.pop_back();
                        for (size_t p; (p = shown.find('\n')) != std::string::npos;) shown.replace(p, 1, " : ");
                        startTyping(e.command);
                        toast(shown);
                        showCatalog = false;
                    }
                    if (!e.runnable) ImGui::EndDisabled();
                    ImGui::PopID();
                    ImGui::TableNextColumn();
                    ImGui::TextDisabled("%s", e.runnable ? e.kind.c_str() : (e.kind + ", not runnable").c_str());
                }
                ImGui::EndTable();
            }
        }
        ImGui::End();
    }

    if (showRoms && prof) {
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(560, 0), ImGuiCond_Appearing);
        std::string title = std::string(prof->familyName) + " ROM files###roms";
        if (ImGui::Begin(title.c_str(), &showRoms, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("Your own copy of a file is used first, then the one built in, then a free replacement.");
            if (ImGui::BeginTable("roms", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
                std::vector<std::string> names;
                for (const char* const* r = prof->roms; *r; r++) names.push_back(*r);
                if (std::string(prof->family) == "apple2") names.push_back("apple2c.rom");     // the //c's own 16K ROM, not built in
                for (const std::string& name : names) {
                    Bytes b;
                    bool chosenFree = settings.geti("c64FreeRoms", 0) && name.rfind("c64-", 0) == 0 && name != "c64-1541.rom";
                    bool mine = readFile(userRomDir + name, b);
                    const char* src = mine && downloadable(name) ? "downloaded"
                        : mine ? "yours"
                        : chosenFree ? "Open ROMs (chosen)"
                        : readFile(bundleDir + "roms/" + name, b) ? "built in"
                        : (freeRom(name) && (readFile(bundleDir + "roms/" + freeRom(name), b) || readFile(userRomDir + freeRom(name), b))) ? "free replacement"
                        : name == "apple2c.rom" ? "not installed (for the //c)" : optionalRom(name) ? "not needed" : "MISSING";
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(name.c_str());
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(src);
                    ImGui::TableNextColumn();
                    ImGui::PushID(name.c_str());
                    if (ImGui::SmallButton("Choose...")) {
                        pendingRomName = name;
                        kbShowOpenFileDialog([](void* ud, const char* const* list, int) {
                            if (list && list[0]) static_cast<DialogResult*>(ud)->put(DLG_ROM, list[0]);
                        }, &dialogs, win, nullptr, 0, nullptr, false);
                    }
                    std::vector<std::string> free;
                    if (std::string(src) == "MISSING") free = freeDownloads({name});
                    if (!free.empty()) {
                        ImGui::SameLine();
                        if (ImGui::SmallButton(downloading ? "Downloading..." : "Download free")) downloadFree(free, name.rfind("c64-", 0) == 0);
                    }
                    if (std::string(src) == "yours") {
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Remove mine")) { SDL_RemovePath((userRomDir + name).c_str()); restart(); }
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::TextDisabled("Folder: %s", userRomDir.c_str());
        }
        ImGui::End();
    }

    if (showType && prof) {
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(520, 300), ImGuiCond_Appearing);
        if (ImGui::Begin("Type text", &showType)) {
            ImGui::TextWrapped("Typed into the %s as if on its keyboard (a BASIC listing, a command...).", findModel(prof, model)->name);
            ImGui::InputTextMultiline("##text", typeBuf, sizeof typeBuf, ImVec2(-1, -ImGui::GetFrameHeightWithSpacing()));
            if (ImGui::Button("Type")) { startTyping(typeBuf); showType = false; }
            ImGui::SameLine();
            if (ImGui::Button("Clear")) typeBuf[0] = 0;
        }
        ImGui::End();
    }

    if (showModemHelp && prof) {
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(520, 0), ImGuiCond_Appearing);
        if (ImGui::Begin("WiFi modem", &showModemHelp)) {
            ImGui::TextWrapped("Like the serial-to-WiFi boxes for real retro computers: the %s's serial port talks to a "
                "Hayes-style modem that connects over the internet.", prof->familyName);
            ImGui::Spacing();
            ImGui::TextWrapped("In a terminal program type ATDT host:port (port 23 if left out) to connect, ATDS 1 to dial "
                "phonebook entry 1, +++ to get back to the modem, ATH to hang up, ATI for help and the phonebook.");
            ImGui::Spacing();
            ImGui::TextWrapped("Or dial from the phonebook in the menu while the terminal program is running.");
        }
        ImGui::End();
    }
    if (showAddEntry) {
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (ImGui::Begin("Add to the phonebook", &showAddEntry, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::InputText("Name", entryName, sizeof entryName);
            ImGui::InputText("Host", entryHost, sizeof entryHost);
            ImGui::InputInt("Port", &entryPort);
            if (ImGui::Button("Add") && entryHost[0]) {
                modem.phonebook.push_back({entryName[0] ? entryName : entryHost, entryHost, entryPort});
                savePhonebook();
                entryName[0] = entryHost[0] = 0;
                entryPort = 23;
                showAddEntry = false;
            }
        }
        ImGui::End();
    }

    if (showTtx) {
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(460, 0), ImGuiCond_Appearing);
        if (ImGui::Begin("Teletext packet server", &showTtx)) {
            ImGui::TextWrapped("Live teletext from a packet server (the TCP stream BeebEm takes, e.g. from a RetroBeeb Server or vbit2): host:port, channel 1 on that port, 2 on the next... Leave it empty to use capture files (.T42) only.");
            ImGui::InputText("##ttx", ttxServer, sizeof ttxServer);
            if (ImGui::Button("Save")) {
                settings.set("teletextServer", ttxServer);
                applyTeletext();
                showTtx = false;
            }
        }
        ImGui::End();
    }
    if (showAun) {
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(480, 320), ImGuiCond_Appearing);
        if (ImGui::Begin("Remote stations (AUN)", &showAun)) {
            ImGui::TextWrapped("One station a line: number, then host or address and optionally :port (e.g. 2 192.168.1.20:32768).");
            ImGui::InputInt("My UDP port", &aunPort);
            ImGui::InputTextMultiline("##hosts", aunHosts, sizeof aunHosts, ImVec2(-1, -ImGui::GetFrameHeightWithSpacing()));
            if (ImGui::Button("Save")) {
                std::string h = aunHosts;
                for (auto& c : h) if (c == '\n') c = ';';
                settings.set("aunHosts", h);
                settings.seti("aunPort", aunPort);
                applyEconet();
                showAun = false;
            }
        }
        ImGui::End();
    }
    if (showEnetNew) {
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (ImGui::Begin("New E-Net server Winchester", &showEnetNew, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::RadioButton("20 MB", &enetNewMb, 20); ImGui::SameLine();
            ImGui::RadioButton("40 MB", &enetNewMb, 40); ImGui::SameLine();
            ImGui::RadioButton("60 MB", &enetNewMb, 60);
            ImGui::InputText("Manager's password (user 00)", enetPass, 5, ImGuiInputTextFlags_CharsUppercase);
            if (ImGui::Button("Make it")) { newEnetDisk(enetNewMb, enetPass); showEnetNew = false; }
        }
        ImGui::End();
    }
    if (showMdfsTerm) {
        std::string out;
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(640, 420), ImGuiCond_Appearing);
        if (ImGui::Begin("MDFS serial terminal", &showMdfsTerm)) {
            // each key typed in the box below goes straight to the serial port
            static std::string pending;
            static char line[64] = "";
            ImGui::SetNextItemWidth(-1);
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            bool enter = ImGui::InputTextWithHint("##send", "type here: keys go to the box", line, sizeof line,
                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackEdit, [](ImGuiInputTextCallbackData* d) {
                    pending.append(d->Buf, size_t(d->BufTextLen));
                    d->DeleteChars(0, d->BufTextLen);
                    return 0;
                });
            if (enter) { pending += '\r'; ImGui::SetKeyboardFocusHere(-1); }
            if (ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Backspace) && !line[0]) pending += '\x08';
            if (ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape)) pending += '\x1b';
            std::string typed;
            typed.swap(pending);
            if (netsvc::mdfsTerminal(typed, out)) {
                for (char c : out) {
                    if (c == '\r') continue;
                    if (c == '\x0c') { mdfsTermText.clear(); continue; }
                    if (c == '\x08') { if (!mdfsTermText.empty()) mdfsTermText.pop_back(); continue; }
                    mdfsTermText += c;
                }
                if (mdfsTermText.size() > 60000) mdfsTermText.erase(0, mdfsTermText.size() - 50000);
            } else ImGui::TextDisabled("The MDFS box isn't running.");
            ImGui::BeginChild("term", ImVec2(0, 0), ImGuiChildFlags_Borders);
            ImGui::TextUnformatted(mdfsTermText.c_str());
            if (!out.empty()) ImGui::SetScrollHereY(1.0f);
            ImGui::EndChild();
        }
        ImGui::End();
    }

    if (showAbout) {
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (ImGui::Begin("About " APP_NAME, &showAbout, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text(APP_NAME " %s", KILOBYTE_VERSION);
#ifdef KB_RETROBEEB
            ImGui::Text("An emulator of the BBC Micro, its relations and the computers built round it.");
            ImGui::Separator();
            ImGui::TextUnformatted(
                "Computers: BBC Micro Model A, B, B+ and B+ 128; BBC Master 128 and Master Compact;\n"
                "Acorn Electron (with Plus 1 and Plus 3), Atom, System 3 and System 5; Cambridge Workstation (32016, Panos);\n"
                "Torch CF240 (Z80, CPN).\n"
                "Second processors: 6502; Master Turbo (65C102); 32016 (Panos); Z80 (CP/M, ZNOS);\n"
                "80186 (Master 512, DOS Plus); ARM (ARM Evaluation System); Torch Z80 Communicator.\n"
                "Expansions: Econet (to a RetroBeeb Server over AUN), Teletext Adapter, Music 5000,\n"
                "sideways ROMs and RAM, 8271 or 1770 discs, SCSI hard disc, WiFi modem.\n"
                "Files: SSD, DSD, ADF, ADL, IMD and (Atom) DSK discs; UEF, ATM and TAP tapes;\n"
                "HDF hard discs; T42 teletext; ROM.");
            ImGui::Separator();
            ImGui::TextUnformatted(
                "Included ROMs and discs are the software of Acorn Computers, the BBC, BBC Soft, Torch Computers,\n"
                "SJ Research, Amcom, Hybrid Technology, Mullard and Digital Research, for use with this emulator;\n"
                "their copyright stays with their owners. Music 5000 emulation after BeebEm's, by Mike Wyatt (GPL).\n"
                "Full details: Help > Open-source licences.");
            ImGui::Separator();
#else
            ImGui::Text("An emulator of classic home computers.");
            ImGui::Separator();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 40);
            ImGui::TextWrapped("%s", "Sinclair: ZX81 (1K or 16K), ZX Spectrum 16K, 48K, 128K, +2, +2A/+2B and +3, Pentagon 128, QL (also 512K and Minerva).\nAmstrad: CPC 464 and 6128, PCW8256, PCW8512 and PCW9512, PC1512, PC1640.\nAcorn: System 3 and System 5, Atom, Electron, BBC Micro Model A, B, B+ and B+ 128, BBC Master 128 and Master Compact, Torch CF240, Cambridge Workstation, Archimedes A3000 (RISC OS 3.11).\nCommodore: PET 2001, 3032 and 4032, CBM 8032, 8096 and 8296, SuperPET SP9000, VIC-20, Commodore 64 (with 1541 drive), 16, Plus/4 and 128, Amiga 500, 500+ and 1200.\nApple: Apple ][, ][ plus, //e, enhanced //e and //c, Apple IIGS (ROM 3, GS/OS), Lisa 2/5, Macintosh 512Ke and Plus.\nAtari: 800XL, 520 ST, 520 STFM and 1040 STF.\nTandy and Dragon: TRS-80 Model I and III, Color Computer 2, Dragon 32 and 64.\nPCs: IBM PC/XT, Tandy 1000 SX, 486 PCs (DX-33, DX2-66, DX4-100), Pentium PC (75 to 233 MHz MMX), DEC Rainbow 100.\nResearch Machines: RM 380Z, LINK 480Z, Nimbus PC-186.\nCP/M and business: Osborne 1 and Executive, Kaypro II, Victor 9000 / Sirius 1, ACT Apricot PC / Xi, LOBO MAX-80, Plexus P/20 (UNIX System V), Torch Triple X (Unix and OpenTop), Olivetti M20 (PCOS and CP/M-8000), Commodore 900 (Coherent).\nS-100: MITS Altair 8800 and IMSAI 8080 (with front panels), Processor Technology Sol-20.\nOthers: Exidy Sorcerer, Camputers Lynx 48K, 96K and 128K, Grundy NewBrain, Oric-1 and Atmos, MSX1 and MSX2, TI-99/4 and 4A.");
            ImGui::PopTextWrapPos();
            ImGui::Separator();
#endif
            ImGui::Text("(c) 2026 Pete Walton. Made using AI from Claude.");
            ImGui::Text("Free software under the GNU GPL v3 or later.");
            ImGui::Text("%s", APP_SITE);
#ifdef KB_RETROBEEB
            ImGui::Text("On iPhone and iPad: https://apps.apple.com/app/retrobeeb/id6848874536");
#ifndef KB_IOS
            ImGui::Text("On Android: https://play.google.com/store/apps/details?id=uk.retrobeeb");      // (Apple doesn't allow other shops' names in an app)
#endif
#endif
        }
        ImGui::End();
    }

    if (showLicences) {
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(vp->Size.x * 0.8f, vp->Size.y * 0.8f), ImGuiCond_Appearing);
        if (ImGui::Begin("Open-source licences", &showLicences)) ImGui::TextUnformatted(licenceText.c_str(), licenceText.c_str() + licenceText.size());
        ImGui::End();
    }

    if (!toastText.empty() && SDL_GetTicks() < toastUntil) {
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y - 24), ImGuiCond_Always, ImVec2(0.5f, 1.0f));
        ImGui::SetNextWindowBgAlpha(0.75f);
        ImGui::Begin("##toast", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
            ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextUnformatted(toastText.c_str());
        ImGui::End();
    }
}

// ------------------------------------------------------------------ on-screen keyboard

bool App::keyboardShown() {
    int osk = settings.geti("osk", kbPadUi() ? 0 : 2);
    return prof && (osk == 1 || (osk == 2 && !SDL_HasKeyboard()));
}

const GenLayout* App::keyboardLayout() {
    const GenModelLayout* ml = findLayouts(prof, model);
    if (!ml) return nullptr;
    bool full = settings.geti("oskFull_" + std::string(prof->family), 1);
    return (full && ml->full) ? ml->full : ml->compact ? ml->compact : ml->full;
}

void App::kbRelease() {
    if (m) {
        for (int c : kbHeldCodes) netsvc::setKey(m, c, false);
        for (int c : kbLatched) netsvc::setKey(m, c, false);
    }
    kbHeldCodes.clear();
    kbLatched.clear();
    kbLocked.clear();
    kbPressed = -1;
}

static ImU32 argb(unsigned c) { return IM_COL32((c >> 16) & 255, (c >> 8) & 255, c & 255, (c >> 24) & 255); }

// The machine's own keyboard (from the Android app's layouts), drawn along
// the bottom of the window and played with the mouse or a finger. Shift-type
// keys latch on a tap, lock on a second and let go on a third.
// Android's control panel: a row of buttons above the keyboard (Games, the
// tape, quick save and load, reset, the keyboard's layout, the trackpad, the
// joystick, hiding the keys), with the game, the tape and the battery under it.
void App::drawToolbar() {
    if (!toolbarShown()) return;
    ImGuiIO& io = ImGui::GetIO();
    float fs = ImGui::GetFontSize(), btnH = fs * 2.2f, infoH = fs * 1.5f, pad = fs * 0.3f;
    float h = btnH + infoH + pad * 2;
    float y = io.DisplaySize.y - kbHeight - h - (kbHeight > 0 ? 0 : insetB);
    ImGui::SetNextWindowPos(ImVec2(0, y));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, h + (kbHeight > 0 ? 0 : insetB)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(insetL + pad, pad));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyle().Colors[ImGuiCol_MenuBarBg]);
    ImGui::Begin("##toolbar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoScrollWithMouse);
    // the buttons for this computer
    struct B { std::string label; std::function<void()> act; bool on = false; };
    std::vector<B> bs;
    bs.push_back({"Open", [this] { showGames = true; }});
    bool tapes = false;
    for (const char* const* t = prof->fileTypes; t && *t; t++)
        for (const char* x : {"tap", "tzx", "cdt", "uef", "cas", "t64", "csw", "pzx", "p", "wav"}) if (std::string(*t) == x) tapes = true;
    if (tapes) bs.push_back({"Tape", [this] { if (m && m->tapeLoaded()) m->tapePlay(!m->tapePlaying()); else toast("No tape in"); }, m && m->tapePlaying()});
    bs.push_back({"Save", [this] { saveState(); }});
    bs.push_back({"Load", [this] { loadState(); }});
    bs.push_back({"Reset", [this] { if (m) { m->reset(); toast("Reset"); } }});
    const GenModelLayout* ml = findLayouts(prof, model);
    if (ml && ml->compact && ml->full && !trackpadWanted())
        bs.push_back({"Layout", [this] { kbRelease(); std::string k = "oskFull_" + std::string(prof->family); settings.seti(k, !settings.geti(k, 1)); }});
    if (machineMouse()) bs.push_back({trackpadWanted() ? "Keys" : "Pad", [this] {
        kbRelease(); std::string k = "trackpad_" + std::string(prof->family); settings.seti(k, !settings.geti(k, 0)); }});
    int joys = 0;
    while (prof->joysticks[joys].label) joys++;
    if (joys > 1) {
        // the joystick's short name; tapping moves on to the next kind
        std::string j = prof->joysticks[joystickType()].label;
        j = j.substr(0, std::min(j.find_first_of(" (/"), size_t(5)));
        bs.push_back({j, [this, joys] { releaseKeys(); settings.seti("joy_" + std::string(prof->family), (joystickType() + 1) % joys); toast(std::string("Joystick: ") + prof->joysticks[joystickType()].label); }});
    }
    bool shown = keyboardShown() || trackpadShown;
    bs.push_back({shown ? "Hide" : "Keys", [this, shown] { kbRelease(); settings.seti("osk", shown ? 0 : 1); }});
    float gap = pad, w = (io.DisplaySize.x - insetL - insetR - pad * 2 - gap * float(bs.size() - 1)) / float(bs.size());
    // smaller text where the buttons are narrow (a phone held upright)
    float widest = 0;
    for (auto& b : bs) widest = std::max(widest, ImGui::CalcTextSize(b.label.c_str()).x);
    float k = std::min(1.0f, (w - fs * 0.5f) / std::max(widest, 1.0f));
    ImGui::SetWindowFontScale(std::max(k, 0.7f));
    for (size_t i = 0; i < bs.size(); i++) {
        if (i) ImGui::SameLine(0, gap);
        ImGui::PushID(int(i));
        if (bs[i].on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_ButtonActive]);
        if (ImGui::Button(bs[i].label.c_str(), ImVec2(w, btnH))) bs[i].act();
        if (bs[i].on) ImGui::PopStyleColor();
        ImGui::PopID();
    }
    ImGui::SetWindowFontScale(1);
    // the game, the tape and the battery
    std::string info = gamePath.empty() ? std::string(prof->familyName) : baseName(gamePath);
    if (m && m->tapeLoaded()) info += m->tapePlaying() ? "   Tape playing" : "   Tape stopped";
    int secs = -1, pct = -1;
    SDL_PowerState ps = SDL_GetPowerInfo(&secs, &pct);
    if (pct >= 0 && ps != SDL_POWERSTATE_NO_BATTERY && ps != SDL_POWERSTATE_UNKNOWN) {
        info += "   Battery " + std::to_string(pct) + "%";
        if (ps == SDL_POWERSTATE_CHARGING) info += ", charging";
        else if (secs > 0) info += ", " + std::to_string(secs / 3600) + "h " + std::to_string(secs / 60 % 60) + "m left";
    }
    float tw = ImGui::CalcTextSize(info.c_str()).x;
    ImGui::SetCursorPos(ImVec2(std::max(pad, (io.DisplaySize.x - tw) / 2), pad + btnH + (infoH - ImGui::GetTextLineHeight()) / 2));
    ImGui::TextDisabled("%s", info.c_str());
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    kbHeight += h + (kbHeight > 0 ? 0 : insetB);
}

// ---- the touch screen's panel and switch row (as on Android) ----

void App::openSheet(bool open) {
    if (open == sheetOpen) return;
    sheetOpen = open;
    if (open) {
        kbRelease(); releaseKeys();
        sheetWasPaused = paused; paused = true;
        sheetPath.clear();
        sheetLand = true; sheetLandOn.clear();
        kbPad = false;
    } else {
        paused = sheetWasPaused;
    }
}

// A finger from the right-hand edge over the picture, moving left, or one moving down
// over the row above the keys, brings the panel in. Those touches aren't the game's.
bool App::sheetGesture(const SDL_Event& e) {
    if (sheetOpen || !prof) return false;
    ImGuiIO& io = ImGui::GetIO();
    float W = io.DisplaySize.x, edge = 22;
    float keysTop = io.DisplaySize.y - kbHeight - switchRowH;
    switch (e.type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        // (with the library or another window up, that edge is for its scroll bar)
        edgeTouch = e.button.x > W - insetR - edge && e.button.y < keysTop &&
                    !(showGames || showCatalog || showRoms || showButtons || showType || showAbout || showLicences || showModemHelp || showAddEntry);
        rowTouch = switchRowH > 0 && e.button.y >= switchRowTop && e.button.y < switchRowTop + switchRowH;
        edgeX = e.button.x; edgeY = e.button.y;
        return edgeTouch;
    case SDL_EVENT_MOUSE_MOTION:
        if (edgeTouch && edgeX - e.motion.x > 50 && edgeX - e.motion.x > 1.5f * std::fabs(e.motion.y - edgeY)) { edgeTouch = false; openSheet(true); }
        if (rowTouch && e.motion.y - edgeY > 30) { rowTouch = false; openSheet(true); return true; }
        return edgeTouch;
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        bool was = edgeTouch;
        edgeTouch = rowTouch = false;
        return was;
    }
    default:
        return false;
    }
}

// ---- the whole app from a controller (the Switch, in its dock) ----

// Sizes for the screen: text and buttons grow with it.
void App::setUiScale(float k) {
    uiScale = k;
    ImGui::GetStyle() = ImGuiStyle();
    applyLook(settings.geti("appLook", APP_FIRST_LOOK));
    ImGui::GetStyle().ScaleAllSizes(k);
    ImGui::GetStyle().FontScaleDpi = k;
}

// Is one of the app's windows (or a pop-up) up? The rows, panel and messages
// that are part of the main screen have names starting ##.
bool App::windowOpen() {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    if (filebrowser::isOpen() || !g.OpenPopupStack.empty()) return true;
    for (ImGuiWindow* w : g.Windows)
        if (w->Active && !w->ParentWindow && !(w->Flags & (ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_ChildWindow)) &&
            std::strncmp(w->Name, "##", 2) != 0 && std::strncmp(w->Name, "Debug##", 7) != 0) return true;
    return false;
}

void App::closeWindows() {
    showRoms = showAbout = showLicences = showGames = showButtons = showCatalog = showType = showModemHelp = showAddEntry =
        showTtx = showAun = showMdfsTerm = showEnetNew = false;
}

// + (Start) is the panel, - (Select) the keyboard; B goes back a step.
bool App::padEvent(const SDL_GamepadButtonEvent& e) {
#ifdef KB_SWITCH
    const int X = SDL_GAMEPAD_BUTTON_NORTH, Y = SDL_GAMEPAD_BUTTON_WEST;
#else
    const int X = SDL_GAMEPAD_BUTTON_WEST, Y = SDL_GAMEPAD_BUTTON_NORTH;
#endif
    const int A = kbRightChooses() ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH, B = kbRightChooses() ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST;
    int b = e.button;
    if (!e.down) {
        if (kbPadHeld == b) kbPadHeld = -1;
        return b == SDL_GAMEPAD_BUTTON_START || b == SDL_GAMEPAD_BUTTON_BACK;     // (the rest: let go of whatever it held)
    }
    bool window = windowOpen();
    if (b == SDL_GAMEPAD_BUTTON_START) {
        if (filebrowser::isOpen()) return true;
        if (window) closeWindows(); else openSheet(!sheetOpen);
        return true;
    }
    if (window) {
        if (b == B) {
            if (filebrowser::isOpen()) filebrowser::back();
            else if (showGames && ImGui::GetCurrentContext()->OpenPopupStack.empty() && library.back()) {}
            else if (ImGui::GetCurrentContext()->OpenPopupStack.empty()) closeWindows();     // (a pop-up closes itself)
        }
        return true;
    }
    if (sheetOpen) {
        sheetDrag = 0;
        if (b == B) {
            if (sheetPath.empty()) openSheet(false);
            else { sheetLandOn = sheetPath.back(); sheetPath.pop_back(); sheetLand = true; }
        } else if (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) {
            sheetTab = std::max(0, sheetTab + (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER ? -1 : 1));      // (kept in range as it's drawn)
            sheetPath.clear();
            sheetLand = true; sheetLandOn.clear();
        }
        return true;
    }
    if (b == SDL_GAMEPAD_BUTTON_BACK) {
        if (kbPad) { kbPad = false; kbRelease(); settings.seti("osk", 0); }
        else {
            for (int i = 0; i < 12; i++) if (padHeld[i]) padButton(i, false);
            if (machineMouse()) settings.seti("trackpad_" + std::string(prof->family), 0);
            settings.seti("osk", 1);
            kbPad = true;
            kbPadPresses.clear(); kbPadHeld = -1; kbMoveDir = -1;
        }
        return true;
    }
    if (kbPad) {
        const int AKEY_ENTER = 66, AKEY_DEL = 67, AKEY_SPACE = 62, AKEY_SHIFT = 59;
        if (b == A) kbPadPresses.push_back({b, -1});
        else if (b == B) { kbPad = false; kbRelease(); }           // the keyboard stays, the controller is the joystick again
        else if (b == X) kbPadPresses.push_back({b, AKEY_DEL});
        else if (b == Y) kbPadPresses.push_back({b, AKEY_SPACE});
        else if (b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) kbPadPresses.push_back({b, AKEY_ENTER});
        else if (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) kbPadPresses.push_back({b, AKEY_SHIFT});
        return true;
    }
    return false;
}

// Before each frame: the controller to ImGui's own navigation while the panel
// or a window is up, and to nothing of ImGui's while a game has it.
// The right stick, for scrolling: how far it is from where it rests. A worn one
// doesn't rest in the middle, and would hold every list at its top.
float App::stickMoved(float y, bool ui) {
    if (!ui) { stickSeen = false; return 0; }
    if (!stickSeen) {
        stickSeen = true;
        stickRest = std::fabs(y) < 0.7f ? y : 0;
#ifdef KB_CONSOLE
        char b[80];
        SDL_snprintf(b, sizeof b, "menu opened: the right stick rests at %.2f", double(y));
        kbStartLog(b);
#endif
    }
    if (std::fabs(y) < std::fabs(stickRest)) stickRest = y;        // (it was being held as the menu opened)
    y -= stickRest;
    return std::fabs(y) < 0.35f ? 0 : y;
}
void App::padNavigate() {
    ImGuiIO& io = ImGui::GetIO();
    bool ui = sheetOpen || windowOpen();
    if (ui != padInUi) {
        padInUi = ui;
        if (ui) ImGui::SetNavCursorVisible(true);
        if (ui) for (int i = 0; i < 12; i++) if (padHeld[i]) padButton(i, false);
        if (ui) io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad; else io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
    }
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    auto button = [&](int b) { return ui && pad && SDL_GetGamepadButton(pad, SDL_GamepadButton(b)); };
    auto axis = [&](int a) { return ui && pad ? float(SDL_GetGamepadAxis(pad, SDL_GamepadAxis(a))) / 32767.0f : 0.0f; };
    const int A = kbRightChooses() ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH, B = kbRightChooses() ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST;
    float x = axis(SDL_GAMEPAD_AXIS_LEFTX), y = axis(SDL_GAMEPAD_AXIS_LEFTY), ry = axis(SDL_GAMEPAD_AXIS_RIGHTY);
    if (const char* drift = SDL_getenv("KILOBYTE_DRIFT")) ry = float(atof(drift));     // tests: a worn stick
    io.AddKeyEvent(ImGuiKey_GamepadFaceDown, button(A));          // choose
    io.AddKeyEvent(ImGuiKey_GamepadFaceRight, button(B));         // back
    io.AddKeyEvent(ImGuiKey_GamepadDpadLeft, button(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || x < -0.5f);
    io.AddKeyEvent(ImGuiKey_GamepadDpadRight, button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || x > 0.5f);
    io.AddKeyEvent(ImGuiKey_GamepadDpadUp, button(SDL_GAMEPAD_BUTTON_DPAD_UP) || y < -0.5f);
    io.AddKeyEvent(ImGuiKey_GamepadDpadDown, button(SDL_GAMEPAD_BUTTON_DPAD_DOWN) || y > 0.5f);
    if (SDL_getenv("KILOBYTE_OLDSTICK") == nullptr) ry = stickMoved(ry, ui);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickUp, ry < -0.2f, std::max(0.0f, -ry));       // the right stick scrolls
    io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickDown, ry > 0.2f, std::max(0.0f, ry));
}

void App::drawSwitchRow() {
    switchRowH = 0;
    if (!prof || !(keyboardShown() || trackpadShown)) return;
    ImGuiIO& io = ImGui::GetIO();
    float fs = ImGui::GetFontSize(), pad = fs * 0.3f, h = fs * 1.9f + pad * 2;
    float y = io.DisplaySize.y - kbHeight - h;
    switchRowTop = y; switchRowH = h;
    const GenLayout* l = keyboardLayout();
    ImU32 bg = l ? IM_COL32((l->theme.caseColor >> 16) & 255, (l->theme.caseColor >> 8) & 255, l->theme.caseColor & 255, 255)
                 : ImGui::GetColorU32(ImGuiCol_MenuBarBg);
    ImVec4 bc = ImGui::ColorConvertU32ToFloat4(bg);
    bool light = 0.299f * bc.x + 0.587f * bc.y + 0.114f * bc.z > 0.55f;
    ImU32 ink = light ? IM_COL32(42, 38, 32, 255) : IM_COL32(230, 230, 238, 255);
    ImGui::SetNextWindowPos(ImVec2(0, y));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(insetL + pad * 2, pad));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, bg);
    ImGui::Begin("##switchrow", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float bh = fs * 1.9f, x0 = insetL + pad * 2, cy = y + h / 2;
    // the battery (drawn, with its percentage), and a tape that's playing
    std::string info;
    int pct = -1, mins = -1;
    bool charging = false;
    kbBattery(pct, charging, mins);
    float tx = x0;
    if (pct >= 0) {
        float bw = fs * 1.3f, bhh = fs * 0.7f, by = cy - bhh / 2;
        dl->AddRect(ImVec2(tx, by), ImVec2(tx + bw, by + bhh), ink, fs * 0.15f, 0, 1.5f);
        dl->AddRectFilled(ImVec2(tx + bw, cy - bhh * 0.2f), ImVec2(tx + bw + fs * 0.12f, cy + bhh * 0.2f), ink);
        float in = fs * 0.12f;
        ImU32 fill = pct <= 15 && !charging ? IM_COL32(220, 60, 40, 255) : charging ? IM_COL32(60, 170, 70, 255) : ink;
        dl->AddRectFilled(ImVec2(tx + in, by + in), ImVec2(tx + in + (bw - 2 * in) * float(std::clamp(pct, 0, 100)) / 100, by + bhh - in), fill);
        tx += bw + fs * 0.5f;
        info = std::to_string(pct) + "%";
        if (charging) info += " charging";
        else if (mins > 0) info += "  " + std::to_string(mins / 60) + " h " + std::to_string(mins % 60) + " min";
    }
    if (kbPad) info += std::string(info.empty() ? "" : "    ") + 
#ifdef KB_VITA
        (kbRightChooses() ? "Circle: press   Cross: done" : "Cross: press   Circle: done") + "   Square: DELETE   Triangle: SPACE   R: RETURN   L: SHIFT";
#else
        "A: press   B: done   X: DELETE   Y: SPACE   R: RETURN   L: SHIFT";
#endif
    if (m && m->tapeLoaded() && m->tapePlaying()) info += info.empty() ? "Tape playing" : "   Tape playing";
    // the switch: the keyboards this computer has, and the trackpad
    struct C { const char* label; int id; };
    std::vector<C> cs;
    const GenModelLayout* ml = findLayouts(prof, model);
    bool both = ml && ml->compact && ml->full;
    if (ml && (ml->compact || ml->full)) cs.push_back({"Large", 0});
    if (both) cs.push_back({"Classic", 1});
    if (machineMouse()) cs.push_back({"Trackpad", 2});
    bool full = settings.geti("oskFull_" + std::string(prof->family), 1);
    int cur = trackpadShown ? 2 : (both && full) ? 1 : 0;
    float sw = 0, seg = fs * 0.9f;
    for (auto& c : cs) sw += ImGui::CalcTextSize(c.label).x + seg * 2;
    float right = io.DisplaySize.x - insetR - pad * 2, sx = right - sw;
    if (!info.empty()) {
        float room = (cs.size() > 1 ? sx : right) - tx - pad * 2;
        dl->PushClipRect(ImVec2(tx, y), ImVec2(tx + std::max(room, 0.0f), y + h), true);
        dl->AddText(ImVec2(tx, cy - ImGui::GetTextLineHeight() / 2), ink, info.c_str());
        dl->PopClipRect();
    }
    if (cs.size() > 1) {
        float r = bh / 2;
        dl->AddRectFilled(ImVec2(sx, cy - r), ImVec2(right, cy + r), light ? IM_COL32(0, 0, 0, 26) : IM_COL32(255, 255, 255, 38), r);
        dl->AddRect(ImVec2(sx, cy - r), ImVec2(right, cy + r), light ? IM_COL32(0, 0, 0, 64) : IM_COL32(255, 255, 255, 80), r);
        float x = sx;
        for (auto& c : cs) {
            float w = ImGui::CalcTextSize(c.label).x + seg * 2;
            bool on = c.id == cur;
            if (on) dl->AddRectFilled(ImVec2(x, cy - r), ImVec2(x + w, cy + r), ink, r);
            dl->AddText(ImVec2(x + seg, cy - ImGui::GetTextLineHeight() / 2), on ? bg : ink, c.label);
            ImGui::SetCursorScreenPos(ImVec2(x, cy - r));
            ImGui::PushID(c.id);
            // on the touch (a tap that slips still counts); the one showing moves on to the next
            ImGui::InvisibleButton("##seg", ImVec2(w, bh));
            if (ImGui::IsItemActivated()) {
                int to = on ? cs[(size_t(&c - cs.data()) + 1) % cs.size()].id : c.id;
                kbRelease();
                std::string fam = prof->family;
                if (machineMouse()) settings.seti("trackpad_" + fam, to == 2);
                if (to != 2 && both) settings.seti("oskFull_" + fam, to == 1);
            }
            ImGui::PopID();
            x += w;
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    kbHeight += h;
}

void App::drawSheet() {
    ImGuiIO& io = ImGui::GetIO();
    if (const char* t = SDL_getenv("KILOBYTE_SHEET"); t && ImGui::GetFrameCount() == 30) {   // tests: the panel open, at a tab
        openSheet(true); sheetTab = atoi(t);
    }
    float target = sheetOpen ? 1.0f : 0.0f;
    float step = io.DeltaTime / 0.18f;
    sheetSlide = sheetSlide < target ? std::min(target, sheetSlide + step) : std::max(target, sheetSlide - step);
    if (sheetSlide <= 0) { sheetShown = false; return; }
    // brought in front of the rest when it appears; a window it opens comes in front of it
    bool appearing = !sheetShown;
    sheetShown = true;
    float fs = ImGui::GetFontSize();
    float W = io.DisplaySize.x, H = io.DisplaySize.y;
    float sw = std::min(fs * 2.2f * 14, W * 0.9f) + insetR;
    float ease = 1 - (1 - sheetSlide) * (1 - sheetSlide);
    float x = W - sw * ease;
#ifdef KB_RETROBEEB
    // the BBC Micro's colours: the cream case and the red keys
    ImU32 paper = IM_COL32(237, 229, 209, 255), ink = IM_COL32(42, 35, 28, 255), tabBg = IM_COL32(200, 64, 43, 255),
          tabOn = IM_COL32(46, 39, 34, 255), tabInk = IM_COL32(255, 243, 221, 255), rowBg = IM_COL32(248, 243, 231, 255),
          rowPress = IM_COL32(240, 207, 198, 255), dim = IM_COL32(42, 35, 28, 110);
#else
    ImGuiStyle& st = ImGui::GetStyle();
    ImU32 paper = ImGui::GetColorU32(st.Colors[ImGuiCol_WindowBg]), ink = ImGui::GetColorU32(st.Colors[ImGuiCol_Text]),
          tabBg = ImGui::GetColorU32(st.Colors[ImGuiCol_Button]), tabOn = ImGui::GetColorU32(st.Colors[ImGuiCol_ButtonActive]),
          tabInk = ink, rowBg = ImGui::GetColorU32(st.Colors[ImGuiCol_FrameBg]), rowPress = ImGui::GetColorU32(st.Colors[ImGuiCol_FrameBgActive]),
          dim = ImGui::GetColorU32(st.Colors[ImGuiCol_TextDisabled]);
#endif
    // the dimmed game behind: a tap there closes the panel
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, int(102 * ease)));
    ImGui::Begin("##sheetback", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoScrollWithMouse);
    if (appearing) ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImGui::SetCursorPos(ImVec2(0, 0));
    if (ImGui::InvisibleButton("##close", ImVec2(std::max(x, 1.0f), H)) && sheetOpen) openSheet(false);
    ImGui::End();
    ImGui::PopStyleColor();
    // the panel
    ImGui::SetNextWindowPos(ImVec2(x, 0));
    ImGui::SetNextWindowSize(ImVec2(sw, H));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, paper);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(fs * 1.1f, std::max(insetT, fs * 0.8f)));
    ImGui::Begin("##sheet", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
    if (appearing) ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    if (kbPadUi() && appearing) ImGui::SetWindowFocus();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(x, 0), ImVec2(x + sw, H), paper, fs * 1.2f, ImDrawFlags_RoundCornersLeft);
    float innerW = sw - insetR - fs * 2.2f;
    // the heading, and Close
    ImGui::PushStyleColor(ImGuiCol_Text, ink);
    ImGui::SetWindowFontScale(1.45f);
    ImGui::TextUnformatted(APP_NAME);
    ImGui::SetWindowFontScale(1);
    float closeW = ImGui::CalcTextSize("Close").x + fs * 1.6f;
    ImGui::SameLine(innerW + fs * 1.1f - closeW);
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(0, 0, 0, 51));
    if (ImGui::Button("Close", ImVec2(closeW, fs * 2.2f))) openSheet(false);
    ImGui::PopStyleColor(3);
    // the tabs: the menus, with the app's own (About, licences) last
    // (kept from one picture to the next: making them looks in folders and at
    // ROMs, which is slow from a memory card)
    if (appearing || !sheetMenusAt || SDL_GetTicks() - sheetMenusAt > 3000) {
    sheetMenusAt = SDL_GetTicks();
    std::vector<MenuNode>& tabs = sheetMenus;
    tabs = buildMenus();
#ifndef KB_RETROBEEB
    if (prof) for (auto& n : tabs) if (n.label == "Machine") n.label = prof->familyName;
#endif
    tabs.erase(std::remove_if(tabs.begin(), tabs.end(), [](const MenuNode& n) { return n.children.empty(); }), tabs.end());
    {
        std::vector<MenuNode> app;
        app.push_back(MenuNode::item("About " APP_NAME, [this] { showAbout = true; }));
        app.push_back(MenuNode::item("Open-source licences", [this] { openLicences(); }));
        if (kbPadUi()) app.push_back(MenuNode::item("Quit " APP_NAME, [this] { quit = true; }));
        auto help = std::find_if(tabs.begin(), tabs.end(), [](const MenuNode& n) { return n.label == "Help"; });
        if (help != tabs.end()) { help->children.push_back(MenuNode::sep()); for (auto& a : app) help->children.push_back(a); }
        else tabs.push_back(MenuNode::sub("About", app));
    }
    }
    const std::vector<MenuNode>& tabs = sheetMenus;
    if (tabs.empty()) { ImGui::PopStyleColor(); ImGui::End(); ImGui::PopStyleVar(4); ImGui::PopStyleColor(); return; }
    sheetTab = std::clamp(sheetTab, 0, int(tabs.size()) - 1);
    // (a finger that has moved is scrolling, not choosing)
    if (io.MouseClicked[0]) sheetDrag = 0;
    if (io.MouseDown[0]) sheetDrag += std::fabs(io.MouseDelta.x) + std::fabs(io.MouseDelta.y);
    ImGui::Dummy(ImVec2(0, fs * 0.3f));
    float tabH = fs * 2.4f;
    ImGui::BeginChild("##tabs", ImVec2(innerW, tabH + fs * 0.2f), kbPadUi() ? ImGuiChildFlags_NavFlattened : ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, fs * 0.4f);
    for (int i = 0; i < int(tabs.size()); i++) {
        if (i) ImGui::SameLine(0, fs * 0.4f);
        bool on = i == sheetTab;
        ImGui::PushStyleColor(ImGuiCol_Button, on ? tabOn : tabBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? tabOn : tabBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, tabOn);
        ImGui::PushStyleColor(ImGuiCol_Text, tabInk);
        ImGui::PushID(i);
        if (ImGui::Button(tabs[size_t(i)].label.c_str(), ImVec2(0, tabH)) && sheetDrag < fs) { sheetTab = i; sheetPath.clear(); }
        if (on && kbPadUi() && ImGui::IsWindowAppearing()) ImGui::SetScrollHereX();
        if (on && sheetLand) ImGui::SetScrollHereX();
        ImGui::PopID();
        ImGui::PopStyleColor(4);
    }
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseDragging(0, fs * 0.4f)) ImGui::SetScrollX(ImGui::GetScrollX() - io.MouseDelta.x);
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::Dummy(ImVec2(0, fs * 0.3f));
    // the rows: the tab's items, and its submenus opened in place
    const std::vector<MenuNode>* list = &tabs[size_t(sheetTab)].children;
    std::string where;
    for (size_t d = 0; d < sheetPath.size(); d++) {
        auto it = std::find_if(list->begin(), list->end(), [&](const MenuNode& n) { return n.label == sheetPath[d] && !n.children.empty(); });
        if (it == list->end()) { sheetPath.resize(d); break; }
        list = &it->children;
        where = it->label;
    }
    ImGui::BeginChild("##rows", ImVec2(innerW, 0), kbPadUi() ? ImGuiChildFlags_NavFlattened : ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
    float rowH = fs * 2.6f;
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, fs * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(fs * 0.9f, 0));
    bool anyRow = std::any_of(list->begin(), list->end(), [](const MenuNode& n) { return !n.separator && n.enabled; });
    auto row = [&](const std::string& label, bool enabled, int mark) {
        // mark: 0 none, 1 a tick, 2 opens a submenu
        ImGui::PushStyleColor(ImGuiCol_Button, rowBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, rowBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, rowPress);
        ImGui::PushStyleColor(ImGuiCol_Text, enabled ? ink : dim);
        ImGui::BeginDisabled(!enabled);
        bool hit = ImGui::Button(label.c_str(), ImVec2(innerW, rowH)) && sheetDrag < fs;
        if (sheetLand && enabled && kbPadUi() && (sheetLandOn.empty() ? (label.rfind("< ", 0) != 0 || !anyRow) : label == sheetLandOn)) {
            ImGui::FocusItem();
            ImGui::SetNavCursorVisible(true);
            ImGui::SetScrollHereY(0.5f);
            sheetLand = false;
        }
        ImGui::EndDisabled();
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        float mx = b.x - fs * 1.4f, my = (a.y + b.y) / 2;
        if (mark == 1) ImGui::GetWindowDrawList()->AddPolyline(std::array<ImVec2, 3>{ImVec2(mx - fs * 0.45f, my), ImVec2(mx - fs * 0.1f, my + fs * 0.35f), ImVec2(mx + fs * 0.5f, my - fs * 0.4f)}.data(), 3, ink, 0, fs * 0.16f);
        if (mark == 2) ImGui::GetWindowDrawList()->AddPolyline(std::array<ImVec2, 3>{ImVec2(mx - fs * 0.15f, my - fs * 0.35f), ImVec2(mx + fs * 0.2f, my), ImVec2(mx - fs * 0.15f, my + fs * 0.35f)}.data(), 3, ink, 0, fs * 0.14f);
        ImGui::PopStyleColor(4);
        ImGui::Dummy(ImVec2(0, fs * 0.15f));
        return hit;
    };
    if (!sheetPath.empty()) {
        if (row("< " + where, true, 0)) { sheetLandOn = sheetPath.back(); sheetPath.pop_back(); sheetLand = true; }
        ImGui::Dummy(ImVec2(0, fs * 0.2f));
    }
    int id = 0;
    for (const MenuNode& n : *list) {
        ImGui::PushID(id++);
        if (n.separator) ImGui::Dummy(ImVec2(0, fs * 0.5f));
        else if (!n.children.empty()) { if (row(n.label, n.enabled, 2)) { sheetPath.push_back(n.label); sheetLand = true; sheetLandOn.clear(); } }
        else if (row(n.label, n.enabled, n.checked ? 1 : 0) && n.action) {
            n.action();
            sheetMenusAt = 0;                                        // (something's changed)
            // what opens a window of its own (a file to choose, a dialog) closes the panel
            if (!n.label.empty() && (n.label.back() == '.' || n.label.find("\xe2\x80\xa6") != std::string::npos)) openSheet(false);
            else if (kbPadUi() && (showAbout || showLicences || showRoms || showButtons || showCatalog || showType)) openSheet(false);
        }
        ImGui::PopID();
    }
    if (sheetLand && !sheetLandOn.empty()) sheetLandOn.clear();     // (that row has gone: the first, next frame)
    ImGui::PopStyleVar(3);
    // a finger drags the list
    ImVec2 rowsAt = ImGui::GetWindowPos(), rowsSize = ImGui::GetWindowSize(), from = io.MouseClickedPos[0];
    if (io.MouseDown[0] && sheetDrag > fs * 0.4f && from.x >= rowsAt.x && from.x < rowsAt.x + rowsSize.x && from.y >= rowsAt.y && from.y < rowsAt.y + rowsSize.y)
        ImGui::SetScrollY(ImGui::GetScrollY() - io.MouseDelta.y);
    // how far down it is, when there's more than fits
    float rowsMax = ImGui::GetScrollMaxY(), rowsNow = ImGui::GetScrollY();
    ImGui::EndChild();
    if (rowsMax > 1) {
        float bh = std::max(fs * 1.5f, rowsSize.y * rowsSize.y / (rowsSize.y + rowsMax)), by = rowsAt.y + (rowsSize.y - bh) * std::min(1.0f, rowsNow / rowsMax);
        float bx = rowsAt.x + rowsSize.x + fs * 0.35f;
        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + fs * 0.25f, by + bh), dim, fs * 0.12f);
    }
    ImGui::PopStyleColor();
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor();
}

// Android's trackpad for mouse computers: slide a finger to move the
// pointer, tap to click, and two buttons under it to hold.
void App::drawTrackpad(float y0, float h) {
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    float fs = ImGui::GetFontSize(), pad = fs * 0.5f, btnH = fs * 3;
    float x0 = insetL + pad, x1 = io.DisplaySize.x - insetR - pad;
    ImVec4 bg = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
    dl->AddRectFilled(ImVec2(0, y0), ImVec2(io.DisplaySize.x, io.DisplaySize.y), ImGui::ColorConvertFloat4ToU32(bg));
    ImVec2 p0(x0, y0 + pad), p1(x1, y0 + h - btnH - pad * 2);
    dl->AddRectFilled(p0, p1, ImGui::GetColorU32(ImGuiCol_FrameBg), fs * 0.6f);
    const char* hint = "Slide to move, tap to click";
    ImVec2 hs = ImGui::CalcTextSize(hint);
    dl->AddText(ImVec2((p0.x + p1.x - hs.x) / 2, (p0.y + p1.y - hs.y) / 2), ImGui::GetColorU32(ImGuiCol_TextDisabled), hint);
    float bw = (x1 - x0 - pad) / 2, by = p1.y + pad;
    ImVec2 l0(x0, by), l1(x0 + bw, by + btnH), r0(x0 + bw + pad, by), r1(x1, by + btnH);
    bool free = !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) && !ImGui::IsAnyItemActive();
    auto in = [&](ImVec2 a, ImVec2 b) { return io.MousePos.x >= a.x && io.MousePos.x < b.x && io.MousePos.y >= a.y && io.MousePos.y < b.y; };
    // the buttons, held while pressed
    int held = 0;
    if (io.MouseDown[0] && free && !trackTouch) {
        if (in(l0, l1)) held |= 1;
        if (in(r0, r1)) held |= 2;
    }
    trackButtons = held;
    if (trackClick > 0 && --trackClick == 0) {}
    if (trackClick > 0) trackButtons |= 1;
    for (int i = 0; i < 2; i++) {
        ImVec2 a = i ? r0 : l0, b = i ? r1 : l1;
        dl->AddRectFilled(a, b, ImGui::GetColorU32((held >> i) & 1 ? ImGuiCol_ButtonActive : ImGuiCol_Button), fs * 0.4f);
        const char* t = i ? "Right" : "Left";
        ImVec2 ts = ImGui::CalcTextSize(t);
        dl->AddText(ImVec2((a.x + b.x - ts.x) / 2, (a.y + b.y - ts.y) / 2), ImGui::GetColorU32(ImGuiCol_Text), t);
    }
    // the pad: moves while a finger is on it; a short still touch clicks
    if (ImGui::IsMouseClicked(0) && free && in(p0, p1)) { trackTouch = true; trackStart = SDL_GetTicks(); trackMoved = 0; }
    if (trackTouch) {
        if (io.MouseDown[0]) {
            float sp = 1.6f;
            mouseDx += io.MouseDelta.x * sp;
            mouseDy += io.MouseDelta.y * sp;
            trackMoved += std::fabs(io.MouseDelta.x) + std::fabs(io.MouseDelta.y);
        } else {
            if (trackMoved < 8 && SDL_GetTicks() - trackStart < 300) trackClick = 4;
            trackTouch = false;
        }
    }
}

void App::drawKeyboard(float top) {
    (void)top;
    kbHeight = 0;
    trackpadShown = false;
    if (trackpadWanted() && (keyboardShown() || (toolbarShown() && !touchUi()))) {
        ImGuiIO& io = ImGui::GetIO();
        float h = std::min(io.DisplaySize.y * 0.34f, ImGui::GetFontSize() * 16) + insetB;
        kbHeight = h;
        trackpadShown = true;
        drawTrackpad(io.DisplaySize.y - h, h - insetB);
        return;
    }
    if (!keyboardShown()) { kbPad = false; if (kbPressed >= 0 || !kbLatched.empty()) kbRelease(); return; }
    const GenLayout* l = keyboardLayout();
    if (!l || !m) return;
    SDL_Gamepad* pad_ = pad;
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    float W = io.DisplaySize.x - insetL - insetR;

    // rows: weights, and the grid of an aligned layout
    std::vector<float> rowTotal(size_t(l->rows), 0);
    for (const GenKeyDef* k = l->keys; k->row >= 0; k++) rowTotal[size_t(k->row)] += k->weight;
    float maxTotal = *std::max_element(rowTotal.begin(), rowTotal.end());
    std::vector<float> rowH(size_t(l->rows), 1.0f);
    for (int r = 0; r < l->rows && l->rowHeights[r] > 0; r++) rowH[size_t(r)] = l->rowHeights[r];
    float rowsTotal = 0;
    for (float h : rowH) rowsTotal += h;
    float pad = 6, brandH = kbPadUi() ? ImGui::GetFontSize() * 1.1f : 18;
    float unit = (W - 2 * pad) / maxTotal;
    float keyH = std::min(unit * 0.95f, (io.DisplaySize.y * 0.42f - brandH - 2 * pad) / rowsTotal);
    kbHeight = rowsTotal * keyH + brandH + 2 * pad + insetB;
    float y0 = io.DisplaySize.y - kbHeight;
    GenTheme t = l->theme;
    int ks = settings.geti("keyStyle", 0);
    if (ks > 0 && ks < int(sizeof KEY_STYLES / sizeof *KEY_STYLES)) {
        // one style for every computer; the name along the top stays
        const KeyStyle& k = KEY_STYLES[ks];
        t.caseColor = k.caseColor; t.key = k.key; t.label = k.label_; t.special = k.special; t.specialLabel = k.specialLabel;
        t.function = k.function; t.functionLabel = k.functionLabel; t.keyword = k.keyword; t.symbol = k.symbol;
        t.brandColor = k.brand; t.brandAccentColor = k.brandAccent;
    }
    std::string brand = std::string(t.brand) + t.brandAccent;

    bool mouseIn = io.MousePos.y >= y0 && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) && !mouseCaptured;
    int hover = -1, idx = 0;
    float y = y0 + brandH + pad;
    int curRow = 0;
    float x = insetL + pad;
    float rowScale = 1;
    auto startRow = [&](int r) {
        float tot = rowTotal[size_t(r)];
        rowScale = l->aligned ? 1.0f : maxTotal / std::max(tot, 0.001f);   // unaligned rows fill the width
        x = insetL + pad;
    };
    startRow(0);
    struct Placed { const GenKeyDef* k; ImVec2 a, b; };
    std::vector<Placed> placed;
    for (const GenKeyDef* k = l->keys; k->row >= 0; k++, idx++) {
        if (k->row != curRow) { y += rowH[size_t(curRow)] * keyH; curRow = k->row; startRow(curRow); }
        float w = k->weight * unit * rowScale;
        ImVec2 a(x + 1.5f, y + 1.5f), b(x + w - 1.5f, y + rowH[size_t(curRow)] * keyH - 1.5f);
        x += w;
        if (k->code <= -1000) continue;
        placed.push_back({k, a, b});
        if (mouseIn && io.MousePos.x >= a.x && io.MousePos.x < b.x && io.MousePos.y >= a.y && io.MousePos.y < b.y) hover = int(placed.size()) - 1;
    }
    // a touch in a gap, or between the outside keys and the screen's edge, is the nearest key's
    if (mouseIn && hover < 0) {
        float best = 14;
        for (size_t i = 0; i < placed.size(); i++) {
            float dx = std::max({placed[i].a.x - io.MousePos.x, 0.0f, io.MousePos.x - placed[i].b.x});
            float dy = std::max({placed[i].a.y - io.MousePos.y, 0.0f, io.MousePos.y - placed[i].b.y});
            float d = std::max(dx, dy);
            if (d < best) { best = d; hover = int(i); }
        }
    }

    // the controller on the keys: the d-pad (or left stick) moves, A presses,
    // and the other buttons are the keys most often wanted
    int pressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left) ? hover : -1;
    if (kbPad && !placed.empty()) {
        if (kbCursor < 0 || kbCursor >= int(placed.size())) {      // start in the middle
            float best = 1e9f;
            for (size_t i = 0; i < placed.size(); i++) {
                float d = std::fabs((placed[i].a.x + placed[i].b.x) / 2 - io.DisplaySize.x / 2) + std::fabs((placed[i].a.y + placed[i].b.y) / 2 - (y0 + io.DisplaySize.y) / 2);
                if (d < best) { best = d; kbCursor = int(i); }
            }
            kbCursorX = (placed[size_t(kbCursor)].a.x + placed[size_t(kbCursor)].b.x) / 2;
        }
        int dir = -1;      // 0 left, 1 right, 2 up, 3 down
        if (pad_) {
            const int dz = 16000;
            int sx = SDL_GetGamepadAxis(pad_, SDL_GAMEPAD_AXIS_LEFTX), sy = SDL_GetGamepadAxis(pad_, SDL_GAMEPAD_AXIS_LEFTY);
            bool sideways = std::abs(sx) > std::abs(sy);
            if (SDL_GetGamepadButton(pad_, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || (sideways && sx < -dz)) dir = 0;
            else if (SDL_GetGamepadButton(pad_, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || (sideways && sx > dz)) dir = 1;
            else if (SDL_GetGamepadButton(pad_, SDL_GAMEPAD_BUTTON_DPAD_UP) || (!sideways && sy < -dz)) dir = 2;
            else if (SDL_GetGamepadButton(pad_, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || (!sideways && sy > dz)) dir = 3;
        }
        uint64_t now = SDL_GetTicks();
        bool step = dir >= 0 && (dir != kbMoveDir || now >= kbMoveAt);
        if (step) kbMoveAt = now + (dir != kbMoveDir ? 320 : 90);
        kbMoveDir = dir;
        if (step) {
            const Placed& at = placed[size_t(kbCursor)];
            int to = -1;
            if (dir < 2) {       // along the row, and round to its other end
                int first = kbCursor, lastOne = kbCursor;
                while (first > 0 && placed[size_t(first) - 1].k->row == at.k->row) first--;
                while (lastOne + 1 < int(placed.size()) && placed[size_t(lastOne) + 1].k->row == at.k->row) lastOne++;
                to = dir == 0 ? (kbCursor > first ? kbCursor - 1 : lastOne) : (kbCursor < lastOne ? kbCursor + 1 : first);
                kbCursorX = (placed[size_t(to)].a.x + placed[size_t(to)].b.x) / 2;
            } else {             // the next row with keys, to the one nearest above or below
                int row = -1;
                for (auto& q : placed) {
                    if (dir == 2 && q.k->row < at.k->row && q.k->row > row) row = q.k->row;
                    if (dir == 3 && q.k->row > at.k->row && (row < 0 || q.k->row < row)) row = q.k->row;
                }
                float best = 1e9f;
                for (size_t i = 0; row >= 0 && i < placed.size(); i++) {
                    if (placed[i].k->row != row) continue;
                    float d = std::max({placed[i].a.x - kbCursorX, 0.0f, kbCursorX - placed[i].b.x});
                    if (d < best) { best = d; to = int(i); }
                }
            }
            if (to >= 0) kbCursor = to;
        }
        if (!kbPadPresses.empty()) {
            auto [button, key] = kbPadPresses.front();
            kbPadPresses.erase(kbPadPresses.begin());
            int at = kbCursor;
            if (key >= 0) {
                at = -1;
                if (const GenKey* g = findKey(prof, model, key); g && g->count)
                    for (size_t i = 0; i < placed.size() && at < 0; i++) if (placed[i].k->code == g->codes[g->count - 1]) at = int(i);
            }
            if (at >= 0) { pressed = at; kbPadHeld = placed[size_t(at)].k->modifier ? -1 : button; }
        }
    }

    // press and release
    if (pressed >= 0) {
        const GenKeyDef* k = placed[size_t(pressed)].k;
        if (k->modifier) {
            if (!kbLatched.count(k->code)) { kbLatched.insert(k->code); netsvc::setKey(m, k->code, true); }
            else if (!kbLocked.count(k->code)) kbLocked.insert(k->code);
            else { kbLatched.erase(k->code); kbLocked.erase(k->code); netsvc::setKey(m, k->code, false); }
        } else {
            for (auto it = kbHeldCodes.rbegin(); it != kbHeldCodes.rend(); ++it) netsvc::setKey(m, *it, false);   // (one still held)
            kbPressed = pressed;
            kbPressedAt = SDL_GetTicks();
            kbHeldCodes.clear();
            if (k->shift >= 0) kbHeldCodes.push_back(k->shift);
            kbHeldCodes.push_back(k->code);
            for (int c : kbHeldCodes) netsvc::setKey(m, c, true);
        }
    }
    // (held at least a few frames: at the screen's edges iOS can hand over a touch together
    // with its lift, and a key down for a single frame can be missed by the computer)
    if (kbPressed >= 0 && kbPadHeld < 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && SDL_GetTicks() - kbPressedAt >= 80) {
        for (auto it = kbHeldCodes.rbegin(); it != kbHeldCodes.rend(); ++it) netsvc::setKey(m, *it, false);
        kbHeldCodes.clear();
        kbPressed = -1;
        // a latched shift applies to one key
        for (auto it = kbLatched.begin(); it != kbLatched.end();) {
            if (kbLocked.count(*it)) { ++it; continue; }
            netsvc::setKey(m, *it, false);
            it = kbLatched.erase(it);
        }
    }

    // Drawn afresh only when it looks different: it's a lot of shapes and
    // letters, and the same again in nearly every picture. (And once a second,
    // so that its letters stay in ImGui's store of them.)
    std::vector<float> look = {float(hover), float(kbPressed), float(kbPad ? kbCursor : -1), float(ks), y0, keyH, unit, insetL, io.DisplaySize.x,
                               io.DisplaySize.y, ImGui::GetFontSize(), float(io.Fonts->TexData ? io.Fonts->TexData->UniqueID : 0), float(uintptr_t(l) & 0xFFFFFF)};
    for (int c : kbLatched) look.push_back(float(kbLocked.count(c) ? -c : c));
    if (look == kbLook && kbDrawnAt + 60 > ImGui::GetFrameCount()) {
        dl->PrimReserve(int(kbIdx.size()), int(kbVtx.size()));
        std::copy(kbVtx.begin(), kbVtx.end(), dl->_VtxWritePtr);
        for (size_t i = 0; i < kbIdx.size(); i++) dl->_IdxWritePtr[i] = ImDrawIdx(kbIdx[i] + dl->_VtxCurrentIdx);
        dl->_VtxWritePtr += kbVtx.size();
        dl->_IdxWritePtr += kbIdx.size();
        dl->_VtxCurrentIdx += unsigned(kbVtx.size());
        return;
    }
    int vtxFrom = dl->VtxBuffer.Size, idxFrom = dl->IdxBuffer.Size;
    unsigned baseFrom = dl->_VtxCurrentIdx;
    dl->AddRectFilled(ImVec2(0, y0), ImVec2(io.DisplaySize.x, io.DisplaySize.y), argb(t.caseColor));
    if (!brand.empty()) {
        dl->AddText(ImVec2(insetL + pad + 4, y0 + 2), argb(t.brandColor), t.brand);
        dl->AddText(ImVec2(insetL + pad + 4 + ImGui::CalcTextSize(t.brand).x, y0 + 2), argb(t.brandAccentColor), t.brandAccent);
    }
    float fontSize = std::clamp(keyH * 0.30f, 9.0f, kbPadUi() ? 33.0f : 22.0f);
    ImFont* font = ImGui::GetFont();
    for (size_t i = 0; i < placed.size(); i++) {
        const Placed& p = placed[i];
        const GenKeyDef* k = p.k;
        unsigned face = k->style == 1 ? t.special : k->style == 2 ? t.function : t.key;
        unsigned ink = k->style == 1 ? t.specialLabel : k->style == 2 ? t.functionLabel : t.label;
        bool down = int(i) == kbPressed || kbLatched.count(k->code);
        ImU32 col = argb(face);
        if (down) col = IM_COL32(255, 200, 60, 255);
        else if (int(i) == hover) col = (col & 0xFF000000) | (((col & 0xFEFEFE) >> 1) + 0x404040);
        dl->AddRectFilled(p.a, p.b, col, 4);
        if (kbLocked.count(k->code)) dl->AddRect(p.a, p.b, IM_COL32(255, 80, 40, 255), 4.0f, ImDrawFlags_None, 2.0f);
        std::string label = k->label;
        float fs = label.size() > 3 ? fontSize * 0.75f : fontSize;
        ImVec2 sz = font->CalcTextSizeA(fs, FLT_MAX, 0, label.c_str());
        float cx = (p.a.x + p.b.x) * 0.5f, cy = (p.a.y + p.b.y) * 0.5f;
        bool small = k->keyword[0] || k->symbol[0];
        ImU32 inkCol = down ? IM_COL32(0, 0, 0, 255) : argb(ink);
        dl->AddText(font, fs, ImVec2(cx - sz.x * 0.5f, small ? p.a.y + 3 : cy - sz.y * 0.5f), inkCol, label.c_str());
        if (k->keyword[0]) {
            float ks = fontSize * 0.55f;
            ImVec2 ksz = font->CalcTextSizeA(ks, FLT_MAX, 0, k->keyword);
            dl->AddText(font, ks, ImVec2(cx - ksz.x * 0.5f, p.b.y - ksz.y - 2), argb(t.keyword), k->keyword);
        }
        if (k->symbol[0]) {
            float ss = fontSize * 0.6f;
            ImVec2 ssz = font->CalcTextSizeA(ss, FLT_MAX, 0, k->symbol);
            dl->AddText(font, ss, ImVec2(p.b.x - ssz.x - 3, p.a.y + 2), argb(t.symbol), k->symbol);
        }
    }
    if (kbPad && kbCursor >= 0 && kbCursor < int(placed.size())) {
        const Placed& p = placed[size_t(kbCursor)];
        dl->AddRect(ImVec2(p.a.x - 3, p.a.y - 3), ImVec2(p.b.x + 3, p.b.y + 3), IM_COL32(0, 0, 0, 255), 6.0f, ImDrawFlags_None, 7.0f);
        dl->AddRect(ImVec2(p.a.x - 3, p.a.y - 3), ImVec2(p.b.x + 3, p.b.y + 3), IM_COL32(255, 220, 40, 255), 6.0f, ImDrawFlags_None, 4.0f);
    }
    kbLook = std::move(look);
    kbDrawnAt = ImGui::GetFrameCount();
    kbVtx.assign(dl->VtxBuffer.Data + vtxFrom, dl->VtxBuffer.Data + dl->VtxBuffer.Size);
    kbIdx.assign(dl->IdxBuffer.Data + idxFrom, dl->IdxBuffer.Data + dl->IdxBuffer.Size);
    for (ImDrawIdx& i : kbIdx) i = ImDrawIdx(i - baseFrom);
    if (dl->_VtxCurrentIdx - baseFrom != unsigned(kbVtx.size())) kbLook.clear();     // (it ran into another batch: don't keep it)
}

// The picture with the screen effects of the Android app's ScreenView:
// monitor colour, flicker reduction (each frame mixed with the one before),
// sharp/fit/stretch sizing, a curved tube with darker corners, glow,
// scanlines and an aperture-grille shadow mask.
void App::drawScreen(float top) {
    const std::vector<uint32_t>& picture = parallel ? front : pixels;
    bool fresh = false;                     // a new texture, with nothing in it yet
    if (!m || picture.empty()) return;
    int w = m->width(), h = m->height();
    if (size_t(w) * size_t(h) != picture.size()) return;
    std::string fam = prof->family;
    if (!tex || w != texW || h != texH) {
        if (tex) SDL_DestroyTexture(tex);
        if (glowTex) SDL_DestroyTexture(glowTex);
        if (scanTex) SDL_DestroyTexture(scanTex);
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
        glowTex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, std::max(1, w / 5), std::max(1, h / 5));
        SDL_SetTextureBlendMode(glowTex, SDL_BLENDMODE_ADD);
        SDL_SetTextureAlphaMod(glowTex, 120);
        SDL_SetTextureScaleMode(glowTex, SDL_SCALEMODE_LINEAR);
        // scanlines for the curved tube: a dark row in every three
        scanTex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, h * 3);
        std::vector<uint32_t> sl(size_t(h) * 3, 0);
        for (int y = 0; y < h; y++) sl[size_t(y) * 3 + 2] = 0x66000000;
        SDL_UpdateTexture(scanTex, nullptr, sl.data(), 4);
        SDL_SetTextureBlendMode(scanTex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(scanTex, SDL_SCALEMODE_LINEAR);
        fresh = true;
        texW = w; texH = h;
        previous.clear();
    }
    if (!maskTex) {
        maskTex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 3, 1);
        const uint32_t stripes[3] = {0xFFFF9696, 0xFF96FF96, 0xFF9696FF};
        SDL_UpdateTexture(maskTex, nullptr, stripes, 12);
        SDL_SetTextureBlendMode(maskTex, SDL_BLENDMODE_MUL);
        SDL_SetTextureScaleMode(maskTex, SDL_SCALEMODE_NEAREST);
    }
    bool curve = settings.geti("curvedScreen", 0), glow = settings.geti("glow", 0);
    bool scan = settings.geti("scanlines", 0), mask = settings.geti("shadowMask", 0);
    int scaleMode = settings.geti("scale", 1);        // 0 sharp, 1 fit, 2 stretch

    // the frame: blended with the last one, in the monitor's colour
    const uint32_t* out = picture.data();
    size_t n = picture.size();
    if (settings.geti("blend_" + fam, fam == "vic20")) {
        if (previous.size() != n) previous = picture;
        shown.resize(n);
        for (size_t i = 0; i < n; i++) {
            uint32_t a = picture[i], b = previous[i];
            shown[i] = (((a & 0xFEFEFE) >> 1) + ((b & 0xFEFEFE) >> 1)) | 0xFF000000u;
            previous[i] = a;
        }
        out = shown.data();
    } else previous.clear();
    const MonitorColour& mon = MONITORS[monitorIndex()];
    if (mon.r || mon.g || mon.b) {
        if (out != shown.data()) { shown.assign(picture.begin(), picture.end()); out = shown.data(); }
        for (size_t i = 0; i < n; i++) {
            uint32_t c = shown[i];
            float l = (0.299f * float((c >> 16) & 255) + 0.587f * float((c >> 8) & 255) + 0.114f * float(c & 255)) * 1.25f;
            auto ch = [&](float k) { float v = l * k; return uint32_t(v > 255 ? 255 : v); };
            shown[i] = 0xFF000000u | ch(mon.r) << 16 | ch(mon.g) << 8 | ch(mon.b);
        }
    }
    if (fresh || paused || parallel || framesRun) SDL_UpdateTexture(tex, nullptr, out, w * 4);      // (not the same one twice)

    int area[4] = {0, 0, w, h};
    if (!settings.geti("border", 1)) m->displayArea(area);
    if (area[2] <= 0 || area[3] <= 0 || area[0] + area[2] > w || area[1] + area[3] > h) { area[0] = area[1] = 0; area[2] = w; area[3] = h; }
    SDL_FRect src = {float(area[0]), float(area[1]), float(area[2]), float(area[3])};
    int ww, wh;
    SDL_GetWindowSize(win, &ww, &wh);
    if (top < insetT) top = insetT;
    float availW = float(ww) - insetL - insetR, availH = float(wh) - top - (kbHeight > 0 ? kbHeight : insetB);
    float picW = src.w * float(m->pixelAspect()), picH = src.h;
    SDL_FRect dst;
    bool sharp = false;
    if (scaleMode == 2) dst = {insetL, top, availW, availH};
    else {
        float s = std::min(availW / picW, availH / picH);
        if (scaleMode == 0 && s >= 1) { s = std::floor(s); sharp = true; }
        dst = {std::floor(insetL + (availW - picW * s) * 0.5f), std::floor(top + (availH - picH * s) * 0.5f), std::floor(picW * s), std::floor(picH * s)};
    }
    if (SDL_getenv("KILOBYTE_TEST")) {        // tests: say where the picture goes when that changes
        static SDL_FRect last;
        if (dst.x != last.x || dst.y != last.y || dst.w != last.w || dst.h != last.h) {
            int ow, oh;
            SDL_GetCurrentRenderOutputSize(ren, &ow, &oh);
            float rsx, rsy;
            SDL_GetRenderScale(ren, &rsx, &rsy);
            SDL_Log("picture %.0f,%.0f %.0fx%.0f in %dx%d, top %.0f, keyboard %.0f, output %dx%d, scale %.2f,%.2f, display %.0fx%.0f fb %.2f",
                    dst.x, dst.y, dst.w, dst.h, ww, wh, top, kbHeight, ow, oh, rsx, rsy, ImGui::GetIO().DisplaySize.x,
                    ImGui::GetIO().DisplaySize.y, ImGui::GetIO().DisplayFramebufferScale.x);
            last = dst;
        }
    }
    // (shrunk, as a big picture with the keyboard up in a small window is, sharp
    // scaling drops whole columns, the thin strokes of a letter among them)
    bool smooth = settings.geti("smooth", 0) || curve || dst.w < src.w - 0.5f || dst.h < src.h - 0.5f;
    (void)sharp;
    SDL_SetTextureScaleMode(tex, smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_PIXELART);

    // where the whole frame lands, so that src fills dst
    float sx = dst.w / src.w, sy = dst.h / src.h;
    SDL_FRect full = {dst.x - src.x * sx, dst.y - src.y * sy, float(w) * sx, float(h) * sy};

    // the curved tube: a mesh over the whole frame, each point drawn in toward the middle
    const int MW = 32, MH = 24;
    std::vector<SDL_Vertex> mesh;
    std::vector<int> idx;
    if (curve) {
        float cx = dst.x + dst.w / 2, cy = dst.y + dst.h / 2, hw = dst.w / 2, hh = dst.h / 2, k = 0.07f;
        for (int y = 0; y <= MH; y++)
            for (int x = 0; x <= MW; x++) {
                float px = full.x + full.w * float(x) / MW, py = full.y + full.h * float(y) / MH;
                float nx = (px - cx) / hw, ny = (py - cy) / hh;
                SDL_Vertex v{};
                v.position = {cx + nx / (1 + k * ny * ny) * hw, cy + ny / (1 + k * nx * nx) * hh};
                v.color = {1, 1, 1, 1};
                v.tex_coord = {float(x) / MW, float(y) / MH};
                mesh.push_back(v);
            }
        for (int y = 0; y < MH; y++)
            for (int x = 0; x < MW; x++) {
                int a = y * (MW + 1) + x;
                idx.insert(idx.end(), {a, a + 1, a + MW + 1, a + 1, a + MW + 2, a + MW + 1});
            }
    }
    auto drawMesh = [&](SDL_Texture* t) {
        if (!SDL_RenderGeometry(ren, t, mesh.data(), int(mesh.size()), idx.data(), int(idx.size()))) SDL_Log("geometry: %s", SDL_GetError());
    };

    // (in window points: SDL scales it to picture itself)
    SDL_Rect clip = {int(std::floor(dst.x)), int(std::floor(dst.y)), int(std::ceil(dst.w)), int(std::ceil(dst.h))};
    SDL_SetRenderClipRect(ren, &clip);
    if (curve) drawMesh(tex);
    else SDL_RenderTexture(ren, tex, &src, &dst);

    if (glow) {
        // a small copy, a fifth of the size, added on top smoothed out
        int gw = std::max(1, w / 5), gh = std::max(1, h / 5);
        glowPixels.assign(size_t(gw) * gh, 0);
        for (int y = 0; y < gh; y++)
            for (int x = 0; x < gw; x++) {
                uint32_t r = 0, g = 0, b = 0;
                for (int yy = 0; yy < 5; yy++)
                    for (int xx = 0; xx < 5; xx++) {
                        uint32_t c = out[size_t(y * 5 + yy) * size_t(w) + size_t(x * 5 + xx)];
                        r += (c >> 16) & 255; g += (c >> 8) & 255; b += c & 255;
                    }
                glowPixels[size_t(y) * gw + x] = 0xFF000000u | (r / 25) << 16 | (g / 25) << 8 | (b / 25);
            }
        SDL_UpdateTexture(glowTex, nullptr, glowPixels.data(), gw * 4);
        if (curve) drawMesh(glowTex);
        else SDL_RenderTexture(ren, glowTex, nullptr, &full);
    }

    if (scan) {
        float lineH = dst.h / src.h;
        if (lineH >= 2.5f) {
            if (curve) drawMesh(scanTex);
            else {
                std::vector<SDL_FRect> rows;
                for (int i = 0; i < int(src.h); i++) rows.push_back({dst.x, dst.y + lineH * (float(i) + 0.66f), dst.w, lineH * 0.34f});
                SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(ren, 0, 0, 0, 0x55);
                SDL_RenderFillRects(ren, rows.data(), int(rows.size()));
            }
        }
    }

    if (mask) {
        // red, green and blue stripes multiplied over the picture, about one per device pixel
        float ds = SDL_GetWindowDisplayScale(win);
        if (ds <= 0) ds = 1;
        float stripe = std::max(1.0f, ds * 0.8f) / ds;
        SDL_RenderTextureTiled(ren, maskTex, nullptr, stripe, &dst);
    }

    if (curve) {
        // darker towards the corners, and the corners rounded off
        std::vector<SDL_Vertex> vg;
        std::vector<int> vi;
        float cx = dst.x + dst.w / 2, cy = dst.y + dst.h / 2, radius = std::max(dst.w, dst.h) * 0.75f;
        const int GW = 16, GH = 12;
        for (int y = 0; y <= GH; y++)
            for (int x = 0; x <= GW; x++) {
                float px = dst.x + dst.w * float(x) / GW, py = dst.y + dst.h * float(y) / GH;
                float t = std::sqrt((px - cx) * (px - cx) + (py - cy) * (py - cy)) / radius;
                float a = t <= 0.6f ? 0 : std::min(1.0f, (t - 0.6f) / 0.4f) * float(0x70) / 255;
                SDL_Vertex v{};
                v.position = {px, py};
                v.color = {0, 0, 0, a};
                vg.push_back(v);
            }
        for (int y = 0; y < GH; y++)
            for (int x = 0; x < GW; x++) {
                int a = y * (GW + 1) + x;
                vi.insert(vi.end(), {a, a + 1, a + GW + 1, a + 1, a + GW + 2, a + GW + 1});
            }
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);     // (untextured geometry blends as the drawing colour does)
        SDL_RenderGeometry(ren, nullptr, vg.data(), int(vg.size()), vi.data(), int(vi.size()));
        float r = std::min(dst.w, dst.h) * 0.045f;
        std::vector<SDL_Vertex> cv;
        auto corner = [&](float ox, float oy, float dx, float dy) {      // (ox, oy) the corner, (dx, dy) inwards
            float ccx = ox + dx * r, ccy = oy + dy * r;
            const int N = 8;
            for (int i = 0; i < N; i++) {
                float a0 = float(i) / N * 1.5707963f, a1 = float(i + 1) / N * 1.5707963f;
                SDL_FPoint p0 = {ccx - dx * r * std::cos(a0), ccy - dy * r * std::sin(a0)};
                SDL_FPoint p1 = {ccx - dx * r * std::cos(a1), ccy - dy * r * std::sin(a1)};
                for (SDL_FPoint p : {SDL_FPoint{ox, oy}, p0, p1}) { SDL_Vertex v{}; v.position = p; v.color = {0, 0, 0, 1}; cv.push_back(v); }
            }
        };
        corner(dst.x, dst.y, 1, 1);
        corner(dst.x + dst.w, dst.y, -1, 1);
        corner(dst.x, dst.y + dst.h, 1, -1);
        corner(dst.x + dst.w, dst.y + dst.h, -1, -1);
        SDL_RenderGeometry(ren, nullptr, cv.data(), int(cv.size()), nullptr, 0);
    }
    SDL_SetRenderClipRect(ren, nullptr);
}

int App::monitorIndex() {
    std::string k = settings.get("monitor_" + std::string(prof->family));
    for (int i = 0; i < int(sizeof MONITORS / sizeof MONITORS[0]); i++) if (k == MONITORS[i].key) return i;
    return 0;
}

// ------------------------------------------------------------------ main loop

// Starting failed: say why on the console and, unless it's a test run, in a message box.
static bool fatal(const char* what) {
    std::string msg = std::string(what) + ": " + SDL_GetError();
    SDL_Log("%s", msg.c_str());
    fprintf(stderr, APP_NAME ": %s\n", msg.c_str());
#ifdef KB_CONSOLE
    kbFatal(msg.c_str());
    return false;
#endif
    if (!SDL_getenv("KILOBYTE_TEST")) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, APP_NAME " couldn't start", msg.c_str(), nullptr);
    return false;
}

bool App::init() {
    kbSystemStart();
#ifdef KB_SWITCH
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");      // (this SDL turns it off: the touch controls here work from it)
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2");
#endif
#ifdef KB_VITA
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");      // (the touch controls here work from it)
    SDL_SetHint(SDL_HINT_VITA_ENABLE_BACK_TOUCH, "0");  // (where the fingers rest)
#endif
    SDL_SetAppMetadata(APP_NAME, KILOBYTE_VERSION, APP_ID);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) return fatal("SDL_Init");
    kbStartLog("SDL started");
#ifndef KB_CONSOLE
    const char* pref = SDL_GetPrefPath(APP_NAME, APP_NAME);
    prefDir = pref ? pref : "./";
#endif
#ifdef KB_SWITCH
    prefDir = "sdmc:/switch/" APP_NAME "/";             // wherever the .nro itself is
    SDL_CreateDirectory(prefDir.c_str());
#endif
#ifdef KB_VITA
    prefDir = "ux0:/data/" APP_NAME "/";
#endif
    userRomDir = prefDir + "roms/";
#ifdef KB_IOS
    // where people can put ROMs from the Files app
    if (const char* d = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS)) userRomDir = std::string(d) + "ROMs/";
#endif
    SDL_CreateDirectory(userRomDir.c_str());
    const char* base = SDL_GetBasePath();
    bundleDir = base ? base : "./";
    settings.path = prefDir + "settings.ini";
    settings.load();
    loadPhonebook();
    modemOn = settings.geti("modem", 0);
    std::stringstream rs(settings.get("recent"));
    for (std::string r; std::getline(rs, r, '\x1f');) if (!r.empty()) recent.push_back(r);

    float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if (scale <= 0) scale = 1;
#ifdef KB_IOS
    scale = 1.4f;  // fingers, not a mouse pointer (sizes are in points)
#endif
#ifdef KB_SWITCH
    // the whole screen: 720p in the hand, 1080p in the dock (SDL changes it between them)
    scale = kbDocked() ? 2.4f : 1.6f;
    win = SDL_CreateWindow(APP_NAME, kbDocked() ? 1920 : 1280, kbDocked() ? 1080 : 720, SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL);
#elif defined(KB_VITA)
    scale = 1.25f;                                      // a 5" screen of 960 x 544
    win = SDL_CreateWindow(APP_NAME, 960, 544, 0);
#else
    int winW = int(960 * scale), winH = int(760 * scale);
#ifdef __HAIKU__
    // its windows are put with the title tab off the top if they're nearly as tall as the screen
    SDL_Rect room;
    if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &room)) { winW = std::min(winW, room.w - 40); winH = std::min(winH, room.h - 90); }
#endif
    win = SDL_CreateWindow(APP_NAME, winW, winH, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
#endif
    if (!win) return fatal("SDL_CreateWindow");
    kbStartLog("window made");
    if (const char* ws = SDL_getenv("KILOBYTE_WINDOW")) {     // tests: a window of this size in points ("756x1158")
        int tw = 0, th = 0;
        if (sscanf(ws, "%dx%d", &tw, &th) == 2 && tw > 0 && th > 0) SDL_SetWindowSize(win, tw, th);
    }
#ifndef __APPLE__
    // (a Mac takes the app's icon from the bundle)
    if (SDL_Surface* icon = SDL_CreateSurfaceFrom(64, 64, SDL_PIXELFORMAT_RGBA32, const_cast<uint8_t*>(ICON64), 64 * 4)) {
        SDL_SetWindowIcon(win, icon);
        SDL_DestroySurface(icon);
    }
#endif
    ren = SDL_CreateRenderer(win, nullptr);
    if (!ren) return fatal("SDL_CreateRenderer");
    kbStartLog("graphics started");
    SDL_SetRenderVSync(ren, 1);

    SDL_AudioSpec spec = {SDL_AUDIO_S16, 1, Machine::SAMPLE_RATE};
    audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (audio) SDL_ResumeAudioStreamDevice(audio);
    else SDL_Log("No sound: %s", SDL_GetError());
    kbStartLog("sound started");

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    applyLook(settings.geti("appLook", APP_FIRST_LOOK));
    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;
    // DejaVu Sans: the keyboards' arrows, £ and the like (the built-in font is ASCII only)
    std::string fontPath = bundleDir + "fonts/DejaVuSans.ttf";
    if (SDL_GetPathInfo(fontPath.c_str(), nullptr)) io.Fonts->AddFontFromFileTTF(fontPath.c_str(), 15.0f);
    {
        int ww, wh, pw, ph;
        SDL_GetWindowSize(win, &ww, &wh);
        SDL_GetWindowSizeInPixels(win, &pw, &ph);
        updateInsets();
        SDL_Log(APP_NAME " %s: window %dx%d (%dx%d pixels), safe insets %.0f %.0f %.0f %.0f, renderer %s, keyboard %d",
                KILOBYTE_VERSION, ww, wh, pw, ph, insetL, insetT, insetR, insetB, SDL_GetRendererName(ren), int(SDL_HasKeyboard()));
    }
    library.ren = ren;
    library.win = win;
    library.prefDir = prefDir;
    LiveDisc::setLogFile(prefDir + "greaseweazle.log");       // what the real disc drive did, for finding faults
    library.openGame = [this](const std::string& p) { openPath(p); };
    library.openOther = [this] { showGames = false; showOpenDialog(); };
    library.toast = [this](const std::string& t) { toast(t); };
    library.folderFor = [this](const std::string& fam) {
        const GenProfile* p = findProfile(fam);
        std::string def = documentsDir(p ? p->familyName : fam);
#ifdef KB_IOS
        return def;     // Kilobyte's own folder in the Files app
#else
        return settings.get("games_" + fam, def);
#endif
    };
    library.setFolder = [this](const std::string& fam, const std::string& f) { settings.set("games_" + fam, f); };
    kbStartLog("copying the included discs, the first time");
    installIncludedDiscs();
    library.geti = [this](const std::string& k, int d) { return settings.geti(k, d); };
    library.seti = [this](const std::string& k, int v) { settings.seti(k, v); };
    ImGui_ImplSDL3_InitForSDLRenderer(win, ren);
    ImGui_ImplSDLRenderer3_Init(ren);
    if (kbPadUi()) {
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);     // (padNavigate gives it the controller)
        if (!settings.geti("padHint", 0)) { settings.seti("padHint", 1); toast("Press " PAD_MENU " for the menu and " PAD_KEYS " for the keyboard"); }
    }
    uiScale = scale;

#ifdef KB_MACOS
    macInstallMenus([this] { return buildMenus(); }, [this] { showAbout = true; }, [this] { openLicences(); }, [this] { quit = true; });
#endif
    const GenProfile* p = findProfile(settings.get("family", APP_FIRST_FAMILY));
    if (!p) p = findProfile(APP_FIRST_FAMILY);
    kbStartLog("starting the computer");
    switchTo(p, settings.geti("model_" + std::string(p->family), defaultModel(p)));
    kbStartLog("ready");
    return true;
}

// For automated checks (KILOBYTE_TEST="frames;text;shot.bmp"): after the
// given number of display frames, type the text ('|' is Return), then a
// second wait, a screenshot and quit.
struct TestScript {
    int at = -1, frame = 0;
    std::string text, shot, menu;
    size_t typed = 0;
    bool keyDown = false;
};
static TestScript testScript() {
    TestScript t;
    const char* s = SDL_getenv("KILOBYTE_TEST");
    if (!s) return t;
    std::stringstream ss(s);
    std::string a;
    std::getline(ss, a, ';'); t.at = atoi(a.c_str());
    std::getline(ss, t.text, ';');
    std::getline(ss, t.shot, ';');
    std::getline(ss, t.menu, ';');      // menu items to choose first: "File/Hard disk (C:)/New Hard Disk/20 MB with FreeDOS", several joined with '+'
    return t;
}
static void pushKey(char c, bool down) {
    SDL_Event e{};
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.down = down;
    char l = char(tolower(uint8_t(c)));
    if (c == '|') { e.key.key = SDLK_RETURN; e.key.scancode = SDL_SCANCODE_RETURN; }
    else if (c == ' ') { e.key.key = SDLK_SPACE; e.key.scancode = SDL_SCANCODE_SPACE; }
    else if (l >= 'a' && l <= 'z') { e.key.key = SDL_Keycode(l); e.key.scancode = SDL_Scancode(SDL_SCANCODE_A + (l - 'a')); }
    else if (c >= '1' && c <= '9') { e.key.key = SDL_Keycode(c); e.key.scancode = SDL_Scancode(SDL_SCANCODE_1 + (c - '1')); }
    else if (c == '0') { e.key.key = SDLK_0; e.key.scancode = SDL_SCANCODE_0; }
    else if (c == '.') { e.key.key = SDLK_PERIOD; e.key.scancode = SDL_SCANCODE_PERIOD; }
    else if (c == '\'') { e.key.key = SDLK_APOSTROPHE; e.key.scancode = SDL_SCANCODE_APOSTROPHE; }      // (the BBC's : by place)
    else if (c == '!') { e.key.key = SDLK_F1; e.key.scancode = SDL_SCANCODE_F1; }        // tests: F1
    else if (c == '^') { e.key.key = SDLK_F9; e.key.scancode = SDL_SCANCODE_F9; }        // tests: F9
    else if (c == '~') { e.key.key = SDLK_ESCAPE; e.key.scancode = SDL_SCANCODE_ESCAPE; } // tests: Escape
    else return;
    SDL_PushEvent(&e);
}

// Tests: a pretend controller, pressing "frame:button[:frames held],..." from KILOBYTE_PAD.
static void testPad(int frame) {
    static const char* script = SDL_getenv("KILOBYTE_PAD");
    static SDL_Joystick* joy = nullptr;
    if (!script) return;
    if (!joy) {
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD; d.naxes = SDL_GAMEPAD_AXIS_COUNT; d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT; d.name = "Test pad";
        joy = SDL_OpenJoystick(SDL_AttachVirtualJoystick(&d));
        if (!joy) { SDL_Log("test: no pad: %s", SDL_GetError()); script = nullptr; return; }
    }
    std::stringstream ss(script);
    std::string one;
    while (std::getline(ss, one, ',')) {
        std::stringstream os(one);
        std::string f, b, n;
        std::getline(os, f, ':'); std::getline(os, b, ':'); std::getline(os, n, ':');
        int at = atoi(f.c_str()), len = n.empty() ? 4 : atoi(n.c_str());
        SDL_GamepadButton button = SDL_GetGamepadButtonFromString(b.c_str());
        if (button == SDL_GAMEPAD_BUTTON_INVALID) continue;
        if (frame == at || frame == at + len) SDL_SetJoystickVirtualButton(joy, button, frame == at);
    }
}

#ifdef KB_CONSOLE
// In the log every ten seconds: how fast the computer runs, and how long a
// frame of it takes to emulate (20 ms is all there is) and one to draw.
void App::logSpeed() {
    static uint64_t from = 0, last = 0;
    static int shownFrames = 0;
    uint64_t now = SDL_GetTicksNS();
    shownFrames++;
    static int late = 0;                    // pictures that came more than two of the screen's refreshes after the one before
    static int pauses = 0;                  // ...and much more
    static double worst = 0;
    if (!from) { from = now; speedFrames = 0; speedNs = 0; shownFrames = 0; late = pauses = 0; worst = 0; last = now; }
    double gap = double(now - last) / 1e6;
    if (gap > 36) late++;
    if (gap > 150) pauses++;
    worst = std::max(worst, gap);
    last = now;
    if (last - from < 10000000000ull) return;
    double s = double(now - from) / 1e9;
    char b[200];
    if (m && speedFrames) {
        SDL_snprintf(b, sizeof b, "speed: %.0f%%, %.1f ms a frame; %.0f pictures a second, %d late, %d pauses (worst %.0f ms); model %s %d%s%s%s%s", speedFrames / s / m->frameRate() * 100,
                     double(speedNs) / 1e6 / speedFrames, shownFrames / s, late, pauses, worst, prof->family, model, m->getOption(OPT_SECOND_PROCESSOR) > 0 ? ", second processor" : "", m->getOption(OPT_TELETEXT) > 0 ? ", teletext" : "", station() ? ", econet" : "", keyboardShown() ? ", keyboard" : "");
        kbStartLog(b);
    }
    from = 0;
}
#endif

// The computer emulated by a second processor, while this one draws. Only then:
// menus, keys and all else that touches the computer happen with the helper
// waiting. For the Vita, where a frame of a BBC takes most of the time there is.
void App::startHelper() {
#ifdef KB_VITA
    parallel = true;
#endif
    if (SDL_getenv("KILOBYTE_PARALLEL")) parallel = true;           // tests
    if (!parallel) return;
    helperGo = SDL_CreateSemaphore(0);
    helperDone = SDL_CreateSemaphore(0);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, reinterpret_cast<void*>(+[](void* a) -> int {
        App* app = static_cast<App*>(a);
        kbHelperProcessor(1);
        for (;;) {
            SDL_WaitSemaphore(app->helperGo);
            if (app->helperQuit) return 0;
            app->runFrames();
            SDL_SignalSemaphore(app->helperDone);
        }
    }));
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, this);
    SDL_SetStringProperty(props, SDL_PROP_THREAD_CREATE_NAME_STRING, "computer");
    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 2 * 1024 * 1024);
    helper = helperGo && helperDone ? SDL_CreateThreadWithProperties(props) : nullptr;
    SDL_DestroyProperties(props);
    if (!helper) parallel = false;
#ifdef KB_CONSOLE
    kbStartLog(helper ? "the computer has a processor to itself" : "one processor for everything");
#endif
}
void App::stopHelper() {
    if (!helper) return;
    helperQuit = true;
    SDL_SignalSemaphore(helperGo);
    SDL_WaitThread(helper, nullptr);
    helper = nullptr;
    parallel = false;
}

void App::run() {
    TestScript test = testScript();
    startHelper();
    while (!quit) {
        if (test.at >= 0) {
            test.frame++;
            int t0 = test.at, per = 6;
            if (const char* fk = SDL_getenv("KILOBYTE_F1")) {          // tests: F1 pressed at that frame (the QL's start-up screen)
                int f = atoi(fk);
                if (test.frame == f || test.frame == f + 8) pushKey('!', test.frame == f);
            }
            if (const char* click = SDL_getenv("KILOBYTE_CLICK")) {     // "x,y[,frame]": a click there (at frame 100 unless given)
                float cx = float(atof(click)), cy = float(atof(strchr(click, ',') + 1));
                const char* third = strchr(strchr(click, ',') + 1, ',');
                int cf = third ? atoi(third + 1) : 100;
                if (test.frame == cf || test.frame == cf + 10) {
                    SDL_Event e{};
                    e.type = SDL_EVENT_MOUSE_MOTION; e.motion.x = cx; e.motion.y = cy; e.motion.windowID = SDL_GetWindowID(win);
                    SDL_PushEvent(&e);
                    e = SDL_Event{};
                    e.type = test.frame == cf ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                    e.button.button = SDL_BUTTON_LEFT; e.button.down = test.frame == cf; e.button.x = cx; e.button.y = cy;
                    e.button.windowID = SDL_GetWindowID(win);
                    SDL_PushEvent(&e);
                }
            }
            if (const char* mouse = SDL_getenv("KILOBYTE_MOUSE")) {     // "frame:dx,dy/frame:L/frame:R/...": moves and taps of a captured mouse
                for (const char* q = mouse; q; q = strchr(q, '/') ? strchr(q, '/') + 1 : nullptr) {
                    const char* c = strchr(q, ':');
                    if (!c || atoi(q) != test.frame) continue;
                    SDL_Event e{};
                    e.common.timestamp = SDL_GetTicksNS();
                    if (c[1] == 'L' || c[1] == 'R') {
                        e.button.windowID = SDL_GetWindowID(win);
                        e.button.button = c[1] == 'L' ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT;
                        for (bool down : {true, false}) { e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP; e.button.down = down; SDL_PushEvent(&e); }
                    } else {
                        e.type = SDL_EVENT_MOUSE_MOTION; e.motion.windowID = SDL_GetWindowID(win);
                        e.motion.xrel = float(atof(c + 1)); e.motion.yrel = strchr(c, ',') ? float(atof(strchr(c, ',') + 1)) : 0;
                        SDL_PushEvent(&e);
                    }
                }
            }
            if (const char* drag = SDL_getenv("KILOBYTE_DRAG")) {       // "x,y,x2,y2,frame,frames[/...]": a finger drags from there to there
                for (const char* d = drag; d; d = strchr(d, '/') ? strchr(d, '/') + 1 : nullptr) {
                    float x1, y1, x2, y2;
                    int from, len;
                    if (sscanf(d, "%f,%f,%f,%f,%d,%d", &x1, &y1, &x2, &y2, &from, &len) != 6 || test.frame < from || test.frame > from + len) continue;
                    float k = float(test.frame - from) / float(len);
                    SDL_Event e{};
                    e.type = SDL_EVENT_MOUSE_MOTION; e.motion.which = SDL_TOUCH_MOUSEID; e.motion.windowID = SDL_GetWindowID(win);
                    e.motion.x = x1 + (x2 - x1) * k; e.motion.y = y1 + (y2 - y1) * k;
                    SDL_PushEvent(&e);
                    if (test.frame != from && test.frame != from + len) continue;
                    float x = e.motion.x, y = e.motion.y;
                    e = SDL_Event{};
                    e.type = test.frame == from ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                    e.button.which = SDL_TOUCH_MOUSEID; e.button.windowID = SDL_GetWindowID(win);
                    e.button.button = SDL_BUTTON_LEFT; e.button.down = test.frame == from; e.button.x = x; e.button.y = y;
                    SDL_PushEvent(&e);
                }
            }
            if (test.frame == (SDL_getenv("KILOBYTE_MENU_AT") ? atoi(SDL_getenv("KILOBYTE_MENU_AT")) : 30) && !test.menu.empty()) {
                if (SDL_getenv("KILOBYTE_MENUCHECK")) {      // tests: items with the same name in one menu
                    std::function<void(const std::vector<MenuNode>&, const std::string&)> check = [&](const std::vector<MenuNode>& level, const std::string& where) {
                        std::set<std::string> seen;
                        for (auto& n : level) {
                            if (n.label.empty()) continue;
                            if (!seen.insert(n.label).second) SDL_Log("test: twice in %s: %s", where.c_str(), n.label.c_str());
                            check(n.children, where + "/" + n.label);
                        }
                    };
                    check(buildMenus(), "");
                }
                // several items, one after another, joined with '+'
                std::stringstream items(test.menu);
                std::string item;
                while (std::getline(items, item, '+')) {
                    std::vector<MenuNode> nodes = buildMenus();
                    const MenuNode* found = nullptr;
                    const std::vector<MenuNode>* level = &nodes;
                    for (std::string left = item; !left.empty();) {       // (a name can have a / of its own)
                        found = nullptr;
                        for (auto& n : *level) if (!n.label.empty() && (left == n.label || left.compare(0, n.label.size() + 1, n.label + "/") == 0)) found = &n;
                        if (!found) break;
                        left.erase(0, found->label.size() + 1);
                        level = &found->children;
                    }
                    if (found && found->action) found->action(); else SDL_Log("test: no menu item %s", item.c_str());
                }
            }
            if (const char* put = SDL_getenv("KILOBYTE_INSERT"); put && m && test.frame == atoi(put) && strchr(put, ':')) insertMedia(strchr(put, ':') + 1);   // "frame:file"
            if (test.frame == 40 && SDL_getenv("KILOBYTE_DRIVE1") && m) insertInDrive(1, SDL_getenv("KILOBYTE_DRIVE1"));   // a file in drive B / DF1:
            if (test.frame == t0 && !test.text.empty() && test.text[0] == '@') {   // "@text": typed by the typist
                std::string t = test.text.substr(1);
                for (auto& c : t) if (c == '|') c = '\n'; else if (c == '`') c = ';';   // ';' would end the field
                startTyping(t);
                test.typed = test.text.size();
            }
            if (test.frame >= t0 && test.typed < test.text.size() && (test.frame - t0) % per == 0) {
                pushKey(test.text[test.typed], !test.keyDown);
                if (test.keyDown) test.typed++;
                test.keyDown = !test.keyDown;
            }
            if (test.typed >= test.text.size() && test.frame >= t0 + int(test.text.size()) * per * 2 + t0) {
                if (SDL_Surface* sfc = SDL_RenderReadPixels(ren, nullptr)) {
                    // no alpha channel: the App Store turns down screenshots that have one
                    if (SDL_Surface* rgb = SDL_ConvertSurface(sfc, SDL_PIXELFORMAT_RGB24)) { SDL_SaveBMP(rgb, test.shot.c_str()); SDL_DestroySurface(rgb); }
                    SDL_DestroySurface(sfc);
                }
                if (const char* raw = SDL_getenv("KILOBYTE_RAWSHOT"); raw && m && !pixels.empty()) {
                    // the computer's own picture, border trimmed as the View setting has it, and its pixel aspect
                    int area[4] = {0, 0, m->width(), m->height()};
                    if (!settings.geti("border", 1)) m->displayArea(area);
                    if (area[2] <= 0 || area[3] <= 0) { area[0] = area[1] = 0; area[2] = m->width(); area[3] = m->height(); }
                    if (SDL_Surface* sfc = SDL_CreateSurfaceFrom(m->width(), m->height(), SDL_PIXELFORMAT_ARGB8888, pixels.data(), m->width() * 4)) {
                        SDL_Surface* part = SDL_CreateSurface(area[2], area[3], SDL_PIXELFORMAT_ARGB8888);
                        SDL_Rect r = {area[0], area[1], area[2], area[3]};
                        SDL_BlitSurface(sfc, &r, part, nullptr);
                        SDL_SaveBMP(part, raw);
                        SDL_DestroySurface(part);
                        SDL_DestroySurface(sfc);
                    }
                    printf("aspect %g\n", m->pixelAspect());
                }
                if (const char* po = SDL_getenv("KILOBYTE_PRINTOUT"); po && m) {     // the printout, as text and PDF
                    std::string t = m->printer.text();
                    writeFileAtomic(std::string(po) + ".txt", Bytes(t.begin(), t.end()));
                    writeFileAtomic(std::string(po) + ".pdf", m->printer.pdf());
                }
                quit = true;
            }
        }
        if (test.at >= 0) testPad(test.frame);
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (touchUi() && sheetGesture(e)) continue;
            ImGui_ImplSDL3_ProcessEvent(&e);
#ifdef KB_CONSOLE
            // (where the finger is, whatever becomes of the mouse movement made from it)
            if (e.type == SDL_EVENT_FINGER_MOTION && ImGui::GetIO().MouseDown[0] && SDL_GetTouchDeviceType(e.tfinger.touchID) == SDL_TOUCH_DEVICE_DIRECT) {
                int fw = 0, fh = 0;
                SDL_GetWindowSize(win, &fw, &fh);
                ImGui::GetIO().AddMousePosEvent(e.tfinger.x * float(fw), e.tfinger.y * float(fh));
            }
#endif
            handleEvent(e);
        }
        for (auto& [purpose, path] : dialogs.take()) {
            if (purpose == DLG_OPEN) {
                std::string dir = path.substr(0, path.find_last_of("/\\") + 1);
                settings.set("openDir", dir);
                openPath(path);
            } else if (purpose == DLG_INSERT && m) {
                settings.set("openDir", path.substr(0, path.find_last_of("/\\") + 1));
                insertMedia(path);
            } else if (purpose == DLG_ECONET_ZIP) {
                installEconetZip(path);
            } else if (purpose == DLG_SIDEWAYS && m) {
                addSidewaysRom(path);
            } else if (purpose > DLG_DRIVE && purpose < DLG_DRIVE + 4 && m) {
                insertInDrive(purpose - DLG_DRIVE, path);
            } else if (purpose == DLG_HD && m) {
                if (attachHardDisk(path, true)) toast(baseName(path) + " is the hard disk" + (m->getOption(OPT_HD_UNREADABLE) > 0 ? ": " + hdHint() : ""));
            } else if (purpose == DLG_MDFS_ROM) {
                Bytes b;
                if (readFile(path, b) && writeFileAtomic(userRomDir + "sj-mdfs103.rom", b)) { toast("MDFS boot ROM installed"); mdfsRunningKey = "-"; applyEconet(); }
            } else if (purpose == DLG_MDFS_DISC) {
                settings.set("mdfsDisc", path); mdfsRunningKey = "-"; applyEconet();
            } else if (purpose == DLG_MDFS_HD) {
                settings.set("mdfsHd", path); applyEconet();
            } else if (purpose == DLG_ENET_HD) {
                settings.set("enetDisk", path); applyEconet();
            } else if (purpose == DLG_CD && m) {
                insertCd(path);
            } else if (purpose == DLG_LASERDISC && m) {
                std::string err;
                if (m->laserDiscInsert(path, err)) { settings.set("lvDisc", path); toast("LaserDisc: " + m->laserDiscStatus()); }
                else toast(err);
            } else if (purpose == DLG_ROM && !pendingRomName.empty()) {
                Bytes b;
                if (readFile(path, b) && writeFileAtomic(userRomDir + pendingRomName, b)) { toast("Using your " + pendingRomName); restart(); }
                else toast("Couldn't use " + baseName(path));
            }
        }
        if (SDL_GetWindowFlags(win) & SDL_WINDOW_MINIMIZED) { SDL_Delay(10); lastTick = 0; continue; }
        if (!parallel) { framesRun = 0; runFrames(); }
        writeBackDisk(false);
        copyRealDisk();
        writeBackTape(false);
        if (SDL_GetTicks() - lastHdFlush > 5000) { lastHdFlush = SDL_GetTicks(); flushHardDisk(); }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        if (kbPadUi()) {
            float k = screenScale();
            if (std::fabs(k - uiScale) > 0.01f) setUiScale(k);         // into or out of the dock
            padNavigate();
        }
        updateInsets();
        kbRunMainThreadWork();     // downloads finished, box art matched
        if (settings.geti("bbcTeletext", 0) && SDL_GetTicks() >= ttxNext && std::string(prof->family) == "bbc") {
            ttxNext = SDL_GetTicks() + 10 * 60 * 1000;
            ttxRefresh();
        }
        ImGui::NewFrame();
        bool fs = !KB_TOUCH && (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN);
        if (fs && !mouseCaptured && SDL_GetTicks() > mouseMovedAt + 3000) ImGui::SetMouseCursor(ImGuiMouseCursor_None);
        if (padQuits) {                 // Select and Start held together for a second
            const bool both = pad && SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK) && SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START);
            if (!both) padQuitAt = 0;
            else if (!padQuitAt) padQuitAt = SDL_GetTicks() + 1000;
            else if (SDL_GetTicks() >= padQuitAt) quit = true;
        }
        // in full screen the menu bar appears when the mouse is at the top
        float mx, my;
        SDL_GetMouseState(&mx, &my);
        float top = 0;
#ifndef KB_MACOS
        bool menu = !fs || (!mouseCaptured && my < 40) || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
        if (touchUi()) top = insetT;
        else if (menu) { drawMenu(); top = fs ? 0 : insetT + ImGui::GetFrameHeight(); }
#else
        (void)fs; (void)my;
#endif
        drawKeyboard(top);
        if (touchUi()) { drawSwitchRow(); drawSheet(); } else drawToolbar();
        drawWindows();
        filebrowser::draw();
        ImGui::Render();
        ImGuiIO& io = ImGui::GetIO();
        if (parallel) {                     // the next frame, while this picture is drawn and waits its turn
            if (front.size() != pixels.size()) front = pixels;
            std::swap(front, pixels);
            framesRun = 0;
            SDL_SignalSemaphore(helperGo);
        }
        SDL_SetRenderScale(ren, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        drawScreen(top);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), ren);
        SDL_RenderPresent(ren);
        if (parallel) {
            SDL_WaitSemaphore(helperDone);
            // A computer that needs most of a refresh for a frame would often
            // just miss the next one, and waste the wait for the one after:
            // its pictures are shown as they're ready instead.
            bool step = paused || !m || frameNs < (inStep ? 13e6 : 11e6);
            if (step != inStep) { inStep = step; SDL_SetRenderVSync(ren, step ? 1 : 0); }
            if (!inStep && !framesRun) SDL_Delay(2);
            if (!framesRun) std::swap(front, pixels);       // (none was due: that's still the latest)
        }
        if (int n = ImGui::GetFrameCount(); n == 1 || n == 60) kbStartLog(n == 1 ? "first picture shown" : "60 pictures shown");
#ifdef KB_CONSOLE
        logSpeed();
#endif
    }
    stopHelper();
}

void App::shutdown() {
    modem.hangUp();                 // (its thread ends with the call)
    writeBackDisk(true);
    saveSession();
    writeBackTape(true);
    netsvc::enetStop();
    netsvc::mdfsStop();
    netsvc::econetServe("");
    netsvc::aun(0, 0, 0, "");
    flushHardDisk();
    delete m;
    m = nullptr;
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    if (pad) SDL_CloseGamepad(pad);
    if (audio) SDL_DestroyAudioStream(audio);
    if (tex) SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    kbSystemEnd();
}

}  // namespace

int main(int argc, char** argv) {
    static App app;                     // (static: it's large for the Switch's stack)
    if (!app.init()) { kbSystemEnd(); return 1; }
    app.launch(argc, argv);
    app.run();
    app.shutdown();
    return 0;
}

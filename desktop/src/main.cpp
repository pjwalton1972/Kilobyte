// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Kilobyte for desktop computers: the same emulated machines as the Android
// app, in an SDL3 window with a Dear ImGui menu bar.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include "core/factory.h"
#include "core/machine.h"
#include "core/media.h"
#include "core/netservices.h"
#include "machines/max80/max80.h"
#include "machines/pet/pet.h"
#include "detect.h"
#include "gen/icon_gen.h"
#include "harddisk.h"
#include "keymap.h"
#include "menu.h"
#include "modem.h"
#include "profiles.h"
#include "zipread.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <functional>
#include <cstdio>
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

const std::set<std::string> WRITABLE_DISKS = {"adl", "dsk", "vdk", "d64", "d80", "d82", "40t", "atd", "ssd", "dsd", "do", "po", "woz",
    "atr", "img", "ima", "vfd", "flp", "st", "image", "dc42", "diskcopy", "dc", "adf", "imd", "2mg", "2img", "trd", "mdv", "mdr"};
const std::set<std::string> TAPE_TYPES = {"tap", "tzx", "pzx", "csw", "cdt", "cas", "uef", "atm", "p", "81", "p81", "t64"};
// What a ZIP can hold to swap between (disks, tapes, cartridges)
const std::set<std::string> MEDIA = {"adl", "tap", "tzx", "cdt", "dsk", "prg", "t64", "d64", "nib", "g64", "ssd", "dsd", "uef", "atm", "40t",
    "atd", "do", "po", "woz", "atr", "cas", "img", "ima", "vfd", "flp", "st", "msa", "image", "dc42", "diskcopy", "dc", "adf", "adz", "dms",
    "imd", "dmk", "2mg", "2img", "hdv", "d80", "d82", "td0", "pzx", "csw", "trd", "scl", "mdv", "mdr"};
const std::set<std::string> HARD_DISKS = {"hdd", "vhd", "hdf", "hda", "hd"};

// The app's own shortcuts: Cmd on a Mac, Ctrl+Shift elsewhere (plain Ctrl
// belongs to the emulated keyboard).
#ifdef __APPLE__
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
    if (!SDL_RenamePath(tmp.c_str(), path.c_str())) { SDL_RemovePath(tmp.c_str()); return false; }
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
enum { DLG_OPEN = 1, DLG_ROM = 2, DLG_HD = 3, DLG_CD = 4, DLG_MDFS_ROM = 5, DLG_MDFS_DISC = 6, DLG_MDFS_HD = 7, DLG_ENET_HD = 8, DLG_DRIVE = 20 /* + drive number */ };

class App {
public:
    bool init();
    void run();
    void shutdown();
    void openPath(const std::string& path);

private:
    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    SDL_Texture* tex = nullptr;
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
    void newDiskInDrive(int d);
    std::string driveName(int d);
    void ejectDrive(int d);
    void newBlankTape();
    void insertNewDisk(const std::string& ext, const std::function<Bytes(int)>& make, const std::string& message, bool eject = true);
    void showDiskContents();
    void swapMedia(size_t i);

    // input
    std::map<SDL_Scancode, std::vector<int>> held;
    uint8_t joyBits = 0;
    std::vector<int> joyKeysDown;
    bool mouseCaptured = false;
    float mouseDx = 0, mouseDy = 0;
    int mouseButtons = 0;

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
    void startMdfs(bool utility);
    void newEnetDisk(int mb, const std::string& pass);
    void newMdfsHd(int mb);
    void pickFile(int purpose, const char* title = nullptr);
    std::vector<MenuNode> econetMenu();

    // UI
    bool showRoms = false, showAbout = false, showLicences = false, showMissing = false, showMenu = true;
    std::vector<std::string> missing;
    std::string licenceText, toastText;
    uint64_t toastUntil = 0;
    std::string pendingRomName;
    DialogResult dialogs;

    void toast(const std::string& s) { toastText = s; toastUntil = SDL_GetTicks() + 3500; }
    Bytes romFile(const std::string& name, bool& found);
    Bytes romsFor(const GenProfile* p);
    void switchTo(const GenProfile* p, int mdl);
    void restart() { if (prof) { const GenProfile* p = prof; prof = nullptr; switchTo(p, model); } }
    void applyOptions();
    void openData(const std::string& name, const Bytes& data, const std::string& sourcePath);
    void writeBackDisk(bool force);
    void flushHardDisk();
    bool hdWhole = false;               // the machine holds the whole disk (written back with takeHardDisk)
    uint64_t lastHdFlush = 0;
    std::string documentsDir(const std::string& sub);
    bool attachHardDisk(const std::string& path, bool reset);
    void attachRememberedMedia();
    void removeHardDisk();
    void newHardDisk(const HardDiskNew& n);
    bool insertCd(const std::string& path);
    Bytes asset(const std::string& name) { bool f; Bytes b = romFile(name, f); return f ? b : Bytes(); }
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
Bytes App::romFile(const std::string& name, bool& found) {
    Bytes b;
    found = true;
    if (readFile(userRomDir + name, b)) return b;
    if (readFile(bundleDir + "roms/" + name, b)) return b;
    if (const char* f = freeRom(name)) {
        if (readFile(userRomDir + f, b) || readFile(bundleDir + "roms/" + f, b)) return b;
    }
    found = false;
    return Bytes(size_t(romSize(name)), 0);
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
}

void App::switchTo(const GenProfile* p, int mdl) {
    if (!findModel(p, mdl)) mdl = defaultModel(p);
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
        flushHardDisk();
        delete m;
        m = createMachine(p->nativeId, romsFor(p));
        prof = p;
        hardDiskPath.clear();
        hdWhole = false;
        settings.set("family", p->family);
        applyOptions();
        if (!missing.empty()) showMissing = true;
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
    m->setOption(OPT_MODEL, mdl);
    if (fresh) attachRememberedMedia();
    if (std::string(p->family) == "max80" && !m->getOption(OPT_DISK_LOADED)) {
        // its boot ROM has no font of its own: the screen stays blank until a disk boots
        toast("The MAX-80 starts from a floppy: File > Open... an .IMD or .DMK disk (LDOS, CP/M...)");
        toastUntil = SDL_GetTicks() + 10000;
    }
    settings.seti("model_" + std::string(p->family), mdl);
    std::string title = std::string("Kilobyte - ") + findModel(p, mdl)->name;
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
void App::newBlankTape() {
    writeBackTape(true);
    m->tapeEject();
    tapePath.clear();
    lastTape.clear();
    toast("Blank tape in: SAVE now makes a new tape file");
}

// A new disk (or cartridge) file, BlankN.ext in this computer's Documents
// folder, put in the drive and written back as it's used.
void App::insertNewDisk(const std::string& ext, const std::function<Bytes(int)>& make, const std::string& message, bool eject) {
    std::string dir = documentsDir(prof->familyName), path;
    int n = 1;
    for (;; n++) { path = dir + "Blank" + std::to_string(n) + "." + ext; if (!SDL_GetPathInfo(path.c_str(), nullptr)) break; }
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

// Drive B and on: a disk file put in, written back where it came from.
void App::insertInDrive(int d, const std::string& path) {
    Bytes data;
    if (!readFile(path, data)) { toast("Couldn't read " + baseName(path)); return; }
    writeBackDisk(true);
    std::string err;
    if (!m->driveLoad(d, data.data(), data.size(), extOf(path), err)) { toast(err.empty() ? "Couldn't use " + baseName(path) : err); return; }
    drivePath[d] = WRITABLE_DISKS.count(extOf(path)) ? path : "";
    driveLast[d] = std::move(data);
    toast(baseName(path) + " is in " + driveName(d));
}

std::string App::driveName(int d) {
    if (std::string(prof->family) == "amiga") return "DF" + std::to_string(d) + ":";
    return std::string("drive ") + char('A' + d);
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
    if (!ok) { toast("Kilobyte can't read the directory of this kind of disk"); return; }
    if (c.entries.empty()) { toast("The disk " + c.title + (c.title.empty() ? "" : " ") + "is empty"); return; }
    catalog = std::move(c);
    showCatalog = true;
}

// Put another disk or tape from the same ZIP in.
void App::swapMedia(size_t i) {
    if (i >= mediaSet.size()) return;
    auto& [name, data] = mediaSet[i];
    std::string ext = extOf(name);
    const char* fam = detectFamily(ext, data, prof->family);
    if (!fam || std::string(fam) != prof->family) { toast(name + " is for a different computer"); return; }
    writeBackDisk(true);
    writeBackTape(true);
    diskPath.clear();
    std::string err;
    if (!m->load(data.data(), data.size(), ext, false, err)) { toast(err.empty() ? "Couldn't load " + name : err); return; }
    if (TAPE_TYPES.count(ext)) { tapePath.clear(); lastTape.clear(); }
    else loadedDisk = data;
    toast("Inserted " + name);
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
std::string App::documentsDir(const std::string& sub) {
    const char* d = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
    std::string dir = std::string(d ? d : prefDir.c_str()) + "Kilobyte/" + sub + "/";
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
    settings.set("hd_" + std::string(prof->family), path);
    if (reset) m->reset();
    return true;
}

void App::removeHardDisk() {
    flushHardDisk();
    m->removeHardDisk();
    hardDiskPath.clear();
    hdWhole = false;
    settings.set("hd_" + std::string(prof->family), "-");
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
    if (std::string(prof->family) == "pc486") m->setOption(OPT_BOOT_CD, n.bootsFromCd ? 1 : 0);
    if (attachHardDisk(path, true)) {
        const HardDiskKind* k = hardDiskKind(prof->family, model);
        toast("Made " + baseName(path) + (k && !k->hint.empty() ? ": " + k->hint : ""));
    }
}

bool App::insertCd(const std::string& path) {
    std::string err;
    if (m->attachCdFile(path, err) != 0) { toast("Couldn't use the CD: " + err); return false; }
    settings.set("cd_pc486", path);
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
    std::string hd = settings.get("hd_" + fam);
    if (fam == "lisa" && hd.empty()) {
        Bytes office = asset("lisa-office.dc42");
        if (!office.empty()) {
            std::string p = documentsDir("Lisa") + "LisaOffice.dc42";
            if (SDL_GetPathInfo(p.c_str(), nullptr) || writeFileAtomic(p, office)) hd = p;
        }
    }
    if (!hd.empty() && hd != "-" && SDL_GetPathInfo(hd.c_str(), nullptr)) attachHardDisk(hd, false);
    if (fam == "pc486") {
        std::string cd = settings.get("cd_pc486");
        std::string err;
        if (!cd.empty() && SDL_GetPathInfo(cd.c_str(), nullptr)) m->attachCdFile(cd, err);
    }
}

void App::addRecent(const std::string& path) {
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
    if (ext == "iso" || ext == "cue") {
        const GenProfile* pc = findProfile("pc486");
        if (prof != pc) switchTo(pc, settings.geti("model_pc486", defaultModel(pc)));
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
            if (p && std::string(fam) == "amiga") mdl = 1200;
            const HardDiskKind* k = p ? hardDiskKind(fam, mdl) : nullptr;
            if (k && std::find(k->exts.begin(), k->exts.end(), ext) != k->exts.end()) {
                if (p != prof || mdl != model) switchTo(p, mdl);
                if (attachHardDisk(path, std::string(fam) != "bbc" && std::string(fam) != "archimedes")) {
                    toast(baseName(path) + " is the hard disk" + (k->hint.empty() ? "" : ": " + k->hint));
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
        for (auto& e : files) {
            std::string x = extOf(e.name);
            if (x.empty() || x == "txt" || x == "nfo" || x == "diz") continue;
            if (detectFamily(x, e.data, prof ? prof->family : "")) { openData(e.name, e.data, ""); mediaSet = std::move(set); addRecent(path); return; }
        }
        toast("Nothing in " + baseName(path) + " that a computer here can use");
        return;
    }
    openData(baseName(path), data, path);
    mediaSet.clear();
    addRecent(path);
}

void App::openData(const std::string& name, const Bytes& data, const std::string& sourcePath) {
    std::string ext = extOf(name);
    const char* fam = detectFamily(ext, data, prof ? prof->family : "");
    if (!fam) { toast("Unsupported file type: ." + ext); return; }
    const GenProfile* p = findProfile(fam);
    if (!p) { toast("Unsupported file type: ." + ext); return; }
    if (p != prof) switchTo(p, settings.geti("model_" + std::string(fam), defaultModel(p)));
    else writeBackDisk(true);
    std::string err;
    if (!m->load(data.data(), data.size(), ext, true, err)) { toast(err.empty() ? "Couldn't load " + name : err); return; }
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
    if (prof->hasMouse && (mouseDx != 0 || mouseDy != 0 || mouseCaptured)) {
        m->setMouse(int(mouseDx), int(mouseDy), mouseButtons);
        mouseDx -= int(mouseDx); mouseDy -= int(mouseDy);
    }
    int n = netsvc::runFrame(m, pixels.data(), pixels.size(), samples, int(sizeof samples / sizeof samples[0]));
    serialExchange();
    if (withAudio && audio && n > 0) SDL_PutAudioStreamData(audio, samples, n * int(sizeof(int16_t)));
    // the picture can change size with the video mode (486 PC)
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
    // the E-Net server: a second BBC (restarts only when its disc changes)
    std::string want = enetOn() ? settings.get("enetDisk") : "";
    if (want != enetRunning) {
        if (want.empty()) netsvc::enetStop();
        else {
            const GenProfile* bbc = findProfile("bbc");
            std::vector<std::string> keep = missing;
            Bytes roms = romsFor(bbc);
            missing = keep;
            int r = netsvc::enetStart(roms, asset("amcom-wfs634b.rom"), want, 254);
            if (r != 0) { toast("Couldn't open the E-Net server's Winchester"); want.clear(); }
        }
        enetRunning = want;
    }
    // the MDFS box (restarts when its discs or mode change)
    std::string hd = settings.get("mdfsHd");
    if (!hd.empty() && !SDL_GetPathInfo(hd.c_str(), nullptr)) hd.clear();
    std::string mwant = (mdfsOn() && !enetOn()) ? settings.get("mdfsDisc") + "|" + hd + "|" + std::to_string(mdfsUtility) : "";
    if (mwant != mdfsRunningKey) {
        if (mwant.empty()) netsvc::mdfsStop();
        else {
            std::string disc = settings.get("mdfsDisc");
            std::string base = disc.substr(0, disc.find_last_of('.'));
            Bytes rom;
            readFile(userRomDir + "sj-mdfs103.rom", rom);
            int r = netsvc::mdfsStart(rom, disc, base + " printer.txt", hd, base + " settings.bin", mdfsUtility);
            if (r == 1) toast("Couldn't read the MDFS system floppy");
            if (r == 2) toast("sj-mdfs103.rom should be the 8K MDFS boot ROM");
            if (r == 3) toast("Couldn't read the MDFS hard disc");
            if (r != 0) mwant.clear();
        }
        mdfsRunningKey = mwant;
    }
    // the built-in file server steps aside for the E-Net and MDFS servers (station 254)
    bool fs = st && settings.geti("econetServer", 1) && enetRunning.empty() && mdfsRunningKey.empty();
    netsvc::econetServe(fs ? documentsDir("Econet") : "");
    if (st && settings.geti("aunOn", 0)) {
        if (!netsvc::aun(settings.geti("aunPort", 32768), st, settings.geti("econetServer", 1) ? 254 : 0, settings.get("aunHosts")))
            toast("Couldn't open UDP port " + std::to_string(settings.geti("aunPort", 32768)) + " for AUN");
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
    SDL_ShowOpenFileDialog([](void* ud, const char* const* list, int) {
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
    bool fs = settings.geti("econetServer", 1);
    e.push_back(N::item("Built-in File Server (Station 254)", [this, fs] { settings.seti("econetServer", !fs); applyEconet(); }, 0, fs));
    e.push_back(N::item("Open the File Server's Folder", [this] {
        std::string d = documentsDir("Econet");
        SDL_OpenURL(("file://" + d).c_str());
    }));
    bool aun = settings.geti("aunOn", 0);
    e.push_back(N::item("Internet Link (AUN, UDP port " + std::to_string(settings.geti("aunPort", 32768)) + ")", [this, aun] { settings.seti("aunOn", !aun); applyEconet(); }, 0, aun));
    e.push_back(N::item("Remote Stations (AUN)...", [this] {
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
        std::string disk = settings.get("enetDisk");
        bool hasDisk = !disk.empty() && SDL_GetPathInfo(disk.c_str(), nullptr);
        bool on = settings.geti("enetServer", 0);
        std::vector<N> en;
        en.push_back(N::item("Server On", [this, on] {
            settings.seti("enetServer", !on);
            if (!on) { settings.seti("mdfsServer", 0); if (!settings.geti("bbcEconetRom", 0)) settings.seti("bbcEconetRom", 1); }
            applyEconet();
            toast(!on ? "E-Net server running (station 254): type *NET on this BBC and log on" : "E-Net server off");
        }, 0, on && hasDisk, hasDisk));
        en.push_back(N::item("Winchester: " + (hasDisk ? baseName(disk) : std::string("none")), nullptr, 0, false, false));
        en.push_back(N::item("New Winchester...", [this] { showEnetNew = true; }));
        en.push_back(N::item("Use a Winchester Image...", [this] { pickFile(DLG_ENET_HD); }));
        en.push_back(N::item("Show the Server's Screen and Keyboard", [this] {
            if (!netsvc::enetRunning()) { toast("The E-Net server isn't running"); return; }
            bool c = !netsvc::enetConsoleShowing();
            netsvc::enetSetConsole(c);
            toast(c ? "This is the E-Net server: *REPORT shows the network (ESCAPE to stop it)" : "Back to this BBC");
        }, 0, netsvc::enetConsoleShowing(), !enetRunning.empty()));
        e.push_back(N::sub("Amcom E-Net File Server", en));
    }
    std::vector<N> md;
    bool mon = settings.geti("mdfsServer", 0);
    bool rom = SDL_GetPathInfo((userRomDir + "sj-mdfs103.rom").c_str(), nullptr);
    std::string disc = settings.get("mdfsDisc"), mhd = settings.get("mdfsHd");
    bool hasDisc = !disc.empty() && SDL_GetPathInfo(disc.c_str(), nullptr);
    md.push_back(N::item("Server On", [this, mon] {
        if (mon) { settings.seti("mdfsServer", 0); mdfsUtility = false; applyEconet(); toast("MDFS server off"); }
        else startMdfs(false);
    }, 0, mon && !mdfsRunningKey.empty(), rom && hasDisc));
    md.push_back(N::sep());
    md.push_back(N::item(std::string("Boot ROM: ") + (rom ? "yours" : "missing") + "...", [this] { pickFile(DLG_MDFS_ROM); }));
    md.push_back(N::item("System Floppy: " + (hasDisc ? baseName(disc) : std::string("none")) + "...", [this] { pickFile(DLG_MDFS_DISC); }));
    std::vector<N> hdm;
    for (int mb : {20, 40, 60}) hdm.push_back(N::item("New " + std::to_string(mb) + " MB Hard Disc", [this, mb] { newMdfsHd(mb); }, 0, false, rom && hasDisc));
    hdm.push_back(N::item("Use a Hard Disc Image...", [this] { pickFile(DLG_MDFS_HD); }));
    hdm.push_back(N::item("No Hard Disc", [this] { settings.set("mdfsHd", ""); applyEconet(); }, 0, mhd.empty()));
    md.push_back(N::sub("Hard Disc (SCSI): " + (mhd.empty() ? std::string("none") : baseName(mhd)), hdm));
    md.push_back(N::sep());
    md.push_back(N::item("Utility Mode (SJ's Menu on the Serial Port)", [this] { startMdfs(true); showMdfsTerm = true; }, 0, mdfsUtility && !mdfsRunningKey.empty(), rom && hasDisc));
    md.push_back(N::item("Restart as the File Server", [this] { startMdfs(false); }, 0, false, mdfsUtility && !mdfsRunningKey.empty()));
    md.push_back(N::item("Serial Terminal...", [this] { showMdfsTerm = true; }, 0, false, !mdfsRunningKey.empty()));
    e.push_back(N::sub("SJ Research MDFS File Server", md));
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
        while (SDL_GetAudioStreamQueued(audio) < perFrame * 3 && guard++ < 6) runOne(true);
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
    joyKeysDown.clear();
    joyBits = 0;
}

void App::keyEvent(const SDL_KeyboardEvent& k, bool down) {
    if (!m) return;
    if (!down) {
        auto it = held.find(k.scancode);
        if (it != held.end()) { for (int c : it->second) netsvc::setKey(m, c, false); held.erase(it); }
        return;
    }
    if (k.repeat || held.count(k.scancode)) return;
#ifdef __APPLE__
    // Cmd with a key is the Mac's (menu shortcuts), not the emulated keyboard's
    // (unless the mouse is captured: then the game gets them, Apple key combinations and all)
    if ((k.mod & SDL_KMOD_GUI) && k.key != SDLK_LGUI && k.key != SDLK_RGUI && !mouseCaptured) return;
#endif
    int ak = androidKeyFor(k.key, k.scancode);
    if (ak < 0) return;
    const GenKey* g = findKey(prof, model, ak);
    if (!g) return;
    std::vector<int> codes(g->codes, g->codes + g->count);
    for (int c : codes) netsvc::setKey(m, c, true);
    held[k.scancode] = codes;
}

// The gamepad: d-pad or left stick and A/B as the joystick, through the
// machine's own port or the keys of the chosen joystick interface.
void App::updateJoystick() {
    uint8_t bits = 0;
    if (pad) {
        const int dz = 12000;
        int x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || x > dz) bits |= JOY_RIGHT;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || x < -dz) bits |= JOY_LEFT;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || y > dz) bits |= JOY_DOWN;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP) || y < -dz) bits |= JOY_UP;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH) || SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST)) bits |= JOY_FIRE;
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

void App::setMouseCapture(bool on) {
    if (on && (!prof || !prof->hasMouse)) return;
    mouseCaptured = on;
    SDL_SetWindowRelativeMouseMode(win, on);
#ifdef __APPLE__
    macMenuShortcuts(!on);      // while playing, Cmd combinations go to the computer
    if (on) toast("Mouse captured: press Ctrl+Option to release it");
#else
    if (on) toast("Mouse captured: press Ctrl+Alt to release it");
#endif
    mouseButtons = 0;
}

void App::handleEvent(const SDL_Event& e) {
    ImGuiIO& io = ImGui::GetIO();
    switch (e.type) {
        case SDL_EVENT_QUIT: quit = true; break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: quit = true; break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: releaseKeys(); break;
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
            if (shortcut(e.key)) break;
            if (!io.WantCaptureKeyboard || mouseCaptured) keyEvent(e.key, true);
            break;
        case SDL_EVENT_KEY_UP: keyEvent(e.key, false); break;
        case SDL_EVENT_GAMEPAD_ADDED: if (!pad) pad = SDL_OpenGamepad(e.gdevice.which); break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (pad && SDL_GetGamepadID(pad) == e.gdevice.which) { SDL_CloseGamepad(pad); pad = nullptr; }
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (mouseCaptured) { mouseDx += e.motion.xrel; mouseDy += e.motion.yrel; }
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            if (mouseCaptured) {
                int bit = e.button.button == SDL_BUTTON_LEFT ? 1 : e.button.button == SDL_BUTTON_RIGHT ? 2 : 0;
                mouseButtons = down ? mouseButtons | bit : mouseButtons & ~bit;
            } else if (down && !io.WantCaptureMouse && prof && prof->hasMouse && e.button.button == SDL_BUTTON_LEFT &&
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
    SDL_ShowOpenFileDialog([](void* ud, const char* const* list, int) {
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
std::vector<MenuNode> App::buildMenus() {
    using N = MenuNode;
    std::vector<N> menus;

    std::vector<N> file;
    file.push_back(N::item("Open...", [this] { showOpenDialog(); }, 'o'));
    std::vector<N> rec;
    for (auto& r : recent) rec.push_back(N::item(baseName(r), [this, r] { openPath(r); }));
    file.push_back(N::sub("Open Recent", rec, !rec.empty()));
    file.push_back(N::sep());
    bool tape = m && m->tapeLoaded();
    file.push_back(N::item(m && m->tapePlaying() ? "Stop Tape" : "Play Tape", [this] { m->tapePlay(!m->tapePlaying()); }, 0, false, tape));
    file.push_back(N::item("Rewind Tape", [this] { m->tapeRewind(); }, 0, false, tape));
    file.push_back(N::item("Eject Tape", [this] { writeBackTape(true); m->tapeEject(); tapePath.clear(); lastTape.clear(); }, 0, false, tape));
    bool disk = m && m->getOption(OPT_DISK_LOADED);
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
                insertNewDisk(k.ext, [this, k](int n) {
                    if (k.asset.empty()) return media::makeBlank(k.id, "BLANK" + std::to_string(n));
                    Bytes b;
                    readFile(bundleDir + k.asset, b);
                    return b;
                }, k.hint);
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
        for (int d = 1; d < std::min(4, m->floppyDrives()); d++) {
            std::vector<N> dm;
            bool in = m->driveLoaded(d);
            dm.push_back(N::item(in ? (drivePath[d].empty() ? std::string("A disk") : baseName(drivePath[d])) : "Empty", nullptr, 0, false, false));
            dm.push_back(N::sep());
            dm.push_back(N::item("Insert Disk...", [this, d] {
                std::string dir = settings.get("openDir");
                SDL_ShowOpenFileDialog([](void* ud, const char* const* list, int) {
                    auto* r = static_cast<std::pair<DialogResult*, int>*>(ud);
                    if (list && list[0]) r->first->put(DLG_DRIVE + r->second, list[0]);
                }, &driveDialog[d], win, nullptr, 0, dir.empty() ? nullptr : dir.c_str(), false);
            }));
            if (fam == "max80" || fam == "amiga") dm.push_back(N::item("New Blank Disk", [this, d] { newDiskInDrive(d); }));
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
                SDL_ShowOpenFileDialog([](void* ud, const char* const* list, int) {
                    if (list && list[0]) static_cast<DialogResult*>(ud)->put(DLG_HD, list[0]);
                }, &dialogs, win, nullptr, 0, nullptr, false);
            }));
            hd.push_back(N::item("Remove Hard Disk", [this] { removeHardDisk(); }, 0, false, !hardDiskPath.empty()));
            file.push_back(N::sep());
            file.push_back(N::sub(k->drive, hd));
        }
        if (std::string(prof->family) == "pc486") {
            std::vector<N> cd;
            std::string cur = settings.get("cd_pc486");
            cd.push_back(N::item(cur.empty() ? "Empty" : baseName(cur), nullptr, 0, false, false));
            cd.push_back(N::sep());
            cd.push_back(N::item("Insert CD...", [this] {
                static SDL_DialogFileFilter f[] = {{"CD images", "iso;cue"}};
                SDL_ShowOpenFileDialog([](void* ud, const char* const* list, int) {
                    if (list && list[0]) static_cast<DialogResult*>(ud)->put(DLG_CD, list[0]);
                }, &dialogs, win, f, 1, nullptr, false);
            }));
            cd.push_back(N::item("Eject CD", [this] { m->ejectCd(); settings.set("cd_pc486", ""); }, 0, false, !cur.empty()));
            bool boot = m->getOption(OPT_BOOT_CD);
            cd.push_back(N::item("Start from the CD", [this, boot] { m->setOption(OPT_BOOT_CD, !boot); m->reset(); }, 0, boot));
            file.push_back(N::sub("CD-ROM Drive", cd));
        }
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
            int id = e->model;
            N n = N::item(md->name, [this, p, id] { switchTo(p, id); }, 0, p == prof && id == model);
            n.tooltip = md->description;
            models.push_back(n);
        }
        comp.push_back(N::sub(mk->name, models));
    }
    comp.push_back(N::sep());
    comp.push_back(N::item("Reset", [this] { if (m) { m->reset(); toast("Reset"); } }, 'r'));
    comp.push_back(N::item("Pause", [this] { paused = !paused; }, 'p', paused));
    comp.push_back(N::item("Fast Forward", [this] { fastForward = !fastForward; }, 0, fastForward));
    comp.push_back(N::sep());
    if (prof) {
        std::vector<N> joys;
        for (int i = 0; prof->joysticks[i].label; i++)
            joys.push_back(N::item(prof->joysticks[i].label, [this, i] { releaseKeys(); settings.seti("joy_" + std::string(prof->family), i); }, 0, joystickType() == i));
        if (!joys.empty()) comp.push_back(N::sub("Joystick", joys));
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
        if (prof->hasMouse) {
            comp.push_back(N::item("Capture Mouse", [this] { setMouseCapture(true); }, 0, mouseCaptured, !mouseCaptured));
            N rel = N::item(
#ifdef __APPLE__
                "Release Mouse (Ctrl+Option)",
#else
                "Release Mouse (Ctrl+Alt)",
#endif
                [this] { setMouseCapture(false); }, 0, false, mouseCaptured);
            comp.push_back(rel);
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
    menus.push_back(N::sub("Computer", comp));

    std::vector<N> view;
    bool fs = SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN;
    N full = N::item(fs ? "Exit Full Screen" : "Enter Full Screen", [this, fs] { SDL_SetWindowFullscreen(win, !fs); }, 'f');
#ifdef __APPLE__
    full.ctrl = true;
#endif
    view.push_back(full);
    bool smooth = settings.geti("smooth", 0), border = settings.geti("border", 1);
    view.push_back(N::item("Smooth Scaling", [this, smooth] { settings.seti("smooth", !smooth); }, 0, smooth));
    view.push_back(N::item("Show Border", [this, border] { settings.seti("border", !border); }, 0, border));
    int osk = settings.geti("osk", 2);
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
    view.push_back(N::sub("On-Screen Keyboard", kb));
    menus.push_back(N::sub("View", view));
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
    if (!ImGui::BeginMainMenuBar()) return;
    if (ImGui::BeginMenu("Kilobyte")) {
        if (ImGui::MenuItem("About Kilobyte")) showAbout = true;
        if (ImGui::MenuItem("Open-source licences")) openLicences();
        ImGui::Separator();
        if (ImGui::MenuItem("Quit", (std::string(ACCEL_NAME) + "Q").c_str())) quit = true;
        ImGui::EndMenu();
    }
    drawNodes(buildMenus(), ACCEL_NAME);
    if (prof) {
        std::string status = findModel(prof, model)->name;
        if (paused) status += "  (paused)";
        float w = ImGui::CalcTextSize(status.c_str()).x;
        ImGui::SameLine(ImGui::GetWindowWidth() - w - ImGui::GetStyle().ItemSpacing.x * 2);
        ImGui::TextDisabled("%s", status.c_str());
    }
    ImGui::EndMainMenuBar();
}

// Ctrl+Shift shortcuts (not on a Mac, where the menu bar has them).
bool App::shortcut(const SDL_KeyboardEvent& k) {
#ifdef __APPLE__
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
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 centre(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f);

    if (showMissing) { ImGui::OpenPopup("ROM files needed"); showMissing = false; }
    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("ROM files needed", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s needs these ROM files, which aren't included:", prof->familyName);
        for (auto& r : missing) ImGui::BulletText("%s", r.c_str());
        ImGui::Text("Add your own copies under Computer > ROM files.");
        if (ImGui::Button("ROM files...")) { showRoms = true; ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Later")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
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
                for (const char* const* r = prof->roms; *r; r++) {
                    std::string name = *r;
                    Bytes b;
                    const char* src = readFile(userRomDir + name, b) ? "yours" : readFile(bundleDir + "roms/" + name, b) ? "built in"
                        : (freeRom(name) && readFile(bundleDir + "roms/" + freeRom(name), b)) ? "free replacement" : optionalRom(name) ? "not needed" : "MISSING";
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(name.c_str());
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(src);
                    ImGui::TableNextColumn();
                    ImGui::PushID(name.c_str());
                    if (ImGui::SmallButton("Choose...")) {
                        pendingRomName = name;
                        SDL_ShowOpenFileDialog([](void* ud, const char* const* list, int) {
                            if (list && list[0]) static_cast<DialogResult*>(ud)->put(DLG_ROM, list[0]);
                        }, &dialogs, win, nullptr, 0, nullptr, false);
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

    if (showAun) {
        ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(480, 320), ImGuiCond_Appearing);
        if (ImGui::Begin("Remote stations (AUN)", &showAun)) {
            ImGui::TextWrapped("One station a line: number, then host or address and optionally :port (e.g. 2 192.168.1.20:32768).");
            ImGui::InputInt("This computer's UDP port", &aunPort);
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
        if (ImGui::Begin("About Kilobyte", &showAbout, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Kilobyte %s", KILOBYTE_VERSION);
            ImGui::Text("An emulator of classic home computers.");
            ImGui::Text("(c) 2026 Pete Walton. Made using AI from Claude.");
            ImGui::Text("Free software under the GNU GPL v3 or later.");
            ImGui::Text("github.com/pjwalton1972/Kilobyte");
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
    int osk = settings.geti("osk", 2);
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
void App::drawKeyboard(float top) {
    (void)top;
    kbHeight = 0;
    if (!keyboardShown()) { if (kbPressed >= 0 || !kbLatched.empty()) kbRelease(); return; }
    const GenLayout* l = keyboardLayout();
    if (!l || !m) return;
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    float W = io.DisplaySize.x;

    // rows: weights, and the grid of an aligned layout
    std::vector<float> rowTotal(size_t(l->rows), 0);
    for (const GenKeyDef* k = l->keys; k->row >= 0; k++) rowTotal[size_t(k->row)] += k->weight;
    float maxTotal = *std::max_element(rowTotal.begin(), rowTotal.end());
    std::vector<float> rowH(size_t(l->rows), 1.0f);
    for (int r = 0; r < l->rows && l->rowHeights[r] > 0; r++) rowH[size_t(r)] = l->rowHeights[r];
    float rowsTotal = 0;
    for (float h : rowH) rowsTotal += h;
    float pad = 6, brandH = 18;
    float unit = (W - 2 * pad) / maxTotal;
    float keyH = std::min(unit * 0.95f, (io.DisplaySize.y * 0.42f - brandH - 2 * pad) / rowsTotal);
    kbHeight = rowsTotal * keyH + brandH + 2 * pad;
    float y0 = io.DisplaySize.y - kbHeight;
    const GenTheme& t = l->theme;
    dl->AddRectFilled(ImVec2(0, y0), ImVec2(W, io.DisplaySize.y), argb(t.caseColor));
    std::string brand = std::string(t.brand) + t.brandAccent;
    if (!brand.empty()) {
        dl->AddText(ImVec2(pad + 4, y0 + 2), argb(t.brandColor), t.brand);
        dl->AddText(ImVec2(pad + 4 + ImGui::CalcTextSize(t.brand).x, y0 + 2), argb(t.brandAccentColor), t.brandAccent);
    }

    bool mouseIn = io.MousePos.y >= y0 && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) && !mouseCaptured;
    int hover = -1, idx = 0;
    float y = y0 + brandH + pad;
    int curRow = 0;
    float x = pad;
    float rowScale = 1;
    auto startRow = [&](int r) {
        float tot = rowTotal[size_t(r)];
        rowScale = l->aligned ? 1.0f : maxTotal / std::max(tot, 0.001f);   // unaligned rows fill the width
        x = pad;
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

    // press and release
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hover >= 0) {
        const GenKeyDef* k = placed[size_t(hover)].k;
        if (k->modifier) {
            if (!kbLatched.count(k->code)) { kbLatched.insert(k->code); netsvc::setKey(m, k->code, true); }
            else if (!kbLocked.count(k->code)) kbLocked.insert(k->code);
            else { kbLatched.erase(k->code); kbLocked.erase(k->code); netsvc::setKey(m, k->code, false); }
        } else {
            kbPressed = hover;
            kbHeldCodes.clear();
            if (k->shift >= 0) kbHeldCodes.push_back(k->shift);
            kbHeldCodes.push_back(k->code);
            for (int c : kbHeldCodes) netsvc::setKey(m, c, true);
        }
    }
    if (kbPressed >= 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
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

    float fontSize = std::clamp(keyH * 0.30f, 9.0f, 22.0f);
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
}

void App::drawScreen(float top) {
    if (!m || pixels.empty()) return;
    int w = m->width(), h = m->height();
    if (size_t(w) * size_t(h) != pixels.size()) return;
    if (!tex || w != texW || h != texH) {
        if (tex) SDL_DestroyTexture(tex);
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
        texW = w; texH = h;
    }
    SDL_SetTextureScaleMode(tex, settings.geti("smooth", 0) ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_PIXELART);
    SDL_UpdateTexture(tex, nullptr, pixels.data(), w * 4);
    int area[4] = {0, 0, w, h};
    if (!settings.geti("border", 1)) m->displayArea(area);
    SDL_FRect src = {float(area[0]), float(area[1]), float(area[2]), float(area[3])};
    int ww, wh;
    SDL_GetWindowSize(win, &ww, &wh);
    float availW = float(ww), availH = float(wh) - top - kbHeight;
    float picW = src.w * float(m->pixelAspect()), picH = src.h;
    // the Spectrum's 4:3 picture and the like: keep the shape, fill the window
    float s = std::min(availW / picW, availH / picH);
    SDL_FRect dst = {(availW - picW * s) * 0.5f, top + (availH - picH * s) * 0.5f, picW * s, picH * s};
    SDL_RenderTexture(ren, tex, &src, &dst);
}

// ------------------------------------------------------------------ main loop

bool App::init() {
    SDL_SetAppMetadata("Kilobyte", KILOBYTE_VERSION, "uk.kilobyteduo.desktop");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) { SDL_Log("SDL_Init: %s", SDL_GetError()); return false; }
    const char* pref = SDL_GetPrefPath("Kilobyte", "Kilobyte");
    prefDir = pref ? pref : "./";
    userRomDir = prefDir + "roms/";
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
    win = SDL_CreateWindow("Kilobyte", int(960 * scale), int(760 * scale), SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!win) { SDL_Log("SDL_CreateWindow: %s", SDL_GetError()); return false; }
#ifndef __APPLE__
    // (a Mac takes the app's icon from the bundle)
    if (SDL_Surface* icon = SDL_CreateSurfaceFrom(64, 64, SDL_PIXELFORMAT_RGBA32, const_cast<uint8_t*>(ICON64), 64 * 4)) {
        SDL_SetWindowIcon(win, icon);
        SDL_DestroySurface(icon);
    }
#endif
    ren = SDL_CreateRenderer(win, nullptr);
    if (!ren) { SDL_Log("SDL_CreateRenderer: %s", SDL_GetError()); return false; }
    SDL_SetRenderVSync(ren, 1);

    SDL_AudioSpec spec = {SDL_AUDIO_S16, 1, Machine::SAMPLE_RATE};
    audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (audio) SDL_ResumeAudioStreamDevice(audio);
    else SDL_Log("No sound: %s", SDL_GetError());

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;
    // DejaVu Sans: the keyboards' arrows, £ and the like (the built-in font is ASCII only)
    std::string fontPath = bundleDir + "fonts/DejaVuSans.ttf";
    if (SDL_GetPathInfo(fontPath.c_str(), nullptr)) io.Fonts->AddFontFromFileTTF(fontPath.c_str(), 15.0f);
    ImGui_ImplSDL3_InitForSDLRenderer(win, ren);
    ImGui_ImplSDLRenderer3_Init(ren);

#ifdef __APPLE__
    macInstallMenus([this] { return buildMenus(); }, [this] { showAbout = true; }, [this] { openLicences(); }, [this] { quit = true; });
#endif
    const GenProfile* p = findProfile(settings.get("family", "spectrum"));
    if (!p) p = findProfile("spectrum");
    switchTo(p, settings.geti("model_" + std::string(p->family), defaultModel(p)));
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
    std::getline(ss, t.menu, ';');      // a menu item to choose first: "File/Hard disk (C:)/New Hard Disk/20 MB with FreeDOS"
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
    else return;
    SDL_PushEvent(&e);
}

void App::run() {
    TestScript test = testScript();
    while (!quit) {
        if (test.at >= 0) {
            test.frame++;
            int t0 = test.at, per = 6;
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
            if (test.frame == (SDL_getenv("KILOBYTE_MENU_AT") ? atoi(SDL_getenv("KILOBYTE_MENU_AT")) : 30) && !test.menu.empty()) {
                std::vector<MenuNode> nodes = buildMenus();
                std::stringstream ps(test.menu);
                std::string part;
                const MenuNode* found = nullptr;
                const std::vector<MenuNode>* level = &nodes;
                while (std::getline(ps, part, '/')) {
                    found = nullptr;
                    for (auto& n : *level) if (n.label == part) found = &n;
                    if (!found) break;
                    level = &found->children;
                }
                if (found && found->action) found->action(); else SDL_Log("test: no menu item %s", test.menu.c_str());
            }
            if (test.frame == t0 && !test.text.empty() && test.text[0] == '@') {   // "@text": typed by the typist
                std::string t = test.text.substr(1);
                for (auto& c : t) if (c == '|') c = '\n';
                startTyping(t);
                test.typed = test.text.size();
            }
            if (test.frame >= t0 && test.typed < test.text.size() && (test.frame - t0) % per == 0) {
                pushKey(test.text[test.typed], !test.keyDown);
                if (test.keyDown) test.typed++;
                test.keyDown = !test.keyDown;
            }
            if (test.typed >= test.text.size() && test.frame >= t0 + int(test.text.size()) * per * 2 + t0) {
                if (SDL_Surface* sfc = SDL_RenderReadPixels(ren, nullptr)) { SDL_SaveBMP(sfc, test.shot.c_str()); SDL_DestroySurface(sfc); }
                quit = true;
            }
        }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL3_ProcessEvent(&e);
            handleEvent(e);
        }
        for (auto& [purpose, path] : dialogs.take()) {
            if (purpose == DLG_OPEN) {
                std::string dir = path.substr(0, path.find_last_of("/\\") + 1);
                settings.set("openDir", dir);
                openPath(path);
            } else if (purpose > DLG_DRIVE && purpose < DLG_DRIVE + 4 && m) {
                insertInDrive(purpose - DLG_DRIVE, path);
            } else if (purpose == DLG_HD && m) {
                if (attachHardDisk(path, true)) toast(baseName(path) + " is the hard disk");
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
            } else if (purpose == DLG_ROM && !pendingRomName.empty()) {
                Bytes b;
                if (readFile(path, b) && writeFileAtomic(userRomDir + pendingRomName, b)) { toast("Using your " + pendingRomName); restart(); }
                else toast("Couldn't use " + baseName(path));
            }
        }
        if (SDL_GetWindowFlags(win) & SDL_WINDOW_MINIMIZED) { SDL_Delay(10); lastTick = 0; continue; }
        runFrames();
        writeBackDisk(false);
        writeBackTape(false);
        if (SDL_GetTicks() - lastHdFlush > 5000) { lastHdFlush = SDL_GetTicks(); flushHardDisk(); }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        bool fs = SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN;
        // in full screen the menu bar appears when the mouse is at the top
        float mx, my;
        SDL_GetMouseState(&mx, &my);
        float top = 0;
#ifndef __APPLE__
        bool menu = !fs || (!mouseCaptured && my < 40) || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
        if (menu) { drawMenu(); top = fs ? 0 : ImGui::GetFrameHeight(); }
#else
        (void)fs; (void)my;
#endif
        drawKeyboard(top);
        drawWindows();
        ImGui::Render();
        ImGuiIO& io = ImGui::GetIO();
        SDL_SetRenderScale(ren, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        drawScreen(top);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), ren);
        SDL_RenderPresent(ren);
    }
}

void App::shutdown() {
    writeBackDisk(true);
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
}

}  // namespace

int main(int argc, char** argv) {
    App app;
    if (!app.init()) return 1;
    if (argc > 1) app.openPath(argv[1]);
    app.run();
    app.shutdown();
    return 0;
}

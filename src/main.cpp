// main.cpp - The Forest Trainer v1.12 (Default + VR)
// External Win32 trainer: attaches with ReadProcessMemory/WriteProcessMemory
// only. No DLL injection, no render/DX hooks, so SteamVR compositing is not
// disturbed. The VR build (TheForestVR.exe) is a separate executable, hence
// the dedicated VR profile + gamepad (XInput) companion hotkeys.
//
// Resolution order per entry: AOB pattern -> pointer chain -> module-relative
// address recovered by the built-in Value Finder. See profiles/*.ini + README.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "core.hpp"
#include "items.hpp"

#ifdef _MSC_VER
#pragma comment(lib, "psapi.lib")
#endif

using namespace tfcore;

#define WM_APP_LOGDONE (WM_APP + 10)
#define WM_APP_SCANDONE (WM_APP + 11)
#define WM_APP_POSDONE (WM_APP + 12)

#define TIMER_ID 1

enum CtrlId {
    IDC_PROFILE = 1001,
    IDC_VRCHK,
    IDC_STATUS,
    IDC_ENTRYLIST,
    IDC_FREEZEEDIT,
    IDC_APPLYFREEZE,
    IDC_RESOLVEALL,
    IDC_REMOVEENTRY,
    IDC_FINDTYPE,
    IDC_FINDVALUE,
    IDC_FINDMODE,
    IDC_FIRSTSCAN,
    IDC_NEXTSCAN,
    IDC_CLEARFINDER,
    IDC_RESULTS,
    IDC_ADDRESULT,
    IDC_LOG,
    IDC_HOTKEYINFO,
    IDC_FLYX,
    IDC_FLYY,
    IDC_FLYZ,
    IDC_FLYSPEED,
    IDC_SCANXYZ,
    IDC_USEFLYXYZ,
    IDC_USEFLYSEL,
    IDC_TOGGLEFLY,
    IDC_ITEMCOMBO,
    IDC_CONSOLECHK,
    IDC_ADDITEMBTN,
    IDC_USEITEMNAMECHK
};

// ---------------------------------------------------------------- state
struct ModuleInfo {
    std::string name;  // e.g. TheForestVR.exe
    uintptr_t base = 0;
    size_t size = 0;
};

struct Entry {
    std::string name;
    ValueType type = ValueType::Float;
    // AOB
    std::string patternStr;
    Pattern pattern;
    int64_t patternOffset = 0;
    // Pointer chain
    std::string pointerModule;
    std::vector<uint64_t> pointerOffsets;
    // Module-relative address (recovered via Value Finder / saved state)
    std::string relModule;
    uint64_t relOffset = 0;
    bool hasRel = false;
    // Runtime
    uintptr_t address = 0;   // resolved absolute address, 0 = unresolved
    bool enabled = false;    // freeze on/off
    double freezeD = 100.0;
    int64_t freezeI = 100;
};

struct FinderHit {
    uint64_t address = 0;
    double dval = 0;
    int64_t ival = 0;
};

// A candidate player position found by the XYZ scan (three consecutive
// floats X,Y,Z whose values are within tolerance of the coordinates shown
// by the game's own F2 debug overlay).
struct PosHit {
    uint64_t base = 0;  // address of X; Y lives at base+4
    float x = 0, y = 0, z = 0;
};

static HWND g_hwnd = nullptr;
static HWND g_log = nullptr;
static HWND g_status = nullptr;
static HWND g_entryList = nullptr;
static HWND g_resultList = nullptr;
static HWND g_freezeEdit = nullptr;
static HWND g_findValue = nullptr;
static HWND g_profileCombo = nullptr;
static HWND g_typeCombo = nullptr;
static HWND g_modeCombo = nullptr;
static HWND g_vrChk = nullptr;
static HWND g_flyXEdit = nullptr;
static HWND g_flyYEdit = nullptr;
static HWND g_flyZEdit = nullptr;
static HWND g_flySpeedEdit = nullptr;
static HWND g_flyToggleBtn = nullptr;
static HWND g_itemCombo = nullptr;
static HWND g_consoleChk = nullptr;
static HWND g_useNameChk = nullptr;
static std::atomic<bool> g_consoleTyping{false};  // pauses hotkeys while typing additem

static HANDLE g_proc = nullptr;
static DWORD g_pid = 0;
static std::string g_procName;
static size_t g_pointerSize = 8;  // detected from the target PE at attach

static std::vector<ModuleInfo> g_modules;
static uintptr_t g_mainBase = 0;
static size_t g_mainSize = 0;

static std::vector<Entry> g_entries;
static size_t g_profileEntryCount = 0;
static std::vector<std::string> g_profileProcesses;
static std::string g_profileModule;
static std::string g_profileName;
static int g_profileIndex = 0;  // 0=default, 1=VR

static std::vector<FinderHit> g_hits;
static std::vector<PosHit> g_posHits;
static int g_resultKind = 0;  // 0 = Value Finder results, 1 = XYZ candidates
static ValueType g_finderType = ValueType::Float;

// Fly state (written by the dedicated FlyLoop thread at ~100 Hz).
static std::atomic<uintptr_t> g_flyYAddr{0};    // absolute address of player-Y float
static std::atomic<bool> g_flyEnabled{false};
static std::atomic<double> g_flySpeed{8.0};     // metres/sec, editable in the UI
static std::string g_flyEntryName;              // entry the Y address came from
static std::atomic<bool> g_scanning{false};
static std::atomic<bool> g_stopFreeze{false};
static std::thread g_freezeThread;
static std::thread g_flyThread;

static std::string g_exeDir;
static bool g_windowVisible = true;

// XInput (loaded dynamically so no import lib is needed on MSVC/MinGW alike)
struct XInputStateRaw {
    DWORD packetNumber;
    struct {
        WORD buttons;
        BYTE leftTrigger;
        BYTE rightTrigger;
        SHORT thumbLX, thumbLY, thumbRX, thumbRY;
    } gamepad;
};
typedef DWORD(WINAPI* PFN_XInputGetState)(DWORD, XInputStateRaw*);
static PFN_XInputGetState g_xinputGetState = nullptr;
static WORD g_prevPadButtons = 0;

// ---------------------------------------------------------------- helpers
static std::string ExeDir() {
    char buf[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string p(buf);
    size_t pos = p.find_last_of("\\/");
    if (pos != std::string::npos) p = p.substr(0, pos + 1);
    return p;
}

static std::string TrimCopy(const std::string& s) { return Trim(s); }

static bool FileExists(const std::string& path) {
    DWORD a = GetFileAttributesA(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static void LogDirect(const std::string& msg);  // fwd

static void Log(const std::string& msg) {
    // Safe to call from worker threads: marshal to the UI thread.
    if (GetCurrentThreadId() == GetWindowThreadProcessId(g_hwnd, nullptr)) {
        LogDirect(msg);
    } else {
        std::string* copy = new std::string(msg);
        PostMessageA(g_hwnd, WM_APP_LOGDONE, 0, reinterpret_cast<LPARAM>(copy));
    }
}

static void LogDirect(const std::string& msg) {
    if (!g_log) return;
    // NOTE: EM_REPLACESEL is ignored by an ES_READONLY edit (the log looked
    // permanently empty). Append via WM_SETTEXT instead, which works, and
    // trim the buffer so a long session cannot grow it without bound.
    int len = GetWindowTextLengthA(g_log);
    std::string cur;
    if (len > 0) {
        std::vector<char> buf(static_cast<size_t>(len) + 1);
        GetWindowTextA(g_log, buf.data(), len + 1);
        cur = buf.data();
    }
    cur += msg + "\r\n";
    const size_t kMaxLog = 60000;
    if (cur.size() > kMaxLog) cur = cur.substr(cur.size() - kMaxLog);
    SetWindowTextA(g_log, cur.c_str());
    int newLen = GetWindowTextLengthA(g_log);
    SendMessageA(g_log, EM_SETSEL, newLen, newLen);
    SendMessageA(g_log, EM_SCROLLCARET, 0, 0);
}

static std::string GetText(HWND h) {
    char buf[1024] = {0};
    GetWindowTextA(h, buf, sizeof(buf));
    return TrimCopy(buf);
}

static bool StrEqI(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    return true;
}

static bool IsFlyEntryName(const std::string& n) {
    return n.size() >= 4 && n.compare(0, 4, "Fly:") == 0;
}

// Both Build entries map to the game's single BuildHack flag
// (Cheats.Creative, the dev-console `buildhack`): it disables resource
// costs AND makes ingredient delivery fast while Build is held.
static bool IsBuildEntryName(const std::string& n) {
    return n.size() >= 6 && n.compare(0, 6, "Build:") == 0;
}

static std::string FormatAddr(uintptr_t a) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(a));
    return buf;
}

static std::string FormatValue(ValueType t, double d, int64_t i) {
    char buf[64];
    if (IsFloatType(t)) {
        if (std::fabs(d - std::round(d)) < 0.0005)
            std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(std::round(d)));
        else
            std::snprintf(buf, sizeof(buf), "%.4g", d);
    } else {
        std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(i));
    }
    return buf;
}

// ---------------------------------------------------------------- process
static DWORD FindProcessPid(const std::vector<std::string>& names) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32 pe = {};
    pe.dwSize = sizeof(pe);
    DWORD found = 0;
    if (Process32First(snap, &pe)) {
        do {
            for (const auto& n : names) {
                if (StrEqI(pe.szExeFile, n)) { found = pe.th32ProcessID; break; }
            }
            if (found) break;
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

static bool EnumModulesOf(DWORD pid, std::vector<ModuleInfo>& out) {
    out.clear();
    HANDLE snap = CreateToolhelp32Snapshot(
        TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32 me = {};
    me.dwSize = sizeof(me);
    if (Module32First(snap, &me)) {
        do {
            ModuleInfo mi;
            mi.name = me.szModule;
            mi.base = reinterpret_cast<uintptr_t>(me.modBaseAddr);
            mi.size = me.modBaseSize;
            out.push_back(mi);
        } while (Module32Next(snap, &me));
    }
    CloseHandle(snap);
    return !out.empty();
}

static const ModuleInfo* FindModule(const std::string& name) {
    for (const auto& m : g_modules)
        if (StrEqI(m.name, name)) return &m;
    return nullptr;
}

static bool ReadMem(uintptr_t addr, void* dst, size_t size) {
    if (!g_proc || !addr) return false;
    SIZE_T got = 0;
    return ReadProcessMemory(g_proc, reinterpret_cast<LPCVOID>(addr), dst, size, &got) &&
           got == size;
}

static bool WriteMem(uintptr_t addr, const void* src, size_t size) {
    if (!g_proc || !addr) return false;
    SIZE_T put = 0;
    return WriteProcessMemory(g_proc, reinterpret_cast<LPVOID>(addr), src, size, &put) &&
           put == size;
}

static bool ReadPointer(uintptr_t addr, uintptr_t& out) {
    uint64_t v = 0;
    if (!ReadMem(addr, &v, g_pointerSize)) return false;
    out = static_cast<uintptr_t>(v);
    return true;
}

// Detect 32/64-bit target from its PE Machine field (robust pointer chains).
static size_t DetectPointerSize(HANDLE proc, uintptr_t base) {
    auto rd = [&](uintptr_t a, void* d, size_t n) -> bool {
        SIZE_T got = 0;
        return ReadProcessMemory(proc, reinterpret_cast<LPCVOID>(a), d, n, &got) && got == n;
    };
    uint16_t magic = 0;
    if (!rd(base, &magic, 2) || magic != 0x5A4D) return 8;  // 'MZ'
    int32_t oem = 0;
    if (!rd(base + 0x3C, &oem, 4) || oem <= 0 || oem > 0x1000) return 8;
    uint16_t machine = 0;
    if (!rd(base + static_cast<uintptr_t>(oem) + 4, &machine, 2)) return 8;
    if (machine == 0x014C) return 4;  // I386
    return 8;                          // AMD64 / ARM64
}

static bool IsReadableProtect(DWORD protect) {
    if (protect & PAGE_GUARD) return false;
    DWORD p = protect & 0xFF;
    return p == PAGE_READONLY || p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
           p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE ||
           p == PAGE_EXECUTE_WRITECOPY;
}

// ----- address resolution -----
static bool ResolvePointerChain(const Entry& e, uintptr_t& out) {
    if (e.pointerModule.empty() || e.pointerOffsets.empty()) return false;
    const ModuleInfo* mod = FindModule(e.pointerModule);
    if (!mod) return false;
    uintptr_t addr = mod->base;
    for (size_t i = 0; i + 1 < e.pointerOffsets.size(); ++i) {
        addr += static_cast<uintptr_t>(e.pointerOffsets[i]);
        if (!ReadPointer(addr, addr)) return false;
    }
    out = addr + static_cast<uintptr_t>(e.pointerOffsets.back());
    return true;
}

static bool ScanPatternInModule(const Entry& e, uintptr_t& out) {
    if (e.pattern.Empty() || !g_mainBase || !g_mainSize) return false;
    const size_t chunkSize = 1 << 20;
    const size_t overlap = e.pattern.Size() > 0 ? e.pattern.Size() - 1 : 0;
    std::vector<uint8_t> buf(chunkSize + overlap);
    const uintptr_t modEnd = g_mainBase + g_mainSize;
    uintptr_t addr = g_mainBase;
    while (addr < modEnd) {
        MEMORY_BASIC_INFORMATION mbi = {};
        if (!VirtualQueryEx(g_proc, reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)))
            break;
        uintptr_t rBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        uintptr_t rEnd = rBase + mbi.RegionSize;
        if (rEnd > modEnd) rEnd = modEnd;
        if (rEnd <= addr) break;
        if (mbi.State == MEM_COMMIT && IsReadableProtect(mbi.Protect)) {
            uintptr_t cur = std::max(addr, rBase);
            while (cur < rEnd) {
                size_t want = static_cast<size_t>(std::min<uintptr_t>(
                    chunkSize + overlap, rEnd - cur));
                SIZE_T got = 0;
                if (ReadProcessMemory(g_proc, reinterpret_cast<LPCVOID>(cur),
                                      buf.data(), want, &got) && got >= e.pattern.Size()) {
                    auto hits = FindPattern(buf.data(), got, e.pattern, 1);
                    if (!hits.empty()) {
                        out = cur + hits[0] + static_cast<uintptr_t>(e.patternOffset);
                        return true;
                    }
                }
                if (got == 0) break;
                cur += chunkSize;
            }
        }
        addr = rEnd;
    }
    return false;
}

static void ResolveEntry(Entry& e) {
    // The Fly Y address is recovered by the XYZ scan within a session;
    // never let a re-resolve (which knows no pattern/pointer for it) wipe it.
    if (IsFlyEntryName(e.name) && e.address) return;
    e.address = 0;
    uintptr_t a = 0;
    if (ScanPatternInModule(e, a)) { e.address = a; return; }
    if (ResolvePointerChain(e, a)) { e.address = a; return; }
    if (e.hasRel) {
        const ModuleInfo* mod = FindModule(e.relModule);
        if (mod) { e.address = mod->base + static_cast<uintptr_t>(e.relOffset); return; }
    }
}

static void ResolveAllEntries(bool verbose) {
    for (auto& e : g_entries) {
        uintptr_t before = e.address;
        ResolveEntry(e);
        if (verbose) {
            if (e.address && e.address != before)
                Log("Resolved [" + e.name + "] @ " + FormatAddr(e.address));
            else if (!e.address)
                Log("Not found [" + e.name + "] - use Value Finder or add Pattern/Pointer in profile .ini");
        }
    }
}

// ---------------------------------------------------------------- freeze
static void FreezeLoop() {
    while (!g_stopFreeze.load()) {
        if (g_proc) {
            for (const auto& e : g_entries) {
                if (!e.enabled || !e.address) continue;
                uint8_t val[8] = {0};
                WriteValue(val, e.type, e.freezeD, e.freezeI);
                WriteMem(e.address, val, ValueSize(e.type));
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

// Fly drives only the player-Y float at ~100 Hz: while enabled it writes the
// stepped altitude every tick (hover when no up/down key is held). X/Z are
// left to the game's own movement code, so WASD/stick still steers.
static void FlyLoop() {
    bool wasOn = false;
    double altitude = 0.0;
    auto lastTick = std::chrono::steady_clock::now();
    const WORD PAD_A = 0x1000, PAD_B = 0x2000;
    while (!g_stopFreeze.load()) {
        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - lastTick).count();
        lastTick = now;
        if (dt > 0.25) dt = 0.25;  // ignore hitches / debugger pauses
        if (g_flyEnabled.load() && g_proc) {
            uintptr_t addr = g_flyYAddr.load();
            if (addr) {
                if (!wasOn) {
                    float y = 0.0f;
                    if (ReadMem(addr, &y, sizeof(y)) && std::isfinite(y))
                        altitude = y;
                    else
                        altitude = 0.0;
                }
                bool up = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
                bool down = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 ||
                            (GetAsyncKeyState('C') & 0x8000) != 0;
                if (g_xinputGetState) {
                    XInputStateRaw st = {};
                    if (g_xinputGetState(0, &st) == ERROR_SUCCESS) {
                        if (st.gamepad.buttons & PAD_A) up = true;
                        if (st.gamepad.buttons & PAD_B) down = true;
                    }
                }
                altitude = StepFlyAltitude(altitude, up, down, g_flySpeed.load(), dt);
                float outY = static_cast<float>(altitude);
                if (!WriteMem(addr, &outY, sizeof(outY))) {
                    g_flyEnabled.store(false);
                    g_flyYAddr.store(0);
                    Log("[Fly] Lost Player Y address - Fly disabled. Re-scan XYZ.");
                }
            }
            wasOn = g_flyEnabled.load();
        } else {
            wasOn = false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

// ---------------------------------------------------------------- profiles
static std::string ReadIniString(const std::string& path, const std::string& section,
                                 const std::string& key, const std::string& def = "") {
    char buf[4096] = {0};
    GetPrivateProfileStringA(section.c_str(), key.c_str(), def.c_str(), buf,
                             sizeof(buf), path.c_str());
    return std::string(buf);
}

static std::vector<std::string> SplitComma(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        size_t j = s.find(',', i);
        if (j == std::string::npos) j = s.size();
        std::string tok = TrimCopy(s.substr(i, j - i));
        if (!tok.empty()) out.push_back(tok);
        i = j + 1;
    }
    return out;
}

static std::string ProfileFilePath(int idx) {
    const char* names[2] = {"v112-default.ini", "v112-vr.ini"};
    const char* dirs[3] = {"profiles\\", "", "..\\profiles\\"};
    for (auto d : dirs) {
        std::string p = g_exeDir + d + names[idx];
        if (FileExists(p)) return p;
        std::string p2 = std::string(d) + names[idx];
        if (FileExists(p2)) return p2;
    }
    return std::string("profiles\\") + names[idx];
}

static void AddBuiltInPresets() {
    const char* names[] = {"Health (God Mode)", "Stamina", "Hunger",
                           "Thirst",         "Sanity",  "Armor", "Fly: Player Y",
                           "Build: No Resource (BuildHack)", "Build: Instant Build (BuildHack)"};
    g_entries.clear();
    g_profileEntryCount = 9;
    for (auto n : names) {
        Entry e;
        e.name = n;
        if (IsBuildEntryName(e.name)) {
            e.type = ValueType::Byte;
            e.freezeD = 1.0;
            e.freezeI = 1;
        } else {
            e.type = ValueType::Float;
            e.freezeD = IsFlyEntryName(e.name) ? 0.0 : 100.0;
            e.freezeI = IsFlyEntryName(e.name) ? 0 : 100;
        }
        g_entries.push_back(e);
    }
}

static void LoadProfile(int idx) {
    g_profileIndex = idx;
    g_entries.clear();
    g_profileEntryCount = 0;
    std::string path = ProfileFilePath(idx);
    if (!FileExists(path)) {
        Log("[Profile] File not found: " + path + " - using built-in presets.");
        AddBuiltInPresets();
        if (idx == 1) {
            g_profileProcesses = {"TheForestVR.exe", "TheForest.exe", "TheForest_DX11.exe"};
            g_profileModule = "TheForestVR.exe";
            g_profileName = "v1.12 VR (built-in)";
        } else {
            g_profileProcesses = {"TheForest.exe", "TheForestVR.exe", "TheForest_DX11.exe"};
            g_profileModule = "TheForest.exe";
            g_profileName = "v1.12 Default (built-in)";
        }
        return;
    }
    g_profileName = ReadIniString(path, "Profile", "Name", idx == 1 ? "VR" : "Default");
    g_profileProcesses = SplitComma(ReadIniString(
        path, "Profile", "Processes", idx == 1 ? "TheForestVR.exe" : "TheForest.exe"));
    g_profileModule =
        ReadIniString(path, "Profile", "Module", g_profileProcesses.empty() ? "" : g_profileProcesses[0]);
    long count = GetPrivateProfileIntA("Profile", "EntryCount", 0, path.c_str());
    for (long i = 1; i <= count; ++i) {
        std::string sec = "Entry" + std::to_string(i);
        Entry e;
        e.name = ReadIniString(path, sec, "Name", "Entry " + std::to_string(i));
        ValueType vt;
        std::string ts = ReadIniString(path, sec, "Type", "float");
        e.type = ParseValueType(ts, vt) ? vt : ValueType::Float;
        e.patternStr = TrimCopy(ReadIniString(path, sec, "Pattern", ""));
        if (!e.patternStr.empty()) ParsePattern(e.patternStr, e.pattern);
        bool ok = false;
        e.patternOffset = ParseSigned(ReadIniString(path, sec, "PatternOffset", "0"), ok);
        e.pointerModule = TrimCopy(ReadIniString(path, sec, "PointerModule", ""));
        e.pointerOffsets = ParseOffsetList(ReadIniString(path, sec, "PointerOffsets", ""));
        std::string fv = TrimCopy(ReadIniString(path, sec, "FreezeValue", "100"));
        e.freezeD = std::atof(fv.c_str());
        e.freezeI = static_cast<int64_t>(std::atoll(fv.c_str()));
        g_entries.push_back(e);
    }
    g_profileEntryCount = g_entries.size();
    if (g_entries.empty()) AddBuiltInPresets();
    Log("[Profile] Loaded: " + g_profileName + " (" + std::to_string(g_entries.size()) +
        " entries) from " + path);
}

// ---------------------------------------------------------------- saved state
static std::string StatePath() { return g_exeDir + "trainer.ini"; }

static void SaveState() {
    std::string path = StatePath();
    char buf[64];
    for (size_t i = 0; i < g_entries.size(); ++i) {
        std::string sec = "Entry" + std::to_string(i);
        std::snprintf(buf, sizeof(buf), "%.6g", g_entries[i].freezeD);
        WritePrivateProfileStringA(sec.c_str(), "Freeze", buf, path.c_str());
        WritePrivateProfileStringA(sec.c_str(), "Enabled", g_entries[i].enabled ? "1" : "0", path.c_str());
    }
    // Persist finder-recovered custom entries as module-relative offsets.
    size_t customCount = g_entries.size() > g_profileEntryCount
                             ? g_entries.size() - g_profileEntryCount
                             : 0;
    WritePrivateProfileStringA("Meta", "CustomCount", std::to_string(customCount).c_str(), path.c_str());
    WritePrivateProfileStringA("Meta", "ProfileIndex", std::to_string(g_profileIndex).c_str(), path.c_str());
    size_t ci = 0;
    for (size_t i = g_profileEntryCount; i < g_entries.size(); ++i, ++ci) {
        std::string sec = "Custom" + std::to_string(ci);
        const Entry& e = g_entries[i];
        WritePrivateProfileStringA(sec.c_str(), "Name", e.name.c_str(), path.c_str());
        WritePrivateProfileStringA(sec.c_str(), "Type", ValueTypeName(e.type), path.c_str());
        WritePrivateProfileStringA(sec.c_str(), "RelModule", e.relModule.c_str(), path.c_str());
        std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(e.relOffset));
        WritePrivateProfileStringA(sec.c_str(), "RelOffset", buf, path.c_str());
    }
}

static void LoadStateIntoEntries() {
    std::string path = StatePath();
    if (!FileExists(path)) return;
    for (size_t i = 0; i < g_entries.size(); ++i) {
        std::string sec = "Entry" + std::to_string(i);
        std::string fv = ReadIniString(path, sec, "Freeze", "");
        if (!fv.empty()) {
            g_entries[i].freezeD = std::atof(fv.c_str());
            g_entries[i].freezeI = static_cast<int64_t>(std::atoll(fv.c_str()));
        }
        g_entries[i].enabled = ReadIniString(path, sec, "Enabled", "0") == "1";
    }
    // Fly is driven by its own loop, never by the freeze list.
    for (auto& e : g_entries)
        if (IsFlyEntryName(e.name)) e.enabled = false;
    // The two Build entries are one shared game flag: restore them in sync.
    {
        bool anyBuildOn = false;
        for (const auto& e : g_entries)
            if (IsBuildEntryName(e.name) && e.enabled) anyBuildOn = true;
        for (auto& e : g_entries)
            if (IsBuildEntryName(e.name)) e.enabled = anyBuildOn;
    }
    long cc = GetPrivateProfileIntA("Meta", "CustomCount", 0, path.c_str());
    for (long i = 0; i < cc; ++i) {
        std::string sec = "Custom" + std::to_string(i);
        Entry e;
        e.name = ReadIniString(path, sec, "Name", "Custom");
        ValueType vt;
        e.type = ParseValueType(ReadIniString(path, sec, "Type", "float"), vt) ? vt : ValueType::Float;
        e.relModule = ReadIniString(path, sec, "RelModule", "");
        bool ok = false;
        e.relOffset = ParseUnsigned(ReadIniString(path, sec, "RelOffset", "0"), ok);
        e.hasRel = ok && !e.relModule.empty();
        // Freeze/enabled for customs were saved under sections after presets
        // only if indices align; re-read by overall index when available.
        std::string fv = ReadIniString(path, "Entry" + std::to_string(g_profileEntryCount + i), "Freeze", "");
        if (!fv.empty()) {
            e.freezeD = std::atof(fv.c_str());
            e.freezeI = static_cast<int64_t>(std::atoll(fv.c_str()));
        }
        e.enabled = ReadIniString(path, "Entry" + std::to_string(g_profileEntryCount + i), "Enabled", "0") == "1";
        if (e.hasRel) g_entries.push_back(e);
    }
    if (cc > 0) Log("[State] Restored " + std::to_string(cc) + " custom finder entr(ies) from trainer.ini");
}

// ---------------------------------------------------------------- attach/detach
static void RefreshEntryList();
static void RefreshResultList();
static void UpdateStatusText();

static void Detach(bool becauseGone) {
    if (g_proc) {
        CloseHandle(g_proc);
        g_proc = nullptr;
    }
    g_pid = 0;
    g_procName.clear();
    g_modules.clear();
    g_mainBase = 0;
    g_mainSize = 0;
    for (auto& e : g_entries) e.address = 0;
    g_flyEnabled.store(false);
    g_flyYAddr.store(0);
    g_hits.clear();
    g_posHits.clear();
    g_resultKind = 0;
    RefreshEntryList();
    RefreshResultList();
    UpdateStatusText();
    if (becauseGone) Log("[Attach] Game process closed. Waiting for relaunch...");
}

// (Re)enumerate the target's modules and cache the main module base.
// Returns false when the snapshot is not ready yet - this happens when the
// trainer polls attach in the same instant Steam creates the game process.
// Callers must retry instead of caching a permanent base=0x0.
static bool RefreshModuleBase() {
    if (!g_proc || !g_pid) return false;
    if (!EnumModulesOf(g_pid, g_modules) || g_modules.empty()) return false;
    const ModuleInfo* mainMod = FindModule(g_profileModule);
    if (!mainMod) mainMod = &g_modules[0];
    if (!mainMod || !mainMod->base) return false;
    g_mainBase = mainMod->base;
    g_mainSize = mainMod->size;
    g_pointerSize = DetectPointerSize(g_proc, g_mainBase);
    return true;
}

static void TryAttach() {
    if (g_proc) return;
    DWORD pid = FindProcessPid(g_profileProcesses);
    if (!pid) return;
    HANDLE proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!proc) {
        proc = OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ |
                               PROCESS_QUERY_INFORMATION | SYNCHRONIZE,
                           FALSE, pid);
    }
    if (!proc) {
        Log("[Attach] Found game PID " + std::to_string(pid) +
            " but OpenProcess failed. Run the trainer as Administrator.");
        return;
    }
    g_proc = proc;
    g_pid = pid;
    char exeBuf[MAX_PATH] = {0};
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32 pe = {};
        pe.dwSize = sizeof(pe);
        if (Process32First(snap, &pe)) {
            do {
                if (pe.th32ProcessID == pid) { g_procName = pe.szExeFile; break; }
            } while (Process32Next(snap, &pe));
        }
        CloseHandle(snap);
    }
    if (g_procName.empty()) g_procName = g_profileProcesses.empty() ? "game" : g_profileProcesses[0];
    (void)exeBuf;

    if (!RefreshModuleBase()) {
        // Game process exists but its modules are not ready yet (just
        // spawned). Drop this attempt silently; the timer polls again.
        CloseHandle(g_proc);
        g_proc = nullptr;
        g_pid = 0;
        g_procName.clear();
        g_modules.clear();
        return;
    }
    Log("[Attach] " + g_procName + " PID " + std::to_string(pid) + " base=" + FormatAddr(g_mainBase) +
        " (" + std::to_string(g_pointerSize) + "-byte pointers)");
    ResolveAllEntries(true);
    {
        size_t unresolved = 0;
        for (const auto& e : g_entries)
            if (!e.address) ++unresolved;
        if (unresolved > 0)
            Log("[Attach] " + std::to_string(unresolved) +
                " preset(s) have no address yet - ON/OFF alone does nothing until "
                "resolved (Value Finder tutorial in README, or use the BepInEx plugin).");
    }
    RefreshEntryList();
    UpdateStatusText();
}

static bool ProcessAlive() {
    if (!g_proc) return false;
    if (WaitForSingleObject(g_proc, 0) == WAIT_OBJECT_0) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(g_proc, &code)) return false;
    return code == STILL_ACTIVE;
}

// ---------------------------------------------------------------- UI refresh
static void RefreshEntryList() {
    if (!g_entryList) return;
    int sel = static_cast<int>(SendMessageA(g_entryList, LB_GETCURSEL, 0, 0));
    SendMessageA(g_entryList, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < g_entries.size(); ++i) {
        const Entry& e = g_entries[i];
        char buf[512];
        std::string addr = e.address ? FormatAddr(e.address) : std::string("not found");
        bool displayOn = IsFlyEntryName(e.name) ? g_flyEnabled.load() : e.enabled;
        std::snprintf(buf, sizeof(buf), "[%s] %s | %s | %s | freeze=%s | F%zu",
                      displayOn ? "ON " : "OFF", e.name.c_str(), ValueTypeName(e.type),
                      addr.c_str(), FormatValue(e.type, e.freezeD, e.freezeI).c_str(), i + 1);
        SendMessageA(g_entryList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf));
    }
    if (sel >= 0 && sel < static_cast<int>(g_entries.size()))
        SendMessageA(g_entryList, LB_SETCURSEL, sel, 0);
}

static void RefreshResultList() {
    if (!g_resultList) return;
    SendMessageA(g_resultList, LB_RESETCONTENT, 0, 0);
    if (g_resultKind == 1) {
        size_t showP = std::min<size_t>(g_posHits.size(), 500);
        for (size_t i = 0; i < showP; ++i) {
            char buf[256];
            std::snprintf(buf, sizeof(buf), "POS 0x%llX  x=%.2f y=%.2f z=%.2f",
                          static_cast<unsigned long long>(g_posHits[i].base),
                          static_cast<double>(g_posHits[i].x),
                          static_cast<double>(g_posHits[i].y),
                          static_cast<double>(g_posHits[i].z));
            SendMessageA(g_resultList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf));
        }
        return;
    }
    size_t show = std::min<size_t>(g_hits.size(), 500);
    for (size_t i = 0; i < show; ++i) {
        char buf[256];
        std::snprintf(buf, sizeof(buf), "0x%llX = %s",
                      static_cast<unsigned long long>(g_hits[i].address),
                      FormatValue(g_finderType, g_hits[i].dval, g_hits[i].ival).c_str());
        SendMessageA(g_resultList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf));
    }
}

static void UpdateStatusText() {
    if (!g_status) return;
    std::string s;
    if (g_proc) {
        s = "Attached: " + g_procName + "  PID " + std::to_string(g_pid) +
            "  Base " + FormatAddr(g_mainBase) + "  Profile: " + g_profileName;
    } else {
        s = "Not attached - waiting for ";
        for (size_t i = 0; i < g_profileProcesses.size(); ++i) {
            if (i) s += " / ";
            s += g_profileProcesses[i];
        }
        s += "...  (start the game, trainer attaches automatically)";
    }
    SetWindowTextA(g_status, s.c_str());
}

// Point Fly at a player-Y float address and mirror it into the
// "Fly: Player Y" entry so the list shows where Fly is bound.
static void SetFlyYAddress(uintptr_t addrY, const std::string& desc) {
    if (!addrY) return;
    g_flyYAddr.store(addrY);
    g_flyEnabled.store(false);
    if (g_flyToggleBtn) SetWindowTextA(g_flyToggleBtn, "Toggle Fly (F7)");
    int flyIdx = -1;
    for (size_t i = 0; i < g_entries.size(); ++i)
        if (IsFlyEntryName(g_entries[i].name)) { flyIdx = static_cast<int>(i); break; }
    if (flyIdx < 0) {
        Entry e;
        e.name = "Fly: Player Y";
        e.type = ValueType::Float;
        e.freezeD = 0.0;
        e.freezeI = 0;
        g_entries.push_back(e);
        flyIdx = static_cast<int>(g_entries.size()) - 1;
    }
    Entry& fly = g_entries[static_cast<size_t>(flyIdx)];
    fly.address = addrY;
    fly.type = ValueType::Float;
    fly.enabled = false;
    fly.hasRel = false;
    fly.relModule.clear();
    fly.relOffset = 0;
    for (const auto& m : g_modules) {
        if (addrY >= m.base && addrY < m.base + m.size) {
            fly.relModule = m.name;
            fly.relOffset = static_cast<uint64_t>(addrY - m.base);
            fly.hasRel = true;
            break;
        }
    }
    g_flyEntryName = fly.name;
    RefreshEntryList();
    Log("[Fly] Player Y bound @ " + FormatAddr(addrY) + " (" + desc + ")" +
        (fly.hasRel ? " - module-relative, survives restart via " + fly.relModule
                    : " - heap address, session only (re-scan XYZ after game restart)"));
    Log("[Fly] Press F7 (or the Toggle Fly button) to fly. Hold SPACE = up, CTRL/C = down. "
        "Horizontal movement is still the game's normal WASD/stick. God Mode (F1) recommended.");
}

static void ToggleFly() {
    // Adopt the Fly entry's resolved address if we do not have one yet
    // (e.g. it was re-resolved after a re-attach).
    if (!g_flyYAddr.load()) {
        for (const auto& e : g_entries) {
            if (IsFlyEntryName(e.name) && e.address) {
                g_flyYAddr.store(e.address);
                g_flyEntryName = e.name;
                break;
            }
        }
    }
    bool turningOn = !g_flyEnabled.load();
    if (turningOn) {
        uintptr_t addr = g_flyYAddr.load();
        if (!addr) {
            Log("[Fly] No Player Y address yet. Use 'Scan XYZ' with the F2 overlay "
                "coordinates (tutorial in README), or find Y with the Value Finder and "
                "click 'Use selected entry as Fly Y'.");
            return;
        }
        float y = 0.0f;
        if (!ReadMem(addr, &y, sizeof(y)) || !std::isfinite(y)) {
            Log("[Fly] Player Y @ " + FormatAddr(addr) + " is not readable - re-scan XYZ.");
            g_flyYAddr.store(0);
            return;
        }
        // Re-read the editable speed (m/s) from the UI.
        if (g_flySpeedEdit) {
            double s = std::atof(GetText(g_flySpeedEdit).c_str());
            if (s > 0.5 && s < 100.0) g_flySpeed.store(s);
        }
    }
    g_flyEnabled.store(turningOn);
    if (g_flyToggleBtn)
        SetWindowTextA(g_flyToggleBtn, turningOn ? "Fly: ON (F7)" : "Toggle Fly (F7)");
    Log(turningOn
            ? "[Fly] ON - SPACE up / CTRL or C down (gamepad A/B in VR Companion). F7 again to land."
            : "[Fly] OFF - gravity is yours again.");
    RefreshEntryList();
    SaveState();
}

static void ToggleEntry(size_t idx) {
    if (idx >= g_entries.size()) return;
    // The Fly slot is not a freeze entry: F7 / double-click toggles flight.
    if (IsFlyEntryName(g_entries[idx].name)) { ToggleFly(); return; }
    // Both Build slots drive ONE game flag (Cheats.Creative / dev-console
    // `buildhack`): No Resource and Instant Build always switch together,
    // exactly like the game's own buildhack. F8 and F9 are the same switch.
    if (IsBuildEntryName(g_entries[idx].name)) {
        uintptr_t sharedAddr = 0;
        bool anyOn = false;
        for (const auto& e : g_entries) {
            if (!IsBuildEntryName(e.name)) continue;
            if (e.enabled) anyOn = true;
            if (!sharedAddr && e.address) sharedAddr = e.address;
        }
        bool turningOn = !anyOn;
        if (turningOn && !sharedAddr) {
            Log("[Build] BuildHack flag address not found yet. Find it once with the "
                "Value Finder: type byte, scan 0, in-game dev console 'buildhack on', "
                "Next Scan exact 1 (tutorial in README), then assign/use that byte entry - "
                "or add a Pattern/Pointer for it in profiles/*.ini.");
            return;
        }
        for (auto& e : g_entries) {
            if (!IsBuildEntryName(e.name)) continue;
            e.enabled = turningOn;
            if (sharedAddr && !e.address) e.address = sharedAddr;
            e.type = ValueType::Byte;
            e.freezeI = 1;
            e.freezeD = 1.0;
        }
        if (!turningOn && sharedAddr) {
            uint8_t zero = 0;
            WriteMem(sharedAddr, &zero, 1);  // restore normal resource costs immediately
        }
        Log(turningOn
                ? "[Build] BuildHack ON (No Resource + Instant Build) - hold the in-game Build button to fill blueprints fast."
                : "[Build] BuildHack OFF - normal resource costs restored.");
        RefreshEntryList();
        SaveState();
        return;
    }
    g_entries[idx].enabled = !g_entries[idx].enabled;
    Log(std::string("[Hotkey] ") + g_entries[idx].name + (g_entries[idx].enabled ? " freeze ON" : " freeze OFF"));
    RefreshEntryList();
    SaveState();
}

// ---------------------------------------------------------------- finder scans
static bool RegionReadable(const MEMORY_BASIC_INFORMATION& mbi) {
    return mbi.State == MEM_COMMIT && IsReadableProtect(mbi.Protect);
}

static void FinderFirstScan(ValueType type, double operandD, int64_t operandI) {
    g_hits.clear();
    const size_t step = ValueSize(type);
    bool truncated = false;
    uintptr_t addr = 0;
    MEMORY_BASIC_INFORMATION mbi = {};
    std::vector<uint8_t> buf(1 << 20);
    while (!truncated && VirtualQueryEx(g_proc, reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi))) {
        uintptr_t rBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        uintptr_t rEnd = rBase + mbi.RegionSize;
        if (RegionReadable(mbi)) {
            uintptr_t cur = rBase;
            while (cur < rEnd) {
                size_t want = static_cast<size_t>(
                    std::min<uintptr_t>(buf.size(), rEnd - cur));
                SIZE_T got = 0;
                if (ReadProcessMemory(g_proc, reinterpret_cast<LPCVOID>(cur),
                                      buf.data(), want, &got) && got >= step) {
                    size_t baseOff = static_cast<size_t>(cur - rBase);
                    size_t first = (step - (baseOff % step)) % step;
                    for (size_t o = first; o + step <= got; o += step) {
                        const uint8_t* p = buf.data() + o;
                        bool match;
                        if (IsFloatType(type)) {
                            double v = ReadAsDouble(p, type);
                            if (std::isnan(v) || std::isinf(v)) continue;
                            match = CompareFloat(v, v, operandD, ScanMode::Exact);
                        } else {
                            int64_t v = ReadAsInt(p, type);
                            match = CompareInt(v, v, operandI, ScanMode::Exact);
                        }
                        if (match) {
                            FinderHit h;
                            h.address = cur + o;
                            h.dval = ReadAsDouble(p, type);
                            h.ival = ReadAsInt(p, type);
                            g_hits.push_back(h);
                            if (g_hits.size() >= 1000000) { truncated = true; break; }
                        }
                    }
                }
                cur += buf.size();
            }
        }
        if (rEnd <= addr) break;
        addr = rEnd;
    }
    if (truncated)
        Log("[Finder] Too many matches (>1,000,000) - scan aborted. Use Next Scan filters "
            "with a more specific value, or take damage/heal before a First Scan flow.");
}

static void FinderNextScan(ValueType type, ScanMode mode, double operandD, int64_t operandI) {
    std::vector<FinderHit> keep;
    keep.reserve(g_hits.size());
    uint8_t cell[8] = {0};
    for (auto& h : g_hits) {
        if (!ReadMem(static_cast<uintptr_t>(h.address), cell, ValueSize(type))) continue;
        double curD = ReadAsDouble(cell, type);
        int64_t curI = ReadAsInt(cell, type);
        bool match = IsFloatType(type)
                         ? CompareFloat(curD, h.dval, operandD, mode)
                         : CompareInt(curI, h.ival, operandI, mode);
        if (match) {
            FinderHit nh = h;
            nh.dval = curD;
            nh.ival = curI;
            keep.push_back(nh);
        }
    }
    g_hits.swap(keep);
}

// ---------------------------------------------------------------- XYZ scan (Fly)
// Finds consecutive float triples (X,Y,Z) within tolerance of the coordinates
// from the game's F2 debug overlay. A triple matching on three axes at once
// is rare in random data, so the candidate list stays small; refine by
// moving in-game and re-scanning with the new coordinates.
static bool ReadTriple(uintptr_t base, float& x, float& y, float& z) {
    uint8_t b[12] = {0};
    if (!ReadMem(base, b, sizeof(b))) return false;
    std::memcpy(&x, b, 4);
    std::memcpy(&y, b + 4, 4);
    std::memcpy(&z, b + 8, 4);
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
}

static bool TripleNear(float x, float y, float z, double cx, double cy, double cz, double tol) {
    return std::fabs(x - cx) <= tol && std::fabs(y - cy) <= tol && std::fabs(z - cz) <= tol;
}

static void ScanXYZPass(bool privateOnly, double cx, double cy, double cz, double tol,
                        std::vector<PosHit>& out, bool& truncated) {
    const size_t chunkSize = 1 << 20;
    std::vector<uint8_t> buf(chunkSize + 16);
    uintptr_t addr = 0;
    MEMORY_BASIC_INFORMATION mbi = {};
    while (!truncated && VirtualQueryEx(g_proc, reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi))) {
        uintptr_t rBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        uintptr_t rEnd = rBase + mbi.RegionSize;
        bool typeOk = !privateOnly || mbi.Type == MEM_PRIVATE;
        if (RegionReadable(mbi) && typeOk) {
            uintptr_t cur = rBase;
            while (cur < rEnd && !truncated) {
                size_t want = static_cast<size_t>(std::min<uintptr_t>(chunkSize + 16, rEnd - cur));
                SIZE_T got = 0;
                if (ReadProcessMemory(g_proc, reinterpret_cast<LPCVOID>(cur),
                                      buf.data(), want, &got) && got >= 12) {
                    uintptr_t baseOff = cur - rBase;
                    size_t first = static_cast<size_t>((4 - (baseOff % 4)) % 4);
                    for (size_t o = first; o + 12 <= got; o += 4) {
                        float x, y, z;
                        std::memcpy(&x, buf.data() + o, 4);
                        std::memcpy(&y, buf.data() + o + 4, 4);
                        std::memcpy(&z, buf.data() + o + 8, 4);
                        if (!TripleNear(x, y, z, cx, cy, cz, tol)) continue;
                        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) continue;
                        PosHit h;
                        h.base = static_cast<uint64_t>(cur + o);
                        h.x = x; h.y = y; h.z = z;
                        if (!out.empty() && out.back().base == h.base) continue;  // chunk overlap
                        out.push_back(h);
                        if (out.size() >= 100000) { truncated = true; break; }
                    }
                }
                cur += chunkSize;
            }
        }
        if (rEnd <= addr) break;
        addr = rEnd;
    }
}

static void RunXYZScan(bool refine) {
    if (!g_proc) { Log("[Fly] Not attached to the game yet."); return; }
    if (g_scanning.load()) { Log("[Fly] A scan is already running..."); return; }
    double cx = std::atof(GetText(g_flyXEdit).c_str());
    double cy = std::atof(GetText(g_flyYEdit).c_str());
    double cz = std::atof(GetText(g_flyZEdit).c_str());
    const double tol = 1.5;  // F2 overlay rounds coordinates; actual floats differ by <1
    bool doRefine = refine && !g_posHits.empty();
    g_scanning.store(true);
    Log(std::string("[Fly] ") + (doRefine ? "Re-scanning XYZ (refining candidates)" : "Scanning XYZ triples") +
        " near x=" + GetText(g_flyXEdit) + " y=" + GetText(g_flyYEdit) + " z=" + GetText(g_flyZEdit) +
        " +/-1.5 ...");
    std::thread([doRefine, cx, cy, cz, tol]() {
        std::vector<PosHit> local;
        if (doRefine) {
            for (const auto& h : g_posHits) {
                float x, y, z;
                if (ReadTriple(static_cast<uintptr_t>(h.base), x, y, z) &&
                    TripleNear(x, y, z, cx, cy, cz, tol)) {
                    PosHit nh = h;
                    nh.x = x; nh.y = y; nh.z = z;
                    local.push_back(nh);
                }
            }
        } else {
            bool truncated = false;
            ScanXYZPass(true, cx, cy, cz, tol, local, truncated);  // player object: private heap
            if (local.empty() && !truncated) {
                Log("[Fly] No XYZ triple in private memory - widening scan to all readable memory...");
                ScanXYZPass(false, cx, cy, cz, tol, local, truncated);
            }
            if (truncated)
                Log("[Fly] Too many XYZ candidates (>100,000) - scan stopped. "
                    "Use more precise coordinates (with decimals from F2) if shown.");
        }
        g_posHits.swap(local);
        g_resultKind = 1;
        g_scanning.store(false);
        PostMessageA(g_hwnd, WM_APP_POSDONE, 0, 0);
    }).detach();
}

static void RunFinderScan(bool first) {
    if (!g_proc) { Log("[Finder] Not attached to the game yet."); return; }
    if (g_scanning.load()) { Log("[Finder] A scan is already running..."); return; }
    int ti = static_cast<int>(SendMessageA(g_typeCombo, CB_GETCURSEL, 0, 0));
    static const ValueType types[] = {ValueType::Float, ValueType::Double, ValueType::Int32,
                                      ValueType::Int64, ValueType::Byte};
    ValueType type = types[(ti >= 0 && ti < 5) ? ti : 0];
    g_finderType = type;
    g_resultKind = 0;  // results list shows Value Finder hits again
    std::string vs = GetText(g_findValue);
    double dval = std::atof(vs.c_str());
    int64_t ival = static_cast<int64_t>(std::atoll(vs.c_str()));
    int mi = static_cast<int>(SendMessageA(g_modeCombo, CB_GETCURSEL, 0, 0));
    ScanMode mode = static_cast<ScanMode>((mi >= 0 && mi < 7) ? mi : 0);

    if (!first && g_hits.empty()) {
        Log("[Finder] No stored results - run First Scan first.");
        return;
    }
    g_scanning.store(true);
    Log(std::string("[Finder] ") + (first ? "First" : "Next") + " scan (" + ValueTypeName(type) +
        (first ? ", exact=" : ", mode=") + (first ? vs : ScanModeName(mode)) + ") ...");
    std::thread([first, type, mode, dval, ival]() {
        if (first)
            FinderFirstScan(type, dval, ival);
        else
            FinderNextScan(type, mode, dval, ival);
        g_scanning.store(false);
        PostMessageA(g_hwnd, WM_APP_SCANDONE, 0, 0);
    }).detach();
}

// ---------------------------------------------------------------- Add Item via dev console
// The external trainer cannot call game methods, so it drives the game's
// own dev console: focus the game window, open it with F1, type
// "additem <id>", Enter, close it. Requires the dev console to be enabled
// (Allow Cheats ON + 'developermodeon' typed at the title screen); the UI
// checkbox gates this so keys are never typed into a normal game session.
struct EnumWinCtx {
    DWORD pid = 0;
    HWND hwnd = nullptr;
};

static BOOL CALLBACK EnumWinProc(HWND h, LPARAM lp) {
    EnumWinCtx* ctx = reinterpret_cast<EnumWinCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == ctx->pid && IsWindowVisible(h) && GetWindowTextLengthA(h) > 0) {
        ctx->hwnd = h;
        return FALSE;
    }
    return TRUE;
}

static HWND FindGameWindow() {
    EnumWinCtx ctx;
    ctx.pid = g_pid;
    EnumWindows(EnumWinProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.hwnd;
}

static void SendVkDownUp(WORD vk, bool down) {
    INPUT inp = {};
    inp.type = INPUT_KEYBOARD;
    inp.ki.wVk = vk;
    inp.ki.wScan = static_cast<WORD>(MapVirtualKeyA(vk, MAPVK_VK_TO_VSC));
    inp.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    SendInput(1, &inp, sizeof(inp));
}

static void TapVkConsole(WORD vk) {
    SendVkDownUp(vk, true);
    Sleep(60);
    SendVkDownUp(vk, false);
    Sleep(60);
}

static void TypeCharConsole(char c) {
    SHORT ks = VkKeyScanA(c);
    if (ks == 0) return;
    WORD vk = static_cast<WORD>(LOWORD(ks));
    bool needShift = (HIWORD(ks) & 1) != 0;
    if (needShift) SendVkDownUp(VK_SHIFT, true);
    SendVkDownUp(vk, true);
    Sleep(35);
    SendVkDownUp(vk, false);
    if (needShift) SendVkDownUp(VK_SHIFT, false);
    Sleep(35);
}

static void AddItemViaConsole(int itemId, const std::string& itemName, bool useName) {
    if (!g_proc) { Log("[Item] Not attached to the game yet."); return; }
    if (g_consoleTyping.load()) { Log("[Item] Already sending a command..."); return; }
    if (!g_consoleChk || SendMessageA(g_consoleChk, BM_GETCHECK, 0, 0) != BST_CHECKED) {
        Log("[Item] Tick 'Dev console aktif (developermodeon)' first - the trainer will type into the game console.");
        return;
    }
    HWND game = FindGameWindow();
    if (!game) { Log("[Item] Game window not found."); return; }
    g_consoleTyping.store(true);
    std::thread([game, itemId, itemName, useName]() {
        SetForegroundWindow(game);
        Sleep(350);
        if (GetForegroundWindow() != game) {
            Log("[Item] Could not focus the game window - click into the game, then try again.");
            g_consoleTyping.store(false);
            return;
        }
        TapVkConsole(VK_F1);  // open dev console
        Sleep(450);
        // The game console accepts an item name OR id (`additem <itemName|itemId>`);
        // its parser rejoins all words after the command, so multi-word names work.
        std::string cmd = useName ? ("additem " + itemName) : ("additem " + std::to_string(itemId));
        for (char c : cmd) TypeCharConsole(c);
        Sleep(120);
        TapVkConsole(VK_RETURN);
        Sleep(350);
        TapVkConsole(VK_F1);  // close dev console
        Log("[Item] Sent '" + cmd + "' (" + itemName + "). If nothing was added, check: "
            "Options > Gameplay > Allow Cheats = ON, and 'developermodeon' typed at the title screen.");
        g_consoleTyping.store(false);
    }).detach();
}

// ---------------------------------------------------------------- XInput / hotkeys
static void InitXInput() {
    const char* dlls[] = {"xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll"};
    for (auto d : dlls) {
        HMODULE h = LoadLibraryA(d);
        if (h) {
            g_xinputGetState = reinterpret_cast<PFN_XInputGetState>(
                reinterpret_cast<void*>(GetProcAddress(h, "XInputGetState")));
            if (g_xinputGetState) return;
        }
    }
}

static void PollGamepad() {
    if (!g_xinputGetState) return;
    if (!SendMessageA(g_vrChk, BM_GETCHECK, 0, 0)) return;  // VR companion only
    XInputStateRaw st = {};
    if (g_xinputGetState(0, &st) != ERROR_SUCCESS) return;
    WORD now = st.gamepad.buttons;
    WORD pressed = static_cast<WORD>(now & ~g_prevPadButtons);
    g_prevPadButtons = now;
    if (!pressed) return;
    const WORD DPAD_UP = 0x0001, DPAD_DOWN = 0x0002, DPAD_LEFT = 0x0004, DPAD_RIGHT = 0x0008;
    const WORD START = 0x0010, BACK = 0x0020, LB = 0x0100, RB = 0x0200;
    const WORD X = 0x4000, Y = 0x8000, A = 0x1000, B = 0x2000;
    if (pressed & DPAD_UP) ToggleEntry(0);
    if (pressed & DPAD_RIGHT) ToggleEntry(1);
    if (pressed & DPAD_DOWN) ToggleEntry(2);
    if (pressed & DPAD_LEFT) ToggleEntry(3);
    if (pressed & X) ToggleEntry(4);
    if (pressed & Y) ToggleEntry(5);
    if (pressed & A) ToggleEntry(6);
    if (pressed & B) ToggleEntry(7);
    if (pressed & LB) ToggleEntry(7);  // LB toggles BuildHack (No Resource + Instant Build)
    if (pressed & RB) ToggleFly();  // RB toggles Fly; A/B held = up/down (in FlyLoop)
    if (pressed & START) {
        g_windowVisible = !g_windowVisible;
        ShowWindow(g_hwnd, g_windowVisible ? SW_SHOW : SW_HIDE);
    }
    if (pressed & BACK) {
        // Back toggles VR companion checkbox state.
        LRESULT c = SendMessageA(g_vrChk, BM_GETCHECK, 0, 0);
        SendMessageA(g_vrChk, BM_SETCHECK, c == BST_CHECKED ? BST_UNCHECKED : BST_CHECKED, 0);
        SendMessageA(g_hwnd, WM_COMMAND, MAKEWPARAM(IDC_VRCHK, BN_CLICKED),
                     reinterpret_cast<LPARAM>(g_vrChk));
    }
}

static bool g_prevKeys[256] = {0};
static bool KeyPressedEdge(int vk) {
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool edge = down && !g_prevKeys[vk & 0xFF];
    g_prevKeys[vk & 0xFF] = down;
    return edge;
}

static void PollHotkeys() {
    if (g_consoleTyping.load()) return;  // keys are being typed into the game console
    if (KeyPressedEdge(VK_INSERT)) {
        g_windowVisible = !g_windowVisible;
        ShowWindow(g_hwnd, g_windowVisible ? SW_SHOW : SW_HIDE);
    }
    if (KeyPressedEdge(VK_END)) {
        PostMessageA(g_hwnd, WM_CLOSE, 0, 0);
        return;
    }
    for (int i = 0; i < 9; ++i) {  // F1..F9 = entries 0..8 (F8/F9 are the BuildHack pair)
        if (KeyPressedEdge(VK_F1 + i)) ToggleEntry(i);
    }
    // Numpad mirrors F1..F6 (handy with a VR keyboard / one hand free).
    for (int i = 0; i < 6; ++i) {
        if (KeyPressedEdge(VK_NUMPAD1 + i)) ToggleEntry(i);
    }
    if (KeyPressedEdge(VK_NUMPAD7)) ToggleFly();
    if (KeyPressedEdge(VK_NUMPAD8)) ToggleEntry(7);
    if (KeyPressedEdge(VK_NUMPAD9)) ToggleEntry(8);
    if (KeyPressedEdge(VK_F10)) {  // VR mode moved F9 -> F10 (F9 is Instant Build now)
        LRESULT c = SendMessageA(g_vrChk, BM_GETCHECK, 0, 0);
        SendMessageA(g_vrChk, BM_SETCHECK, c == BST_CHECKED ? BST_UNCHECKED : BST_CHECKED, 0);
        SendMessageA(g_hwnd, WM_COMMAND, MAKEWPARAM(IDC_VRCHK, BN_CLICKED),
                     reinterpret_cast<LPARAM>(g_vrChk));
    }
    PollGamepad();
}

// ---------------------------------------------------------------- window proc
static HWND Make(HWND parent, const char* cls, const char* text, DWORD style,
                 int x, int y, int w, int height, int id) {
    HWND result = CreateWindowA(cls, text, style, x, y, w, height, parent,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                GetModuleHandleA(nullptr), nullptr);
    return result;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        HFONT font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        auto setFont = [&](HWND h) { if (h) SendMessageA(h, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE); };

        Make(hwnd, "STATIC", "Profile:", WS_CHILD | WS_VISIBLE, 10, 12, 55, 18, 0);
        g_profileCombo = Make(hwnd, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                              68, 10, 230, 120, IDC_PROFILE);
        SendMessageA(g_profileCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("v1.12 Default - TheForest.exe"));
        SendMessageA(g_profileCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("v1.12 VR - TheForestVR.exe"));
        SendMessageA(g_profileCombo, CB_SETCURSEL, 0, 0);
        setFont(g_profileCombo);

        g_vrChk = Make(hwnd, "BUTTON", "VR Companion Mode", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                       310, 12, 170, 20, IDC_VRCHK);
        setFont(g_vrChk);

        g_status = Make(hwnd, "STATIC", "Not attached...", WS_CHILD | WS_VISIBLE, 10, 38, 750, 18, IDC_STATUS);
        setFont(g_status);

        Make(hwnd, "STATIC", "Freeze entries (F1..F6 / gamepad toggles slots):", WS_CHILD | WS_VISIBLE, 10, 62, 370, 18, 0);
        g_entryList = Make(hwnd, "LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | LBS_NOTIFY,
                           10, 82, 375, 168, IDC_ENTRYLIST);
        setFont(g_entryList);

        Make(hwnd, "STATIC", "Freeze value:", WS_CHILD | WS_VISIBLE, 10, 256, 90, 18, 0);
        g_freezeEdit = Make(hwnd, "EDIT", "100", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                            105, 254, 90, 22, IDC_FREEZEEDIT);
        setFont(g_freezeEdit);
        HWND b1 = Make(hwnd, "BUTTON", "Apply to selected", WS_CHILD | WS_VISIBLE, 200, 254, 185, 24, IDC_APPLYFREEZE);
        setFont(b1);
        HWND b2 = Make(hwnd, "BUTTON", "Re-resolve (AOB/Pointer)", WS_CHILD | WS_VISIBLE, 10, 284, 185, 24, IDC_RESOLVEALL);
        setFont(b2);
        HWND b3 = Make(hwnd, "BUTTON", "Remove selected", WS_CHILD | WS_VISIBLE, 200, 284, 185, 24, IDC_REMOVEENTRY);
        setFont(b3);

        Make(hwnd, "STATIC", "Value Finder (find any stat address):", WS_CHILD | WS_VISIBLE, 400, 62, 360, 18, 0);
        g_typeCombo = Make(hwnd, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                           400, 82, 120, 120, IDC_FINDTYPE);
        SendMessageA(g_typeCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("float"));
        SendMessageA(g_typeCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("double"));
        SendMessageA(g_typeCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("int32"));
        SendMessageA(g_typeCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("int64"));
        SendMessageA(g_typeCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("byte/bool"));
        SendMessageA(g_typeCombo, CB_SETCURSEL, 0, 0);
        setFont(g_typeCombo);

        g_findValue = Make(hwnd, "EDIT", "100", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                           525, 82, 120, 22, IDC_FINDVALUE);
        setFont(g_findValue);
        Make(hwnd, "STATIC", "value", WS_CHILD | WS_VISIBLE, 648, 84, 40, 18, 0);

        g_modeCombo = Make(hwnd, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                           400, 110, 245, 140, IDC_FINDMODE);
        const char* modes[] = {"Exact value", "Changed", "Unchanged", "Increased",
                               "Decreased", "Increased by", "Decreased by"};
        for (auto m : modes) SendMessageA(g_modeCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
        SendMessageA(g_modeCombo, CB_SETCURSEL, 0, 0);
        setFont(g_modeCombo);

        HWND fb1 = Make(hwnd, "BUTTON", "First Scan", WS_CHILD | WS_VISIBLE, 400, 138, 120, 24, IDC_FIRSTSCAN);
        HWND fb2 = Make(hwnd, "BUTTON", "Next Scan", WS_CHILD | WS_VISIBLE, 525, 138, 120, 24, IDC_NEXTSCAN);
        setFont(fb1); setFont(fb2);

        g_resultList = Make(hwnd, "LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | LBS_NOTIFY,
                            400, 168, 360, 140, IDC_RESULTS);
        setFont(g_resultList);
        HWND fb3 = Make(hwnd, "BUTTON", "Add result to freeze list", WS_CHILD | WS_VISIBLE, 400, 314, 360, 24, IDC_ADDRESULT);
        setFont(fb3);

        // ---- Fly panel: XYZ from the in-game F2 debug overlay ----
        Make(hwnd, "STATIC", "FLY - enter X/Y/Z from the in-game F2 overlay, Scan XYZ, move, Re-scan, then Use as Fly Y:",
             WS_CHILD | WS_VISIBLE, 10, 346, 750, 18, 0);
        Make(hwnd, "STATIC", "X", WS_CHILD | WS_VISIBLE, 10, 370, 16, 18, 0);
        g_flyXEdit = Make(hwnd, "EDIT", "0", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                          28, 368, 65, 22, IDC_FLYX);
        Make(hwnd, "STATIC", "Y", WS_CHILD | WS_VISIBLE, 100, 370, 16, 18, 0);
        g_flyYEdit = Make(hwnd, "EDIT", "0", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                          118, 368, 65, 22, IDC_FLYY);
        Make(hwnd, "STATIC", "Z", WS_CHILD | WS_VISIBLE, 190, 370, 16, 18, 0);
        g_flyZEdit = Make(hwnd, "EDIT", "0", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                          208, 368, 65, 22, IDC_FLYZ);
        Make(hwnd, "STATIC", "Speed (m/s)", WS_CHILD | WS_VISIBLE, 285, 370, 85, 18, 0);
        g_flySpeedEdit = Make(hwnd, "EDIT", "8", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                              372, 368, 50, 22, IDC_FLYSPEED);
        Make(hwnd, "STATIC", "tolerance +/-1.5 (overlay rounds)", WS_CHILD | WS_VISIBLE, 432, 370, 260, 18, 0);
        setFont(g_flyXEdit); setFont(g_flyYEdit); setFont(g_flyZEdit); setFont(g_flySpeedEdit);

        HWND flyB1 = Make(hwnd, "BUTTON", "Scan / Re-scan XYZ", WS_CHILD | WS_VISIBLE, 10, 396, 185, 26, IDC_SCANXYZ);
        HWND flyB2 = Make(hwnd, "BUTTON", "Use XYZ result as Fly Y", WS_CHILD | WS_VISIBLE, 200, 396, 185, 26, IDC_USEFLYXYZ);
        HWND flyB3 = Make(hwnd, "BUTTON", "Use selected entry as Fly Y", WS_CHILD | WS_VISIBLE, 390, 396, 185, 26, IDC_USEFLYSEL);
        g_flyToggleBtn = Make(hwnd, "BUTTON", "Toggle Fly (F7)", WS_CHILD | WS_VISIBLE, 580, 396, 180, 26, IDC_TOGGLEFLY);
        setFont(flyB1); setFont(flyB2); setFont(flyB3); setFont(g_flyToggleBtn);

        // ---- Add Item picker (selectable by name/ID) ----
        Make(hwnd, "STATIC", "ADD ITEM - pilih item, lalu Add (command additem <id> via dev console game):",
             WS_CHILD | WS_VISIBLE, 10, 430, 750, 18, 0);
        g_itemCombo = Make(hwnd, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                           10, 450, 330, 220, IDC_ITEMCOMBO);
        for (int i = 0; i < kItemDefCount; ++i) {
            char buf[160];
            std::snprintf(buf, sizeof(buf), "[%d] %s", kItemDefs[i].id, kItemDefs[i].name);
            SendMessageA(g_itemCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf));
        }
        SendMessageA(g_itemCombo, CB_SETCURSEL, 0, 0);
        setFont(g_itemCombo);
        g_consoleChk = Make(hwnd, "BUTTON", "Dev console aktif (developermodeon)",
                            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 350, 452, 250, 20, IDC_CONSOLECHK);
        setFont(g_consoleChk);
        HWND itemB = Make(hwnd, "BUTTON", "Add Item", WS_CHILD | WS_VISIBLE, 610, 450, 150, 26, IDC_ADDITEMBTN);
        setFont(itemB);
        g_useNameChk = Make(hwnd, "BUTTON", "Kirim pakai nama",
                            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 10, 479, 180, 20, IDC_USEITEMNAMECHK);
        setFont(g_useNameChk);
        Make(hwnd, "STATIC", "External: Allow Cheats ON + developermodeon. Jumlah=penuh. Plugin: Items.AddItemName/AddItemId + F10.",
             WS_CHILD | WS_VISIBLE, 200, 480, 560, 18, 0);

        Make(hwnd, "STATIC", "Log:", WS_CHILD | WS_VISIBLE, 10, 504, 60, 18, 0);
        g_log = Make(hwnd, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | ES_MULTILINE |
                                     ES_AUTOVSCROLL | ES_READONLY,
                     10, 524, 750, 260, IDC_LOG);
        setFont(g_log);

        HWND info = Make(hwnd, "STATIC",
                           "Hotkeys: INSERT show/hide | END exit | F1-F6 slots | F7 Fly | F8/F9 BuildHack | F10 VR mode   "
                           "Fly keys: SPACE up, CTRL/C down | VR gamepad: RB fly, LB BuildHack, A/B up/down",
                           WS_CHILD | WS_VISIBLE, 10, 790, 750, 18, IDC_HOTKEYINFO);
        setFont(info);

        g_exeDir = ExeDir();
        InitXInput();
        LoadProfile(0);
        LoadStateIntoEntries();
        RefreshEntryList();
        UpdateStatusText();
        Log("=== The Forest Trainer v1.12 (Default + VR) ===");
        Log("External trainer - no injection. Single-player use only; do not use to grief co-op partners.");
        Log("Run this trainer as Administrator if attaching fails.");
        Log("Presets show 'not found' until their address is known: click a preset, then use the");
        Log("Value Finder (tutorial in README.md): First Scan the current value, change it in-game,");
        Log("Next Scan = Increased/Decreased, repeat until 1 result, then 'Add result to freeze list'.");
        Log("[Fly] In-game press F2 (dev overlay) and note X/Y/Z, type them in the FLY row, Scan XYZ.");
        Log("[Fly] Walk somewhere, update X/Y/Z, Scan again to refine to 1 candidate, Use as Fly Y, then F7.");
        Log("[Build] F8/F9 = BuildHack (No Resource + Instant Build, one shared game flag). VR mode is now F10.");
        Log("[Item] Pilih item di ADD ITEM -> tick dev console aktif -> Add Item (needs Allow Cheats + developermodeon).");
        if (!g_xinputGetState)
            Log("[VR] XInput not loaded - gamepad hotkeys unavailable (keyboard F1..F6 still work).");
        SetTimer(hwnd, TIMER_ID, 150, nullptr);
        g_stopFreeze.store(false);
        g_freezeThread = std::thread(FreezeLoop);
        g_flyThread = std::thread(FlyLoop);
        return 0;
    }
    case WM_TIMER: {
        PollHotkeys();
        if (!g_proc) {
            TryAttach();
        } else if (!ProcessAlive()) {
            Detach(true);
        } else if (!g_mainBase && RefreshModuleBase()) {
            // Recovered from an early-attach race (modules not ready yet).
            Log("[Attach] Module base recovered: " + FormatAddr(g_mainBase));
            ResolveAllEntries(true);
            RefreshEntryList();
            UpdateStatusText();
        }
        return 0;
    }
    case WM_APP_LOGDONE: {
        std::string* s = reinterpret_cast<std::string*>(lp);
        if (s) { LogDirect(*s); delete s; }
        return 0;
    }
    case WM_APP_POSDONE: {
        RefreshResultList();
        g_resultKind = 1;
        if (g_posHits.empty()) {
            Log("[Fly] 0 XYZ candidates - double-check the F2 coordinates you typed, then Scan again.");
        } else if (g_posHits.size() == 1) {
            Log("[Fly] Exactly 1 XYZ candidate - click 'Use XYZ result as Fly Y', then F7 to fly.");
        } else {
            Log("[Fly] " + std::to_string(g_posHits.size()) +
                " XYZ candidates shown above. Walk to a new spot, update X/Y/Z from F2, "
                "then click 'Scan / Re-scan XYZ' again to refine.");
        }
        return 0;
    }
    case WM_APP_SCANDONE: {
        if (g_hits.size() == 1)
            Log("[Finder] Exactly 1 result - select it below and click 'Add result to freeze list'.");
        else
            Log("[Finder] " + std::to_string(g_hits.size()) + " result(s). Change the value in-game and Next Scan.");
        RefreshResultList();
        UpdateStatusText();
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);
        switch (id) {
        case IDC_PROFILE:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageA(g_profileCombo, CB_GETCURSEL, 0, 0));
                if (sel != g_profileIndex) {
                    SaveState();
                    if (g_proc) Detach(false);
                    g_entries.clear();
                    g_hits.clear();
                    LoadProfile(sel);
                    LoadStateIntoEntries();
                    RefreshEntryList();
                    RefreshResultList();
                    UpdateStatusText();
                    if (g_proc) ResolveAllEntries(true);
                }
            }
            break;
        case IDC_VRCHK: {
            bool on = SendMessageA(g_vrChk, BM_GETCHECK, 0, 0) == BST_CHECKED;
            SetWindowPos(hwnd, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            Log(on ? "[VR] Companion Mode ON: window topmost. Use gamepad D-Pad/X/Y or F1..F6. "
                     "Profile -> switch to 'v1.12 VR' so it attaches to TheForestVR.exe."
                   : "[VR] Companion Mode OFF.");
            break;
        }
        case IDC_ENTRYLIST:
            if (code == LBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageA(g_entryList, LB_GETCURSEL, 0, 0));
                if (sel >= 0 && sel < static_cast<int>(g_entries.size())) {
                    const Entry& e = g_entries[sel];
                    SetWindowTextA(g_freezeEdit, FormatValue(e.type, e.freezeD, e.freezeI).c_str());
                }
            }
            if (code == LBN_DBLCLK) {
                int sel = static_cast<int>(SendMessageA(g_entryList, LB_GETCURSEL, 0, 0));
                ToggleEntry(static_cast<size_t>(sel < 0 ? 0 : sel));
            }
            break;
        case IDC_APPLYFREEZE: {
            int sel = static_cast<int>(SendMessageA(g_entryList, LB_GETCURSEL, 0, 0));
            if (sel < 0 || sel >= static_cast<int>(g_entries.size())) {
                Log("[Freeze] Select an entry first.");
                break;
            }
            std::string v = GetText(g_freezeEdit);
            g_entries[sel].freezeD = std::atof(v.c_str());
            g_entries[sel].freezeI = static_cast<int64_t>(std::atoll(v.c_str()));
            Log("[Freeze] " + g_entries[sel].name + " = " + v);
            RefreshEntryList();
            SaveState();
            break;
        }
        case IDC_RESOLVEALL:
            if (!g_proc) { Log("[Resolve] Not attached yet."); break; }
            ResolveAllEntries(true);
            RefreshEntryList();
            break;
        case IDC_REMOVEENTRY: {
            int sel = static_cast<int>(SendMessageA(g_entryList, LB_GETCURSEL, 0, 0));
            if (sel < 0 || sel >= static_cast<int>(g_entries.size())) break;
            Log("[Freeze] Removed entry: " + g_entries[sel].name);
            if (g_entries[sel].address &&
                g_entries[sel].address == g_flyYAddr.load()) {
                g_flyEnabled.store(false);
                g_flyYAddr.store(0);
                if (g_flyToggleBtn) SetWindowTextA(g_flyToggleBtn, "Toggle Fly (F7)");
                Log("[Fly] Fly Y source entry removed - Fly disabled.");
            }
            g_entries.erase(g_entries.begin() + sel);
            RefreshEntryList();
            SaveState();
            break;
        }
        case IDC_FIRSTSCAN:
            RunFinderScan(true);
            break;
        case IDC_NEXTSCAN:
            RunFinderScan(false);
            break;
        case IDC_CLEARFINDER:
            g_hits.clear();
            RefreshResultList();
            Log("[Finder] Results cleared.");
            break;
        case IDC_RESULTS:
            if (code == LBN_DBLCLK) {
                SendMessageA(hwnd, WM_COMMAND,
                             MAKEWPARAM(g_resultKind == 1 ? IDC_USEFLYXYZ : IDC_ADDRESULT, BN_CLICKED),
                             reinterpret_cast<LPARAM>(lp));
            }
            break;
        case IDC_SCANXYZ:
            RunXYZScan(!g_posHits.empty());
            break;
        case IDC_FLYSPEED:
            if (code == EN_CHANGE) {
                double s = std::atof(GetText(g_flySpeedEdit).c_str());
                if (s > 0.5 && s < 100.0) g_flySpeed.store(s);
            }
            break;
        case IDC_USEFLYXYZ: {
            if (g_resultKind != 1 || g_posHits.empty()) {
                Log("[Fly] Run 'Scan / Re-scan XYZ' first, then pick a POS result.");
                break;
            }
            int sel = static_cast<int>(SendMessageA(g_resultList, LB_GETCURSEL, 0, 0));
            if (sel < 0 || sel >= static_cast<int>(g_posHits.size())) {
                if (g_posHits.size() == 1) sel = 0;
                else { Log("[Fly] Select one POS candidate first (double-click also works)."); break; }
            }
            const PosHit& h = g_posHits[static_cast<size_t>(sel)];
            char desc[128];
            std::snprintf(desc, sizeof(desc), "XYZ scan x=%.2f y=%.2f z=%.2f", h.x, h.y, h.z);
            SetFlyYAddress(static_cast<uintptr_t>(h.base + 4), desc);
            break;
        }
        case IDC_USEFLYSEL: {
            int sel = static_cast<int>(SendMessageA(g_entryList, LB_GETCURSEL, 0, 0));
            if (sel < 0 || sel >= static_cast<int>(g_entries.size())) {
                Log("[Fly] Select an entry first (find Player Y with the Value Finder, add it, select it here).");
                break;
            }
            Entry& e = g_entries[static_cast<size_t>(sel)];
            if (!e.address) {
                Log("[Fly] Selected entry '" + e.name + "' has no resolved address yet.");
                break;
            }
            if (e.type != ValueType::Float) {
                Log("[Fly] Player Y must be a float entry - selected type is " + std::string(ValueTypeName(e.type)) + ".");
                break;
            }
            uintptr_t addr = e.address;
            std::string nm = e.name;
            SetFlyYAddress(addr, "selected entry " + nm);
            // The source entry must not also freeze-fight the Fly loop.
            if (sel < static_cast<int>(g_entries.size()) && g_entries[static_cast<size_t>(sel)].enabled) {
                g_entries[static_cast<size_t>(sel)].enabled = false;
                RefreshEntryList();
            }
            break;
        }
        case IDC_TOGGLEFLY:
            ToggleFly();
            break;
        case IDC_ADDITEMBTN: {
            int sel = static_cast<int>(SendMessageA(g_itemCombo, CB_GETCURSEL, 0, 0));
            if (sel < 0 || sel >= kItemDefCount) {
                Log("[Item] Pilih item dulu di kotak ADD ITEM.");
                break;
            }
            bool useName = g_useNameChk &&
                SendMessageA(g_useNameChk, BM_GETCHECK, 0, 0) == BST_CHECKED;
            AddItemViaConsole(kItemDefs[sel].id, kItemDefs[sel].name, useName);
            break;
        }
        case IDC_ADDRESULT: {
            if (g_resultKind == 1) {  // POS list is showing: Add means "use as Fly Y"
                SendMessageA(hwnd, WM_COMMAND, MAKEWPARAM(IDC_USEFLYXYZ, BN_CLICKED),
                             reinterpret_cast<LPARAM>(lp));
                break;
            }
            int sel = static_cast<int>(SendMessageA(g_resultList, LB_GETCURSEL, 0, 0));
            // IDC_CLEARFINDER button has no visible control; clear via re-First-Scan.
            if (sel < 0 || sel >= static_cast<int>(g_hits.size())) {
                Log("[Finder] Select a result first (double-click a result also works).");
                break;
            }
            Entry e;
            e.name = "Custom " + FormatAddr(static_cast<uintptr_t>(g_hits[sel].address)) +
                     " (" + ValueTypeName(g_finderType) + ")";
            e.type = g_finderType;
            e.address = static_cast<uintptr_t>(g_hits[sel].address);
            e.freezeD = g_hits[sel].dval;
            e.freezeI = g_hits[sel].ival;
            // Module-relative recovery so the entry survives a game restart.
            for (const auto& m : g_modules) {
                if (e.address >= m.base && e.address < m.base + m.size) {
                    e.relModule = m.name;
                    e.relOffset = static_cast<uint64_t>(e.address - m.base);
                    e.hasRel = true;
                    break;
                }
            }
            // Heap values (majority of game stats) are NOT module-relative:
            // they will be session-only after a restart, which the log states.
            g_entries.push_back(e);
            int idx = static_cast<int>(g_entries.size()) - 1;
            SendMessageA(g_entryList, LB_SETCURSEL, idx, 0);
            SetWindowTextA(g_freezeEdit, FormatValue(e.type, e.freezeD, e.freezeI).c_str());
            RefreshEntryList();
            SendMessageA(g_entryList, LB_SETCURSEL, idx, 0);
            Log("[Finder] Added " + e.name + " @ " + FormatAddr(e.address) +
                (e.hasRel ? " (module-relative, survives restart via " + e.relModule + ")"
                          : " (heap address - session only, re-scan after game restart)"));
            Log("[Finder] Now set its freeze value, then double-click the entry (or F-key slot) to freeze ON.");
            break;
        }
        }
        // Clear-finder is reachable through the Results list header action:
        if (id == IDC_CLEARFINDER) { /* handled above (no control bound) */ }
        return 0;
    }
    case WM_CLOSE:
        KillTimer(hwnd, TIMER_ID);
        SaveState();
        g_stopFreeze.store(true);
        if (g_flyThread.joinable()) g_flyThread.join();
        if (g_freezeThread.joinable()) g_freezeThread.join();
        if (g_proc) { CloseHandle(g_proc); g_proc = nullptr; }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nShow) {
    WNDCLASSA wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = "TheForestTrainerV112";
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    if (!RegisterClassA(&wc)) return 1;

    HWND hwnd = CreateWindowA(wc.lpszClassName, "The Forest Trainer v1.12 - Default + VR",
                              WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                              CW_USEDEFAULT, CW_USEDEFAULT, 780, 850,
                              nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return static_cast<int>(msg.wParam);
}

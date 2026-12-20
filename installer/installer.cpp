// From Dust Community Patch by TRG: the installer.
//
// One window, drawn like the game's own menus (dark blue, translucent rounded boxes, DIN-style type).
// It finds From Dust in Steam's libraries and in Ubisoft Connect, or takes a folder the player chooses,
// and installs, updates or removes the patch there. The patch's files are resources of this program.
//
//   (no arguments)                  the window
//   --install <dir> [--no-laa]      the window, installing at once (used when it restarts as administrator)
//   --uninstall <dir>               the window, removing at once
// For development (no window is shown):
//   --test-render <dir>             draws every screen to <dir>\screen-*.bmp
//   --test-detect <log>             writes the installs found to <log>
//   --test-run <log> --install <dir> | --uninstall <dir>     does the work, writes what happened to <log>
//   --steam-root <dir>, --ubi-root <dir>, --no-registry      where to look, instead of the registry
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string>
#include <vector>
#include <algorithm>
#include "../src/version.h"
#include "../src/steamrecord.h"
#include "../src/releases.h"
#include "resource.h"
#define WIDEN2(x) L##x
#define WIDEN(x) WIDEN2(x)
#define VERSION_W WIDEN(VERSION)

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "version.lib")
#pragma comment(lib, "winhttp.lib")
#endif

namespace {

const wchar_t kProduct[] = L"From Dust: Community Patch";        // the DLL's ProductName
const wchar_t kExe[] = L"From_Dust.exe";
const wchar_t kPrefix[] = L"FromDust.CommunityPatch.";

// ---- the files --------------------------------------------------------------------------------------------
struct Payload { int id; const wchar_t* name; bool keep; };       // keep: an existing file is the player's (settings)
const Payload kFiles[] = {
    { IDR_DLL, L"dinput8.dll", false },
    { IDR_INI, L"FromDust.CommunityPatch.ini", true },
    { IDR_MODEL, L"FromDust.CommunityPatch.esrgan.bin", false },
    { IDR_XBOX, L"FromDust.CommunityPatch.prompts-xbox.dds", false },
    { IDR_PS, L"FromDust.CommunityPatch.prompts-playstation.dds", false },
    { IDR_HUD, L"FromDust.CommunityPatch.prompts-hud.bin", false },
    { IDR_LICENSE, L"FromDust.CommunityPatch.license.txt", false },
    { IDR_THIRD, L"FromDust.CommunityPatch.third-party.txt", false },
};

std::wstring Join(const std::wstring& dir, const wchar_t* name) {
    std::wstring s = dir;
    if (!s.empty() && s.back() != L'\\' && s.back() != L'/') s += L'\\';
    return s + name;
}
bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
bool IsDir(const std::wstring& p) { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
std::wstring Norm(std::wstring p) {
    for (auto& c : p) if (c == L'/') c = L'\\';
    while (p.size() > 3 && p.back() == L'\\') p.pop_back();
    wchar_t full[MAX_PATH * 2];
    if (GetFullPathNameW(p.c_str(), MAX_PATH * 2, full, nullptr)) p = full;
    return p;
}
std::wstring Lower(std::wstring s) { for (auto& c : s) c = towlower(c); return s; }
std::wstring Utf16(const std::string& s) {
    std::wstring w(s.size(), 0);
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], (int)w.size());
    w.resize(n > 0 ? n : 0);
    return w;
}
std::string Utf8(const std::wstring& w) {
    std::string s(w.size() * 3, 0);
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], (int)s.size(), nullptr, nullptr);
    s.resize(n > 0 ? n : 0);
    return s;
}

// The version of the patch in a DLL, or "" when the DLL is not the patch's.
std::wstring PatchVersion(const std::wstring& dll) {
    DWORD h = 0, n = GetFileVersionInfoSizeW(dll.c_str(), &h);
    if (!n) return L"";
    std::vector<uint8_t> buf(n);
    if (!GetFileVersionInfoW(dll.c_str(), 0, n, buf.data())) return L"";
    wchar_t* v = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(buf.data(), L"\\StringFileInfo\\040904b0\\ProductName", (void**)&v, &len) || !v || wcscmp(v, kProduct)) return L"";
    if (!VerQueryValueW(buf.data(), L"\\StringFileInfo\\040904b0\\ProductVersion", (void**)&v, &len) || !v) return L"?";
    return v;
}

// ---- finding the game ----------------------------------------------------------------------------------
struct Install { std::wstring kind, dir, version; };
std::wstring g_steamRoot, g_ubiRoot;
bool g_noRegistry;

std::wstring RegString(HKEY root, const wchar_t* key, const wchar_t* value, REGSAM view = 0) {
    HKEY k;
    if (RegOpenKeyExW(root, key, 0, KEY_READ | view, &k)) return L"";
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD type = 0, size = sizeof buf - sizeof(wchar_t);
    LONG r = RegQueryValueExW(k, value, nullptr, &type, (BYTE*)buf, &size);
    RegCloseKey(k);
    return r == 0 && (type == REG_SZ || type == REG_EXPAND_SZ) ? std::wstring(buf) : L"";
}

std::string ReadText(const std::wstring& path, size_t cap = 4 << 20) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "";
    LARGE_INTEGER n;
    std::string s;
    if (GetFileSizeEx(h, &n) && n.QuadPart > 0 && (size_t)n.QuadPart < cap) {
        s.resize((size_t)n.QuadPart);
        DWORD got = 0;
        if (!ReadFile(h, &s[0], (DWORD)s.size(), &got, nullptr)) got = 0;
        s.resize(got);
    }
    CloseHandle(h);
    return s;
}

// Under Wine (Proton, Lutris, Bottles), Z: is the Linux file system's root.
// Wine (and Proton) keeps its settings under HKCU\Software\Wine.
bool UnderWine() {
    static int w = -1;
    if (w < 0) {
        HKEY k;
        w = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Wine", 0, KEY_READ, &k) == ERROR_SUCCESS;
        if (w) RegCloseKey(k);
    }
    return w == 1;
}
std::wstring FromUnix(const std::wstring& p) {
    std::wstring r = L"Z:" + p;
    for (auto& c : r) if (c == L'/') c = L'\\';
    return r;
}

// The "path" entries of steamapps\libraryfolders.vdf (backslashes are written doubled; on Linux, a
// Linux path).
std::vector<std::wstring> SteamLibraries(const std::wstring& root) {
    std::vector<std::wstring> out = { root };
    std::string vdf = ReadText(Join(root, L"steamapps\\libraryfolders.vdf"));
    for (size_t at = 0; (at = vdf.find("\"path\"", at)) != std::string::npos; at += 6) {
        size_t a = vdf.find('"', at + 6);
        if (a == std::string::npos) break;
        std::string v;
        size_t b = a + 1;
        for (; b < vdf.size() && vdf[b] != '"'; b++) {
            if (vdf[b] == '\\' && b + 1 < vdf.size()) b++;
            v += vdf[b];
        }
        if (!v.empty()) out.push_back(v[0] == '/' ? FromUnix(Utf16(v)) : Utf16(v));
    }
    return out;
}

std::vector<Install> Detect() {
    std::vector<Install> found;
    // One game seen through several paths (links: on Linux /home and /var/home, ~/.steam/steam and
    // ~/.local/share/Steam) is one: the same file on the same volume.
    std::vector<uint64_t> ids;
    auto fileId = [](const std::wstring& path) -> uint64_t {
        HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return 0;
        BY_HANDLE_FILE_INFORMATION fi;
        uint64_t id = GetFileInformationByHandle(h, &fi) ? ((uint64_t)fi.nFileIndexHigh << 32 | fi.nFileIndexLow) ^ ((uint64_t)fi.dwVolumeSerialNumber << 40) : 0;
        CloseHandle(h);
        return id;
    };
    auto add = [&](const wchar_t* kind, std::wstring dir) {
        if (dir.empty()) return;
        dir = Norm(dir);
        if (!Exists(Join(dir, kExe))) return;
        for (auto& f : found) if (Lower(f.dir) == Lower(dir)) return;
        uint64_t id = fileId(Join(dir, kExe));
        if (id && std::find(ids.begin(), ids.end(), id) != ids.end()) return;
        ids.push_back(id);
        found.push_back({ kind, dir, PatchVersion(Join(dir, L"dinput8.dll")) });
    };
    std::vector<std::wstring> steam;
    if (!g_steamRoot.empty()) steam.push_back(g_steamRoot);
    if (!g_noRegistry) {
        steam.push_back(RegString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"));
        steam.push_back(RegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath", KEY_WOW64_32KEY));
        steam.push_back(RegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath", KEY_WOW64_64KEY));
    }
    // Run on Linux through Wine: the Linux Steam in the home folder (native, Flatpak, Snap). Wine gives the
    // home folder as WINEHOMEDIR ("\\??\\Z:\\home\\name"); HOME, when it is passed on, is the Linux path.
    if (!g_noRegistry && UnderWine()) {
        wchar_t buf[MAX_PATH] = {};
        std::wstring home;
        if (GetEnvironmentVariableW(L"WINEHOMEDIR", buf, MAX_PATH)) home = wcsncmp(buf, L"\\??\\", 4) ? buf : buf + 4;
        else if (GetEnvironmentVariableW(L"HOME", buf, MAX_PATH) && buf[0] == L'/') home = FromUnix(buf);
        if (!home.empty())
            for (const wchar_t* sub : { L"\\.local\\share\\Steam", L"\\.steam\\steam", L"\\.var\\app\\com.valvesoftware.Steam\\.local\\share\\Steam",
                                        L"\\.var\\app\\com.valvesoftware.Steam\\data\\Steam", L"\\snap\\steam\\common\\.local\\share\\Steam" })
                steam.push_back(home + sub);
    }
    for (auto& root : steam)
        if (!root.empty())
            for (auto& lib : SteamLibraries(Norm(root))) add(L"Steam", Join(lib, L"steamapps\\common\\From Dust"));

    std::vector<std::wstring> ubi;
    if (!g_ubiRoot.empty()) ubi.push_back(g_ubiRoot);
    if (!g_noRegistry) {
        for (REGSAM view : { (REGSAM)KEY_WOW64_32KEY, (REGSAM)KEY_WOW64_64KEY }) {
            HKEY k;
            if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Ubisoft\\Launcher\\Installs", 0, KEY_READ | view, &k)) {
                wchar_t name[64];
                for (DWORD i = 0;; i++) {
                    DWORD n = 64;
                    if (RegEnumKeyExW(k, i, name, &n, nullptr, nullptr, nullptr, nullptr)) break;
                    std::wstring sub = std::wstring(L"SOFTWARE\\Ubisoft\\Launcher\\Installs\\") + name;
                    add(L"Ubisoft Connect", RegString(HKEY_LOCAL_MACHINE, sub.c_str(), L"InstallDir", view));
                }
                RegCloseKey(k);
            }
            std::wstring launcher = RegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Ubisoft\\Launcher", L"InstallDir", view);
            if (!launcher.empty()) ubi.push_back(launcher);
        }
        wchar_t pf[MAX_PATH];
        if (GetEnvironmentVariableW(L"ProgramFiles(x86)", pf, MAX_PATH)) ubi.push_back(Join(pf, L"Ubisoft\\Ubisoft Game Launcher"));
    }
    for (auto& root : ubi) if (!root.empty()) add(L"Ubisoft Connect", Join(Norm(root), L"games\\From Dust"));
    return found;
}

// ---- installing ----------------------------------------------------------------------------------------
std::wstring g_log;                                    // --test-run
void Say(const wchar_t* fmt, ...) {
    wchar_t b[1024];
    va_list a;
    va_start(a, fmt);
    _vsnwprintf(b, 1023, fmt, a);
    va_end(a);
    b[1023] = 0;
    if (g_log.empty()) return;
    std::string s = Utf8(b) + "\r\n";
    HANDLE h = CreateFileW(g_log.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD put;
    WriteFile(h, s.data(), (DWORD)s.size(), &put, nullptr);
    CloseHandle(h);
}

struct Result { bool ok; bool denied; std::wstring message; };
typedef void (*Progress)(float done, const wchar_t* step);

// The game is running from `dir` when its exe can't be opened for writing: Windows keeps a running program's
// file from being written ("in use"). No other program is looked at.
bool GameRunning(const std::wstring& dir) {
    HANDLE h = CreateFileW(Join(dir, kExe).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return false; }
    return GetLastError() == ERROR_SHARING_VIOLATION;
}

Result Fail(DWORD e, const std::wstring& what) {
    Result r = { false, e == ERROR_ACCESS_DENIED, L"" };
    if (e == ERROR_ACCESS_DENIED) r.message = what + L": Windows did not allow it. Try again as administrator.";
    else if (e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION) r.message = what + L": the file is in use. Close the game and try again.";
    else if (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL) r.message = what + L": the disk is full.";
    else {
        wchar_t b[64];
        swprintf(b, 64, L" (Windows error %lu).", e);
        r.message = what + L" failed" + b;
    }
    Say(L"error: %s", r.message.c_str());
    return r;
}

DWORD WriteAll(const std::wstring& path, const void* data, DWORD size) {
    std::wstring tmp = path + L".new";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    DWORD put = 0, e = 0;
    if (!WriteFile(h, data, size, &put, nullptr) || put != size) e = GetLastError() ? GetLastError() : ERROR_WRITE_FAULT;
    if (!FlushFileBuffers(h) && !e) e = GetLastError();
    CloseHandle(h);
    if (!e && !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) e = GetLastError();
    if (e) DeleteFileW(tmp.c_str());
    return e;
}

// The PE header checksum (the linker's algorithm): 16-bit words summed with carry, the checksum field
// itself counted as 0, plus the file's size.
bool PeChecksum(const std::wstring& exe, uint32_t pe, DWORD& sum) {
    std::string s = ReadText(exe, 256 << 20);
    if (s.size() < pe + 0x5c) return false;
    uint64_t t = 0;
    size_t n = s.size(), at = pe + 0x58;
    for (size_t i = 0; i < n; i += 2) {
        if (i >= at && i < at + 4) continue;
        uint32_t w = (uint8_t)s[i] | (i + 1 < n ? (uint32_t)(uint8_t)s[i + 1] << 8 : 0);
        t += w;
        t = (t & 0xffff) + (t >> 16);
    }
    t = (t & 0xffff) + (t >> 16);
    sum = (DWORD)(t + n);
    return true;
}

// Large address aware: lets the 32-bit game use 4 GB instead of 2 (the upscaled textures need it).
DWORD SetLargeAddressAware(const std::wstring& exe, bool on, bool* changed) {
    *changed = false;
    HANDLE h = CreateFileW(exe.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    DWORD e = 0, got = 0;
    uint8_t head[1024];
    if (!ReadFile(h, head, sizeof head, &got, nullptr) || got < 512) e = ERROR_BAD_EXE_FORMAT;
    uint32_t pe = 0;
    if (!e) { memcpy(&pe, head + 0x3c, 4); if (pe + 0x60 > got || memcmp(head + pe, "PE\0\0", 4)) e = ERROR_BAD_EXE_FORMAT; }
    if (!e) {
        uint16_t ch;
        memcpy(&ch, head + pe + 0x16, 2);
        uint16_t want = on ? (ch | IMAGE_FILE_LARGE_ADDRESS_AWARE) : (ch & ~IMAGE_FILE_LARGE_ADDRESS_AWARE);
        if (want != ch) {
            DWORD put;
            SetFilePointer(h, pe + 0x16, nullptr, FILE_BEGIN);
            if (!WriteFile(h, &want, 2, &put, nullptr)) e = GetLastError();
            else *changed = true;
        }
    }
    CloseHandle(h);
    if (e || !*changed) return e;
    DWORD newSum;                                         // the header checksum, as the linker writes it
    if (!PeChecksum(exe, pe, newSum)) return 0;
    h = CreateFileW(exe.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    DWORD put;
    SetFilePointer(h, pe + 0x58, nullptr, FILE_BEGIN);
    WriteFile(h, &newSum, 4, &put, nullptr);
    CloseHandle(h);
    return 0;
}
bool IsLargeAddressAware(const std::wstring& exe) {
    std::string s = ReadText(exe, 64 << 20);
    if (s.size() < 512) return false;
    uint32_t pe;
    memcpy(&pe, s.data() + 0x3c, 4);
    if (pe + 0x18 > s.size()) return false;
    uint16_t ch;
    memcpy(&ch, s.data() + pe + 0x16, 2);
    return (ch & IMAGE_FILE_LARGE_ADDRESS_AWARE) != 0;
}

Result DoInstall(const std::wstring& dir, bool laa, Progress progress) {
    Say(L"install to %s (4 GB: %s)", dir.c_str(), laa ? L"yes" : L"no");
    if (!Exists(Join(dir, kExe))) return { false, false, L"From_Dust.exe is not in this folder. Choose the folder the game is installed in." };
    if (GameRunning(dir)) return { false, false, L"From Dust is running. Close the game, then try again." };
    int n = sizeof kFiles / sizeof *kFiles;
    std::wstring dll = Join(dir, L"dinput8.dll");
    if (Exists(dll) && PatchVersion(dll).empty()) {      // someone else's dinput8.dll: kept beside it
        std::wstring keep = Join(dir, L"dinput8.dll.backup");
        for (int i = 2; Exists(keep); i++) keep = Join(dir, (L"dinput8.dll.backup" + std::to_wstring(i)).c_str());
        if (!MoveFileW(dll.c_str(), keep.c_str())) return Fail(GetLastError(), L"Keeping the other dinput8.dll");
        Say(L"another dinput8.dll moved to %s", keep.c_str());
    }
    for (int i = 0; i < n; i++) {
        const Payload& f = kFiles[i];
        std::wstring path = Join(dir, f.name);
        if (progress) progress((float)i / (n + 1), f.name);
        if (f.keep && Exists(path)) { Say(L"kept %s", f.name); continue; }
        HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(f.id), MAKEINTRESOURCEW(10));
        HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
        const void* data = g ? LockResource(g) : nullptr;
        DWORD size = r ? SizeofResource(nullptr, r) : 0;
        if (!data || !size) return { false, false, std::wstring(L"This installer is damaged: ") + f.name + L" is missing from it." };
        if (DWORD e = WriteAll(path, data, size)) return Fail(e, std::wstring(L"Writing ") + f.name);
        Say(L"wrote %s (%lu bytes)", f.name, size);
        Sleep(30);                                        // lets the bar be seen
    }
    if (progress) progress((float)n / (n + 1), L"From_Dust.exe");
    std::wstring exe = Join(dir, kExe), marker = Join(dir, L"FromDust.CommunityPatch.laa");
    if (laa) {
        if (!IsLargeAddressAware(exe)) {
            std::wstring backup = exe + L".backup";
            bool ours = !Exists(backup);                  // a backup that was there already is not ours to remove later
            if (ours && !CopyFileW(exe.c_str(), backup.c_str(), TRUE)) return Fail(GetLastError(), L"Backing up From_Dust.exe");
            bool changed;
            if (DWORD e = SetLargeAddressAware(exe, true, &changed)) return Fail(e, L"Setting From_Dust.exe to use 4 GB");
            if (changed) { WriteAll(marker, ours ? "2" : "1", 1); Say(L"From_Dust.exe set to use 4 GB (backup: From_Dust.exe.backup)"); }
        } else Say(L"From_Dust.exe already uses 4 GB");
    }
    // Steam's Ubisoft Connect installer no longer runs before every start (src/steamrecord.h).
    if (steamrecord::NotNeeded(GetPrivateProfileIntW(L"General", L"Offline", 2, Join(dir, L"FromDust.CommunityPatch.ini").c_str()))) {
        int r = steamrecord::Record(dir.c_str());
        if (r == 1) Say(L"Steam's Ubisoft Connect install step recorded as done");
        else if (r < 0) Say(L"could not record Steam's Ubisoft Connect install step (the patch tries again when the game starts)");
    }
    if (progress) progress(1, L"");
    return { true, false, L"" };
}

void RemoveTree(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(Join(dir, L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            std::wstring p = Join(dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveTree(p);
            else { SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(p.c_str()); }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}

Result DoUninstall(const std::wstring& dir, Progress progress) {
    Say(L"uninstall from %s", dir.c_str());
    if (GameRunning(dir)) return { false, false, L"From Dust is running. Close the game, then try again." };
    std::wstring dll = Join(dir, L"dinput8.dll");
    if (progress) progress(0.1f, L"dinput8.dll");
    if (Exists(dll) && !PatchVersion(dll).empty()) {
        if (!DeleteFileW(dll.c_str())) return Fail(GetLastError(), L"Removing dinput8.dll");
        Say(L"removed dinput8.dll");
        std::wstring keep = Join(dir, L"dinput8.dll.backup");
        if (Exists(keep) && MoveFileW(keep.c_str(), dll.c_str())) Say(L"the earlier dinput8.dll is back");
    }
    std::wstring exe = Join(dir, kExe), marker = Join(dir, L"FromDust.CommunityPatch.laa");
    if (progress) progress(0.3f, L"From_Dust.exe");
    if (Exists(marker)) {                                 // the 4 GB setting was this installer's: taken back
        bool changed;
        if (DWORD e = SetLargeAddressAware(exe, false, &changed)) return Fail(e, L"Putting From_Dust.exe back");
        if (ReadText(marker) == "2") DeleteFileW((exe + L".backup").c_str());
        Say(L"From_Dust.exe back to 2 GB");
    }
    int r = steamrecord::Unrecord();
    if (r) Say(r > 0 ? L"Steam's Ubisoft Connect install step: the patch's record taken back" : L"could not take back the patch's record of Steam's Ubisoft Connect install step");
    if (progress) progress(0.5f, L"FromDust.CommunityPatch files");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(Join(dir, L"FromDust.CommunityPatch.*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring p = Join(dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveTree(p);
            else if (!DeleteFileW(p.c_str())) { DWORD e = GetLastError(); FindClose(h); return Fail(e, std::wstring(L"Removing ") + fd.cFileName); }
            Say(L"removed %s", fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (progress) progress(1, L"");
    return { true, false, L"" };
}

// ---- drawing --------------------------------------------------------------------------------------------
struct RectF { float x0, y0, x1, y1; bool in(float x, float y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; } };

struct Canvas {
    uint32_t* px;
    int w, h;
    static uint32_t Pm(int r, int g, int b, float a) {
        int A = (int)(a * 255 + 0.5f);
        return (uint32_t)A << 24 | (uint32_t)(r * A / 255) << 16 | (uint32_t)(g * A / 255) << 8 | (uint32_t)(b * A / 255);
    }
    static uint32_t Over(uint32_t s, uint32_t d, int cov) {
        if (cov <= 0) return d;
        uint32_t sa = (s >> 24) * cov >> 8, inv = 255 - sa;
        uint32_t r = (((s >> 16) & 255) * cov >> 8) + (((d >> 16) & 255) * inv + 127) / 255;
        uint32_t g = (((s >> 8) & 255) * cov >> 8) + (((d >> 8) & 255) * inv + 127) / 255;
        uint32_t b = ((s & 255) * cov >> 8) + ((d & 255) * inv + 127) / 255;
        uint32_t a = sa + ((d >> 24) * inv + 127) / 255;
        return (a > 255 ? 255 : a) << 24 | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
    }
    void RoundRect(RectF r, float rad, uint32_t c) {
        int x0 = (int)floorf(r.x0), x1 = (int)ceilf(r.x1), y0 = (int)floorf(r.y0), y1 = (int)ceilf(r.y1);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
        for (int y = y0; y < y1; y++) {
            float fy = y + 0.5f, dy = fy < r.y0 + rad ? r.y0 + rad - fy : fy > r.y1 - rad ? fy - (r.y1 - rad) : 0;
            float ey = fminf(fminf(fy - r.y0 + 0.5f, r.y1 - fy + 0.5f), 1.f);
            for (int x = x0; x < x1; x++) {
                float fx = x + 0.5f, dx = fx < r.x0 + rad ? r.x0 + rad - fx : fx > r.x1 - rad ? fx - (r.x1 - rad) : 0;
                float cov = fminf(fminf(fx - r.x0 + 0.5f, r.x1 - fx + 0.5f), 1.f) * ey;
                if (dx > 0 && dy > 0) cov = fminf(cov, rad + 0.5f - sqrtf(dx * dx + dy * dy));
                if (cov > 0) px[y * w + x] = Over(c, px[y * w + x], (int)(fminf(cov, 1.f) * 256));
            }
        }
    }
    void Ring(float cx, float cy, float rad, float width, uint32_t c) {         // an anti-aliased circle outline
        int x0 = (int)(cx - rad - 2), x1 = (int)(cx + rad + 2), y0 = (int)(cy - rad - 2), y1 = (int)(cy + rad + 2);
        for (int y = y0 < 0 ? 0 : y0; y < y1 && y < h; y++)
            for (int x = x0 < 0 ? 0 : x0; x < x1 && x < w; x++) {
                float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
                float cov = fminf(fminf(d - (rad - width) + 0.5f, rad - d + 0.5f), 1.f);
                if (cov > 0) px[y * w + x] = Over(c, px[y * w + x], (int)(cov * 256));
            }
    }
    void Line(float ax, float ay, float bx, float by, float width, uint32_t c) {
        int x0 = (int)(fminf(ax, bx) - width - 1), x1 = (int)(fmaxf(ax, bx) + width + 2);
        int y0 = (int)(fminf(ay, by) - width - 1), y1 = (int)(fmaxf(ay, by) + width + 2);
        float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
        for (int y = y0 < 0 ? 0 : y0; y < y1 && y < h; y++)
            for (int x = x0 < 0 ? 0 : x0; x < x1 && x < w; x++) {
                float px_ = x + 0.5f - ax, py = y + 0.5f - ay, t = len2 > 0 ? fmaxf(0.f, fminf(1.f, (px_ * dx + py * dy) / len2)) : 0;
                float ex = px_ - t * dx, ey = py - t * dy, d = sqrtf(ex * ex + ey * ey);
                float cov = fminf(width / 2 - d + 0.5f, 1.f);
                if (cov > 0) px[y * w + x] = Over(c, px[y * w + x], (int)(cov * 256));
            }
    }
};

wchar_t g_face[32] = L"Segoe UI";
int CALLBACK FontFound(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) { *(bool*)p = true; return 0; }
void ChooseFace() {
    // Bahnschrift on Windows 10 and 11. Under Wine (Linux, through Proton) the Windows faces can be listed yet
    // drawn with a serif stand-in; Proton's Arial is a real sans (Liberation Sans).
    HDC dc = GetDC(nullptr);
    static const wchar_t* const windows[] = { L"Bahnschrift", L"Segoe UI", L"Tahoma", L"Arial" };
    static const wchar_t* const wine[] = { L"Arial", L"Liberation Sans", L"Tahoma" };
    bool w = UnderWine();
    for (const wchar_t* face : w ? std::vector<const wchar_t*>(wine, wine + 3) : std::vector<const wchar_t*>(windows, windows + 4)) {
        LOGFONTW lf = {};
        lf.lfCharSet = DEFAULT_CHARSET;
        wcscpy(lf.lfFaceName, face);
        bool found = false;
        EnumFontFamiliesExW(dc, &lf, FontFound, (LPARAM)&found, 0);
        if (found) { wcscpy(g_face, face); break; }
    }
    ReleaseDC(nullptr, dc);
}

// Text through GDI, white on black, laid on the canvas in its colour. align 0 left, 1 centre, 2 right;
// y is the middle of the first line. Returns the width drawn.
float Text(Canvas& cv, const std::wstring& s, float x, float y, float size, int weight, uint32_t color, int align, float wrap = 0, float spacing = 0) {
    if (s.empty()) return 0;
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT f = CreateFontW(-(int)(size + 0.5f), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, 0, g_face);
    auto of = SelectObject(dc, f);
    if (spacing) SetTextCharacterExtra(dc, (int)spacing);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    RECT rc = { 0, 0, wrap > 0 ? (LONG)wrap : 8192, 0 };
    UINT fmt = DT_NOPREFIX | (wrap > 0 ? DT_WORDBREAK : DT_SINGLELINE) | (align == 1 ? DT_CENTER : align == 2 ? DT_RIGHT : DT_LEFT);
    DrawTextW(dc, s.c_str(), (int)s.size(), &rc, fmt | DT_CALCRECT);
    int extra = spacing && wrap <= 0 ? (int)(s.size() * spacing) : 0;     // DrawText's measure leaves out the spacing
    int tw = rc.right + extra + 4 + (int)(size * 0.3f), th = rc.bottom + 2;      // room for overhangs the measure leaves out
    float drawn = (float)(rc.right + extra);
    if (wrap > 0) tw = (int)wrap + 4;
    BITMAPINFO bi = {};
    bi.bmiHeader = { sizeof bi.bmiHeader, tw, -th, 1, 32 };
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits) {
        auto ob = SelectObject(dc, bmp);
        memset(bits, 0, (size_t)tw * th * 4);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        RECT dr = { 2, 0, tw - 2, th };
        DrawTextW(dc, s.c_str(), (int)s.size(), &dr, fmt);
        GdiFlush();
        int left = (int)(align == 1 ? x - tw / 2.f : align == 2 ? x - tw + 2 : x - 2);
        int top = (int)(y - tm.tmHeight / 2.f + 0.5f);
        for (int j = 0; j < th; j++) {
            int yy = top + j;
            if (yy < 0 || yy >= cv.h) continue;
            const uint32_t* src = (const uint32_t*)bits + j * tw;
            for (int i = 0; i < tw; i++) {
                int xx = left + i;
                if (xx < 0 || xx >= cv.w) continue;
                int cov = (src[i] >> 8) & 255;
                if (cov) cv.px[yy * cv.w + xx] = Canvas::Over(color, cv.px[yy * cv.w + xx], cov + (cov >> 7));
            }
        }
        SelectObject(dc, ob);
    }
    if (bmp) DeleteObject(bmp);
    SelectObject(dc, of);
    DeleteObject(f);
    DeleteDC(dc);
    return drawn;
}

// ---- the window's state ----------------------------------------------------------------------------------
enum Screen { S_MAIN, S_WORK, S_DONE, S_ERROR, S_NEWER, S_FETCH };   // S_NEWER: a newer setup is out
enum Hit { H_NONE, H_CLOSE, H_ROW0 = 10, H_BROWSE = 40, H_LAA, H_UNINSTALL, H_PRIMARY, H_SECONDARY };

const float W = 1000, H = 640;                      // the window, in pixels at 100%
Screen g_screen = S_MAIN;
std::vector<Install> g_installs;
int g_sel = -1, g_hover = H_NONE, g_pressed = H_NONE;
bool g_laa = true, g_uninstalling, g_denied, g_admin;
float g_progress;
std::wstring g_step, g_error, g_doneDir;
// A newer release (the check at start): its version, its Windows setup and where that was saved.
std::wstring g_newVersion, g_newPath;
releases::Release g_newer;
bool g_fetchFailed;                                 // S_ERROR is about downloading the setup
HWND g_wnd;
float g_scale = 1;
std::vector<uint32_t> g_bg, g_px;
int g_bgW, g_bgH;

const uint32_t kWhite = Canvas::Pm(255, 255, 255, 1), kGrey = Canvas::Pm(178, 182, 190, 1), kDim = Canvas::Pm(128, 134, 146, 1);
const uint32_t kGold = Canvas::Pm(240, 196, 120, 1), kSand = Canvas::Pm(214, 170, 104, 1);

// The sky behind everything: the main menu's deep blue, a glow and specks of dust.
void Background(int w, int h, float s) {
    if (g_bgW == w && g_bgH == h) return;
    g_bg.assign((size_t)w * h, 0);
    g_bgW = w; g_bgH = h;
    for (int y = 0; y < h; y++) {
        float t = (float)y / h;
        for (int x = 0; x < w; x++) {
            float fx = (float)x / w;
            float r = 14 - 10 * t, g = 34 - 24 * t, b = 66 - 46 * t;
            float g1 = expf(-((fx - 0.72f) * (fx - 0.72f) * 5 + (t - 0.12f) * (t - 0.12f) * 9));   // cold light, top right
            r += 30 * g1; g += 70 * g1; b += 120 * g1;
            float g2 = expf(-((fx - 0.15f) * (fx - 0.15f) * 6 + (t - 1.0f) * (t - 1.0f) * 7));     // warm dust, bottom left
            r += 70 * g2; g += 48 * g2; b += 22 * g2;
            float v = 1 - 0.35f * ((fx - 0.5f) * (fx - 0.5f) * 2.2f + (t - 0.45f) * (t - 0.45f) * 1.6f);
            auto c = [](float a) { return (uint32_t)(a < 0 ? 0 : a > 255 ? 255 : a); };
            g_bg[(size_t)y * w + x] = 0xFF000000u | c(r * v) << 16 | c(g * v) << 8 | c(b * v);
        }
    }
    Canvas cv = { g_bg.data(), w, h };
    uint32_t seed = 1943;
    for (int i = 0; i < 140; i++) {                       // specks
        seed = seed * 1664525 + 1013904223;
        float x = (seed >> 8) % 10000 / 10000.f * w;
        seed = seed * 1664525 + 1013904223;
        float y = (seed >> 8) % 10000 / 10000.f * h;
        seed = seed * 1664525 + 1013904223;
        float a = 0.08f + (seed >> 8) % 100 / 100.f * 0.35f, r = (0.6f + (seed >> 16) % 100 / 100.f * 1.4f) * s;
        cv.RoundRect({ x - r, y - r, x + r, y + r }, r, Canvas::Pm(200, 220, 255, a));
    }
}

struct L {                                          // logical to device pixels
    float s;
    float X(float u) const { return u * s; }
    RectF R(float x0, float y0, float x1, float y1) const { return { x0 * s, y0 * s, x1 * s, y1 * s }; }
};

RectF RowRect(const L& l, int i) { return l.R(64, 236 + i * 66.f, 936, 296 + i * 66.f); }
int RowsShown() { return (int)std::min<size_t>(g_installs.size(), 3); }
RectF BrowseRect(const L& l) { float y = 236 + RowsShown() * 66.f + (g_installs.empty() ? 70 : 0); return l.R(64, y, 380, y + 46); }
RectF LaaRect(const L& l) { return l.R(64, 470, 760, 516); }
RectF CloseRect(const L& l) { return l.R(940, 18, 980, 58); }
RectF PrimaryRect(const L& l) { return l.R(686, 562, 936, 612); }
RectF SecondaryRect(const L& l) { return l.R(466, 562, 666, 612); }
RectF UninstallRect(const L& l) { return l.R(64, 562, 284, 612); }

// A folder as its owner knows it: on Linux (through Wine) Z:\home\... is /home/...
std::wstring Shown(const std::wstring& dir) {
    if (dir.size() < 3 || towlower(dir[0]) != L'z' || dir[1] != L':' || dir[2] != L'\\' || !UnderWine()) return dir;
    std::wstring r = dir.substr(2);
    for (auto& c : r) if (c == L'\\') c = L'/';
    return r;
}

bool SelHasPatch() { return g_sel >= 0 && g_sel < (int)g_installs.size() && !g_installs[g_sel].version.empty(); }
std::wstring PrimaryLabel() {
    if (g_screen == S_DONE) return g_uninstalling ? L"Close" : L"Play From Dust";
    if (g_screen == S_ERROR) return g_denied && !g_admin && !g_fetchFailed ? L"Run as administrator" : L"Back";
    if (!SelHasPatch()) return L"Install";
    return g_installs[g_sel].version == Utf16(VERSION) ? L"Reinstall" : L"Update";
}

void Button(Canvas& cv, const L& l, RectF r, const std::wstring& label, bool hover, bool primary, bool enabled = true) {
    float s = l.s;
    uint32_t edge = !enabled ? Canvas::Pm(70, 74, 82, 0.5f) : primary ? (hover ? kGold : Canvas::Pm(214, 170, 104, 0.85f)) : hover ? Canvas::Pm(255, 255, 255, 0.85f) : Canvas::Pm(110, 116, 128, 0.6f);
    cv.RoundRect(r, 12 * s, edge);
    RectF in = { r.x0 + 2 * s, r.y0 + 2 * s, r.x1 - 2 * s, r.y1 - 2 * s };
    cv.RoundRect(in, 10 * s, primary ? (hover ? Canvas::Pm(96, 70, 34, 1) : Canvas::Pm(62, 46, 24, 0.96f)) : hover ? Canvas::Pm(58, 60, 66, 1) : Canvas::Pm(14, 18, 26, 0.92f));
    Text(cv, label, (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2, 24 * s, FW_SEMIBOLD, !enabled ? kDim : hover || primary ? kWhite : Canvas::Pm(214, 214, 214, 1), 1);
}

// The breath of the game's cursor, as a mark: a ring with a curl.
void Mark(Canvas& cv, float cx, float cy, float r, uint32_t c, bool filled) {
    cv.Ring(cx, cy, r, 2.2f * (r / 11), c);
    if (filled) cv.RoundRect({ cx - r * 0.45f, cy - r * 0.45f, cx + r * 0.45f, cy + r * 0.45f }, r * 0.45f, c);
}

void Render(Canvas& cv) {
    L l = { g_scale };
    float s = l.s;
    Background(cv.w, cv.h, s);
    memcpy(cv.px, g_bg.data(), g_bg.size() * 4);

    // title
    Text(cv, L"From Dust", l.X(60), l.X(78), 64 * s, FW_LIGHT, kWhite, 0);
    float tw = Text(cv, L"COMMUNITY PATCH", l.X(64), l.X(130), 21 * s, FW_SEMIBOLD, kSand, 0, 0, 4 * s);
    Text(cv, L"by TRG", l.X(64) + tw + 16 * s, l.X(130), 21 * s, FW_NORMAL, kGrey, 0);
    Text(cv, L"Version " VERSION_W, l.X(920), l.X(130), 18 * s, FW_NORMAL, kDim, 2);
    RectF cr = CloseRect(l);
    if (g_hover == H_CLOSE) cv.RoundRect(cr, 10 * s, Canvas::Pm(255, 255, 255, 0.12f));
    float cx = (cr.x0 + cr.x1) / 2, cy = (cr.y0 + cr.y1) / 2, k = 8 * s;
    cv.Line(cx - k, cy - k, cx + k, cy + k, 2 * s, g_hover == H_CLOSE ? kWhite : kGrey);
    cv.Line(cx - k, cy + k, cx + k, cy - k, 2 * s, g_hover == H_CLOSE ? kWhite : kGrey);

    RectF panel = l.R(40, 168, 960, 540);
    cv.RoundRect(panel, 26 * s, Canvas::Pm(0, 0, 0, 0.5f));

    if (g_screen == S_MAIN) {
        Text(cv, L"Choose your game", l.X(64), l.X(204), 28 * s, FW_SEMIBOLD, kWhite, 0);
        if (g_installs.empty())
            Text(cv, L"From Dust was not found in Steam or Ubisoft Connect. Choose the folder that has From_Dust.exe in it.", l.X(64), l.X(256), 21 * s, FW_NORMAL, kGrey, 0, 860 * s);
        for (int i = 0; i < RowsShown(); i++) {
            const Install& in = g_installs[i];
            RectF r = RowRect(l, i);
            bool sel = i == g_sel, hov = g_hover == H_ROW0 + i;
            if (sel || hov) cv.RoundRect(r, 16 * s, Canvas::Pm(255, 255, 255, sel ? 0.10f : 0.05f));
            float my = (r.y0 + r.y1) / 2;
            Mark(cv, r.x0 + 30 * s, my, 11 * s, sel ? kGold : kDim, sel);
            Text(cv, in.kind, r.x0 + 58 * s, my - 11 * s, 23 * s, FW_SEMIBOLD, sel ? kWhite : kGrey, 0);
            Text(cv, Shown(in.dir), r.x0 + 58 * s, my + 14 * s, 17 * s, FW_NORMAL, sel ? kGrey : kDim, 0);
            std::wstring st = in.version.empty() ? L"Not installed" : L"Patch " + in.version + L" installed";
            Text(cv, st, r.x1 - 20 * s, my, 19 * s, FW_NORMAL, in.version.empty() ? kDim : kSand, 2);
        }
        RectF br = BrowseRect(l);
        bool bh = g_hover == H_BROWSE;
        cv.RoundRect(br, 12 * s, bh ? Canvas::Pm(255, 255, 255, 0.14f) : Canvas::Pm(255, 255, 255, 0.06f));
        Text(cv, L"Browse for the game folder...", (br.x0 + br.x1) / 2, (br.y0 + br.y1) / 2, 21 * s, FW_NORMAL, bh ? kWhite : kGrey, 1);

        RectF lr = LaaRect(l);
        bool lh = g_hover == H_LAA;
        RectF box = { lr.x0 + 4 * s, lr.y0 + 10 * s, lr.x0 + 30 * s, lr.y0 + 36 * s };
        cv.RoundRect(box, 6 * s, lh ? Canvas::Pm(255, 255, 255, 0.85f) : Canvas::Pm(140, 146, 158, 0.8f));
        cv.RoundRect({ box.x0 + 2 * s, box.y0 + 2 * s, box.x1 - 2 * s, box.y1 - 2 * s }, 4 * s, g_laa ? Canvas::Pm(62, 46, 24, 1) : Canvas::Pm(10, 14, 22, 1));
        if (g_laa) {
            cv.Line(box.x0 + 7 * s, box.y0 + 13 * s, box.x0 + 11.5f * s, box.y0 + 18 * s, 2.6f * s, kGold);
            cv.Line(box.x0 + 11.5f * s, box.y0 + 18 * s, box.x0 + 19 * s, box.y0 + 8 * s, 2.6f * s, kGold);
        }
        Text(cv, L"Let the game use 4 GB of memory (recommended)", lr.x0 + 44 * s, lr.y0 + 14 * s, 20 * s, FW_NORMAL, lh ? kWhite : Canvas::Pm(220, 220, 224, 1), 0);
        Text(cv, L"Needed for the upscaled textures. Changes From_Dust.exe; a backup is kept.", lr.x0 + 44 * s, lr.y0 + 37 * s, 16 * s, FW_NORMAL, kDim, 0);

        if (SelHasPatch()) Button(cv, l, UninstallRect(l), L"Uninstall", g_hover == H_UNINSTALL, false);
        Button(cv, l, PrimaryRect(l), PrimaryLabel(), g_hover == H_PRIMARY, true, g_sel >= 0);
    } else if (g_screen == S_WORK) {
        Text(cv, g_uninstalling ? L"Removing the patch" : L"Installing the patch", l.X(500), l.X(300), 34 * s, FW_SEMIBOLD, kWhite, 1);
        Text(cv, Shown(g_doneDir), l.X(500), l.X(344), 18 * s, FW_NORMAL, kDim, 1);
        RectF bar = l.R(150, 392, 850, 424);
        cv.RoundRect(bar, 16 * s, Canvas::Pm(255, 255, 255, 0.10f));
        float p = g_progress < 0 ? 0 : g_progress > 1 ? 1 : g_progress, wd = (bar.x1 - bar.x0) * p;
        if (wd > 32 * s) cv.RoundRect({ bar.x0, bar.y0, bar.x0 + wd, bar.y1 }, 16 * s, Canvas::Pm(214, 160, 60, 0.85f));
        Text(cv, g_step, l.X(500), l.X(462), 19 * s, FW_NORMAL, kGrey, 1);
    } else if (g_screen == S_DONE) {
        float mx = l.X(500), my = l.X(262);
        cv.Ring(mx, my, 34 * s, 3 * s, kGold);
        if (g_uninstalling) cv.Line(mx - 14 * s, my, mx + 14 * s, my, 4 * s, kGold);
        else {
            cv.Line(mx - 15 * s, my + 1 * s, mx - 4 * s, my + 12 * s, 4 * s, kGold);
            cv.Line(mx - 4 * s, my + 12 * s, mx + 16 * s, my - 12 * s, 4 * s, kGold);
        }
        Text(cv, g_uninstalling ? L"The patch is removed" : L"The patch is installed", l.X(500), l.X(340), 36 * s, FW_SEMIBOLD, kWhite, 1);
        Text(cv, Shown(g_doneDir), l.X(500), l.X(380), 18 * s, FW_NORMAL, kDim, 1);
        if (!g_uninstalling) {
            Text(cv, L"Start the game. Its settings are in Help & Options > Community Patch Settings.", l.X(500), l.X(428), 20 * s, FW_NORMAL, kGrey, 1);
            Text(cv, L"For sharper textures, build them there under Textures. It uses your graphics card and takes a few minutes.", l.X(500), l.X(462), 18 * s, FW_NORMAL, kDim, 1, 820 * s);
        } else
            Text(cv, L"From Dust is back to how it was. Your saved games are not touched.", l.X(500), l.X(436), 20 * s, FW_NORMAL, kGrey, 1);
        if (!g_uninstalling) Button(cv, l, SecondaryRect(l), L"Close", g_hover == H_SECONDARY, false);
        Button(cv, l, PrimaryRect(l), PrimaryLabel(), g_hover == H_PRIMARY, true);
    } else if (g_screen == S_NEWER) {
        float mx = l.X(500), my = l.X(250);
        cv.Ring(mx, my, 30 * s, 3 * s, kGold);
        cv.Line(mx, my - 14 * s, mx, my + 13 * s, 4 * s, kGold);
        cv.Line(mx - 11 * s, my + 2 * s, mx, my + 13 * s, 4 * s, kGold);
        cv.Line(mx + 11 * s, my + 2 * s, mx, my + 13 * s, 4 * s, kGold);
        Text(cv, L"A newer version is out", l.X(500), l.X(322), 36 * s, FW_SEMIBOLD, kWhite, 1);
        Text(cv, L"This setup installs version " VERSION_W L". Version " + g_newVersion + L" is on the patch's GitHub page.", l.X(500), l.X(374), 21 * s, FW_NORMAL, kGrey, 1, 820 * s);
        Text(cv, L"Get the newest setup now? It is saved next to this one and starts when it is ready.", l.X(500), l.X(414), 19 * s, FW_NORMAL, kDim, 1, 820 * s);
        Button(cv, l, SecondaryRect(l), L"Use this one", g_hover == H_SECONDARY, false);
        Button(cv, l, PrimaryRect(l), L"Get " + g_newVersion, g_hover == H_PRIMARY, true);
    } else if (g_screen == S_FETCH) {
        Text(cv, L"Downloading the newest setup", l.X(500), l.X(300), 34 * s, FW_SEMIBOLD, kWhite, 1);
        Text(cv, L"Version " + g_newVersion + L", from github.com/TekRantGaming/From-Dust-Community-Patch", l.X(500), l.X(344), 18 * s, FW_NORMAL, kDim, 1);
        RectF bar = l.R(150, 392, 850, 424);
        cv.RoundRect(bar, 16 * s, Canvas::Pm(255, 255, 255, 0.10f));
        float p = g_progress < 0 ? 0 : g_progress > 1 ? 1 : g_progress, wd = (bar.x1 - bar.x0) * p;
        if (wd > 32 * s) cv.RoundRect({ bar.x0, bar.y0, bar.x0 + wd, bar.y1 }, 16 * s, Canvas::Pm(214, 160, 60, 0.85f));
        Text(cv, g_step, l.X(500), l.X(462), 19 * s, FW_NORMAL, kGrey, 1);
    } else {
        Text(cv, g_fetchFailed ? L"The newest setup could not be downloaded" : g_uninstalling ? L"The patch could not be removed" : L"The patch could not be installed",
             l.X(500), l.X(282), 34 * s, FW_SEMIBOLD, kWhite, 1);
        Text(cv, g_error, l.X(500), l.X(350), 21 * s, FW_NORMAL, kGrey, 1, 820 * s);
        if (g_denied && !g_admin && !g_fetchFailed) Button(cv, l, SecondaryRect(l), L"Back", g_hover == H_SECONDARY, false);
        Button(cv, l, PrimaryRect(l), PrimaryLabel(), g_hover == H_PRIMARY, true);
    }
    Text(cv, L"Not affiliated with Ubisoft. From Dust is a trademark of Ubisoft Entertainment.", l.X(500), l.X(626), 14 * s, FW_NORMAL, Canvas::Pm(120, 126, 140, 0.8f), 1);
}

int HitTest(float x, float y) {
    L l = { g_scale };
    if (CloseRect(l).in(x, y)) return H_CLOSE;
    if (g_screen == S_MAIN) {
        for (int i = 0; i < RowsShown(); i++) if (RowRect(l, i).in(x, y)) return H_ROW0 + i;
        if (BrowseRect(l).in(x, y)) return H_BROWSE;
        if (LaaRect(l).in(x, y)) return H_LAA;
        if (SelHasPatch() && UninstallRect(l).in(x, y)) return H_UNINSTALL;
        if (g_sel >= 0 && PrimaryRect(l).in(x, y)) return H_PRIMARY;
    } else if (g_screen == S_NEWER) {
        if (PrimaryRect(l).in(x, y)) return H_PRIMARY;
        if (SecondaryRect(l).in(x, y)) return H_SECONDARY;
    } else if (g_screen == S_DONE || g_screen == S_ERROR) {
        if (PrimaryRect(l).in(x, y)) return H_PRIMARY;
        if ((g_screen == S_DONE && !g_uninstalling) || (g_screen == S_ERROR && g_denied && !g_admin && !g_fetchFailed))
            if (SecondaryRect(l).in(x, y)) return H_SECONDARY;
    }
    return H_NONE;
}

// ---- actions ------------------------------------------------------------------------------------------------
void Refresh() { if (g_wnd) InvalidateRect(g_wnd, nullptr, FALSE); }

void Rescan(const std::wstring& prefer) {
    g_installs = Detect();
    g_sel = g_installs.empty() ? -1 : 0;
    if (!prefer.empty()) {
        std::wstring p = Lower(Norm(prefer));
        int i = 0;
        for (; i < (int)g_installs.size(); i++) if (Lower(g_installs[i].dir) == p) break;
        if (i == (int)g_installs.size()) g_installs.insert(g_installs.begin(), { L"Chosen folder", Norm(prefer), PatchVersion(Join(prefer, L"dinput8.dll")) }), i = 0;
        if (i >= 3) { Install x = g_installs[i]; g_installs.erase(g_installs.begin() + i); g_installs.insert(g_installs.begin(), x); i = 0; }
        g_sel = i;
    }
}

void Browse() {
    IFileOpenDialog* d = nullptr;
    static const GUID clsid = { 0xDC1C5A9C, 0xE88A, 0x4DDE, { 0xA5, 0xA1, 0x60, 0xF8, 0x2A, 0x20, 0xAE, 0xF7 } };
    static const GUID iid = { 0xd57c7288, 0xd4ad, 0x4768, { 0xbe, 0x02, 0x9d, 0x96, 0x95, 0x32, 0xd9, 0x60 } };
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, iid, (void**)&d))) return;
    DWORD o = 0;
    d->GetOptions(&o);
    d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    d->SetTitle(L"Choose the From Dust folder (the one with From_Dust.exe)");
    for (;;) {
        if (FAILED(d->Show(g_wnd))) break;
        IShellItem* it = nullptr;
        wchar_t* path = nullptr;
        if (SUCCEEDED(d->GetResult(&it)) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            std::wstring dir = path;
            CoTaskMemFree(path);
            it->Release();
            if (Exists(Join(dir, kExe))) { Rescan(dir); break; }
            MessageBoxW(g_wnd, L"From_Dust.exe is not in that folder. Choose the folder the game is installed in.\n\n"
                               L"Steam: right-click From Dust in your library, then Manage > Browse local files.\n"
                               L"Ubisoft Connect: the game's Properties, then Open folder.",
                        L"From Dust Community Patch", MB_OK | MB_ICONINFORMATION);
            continue;
        }
        if (it) it->Release();
        break;
    }
    d->Release();
}

const UINT WM_PROGRESS = WM_APP + 1, WM_FINISHED = WM_APP + 2, WM_NEWER = WM_APP + 3, WM_FETCHED = WM_APP + 4;

// ---- a newer setup -----------------------------------------------------------------------------------------
// At start (the window only), GitHub is asked for the latest release. When it is newer than this setup
// (someone kept an old copy, or got it elsewhere), the window says so and offers to get the newest
// setup, which is saved next to this one and started. Nothing is sent but the request.
std::wstring g_pretend;                             // tests: --pretend-version
std::wstring Version() { return g_pretend.empty() ? Utf16(VERSION) : g_pretend; }
bool CheckNewer(releases::Release& r) {
    std::string j;
    if (!releases::Get(releases::kLatest, j, 1 << 20) || !releases::Parse(j, releases::kWindowsSetup, r)) return false;
    return releases::Compare(r.version.c_str(), Utf8(Version()).c_str()) > 0 && r.size > 0;
}
DWORD WINAPI CheckWorker(void*) {
    releases::Release r;
    if (CheckNewer(r)) {
        g_newer = r;
        PostMessageW(g_wnd, WM_NEWER, 0, 0);
    }
    return 0;
}
// The newest setup into `dir` (or the temporary folder); its path, or "" and `err`.
void FetchProgress(size_t done, size_t total, void*) { if (total && g_wnd) PostMessageW(g_wnd, WM_PROGRESS, (WPARAM)(1000.0 * done / total), 0); }
std::wstring Fetch(const releases::Release& r, const std::wstring& dir, std::wstring& err) {
    std::string data;
    if (!releases::Get(r.url, data, 256u << 20, FetchProgress)) { err = L"The download did not complete. Check your internet connection and try again."; return L""; }
    if ((long long)data.size() != r.size || data.size() < 4096 || data[0] != 'M' || data[1] != 'Z') { err = L"The download is not the setup it should be."; return L""; }
    std::wstring name = Utf16(r.url.substr(r.url.rfind('/') + 1));
    if (name.empty() || name.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) name = L"FromDust.CommunityPatch-Automatic-Setup-Windows.exe";
    wchar_t tmp[MAX_PATH];
    std::wstring dirs[2] = { dir, GetTempPathW(MAX_PATH, tmp) ? std::wstring(tmp) : L"" };
    for (auto& d : dirs) {
        if (d.empty()) continue;
        std::wstring path = Join(d, name.c_str());
        if (!WriteAll(path, data.data(), (DWORD)data.size())) return path;
    }
    err = L"The newest setup could not be saved.";
    return L"";
}
DWORD WINAPI FetchWorker(void*) {
    wchar_t self[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
    std::wstring dir = self;
    dir = dir.substr(0, dir.find_last_of(L"\\/"));
    std::wstring err, path = Fetch(g_newer, dir, err);
    g_newPath = path;
    g_error = err;
    PostMessageW(g_wnd, WM_FETCHED, 0, 0);
    return 0;
}
void GetNewer() {
    g_screen = S_FETCH;
    g_progress = 0;
    g_step = L"";
    Refresh();
    HANDLE t = CreateThread(nullptr, 0, FetchWorker, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}
struct Job { std::wstring dir; bool laa, uninstall; };
Result g_result;
wchar_t g_stepName[128];
void OnProgress(float p, const wchar_t* step) {
    wcsncpy(g_stepName, step, 127);
    PostMessageW(g_wnd, WM_PROGRESS, (WPARAM)(p * 1000), 0);
}
DWORD WINAPI Worker(void* arg) {
    Job* j = (Job*)arg;
    g_result = j->uninstall ? DoUninstall(j->dir, OnProgress) : DoInstall(j->dir, j->laa, OnProgress);
    Sleep(250);
    PostMessageW(g_wnd, WM_FINISHED, 0, 0);
    delete j;
    return 0;
}
void Start(const std::wstring& dir, bool uninstall) {
    g_screen = S_WORK;
    g_uninstalling = uninstall;
    g_progress = 0;
    g_step = L"";
    g_doneDir = dir;
    Refresh();
    HANDLE t = CreateThread(nullptr, 0, Worker, new Job{ dir, g_laa, uninstall }, 0, nullptr);
    if (t) CloseHandle(t);
}

void AsAdmin() {
    wchar_t self[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
    std::wstring args = (g_uninstalling ? L"--uninstall \"" : L"--install \"") + g_doneDir + L"\"" + (g_laa ? L"" : L" --no-laa") + L" --admin";
    SHELLEXECUTEINFOW e = { sizeof e };
    e.fMask = SEE_MASK_NOASYNC;
    e.hwnd = g_wnd;
    e.lpVerb = L"runas";
    e.lpFile = self;
    e.lpParameters = args.c_str();
    e.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&e)) PostMessageW(g_wnd, WM_CLOSE, 0, 0);
}

void Play() {
    std::wstring dir = g_doneDir;
    if (Lower(dir).find(L"\\steamapps\\common\\") != std::wstring::npos) ShellExecuteW(nullptr, L"open", L"steam://rungameid/33460", nullptr, nullptr, SW_SHOWNORMAL);
    else ShellExecuteW(nullptr, L"open", Join(dir, kExe).c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
    PostMessageW(g_wnd, WM_CLOSE, 0, 0);
}

void Click(int hit) {
    switch (hit) {
    case H_CLOSE: PostMessageW(g_wnd, WM_CLOSE, 0, 0); break;
    case H_BROWSE: Browse(); break;
    case H_LAA: g_laa = !g_laa; break;
    case H_UNINSTALL: Start(g_installs[g_sel].dir, true); break;
    case H_PRIMARY:
        if (g_screen == S_NEWER) GetNewer();
        else if (g_screen == S_MAIN) Start(g_installs[g_sel].dir, false);
        else if (g_screen == S_DONE) { if (g_uninstalling) PostMessageW(g_wnd, WM_CLOSE, 0, 0); else Play(); }
        else if (g_fetchFailed) { g_fetchFailed = false; g_screen = S_MAIN; }
        else if (g_denied && !g_admin) AsAdmin();
        else { std::wstring d = g_doneDir; g_screen = S_MAIN; Rescan(d); }
        break;
    case H_SECONDARY:
        if (g_screen == S_NEWER) g_screen = S_MAIN;
        else if (g_screen == S_DONE) PostMessageW(g_wnd, WM_CLOSE, 0, 0);
        else { std::wstring d = g_doneDir; g_screen = S_MAIN; Rescan(d); }
        break;
    default:
        if (hit >= H_ROW0 && hit < H_ROW0 + 3) g_sel = hit - H_ROW0;
    }
    Refresh();
}

LRESULT CALLBACK Proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_NCHITTEST: {
        POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
        ScreenToClient(w, &p);
        if (HitTest((float)p.x, (float)p.y) == H_NONE && p.y < 160 * g_scale) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_MOUSEMOVE: {
        int h = HitTest((float)(short)LOWORD(lp), (float)(short)HIWORD(lp));
        if (h != g_hover) { g_hover = h; Refresh(); }
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, w, 0 };
        TrackMouseEvent(&t);
        SetCursor(LoadCursor(nullptr, h != H_NONE ? IDC_HAND : IDC_ARROW));
        return 0;
    }
    case WM_MOUSELEAVE: g_hover = H_NONE; Refresh(); return 0;
    case WM_SETCURSOR: if (LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursor(nullptr, g_hover != H_NONE ? IDC_HAND : IDC_ARROW)); return TRUE; } break;
    case WM_LBUTTONDOWN: g_pressed = HitTest((float)(short)LOWORD(lp), (float)(short)HIWORD(lp)); SetCapture(w); return 0;
    case WM_LBUTTONUP: {
        ReleaseCapture();
        int h = HitTest((float)(short)LOWORD(lp), (float)(short)HIWORD(lp));
        if (h == g_pressed && h != H_NONE && g_screen != S_WORK && g_screen != S_FETCH) Click(h);
        g_pressed = H_NONE;
        return 0;
    }
    case WM_KEYDOWN:
        if (g_screen == S_WORK || g_screen == S_FETCH) return 0;
        if (wp == VK_ESCAPE && g_screen == S_NEWER) Click(H_SECONDARY);
        else if (wp == VK_ESCAPE) PostMessageW(w, WM_CLOSE, 0, 0);
        else if (wp == VK_RETURN && (g_screen != S_MAIN || g_sel >= 0)) Click(H_PRIMARY);
        else if (g_screen == S_MAIN && wp == VK_UP && g_sel > 0) { g_sel--; Refresh(); }
        else if (g_screen == S_MAIN && wp == VK_DOWN && g_sel + 1 < RowsShown()) { g_sel++; Refresh(); }
        return 0;
    case WM_PROGRESS:
        g_progress = wp / 1000.f;
        if (g_screen == S_FETCH) {
            wchar_t b[64];
            _snwprintf(b, 63, L"%d%% of %.1f MB", (int)(g_progress * 100), g_newer.size / 1048576.0);
            b[63] = 0;
            g_step = b;
        } else g_step = g_stepName;
        Refresh();
        return 0;
    case WM_NEWER:                                       // only before anything is started
        if (g_screen != S_MAIN) return 0;
        g_newVersion = Utf16(g_newer.version);
        g_screen = S_NEWER;
        g_hover = H_NONE;
        Refresh();
        return 0;
    case WM_FETCHED:
        if (g_newPath.empty()) { g_screen = S_ERROR; g_fetchFailed = true; g_denied = false; Refresh(); return 0; }
        ShellExecuteW(nullptr, L"open", g_newPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        PostMessageW(w, WM_CLOSE, 0, 0);
        return 0;
    case WM_FINISHED:
        g_screen = g_result.ok ? S_DONE : S_ERROR;
        g_denied = g_result.denied;
        g_error = g_result.message;
        g_hover = H_NONE;
        Refresh();
        return 0;
    case WM_CLOSE: if (g_screen == S_WORK || g_screen == S_FETCH) return 0; break;
    case WM_DPICHANGED: {
        g_scale = HIWORD(wp) / 96.f;
        RECT* r = (RECT*)lp;
        SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Refresh();
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        RECT rc;
        GetClientRect(w, &rc);
        int cw = rc.right, ch = rc.bottom;
        if (cw > 0 && ch > 0) {
            g_px.resize((size_t)cw * ch);
            Canvas cv = { g_px.data(), cw, ch };
            Render(cv);
            BITMAPINFO bi = {};
            bi.bmiHeader = { sizeof bi.bmiHeader, cw, -ch, 1, 32 };
            SetDIBitsToDevice(dc, 0, 0, cw, ch, 0, 0, 0, ch, g_px.data(), &bi, DIB_RGB_COLORS);
        }
        EndPaint(w, &ps);
        return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

// ---- development ----------------------------------------------------------------------------------------------
void SaveBmp(const std::wstring& path, const Canvas& cv) {
    BITMAPFILEHEADER fh = { 0x4D42 };
    BITMAPINFOHEADER ih = { sizeof ih, cv.w, -cv.h, 1, 32 };
    DWORD bytes = (DWORD)cv.w * cv.h * 4;
    fh.bfOffBits = sizeof fh + sizeof ih;
    fh.bfSize = fh.bfOffBits + bytes;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD put;
    WriteFile(h, &fh, sizeof fh, &put, nullptr);
    WriteFile(h, &ih, sizeof ih, &put, nullptr);
    WriteFile(h, cv.px, bytes, &put, nullptr);
    CloseHandle(h);
}

void TestRender(const std::wstring& dir) {
    g_scale = 1.5f;
    int w = (int)(W * g_scale), h = (int)(H * g_scale);
    std::vector<uint32_t> px((size_t)w * h);
    Canvas cv = { px.data(), w, h };
    auto shot = [&](const wchar_t* name) { Render(cv); SaveBmp(Join(dir, name), cv); };
    g_installs = Detect();
    g_sel = g_installs.empty() ? -1 : 0;
    g_screen = S_MAIN;
    shot(L"screen-main.bmp");
    g_hover = H_PRIMARY;
    shot(L"screen-main-hover.bmp");
    g_hover = H_NONE;
    auto keep = g_installs;
    g_installs.clear();
    g_sel = -1;
    shot(L"screen-none.bmp");
    g_installs = keep;
    g_sel = 0;
    g_screen = S_WORK; g_progress = 0.55f; g_step = L"FromDust.CommunityPatch.esrgan.bin"; g_doneDir = g_installs.empty() ? L"C:\\Games\\From Dust" : g_installs[0].dir;
    shot(L"screen-work.bmp");
    g_screen = S_DONE; g_uninstalling = false;
    shot(L"screen-done.bmp");
    g_uninstalling = true;
    shot(L"screen-removed.bmp");
    g_uninstalling = false;
    g_screen = S_ERROR; g_denied = true; g_error = L"Writing dinput8.dll: Windows did not allow it. Try again as administrator.";
    shot(L"screen-error.bmp");
    g_denied = false;
    g_newVersion = L"1.0.4"; g_newer.size = 7873024;
    g_screen = S_NEWER;
    shot(L"screen-newer.bmp");
    g_screen = S_FETCH; g_progress = 0.4f; g_step = L"40% of 7.5 MB";
    shot(L"screen-fetch.bmp");
    g_screen = S_ERROR; g_fetchFailed = true; g_error = L"The download did not complete. Check your internet connection and try again.";
    shot(L"screen-fetch-error.bmp");
    g_fetchFailed = false;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring render, detect, install, uninstall, fetch;
    bool test = false;
    for (int i = 1; i < argc; i++) {
        std::wstring a = argv[i], next = i + 1 < argc ? argv[i + 1] : L"";
        if (a == L"--test-render") render = next, i++;
        else if (a == L"--test-detect") g_log = next, detect = L"1", i++;
        else if (a == L"--test-run") g_log = next, test = true, i++;
        else if (a == L"--install") install = next, i++;
        else if (a == L"--uninstall") uninstall = next, i++;
        else if (a == L"--no-laa") g_laa = false;
        else if (a == L"--admin") g_admin = true;
        else if (a == L"--steam-root") g_steamRoot = next, i++;
        else if (a == L"--ubi-root") g_ubiRoot = next, i++;
        else if (a == L"--no-registry") g_noRegistry = true;
        else if (a == L"--pretend-version") g_pretend = next, i++;          // tests: as if this were an older setup
        else if (a == L"--test-fetch") g_log = next, fetch = L"1", i++;       // tests: check and download, start nothing
    }
    LocalFree(argv);
    ChooseFace();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (!render.empty()) { TestRender(render); return 0; }
    if (!fetch.empty()) {
        releases::Release r;
        if (!CheckNewer(r)) { Say(L"no newer release than %s", Version().c_str()); return 0; }
        Say(L"newer: %s, %s (%lld bytes)", Utf16(r.version).c_str(), Utf16(r.url).c_str(), r.size);
        std::wstring dir = g_log.substr(0, g_log.find_last_of(L"\\/")), err, path = Fetch(r, dir, err);
        Say(path.empty() ? L"failed: %s" : L"saved: %s", path.empty() ? err.c_str() : path.c_str());
        return path.empty() ? 1 : 0;
    }
    if (!detect.empty()) {
        for (auto& f : Detect()) Say(L"%s|%s|%s", f.kind.c_str(), f.dir.c_str(), f.version.empty() ? L"-" : f.version.c_str());
        Say(L"done");
        return 0;
    }
    if (test) {
        Result r = !uninstall.empty() ? DoUninstall(Norm(uninstall), nullptr) : DoInstall(Norm(install), g_laa, nullptr);
        Say(L"result: %s %s", r.ok ? L"ok" : L"failed", r.message.c_str());
        return r.ok ? 0 : 1;
    }

    // the window
    typedef BOOL(WINAPI * DpiCtx)(HANDLE);
    if (auto f = (DpiCtx)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext")) f((HANDLE)-4);
    else SetProcessDPIAware();
    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.f;
    ReleaseDC(nullptr, sdc);
    POINT pt = { 0, 0 };
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    typedef UINT(WINAPI * DpiWnd)(HWND);
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoW(mon, &mi);
    // Within the screen, whatever its scaling says (Wine on a 185 % desktop gave a window taller than it).
    auto fit = [&](float sc) { return fminf(sc, fminf((mi.rcWork.right - mi.rcWork.left) * 0.94f / W, (mi.rcWork.bottom - mi.rcWork.top) * 0.94f / H)); };
    g_scale = fit(g_scale);
    int ww = (int)(W * g_scale), wh = (int)(H * g_scale);
    int x = (mi.rcWork.left + mi.rcWork.right - ww) / 2, y = (mi.rcWork.top + mi.rcWork.bottom - wh) / 2;

    WNDCLASSW wc = {};
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = Proc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"FromDustCommunityPatchInstaller";
    RegisterClassW(&wc);
    g_wnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"From Dust Community Patch by TRG", WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX, x, y, ww, wh,
                            nullptr, nullptr, inst, nullptr);
    if (!g_wnd) return 1;
    typedef HRESULT(WINAPI * DwmSet)(HWND, DWORD, const void*, DWORD);
    if (HMODULE dwm = LoadLibraryW(L"dwmapi.dll"))
        if (auto f = (DwmSet)GetProcAddress(dwm, "DwmSetWindowAttribute")) { int round = 2; f(g_wnd, 33, &round, sizeof round); }
    UINT dpi = 0;
    if (auto f = (DpiWnd)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")) dpi = f(g_wnd);
    if (dpi && fabsf(dpi / 96.f - g_scale) > 0.01f) {
        g_scale = fit(dpi / 96.f);
        ww = (int)(W * g_scale); wh = (int)(H * g_scale);
        SetWindowPos(g_wnd, nullptr, x, y, ww, wh, SWP_NOZORDER);
    }
    std::wstring now = !install.empty() ? install : uninstall;
    Rescan(now);
    ShowWindow(g_wnd, show);
    UpdateWindow(g_wnd);
    if (!install.empty()) Start(Norm(install), false);
    else if (!uninstall.empty()) Start(Norm(uninstall), true);
    else if (!g_admin) { HANDLE t = CreateThread(nullptr, 0, CheckWorker, nullptr, 0, nullptr); if (t) CloseHandle(t); }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return 0;
}

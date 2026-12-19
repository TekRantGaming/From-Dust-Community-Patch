// Steam's install script for From Dust (33460_install.vdf) runs UbisoftConnectInstaller.exe /s
// before the game starts, until the step is recorded as done: a DWORD named after the step,
// lowercased, under HKLM\SOFTWARE\Valve\Steam\Apps\33460 (32-bit view). When the installer does not
// finish (Ubisoft Connect not wanted, or already installed and the old bundled installer fails or
// is cancelled), that record is never made, and its installer pops up at every start.
// The step is recorded as done when it is not needed: the patch starts the game without Ubisoft
// Connect (Offline=2), or Ubisoft Connect is installed already. A second value says the patch made
// the record, so only that record is ever taken back (when the game would need Ubisoft Connect and
// it is not installed, or the patch is uninstalled). Users may write to Steam's key without being
// administrators. Used by the patch (main.cpp) and the setup program (installer.cpp).
// FD_TEST_STEAMKEY (a key under HKEY_CURRENT_USER) is used instead, for tests.
#pragma once
#include <windows.h>

namespace steamrecord {

static const wchar_t kStep[] = L"ubisoft connect pc client";
static const wchar_t kMark[] = L"FromDust.CommunityPatch";

static HKEY Open(bool write) {
    wchar_t test[256];
    HKEY root = HKEY_LOCAL_MACHINE, k = nullptr;
    const wchar_t* path = L"SOFTWARE\\Valve\\Steam\\Apps\\33460";
    REGSAM view = KEY_WOW64_32KEY;
    if (GetEnvironmentVariableW(L"FD_TEST_STEAMKEY", test, 256) - 1u < 255u) { root = HKEY_CURRENT_USER; path = test; view = 0; }
    LONG r = write ? RegCreateKeyExW(root, path, 0, nullptr, 0, KEY_READ | KEY_SET_VALUE | view, nullptr, &k, nullptr)
                   : RegOpenKeyExW(root, path, 0, KEY_READ | view, &k);
    return r ? nullptr : k;
}
static bool Has(HKEY k, const wchar_t* name) { return RegQueryValueExW(k, name, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; }

// The game folder holds Steam's install script: the Steam version.
static bool IsSteam(const wchar_t* gameDir) {
    wchar_t p[MAX_PATH + 32];
    lstrcpynW(p, gameDir, MAX_PATH);
    int n = lstrlenW(p);
    if (n && p[n - 1] != L'\\' && p[n - 1] != L'/') lstrcatW(p, L"\\");
    lstrcatW(p, L"33460_install.vdf");
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

// Ubisoft Connect is installed: its folder, from its own key, holds UbisoftConnect.exe (or upc.exe).
static bool UbisoftConnectInstalled() {
    wchar_t dir[MAX_PATH] = {}, p[MAX_PATH + 32];
    DWORD size, type = 0;
    static const REGSAM views[] = { KEY_WOW64_32KEY, KEY_WOW64_64KEY };
    static const wchar_t* const exes[] = { L"UbisoftConnect.exe", L"upc.exe" };
    for (REGSAM view : views) {
        HKEY k;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Ubisoft\\Launcher", 0, KEY_READ | view, &k)) continue;
        size = sizeof dir - sizeof *dir;
        LONG r = RegQueryValueExW(k, L"InstallDir", nullptr, &type, (BYTE*)dir, &size);
        RegCloseKey(k);
        if (r || (type != REG_SZ && type != REG_EXPAND_SZ) || !dir[0]) continue;
        for (const wchar_t* exe : exes) {
            lstrcpynW(p, dir, MAX_PATH);
            int n = lstrlenW(p);
            if (n && p[n - 1] != L'\\' && p[n - 1] != L'/') lstrcatW(p, L"\\");
            lstrcatW(p, exe);
            if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) return true;
        }
    }
    return false;
}
// The step is not needed: the game starts without Ubisoft Connect, or it is there already.
static bool NotNeeded(int offline) { return offline == 2 || UbisoftConnectInstalled(); }

// 1: recorded now, 2: recorded already (by Steam or the patch), -1: could not, 0: nothing to do.
static int Record(const wchar_t* gameDir) {
    if (!IsSteam(gameDir)) return 0;
    HKEY k = Open(true);
    if (!k) return -1;
    int r = 2;
    if (!Has(k, kStep)) {
        DWORD one = 1;
        r = RegSetValueExW(k, kMark, 0, REG_DWORD, (const BYTE*)&one, 4) || RegSetValueExW(k, kStep, 0, REG_DWORD, (const BYTE*)&one, 4) ? -1 : 1;
    }
    RegCloseKey(k);
    return r;
}
// Takes back a record the patch made. 1: taken back, 0: none of the patch's, -1: could not.
static int Unrecord() {
    HKEY k = Open(false);
    if (!k) return 0;
    bool ours = Has(k, kMark);
    RegCloseKey(k);
    if (!ours || !(k = Open(true))) return ours ? -1 : 0;
    LONG a = RegDeleteValueW(k, kStep), b = RegDeleteValueW(k, kMark);
    RegCloseKey(k);
    return (a == ERROR_SUCCESS || a == ERROR_FILE_NOT_FOUND) && b == ERROR_SUCCESS ? 1 : -1;
}

} // namespace steamrecord

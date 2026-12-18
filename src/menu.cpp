// Community Patch Settings: an entry in the main menu's Help & Options box, and the page it opens.
// Sandbox: an entry in the Play box that opens the challenge menu with every map (freeplay.cpp).
// More from TRG Studios: an entry in the top-level list that opens the projects page (projects.cpp).
//
// The menus are Flash movies. The main menu (map_launcher_16_by_9/16_by_10/4_by_3.feu) is patched in
// memory as the player receives it (exe 775990: handle, level, 0, data, size), so the game's files
// stay as they are; swfpatch.cpp adds the button. Its click reaches the main menu's item handler in
// the gameplay DLL (dustai 1001dc60: item name, "activate"), which opens the page (settings.cpp).
// The same hook fixes the Control settings movie's PlayStation pad labels (swfpatch.cpp, FixPadLabels).
#include "common.h"

int PatchMenuMovie(const uint8_t* in, size_t n, uint8_t** out, size_t* outLen, int which);
int FixPadLabels(const uint8_t* in, size_t n, uint8_t** out, size_t* outLen);
extern const char* const kPatchButton;
extern const char* const kSandboxButton;
extern const char* const kChallengeButton;
extern const char* const kMoreButton;
static int g_rows;                                        // 1 settings, 2 sandbox, 4 more from TRG Studios

static uint32_t Crc(const uint8_t* p, size_t n) {
    uint32_t c = ~0u;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = c >> 1 ^ (c & 1 ? 0xEDB88320 : 0);
    }
    return ~c;
}

// Patched movies, by the CRC of the original: the player may keep the data it was given.
static struct { uint32_t crc; size_t n; uint8_t* data; } g_cache[8];

typedef int(__cdecl* StreamT)(void*, uintptr_t, uintptr_t, const uint8_t*, int);
static StreamT oStream;
static int __cdecl hStream(void* h, uintptr_t level, uintptr_t zero, const uint8_t* data, int size) {
    Guard([&] {
        if (!data || size < 1024 || size > (64 << 20) || data[0] != 'U' || data[1] != 'E' || data[2] != 'F') return;
        if (At<uint32_t>((uintptr_t)data + 4) != (uint32_t)size) return;
        uint32_t crc = Crc(data, size);
        for (auto& c : g_cache)
            if (c.data && c.crc == crc) { data = c.data; size = (int)c.n; return; }
        uint8_t* out;
        size_t n;
        int added = g_rows ? PatchMenuMovie(data, size, &out, &n, g_rows) : 0;
        if (added)
            Log("[menu] main menu movie %08x patched (%d -> %u bytes):%s%s%s", crc, size, (unsigned)n,
                added & 1 ? " Community Patch Settings" : "", added & 2 ? " Sandbox" : "", added & 4 ? " More from TRG Studios" : "");
        else if (FixPadLabels(data, size, &out, &n))
            Log("[menu] Control settings movie %08x: PlayStation pad labels fixed", crc);
        else return;
        for (auto& c : g_cache)                           // kept for good: the player may still use it
            if (!c.data) { c = { crc, n, out }; break; }
        data = out;
        size = (int)n;
    });
    return oStream(h, level, zero, data, size);
}

// ---- the main menu's item handler (dustai) --------------------------------------------------
struct WStr { const wchar_t* s; };
typedef void(__fastcall* ItemT)(uintptr_t, void*, WStr*, WStr*);
static ItemT oItem;
static bool Is(const wchar_t* s, const char* want) {
    wchar_t w[32];
    MultiByteToWideChar(CP_ACP, 0, want, -1, w, 32);
    return !wcscmp(s, w);
}
static void __fastcall hItem(uintptr_t self, void* edx, WStr* name, WStr* action) {
    int ours = 0;
    Guard([&] {
        if (name && action && name->s && action->s && !wcscmp(action->s, L"activate"))
            ours = Is(name->s, kPatchButton) ? 1 : Is(name->s, kSandboxButton) ? 2 : Is(name->s, kChallengeButton) ? 3 : Is(name->s, kMoreButton) ? 4 : 0;
    });
    if (ours == 1) {
        Log("[menu] Community Patch Settings opened");
        SettingsOpen();
        return;
    }
    if (ours == 4) {
        Log("[menu] More from TRG Studios opened");
        ProjectsOpen();
        return;
    }
    if (ours) {                                       // the challenge menu opens next and asks for its list
        Log("[menu] %s chosen", ours == 2 ? "Sandbox" : "Challenge mode");
        FreeplayMenu(ours == 2);
        return;
    }
    oItem(self, edx, name, action);
}

void MenuInit() {
    g_rows = (IniInt("Interface", "SettingsMenu", 1) ? 1 : 0) | (FreeplayOn() ? 2 : 0) | (IniInt("Interface", "MoreFromTrg", 1) ? 4 : 0);
    if (!(g_rows & 1)) Log("[menu] settings menu off");
    oStream = (StreamT)Hook("movie stream", 0x775990, "51 8b 44 24 08 53 85 c0", 5, (void*)hStream);
}

// The handler starts by comparing the item with L"m_new_story"; found by that, in either build.
static uintptr_t FindItemHandler() {
    auto nt = (IMAGE_NT_HEADERS*)(g_dust + ((IMAGE_DOS_HEADER*)g_dust)->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    static const uint8_t head[] = { 0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x83, 0xec, 0x0c, 0x53, 0x56, 0x8b, 0x75, 0x08, 0x57, 0x8b, 0xf9, 0x68 };
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        auto b = (const uint8_t*)g_dust + sec->VirtualAddress;
        size_t n = sec->Misc.VirtualSize;
        for (size_t k = 0; k + sizeof head + 4 <= n; k++) {
            if (memcmp(b + k, head, sizeof head)) continue;
            auto str = At<const wchar_t*>((uintptr_t)(b + k + sizeof head));
            if ((uintptr_t)str > g_dust && !IsBadReadPtr(str, 24) && !wcscmp(str, L"m_new_story")) return (uintptr_t)(b + k);
        }
    }
    return 0;
}

void MenuDustLoaded() {
    if (!g_dust || !oStream) return;
    uintptr_t va = 0;
    Guard([&] { va = FindItemHandler(); });
    if (!va) { Log("[menu] main menu item handler not found, Community Patch Settings cannot open"); return; }
    oItem = (ItemT)Hook("menu items", va, "55 8b ec 83 e4 f8 83 ec 0c 53 56", 6, (void*)hItem);
}

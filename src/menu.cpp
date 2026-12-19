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
#include "update.h"

int PatchMenuMovie(const uint8_t* in, size_t n, uint8_t** out, size_t* outLen, int which);
int FixPadLabels(const uint8_t* in, size_t n, uint8_t** out, size_t* outLen);
int PatchTextDialog(const uint8_t* in, size_t n, uint8_t** out, size_t* outLen);
extern const char* const kTextShown;
extern const char* const kTextHidden;
void SettingsTextBox(bool shown);
bool SettingsKeyboardOn();
extern const char* const kPatchButton;
extern const char* const kSandboxButton;
extern const char* const kChallengeButton;
extern const char* const kMoreButton;
extern const char* const kAchButton;
static int g_rows;                                        // 1 settings, 2 sandbox, 4 more from TRG Studios, 8 achievements

static uint32_t Crc(const uint8_t* p, size_t n) {
    uint32_t c = ~0u;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = c >> 1 ^ (c & 1 ? 0xEDB88320 : 0);
    }
    return ~c;
}

// Patched movies, by the CRC of the original: the player may keep the data it was given.
static struct { uint32_t crc; size_t n; uint8_t* data; bool menu; } g_cache[8];   // menu: the main menu


// The player owns the data it is streamed: when a movie is unloaded (the profile name dialog is, once
// closed) it frees it through the game's allocator (8562a0), which knows only its own blocks. A patched
// copy is ours, so that free is turned into one of the game's original, kept here until then.
static struct { void* volatile ours; void* orig; } g_handed[16];
static volatile LONG g_handedN;
typedef int(__cdecl* FreeT)(void*, void*);
static FreeT oFree;
static int __cdecl hFree(void* heap, void* p) {
    if (p && g_handedN) {
        for (auto& c : g_cache)
            if (c.data == p) {
                for (auto& h : g_handed)
                    if (h.ours == p && InterlockedCompareExchangePointer((void* volatile*)&h.ours, nullptr, p) == p) {
                        void* orig = h.orig;
                        InterlockedDecrement(&g_handedN);
                        return oFree(heap, orig);
                    }
                return 0;                                 // never the game's to free
            }
    }
    return oFree(heap, p);
}
static void Handed(const uint8_t* ours, const uint8_t* orig) {
    for (auto& h : g_handed)
        if (!h.ours) {
            h.orig = (void*)orig;
            InterlockedIncrement(&g_handedN);
            InterlockedExchangePointer((void* volatile*)&h.ours, (void*)ours);
            return;
        }
}

typedef int(__cdecl* StreamT)(void*, uintptr_t, uintptr_t, const uint8_t*, int);
static StreamT oStream;
static int __cdecl hStream(void* h, uintptr_t level, uintptr_t zero, const uint8_t* data, int size) {
    Guard([&] {
        if (!data || size < 1024 || size > (64 << 20) || data[0] != 'U' || data[1] != 'E' || data[2] != 'F') return;
        if (At<uint32_t>((uintptr_t)data + 4) != (uint32_t)size) return;
        uint32_t crc = Crc(data, size);
        for (auto& c : g_cache)
            if (c.data && c.crc == crc) {
                if (c.menu) UpdateMainMenu();
                Handed(c.data, data); data = c.data; size = (int)c.n; return;
            }
        uint8_t* out;
        size_t n;
        int added = g_rows ? PatchMenuMovie(data, size, &out, &n, g_rows) : 0;
        if (added) UpdateMainMenu();
        if (added)
            Log("[menu] main menu movie %08x patched (%d -> %u bytes):%s%s%s%s", crc, size, (unsigned)n,
                added & 1 ? " Community Patch Settings" : "", added & 2 ? " Sandbox" : "", added & 8 ? " Achievements" : "",
                added & 4 ? " More from TRG Studios" : "");
        else if (FixPadLabels(data, size, &out, &n))
            Log("[menu] Control settings movie %08x: PlayStation pad labels fixed", crc);
        else if (oFree && SettingsKeyboardOn() && PatchTextDialog(data, size, &out, &n))
            Log("[menu] text box movie %08x: tells the on-screen keyboard when it is shown", crc);
        else return;
        bool kept = false;
        for (auto& c : g_cache)                           // kept for good: the player may still use it
            if (!c.data) { c = { crc, n, out, added != 0 }; kept = true; break; }
        if (!kept) { free(out); return; }
        Handed(out, data);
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
            ours = Is(name->s, kPatchButton) ? 1 : Is(name->s, kSandboxButton) ? 2 : Is(name->s, kChallengeButton) ? 3 : Is(name->s, kMoreButton) ? 4 : Is(name->s, kAchButton) ? 8 : 0;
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
    if (ours == 8) {
        Log("[menu] Achievements opened");
        AchievementsOpen();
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
    g_rows = (IniInt("Interface", "SettingsMenu", 1) ? 1 : 0) | (FreeplayOn() ? 2 : 0) | (IniInt("Interface", "MoreFromTrg", 1) ? 4 : 0) |
             (AchievementsMenuOn() ? 8 : 0);
    if (!(g_rows & 1)) Log("[menu] settings menu off");
    oStream = (StreamT)Hook("movie stream", 0x775990, "51 8b 44 24 08 53 85 c0", 5, (void*)hStream);
    if (oStream) oFree = (FreeT)Hook("movie data free", 0x8562a0, "8b 44 24 08 50 e8", 5, (void*)hFree);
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

// ---- the movies' events to the game (dustai) ------------------------------------------------
// PCUIEvents.Send(id, ...) from a movie reaches this handler (thiscall: argc, argv; argv[0] the id as
// text). Ids above 999 that it does not know go on to the game's other handler; the text box ids
// (swfpatch.cpp, PatchTextDialog) are taken here.
typedef int(__fastcall* EventsT)(uintptr_t, void*, int, const wchar_t**);
static EventsT oEvents;
static int __fastcall hEvents(uintptr_t self, void* edx, int argc, const wchar_t** argv) {
    int which = 0;
    Guard([&] {
        if (argc < 1 || !argv || !argv[0]) return;
        char id[8] = {};
        for (int i = 0; i < 7 && argv[0][i]; i++) id[i] = (char)argv[0][i];
        which = !strcmp(id, kTextShown) ? 1 : !strcmp(id, kTextHidden) ? 2 : 0;
    });
    if (which) {
        SettingsTextBox(which == 1);
        return 1;
    }
    return oEvents(self, edx, argc, argv);
}
static uintptr_t FindEvents() {
    auto nt = (IMAGE_NT_HEADERS*)(g_dust + ((IMAGE_DOS_HEADER*)g_dust)->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    // mov eax, 1a94h; call _chkstk; cmp [esp+1a98h], 0; push edi; mov edi, ecx
    static const uint8_t a[] = { 0xb8, 0x94, 0x1a, 0x00, 0x00, 0xe8 }, b[] = { 0x83, 0xbc, 0x24, 0x98, 0x1a, 0x00, 0x00, 0x00, 0x57, 0x8b, 0xf9 };
    uintptr_t found = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        auto p = (const uint8_t*)g_dust + sec->VirtualAddress;
        size_t n = sec->Misc.VirtualSize;
        for (size_t k = 0; k + 32 <= n; k++) {
            if (memcmp(p + k, a, sizeof a) || memcmp(p + k + 10, b, sizeof b)) continue;
            if (found) return 0;                          // must be unique
            found = (uintptr_t)(p + k);
        }
    }
    return found;
}

void MenuDustLoaded() {
    oEvents = nullptr;
    if (g_dust && SettingsKeyboardOn()) {
        uintptr_t va = 0;
        Guard([&] { va = FindEvents(); });
        if (va) oEvents = (EventsT)Hook("movie events", va, "b8 94 1a 00 00", 5, (void*)hEvents);
        else Log("[menu] movie events handler not found, the on-screen keyboard stays off");
    }
    if (!g_dust || !oStream) return;
    uintptr_t va = 0;
    Guard([&] { va = FindItemHandler(); });
    if (!va) { Log("[menu] main menu item handler not found, Community Patch Settings cannot open"); return; }
    oItem = (ItemT)Hook("menu items", va, "55 8b ec 83 e4 f8 83 ec 0c 53 56", 6, (void*)hItem);
}

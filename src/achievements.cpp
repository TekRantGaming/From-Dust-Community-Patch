// Achievements: the twelve of the Xbox 360 version (200 G), unlocked by the game's own rules.
//
// The PC game still runs the Xbox achievement logic. The gameplay DLL keeps an AchievementSet at
// game+2c8 (2011 build): +14 points to twelve objects in id order, each with
// "done" at +4 and its id at +c, counting lava absorbed, powers used, trees uprooted, villages lost,
// maps greened and challenges won, and saving them with the profile ("AchievementSection"). When one
// is earned it calls award::Manager::Unlock(user, id) in the exe (836370), which queues an UnlockTask
// whose work (6e1820) is an empty stub on PC. That call is hooked: it is the moment the Xbox version
// showed its notification.
//
// Ids, from the order the set builds them and what each counts or waits for:
//   0 Exhaling (map 1 done)      1 Hell (map 6, Wildfires)       2 The End of Our Journey (map 12)
//   3 Sanctuary (map 13)         4 Safe Journey (villages lost)  5 Memories Found (the Memory)
//   6 Green Thumb (vegetation)   7 Gauntlet (challenges)         8 Last Breath (3, 5, 6, 7 and more)
//   9 Krakatau (lava absorbed)  10 Powermonger (powers used)    11 Amazon (trees uprooted)
//
// Unlocks are kept in FromDust.CommunityPatch.achievements.ini next to the game, with the time. The
// profile's own "done" flags are read too (2011 build): achievements earned before the patch, or
// while it was not installed, count without a notification.
// The notification (drawn by settings.cpp) and its chime follow the TRG ports' style (the TRG
// Launcher's achievement_toast.cpp): a green orb grows in, unfolds into a bar with "Achievement
// unlocked" and the name, then folds away.
//
// Names and descriptions are the game's own (Gen_Common: 000_Achievement_Map1_Title and on). The icons
// are the Xbox 360 ones, from Xbox Live's image server for the title (58410A91), fetched once in the
// background into FromDust.CommunityPatch.cache\achievements\ and not shipped with the patch. Nothing
// is sent but the request for the picture. Until they arrive (or with [Achievements] Icons=0) the orb
// shows a drawn trophy.
#include "common.h"
#include <mmsystem.h>
#include <winhttp.h>
#include <wincodec.h>
#include <math.h>
#include <string>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "ole32.lib")
#endif

namespace {

const AchInfo kAch[ACH_COUNT] = {
    { "Exhaling", "Create the Breath of the elements.", 10 },
    { "Hell", "Complete the Wildfire territory.", 10 },
    { "The End of Our Journey", "Complete the Movements territory.", 10 },
    { "Sanctuary", "Create a sanctuary for the tribe.", 20 },
    { "Safe Journey", "Finish the story mode without losing more than 5 villages.", 10 },
    { "Memories Found", "Complete the Memory of the tribe.", 20 },
    { "Green Thumb", "Cover each map with vegetation.", 20 },
    { "Gauntlet", "Complete every challenge.", 20 },
    { "Last Breath", "Complete all challenges, all territories, the Memory of the tribe and cover each map with vegetation.", 50 },
    { "Krakatau", "Absorb the equivalent of the earth's core in lava.", 10 },
    { "Powermonger", "Use the powers of the Breath 100 times.", 10 },
    { "Amazon", "Uproot and replant 100 trees during the game.", 10 },
};
// Each one's picture on Xbox Live: http://image.xboxlive.com/global/t.58410a91/ach/0/<n>
const int kImage[ACH_COUNT] = { 0x2, 0x3, 0x4, 0x5, 0xd, 0xa, 0x7, 0x6, 0x8, 0x9, 0xb, 0xc };

CRITICAL_SECTION g_cs;
bool g_ready;
uint32_t g_when[ACH_COUNT];                               // unix time of the unlock, 0 locked
volatile LONG g_mask;
bool g_popups = true, g_sound = true;
int g_volume = 80;
char g_path[MAX_PATH];

struct Toast { int id; DWORD queued; };
std::vector<Toast> g_queue;                               // under g_cs; [0] is shown
DWORD g_shownAt;                                          // when [0] first drew, 0 not yet

uint32_t Now() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER t;
    t.LowPart = ft.dwLowDateTime;
    t.HighPart = ft.dwHighDateTime;
    return (uint32_t)((t.QuadPart - 116444736000000000ull) / 10000000ull);
}

void Load() {
    char* test = getenv("FD_TEST_ACH");                    // the harness keeps its own list
    if (test && *test) _snprintf(g_path, MAX_PATH - 1, "%s", test);
    else _snprintf(g_path, MAX_PATH - 1, "%sFromDust.CommunityPatch.achievements.ini", g_dir);
    LONG mask = 0;
    for (int i = 0; i < ACH_COUNT; i++) {
        char v[32];
        GetPrivateProfileStringA("Unlocked", kAch[i].name, "", v, sizeof v, g_path);
        g_when[i] = (uint32_t)strtoul(v, nullptr, 10);
        if (g_when[i]) mask |= 1 << i;
    }
    g_mask = mask;
}

void Save(int i) {
    char v[32];
    _snprintf(v, sizeof v - 1, "%u", g_when[i]);
    v[sizeof v - 1] = 0;
    if (!WritePrivateProfileStringA("Unlocked", kAch[i].name, v, g_path)) Log("[achievements] could not write %s", g_path);
    WritePrivateProfileStringA(nullptr, nullptr, nullptr, g_path);
}

// Unlocks i; with a notification when `toast`. False if it already was.
bool Unlock(int i, bool toast, const char* how) {
    if (i < 0 || i >= ACH_COUNT || !g_ready) return false;
    EnterCriticalSection(&g_cs);
    bool fresh = !g_when[i];
    if (fresh) {
        g_when[i] = Now();
        InterlockedOr(&g_mask, 1 << i);
        Save(i);
        if (toast && g_popups) g_queue.push_back({ i, GetTickCount() });
        else if (toast && g_sound) AchievementsChime();
    }
    LeaveCriticalSection(&g_cs);
    if (fresh) Log("[achievements] %s unlocked (%d G, %s)", kAch[i].name, kAch[i].points, how);
    return fresh;
}

// ---- the game's unlock (exe) --------------------------------------------------------------------
typedef void(__fastcall* UnlockT)(void*, void*, int, int);
UnlockT oUnlock;
void __fastcall hUnlock(void* self, void* edx, int user, int id) {
    Guard([&] { Unlock(id, true, "the game's own unlock"); });
    oUnlock(self, edx, user, id);
}

// ---- the profile's flags (2011 build) -----------------------------------------------------------
DWORD g_pollAt;
DWORD g_doneSince[ACH_COUNT];                             // when a flag was first seen set
bool g_shapeBad;

void Poll() {
    if (!g_dust || !g_dust2011 || g_shapeBad) return;
    uintptr_t game = Game();
    if (!game) return;
    uintptr_t set = At<uintptr_t>(game + 0x2c8);
    if (!set) return;
    uintptr_t data = At<uintptr_t>(set + 0x14);           // twelve pointers, in id order
    if (!data) return;
    DWORD now = GetTickCount();
    for (int i = 0; i < ACH_COUNT; i++) {
        uintptr_t a = At<uintptr_t>(data + i * 4);
        if (!a || At<int>(a + 0xc) != i) { g_shapeBad = true; Log("[achievements] the game's set is not as expected, not read"); return; }
        bool done = At<uint8_t>(a + 4) != 0;
        if (!done || (g_mask & (1 << i))) { g_doneSince[i] = 0; continue; }
        // The game's own unlock comes right after the flag is set; give it time to arrive.
        if (!g_doneSince[i]) g_doneSince[i] = now | 1;
        else if (now - g_doneSince[i] > 3000) Unlock(i, false, "already earned in the profile");
    }
}

// ---- the icons ----------------------------------------------------------------------------------------
struct Icon { uint32_t *px, *grey; int w, h; };
Icon g_icon[ACH_COUNT];
SRWLOCK g_iconLock = SRWLOCK_INIT;
volatile LONG g_iconVersion, g_iconStarted;

bool HttpGetImage(int n, std::string& out) {             // only this host and path
    out.clear();
    wchar_t path[64];
    _snwprintf(path, 63, L"/global/t.58410a91/ach/0/%x", n);
    path[63] = 0;
    bool ok = false;
    HINTERNET s = WinHttpOpen(L"FromDust-CommunityPatch", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET c = s ? WinHttpConnect(s, L"image.xboxlive.com", INTERNET_DEFAULT_HTTP_PORT, 0) : nullptr;
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0) : nullptr;
    if (r) {
        WinHttpSetTimeouts(r, 8000, 8000, 10000, 15000);
        DWORD status = 0, len = sizeof status;
        if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr) &&
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX) &&
            status == 200) {
            ok = true;
            for (;;) {
                DWORD avail = 0, got = 0;
                if (!WinHttpQueryDataAvailable(r, &avail)) { ok = false; break; }
                if (!avail) break;
                if (out.size() + avail > (256 << 10)) { ok = false; break; }
                size_t at = out.size();
                out.resize(at + avail);
                if (!WinHttpReadData(r, &out[at], avail, &got)) { ok = false; break; }
                out.resize(at + got);
            }
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    if (!ok || out.size() < 8 || memcmp(out.data(), "\x89PNG\r\n\x1a\n", 8)) { out.clear(); return false; }
    return true;
}

// PNG to premultiplied BGRA (WIC).
bool DecodePng(const std::string& data, Icon& a) {
    static const GUID clsidFactory = { 0xcacaf262, 0x9370, 0x4615, { 0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a } };
    static const GUID iidFactory = { 0xec5ec8a9, 0xc395, 0x4314, { 0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70 } };
    static const GUID pbgra = { 0x6fddc324, 0x4e03, 0x4bfe, { 0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x10 } };
    a = {};
    IWICImagingFactory* f = nullptr;
    IWICStream* st = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* cv = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(clsidFactory, nullptr, CLSCTX_INPROC_SERVER, iidFactory, (void**)&f)) &&
        SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromMemory((BYTE*)data.data(), (DWORD)data.size())) &&
        SUCCEEDED(f->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &dec)) && SUCCEEDED(dec->GetFrame(0, &fr))) {
        UINT w = 0, h = 0;
        fr->GetSize(&w, &h);
        if (w && h && w <= 256 && h <= 256 && SUCCEEDED(f->CreateFormatConverter(&cv)) &&
            SUCCEEDED(cv->Initialize(fr, pbgra, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
            a.px = (uint32_t*)malloc((size_t)w * h * 4);
            a.grey = (uint32_t*)malloc((size_t)w * h * 4);
            if (a.px && a.grey && SUCCEEDED(cv->CopyPixels(nullptr, w * 4, w * h * 4, (BYTE*)a.px))) {
                a.w = (int)w;
                a.h = (int)h;
                ok = true;
                for (UINT i = 0; i < w * h; i++) {        // locked: grey and dimmer
                    uint32_t p = a.px[i], al = p >> 24;
                    uint32_t y = (((p >> 16) & 255) * 77 + ((p >> 8) & 255) * 150 + (p & 255) * 29) >> 8;
                    y = y * 55 / 100;
                    a.grey[i] = al << 24 | y << 16 | y << 8 | y;
                }
            } else {
                free(a.px);
                free(a.grey);
                a = {};
            }
        }
    }
    if (cv) cv->Release();
    if (fr) fr->Release();
    if (dec) dec->Release();
    if (st) st->Release();
    if (f) f->Release();
    return ok;
}

std::string IconDir() { return std::string(g_dir) + "FromDust.CommunityPatch.cache\\achievements\\"; }

bool ReadAll(const std::string& path, std::string& out) {
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER n;
    bool ok = GetFileSizeEx(h, &n) && n.QuadPart > 8 && n.QuadPart < (256 << 10);
    if (ok) {
        out.resize((size_t)n.QuadPart);
        DWORD got = 0;
        ok = ReadFile(h, &out[0], (DWORD)out.size(), &got, nullptr) && got == out.size();
    }
    CloseHandle(h);
    return ok;
}

void WriteAll(const std::string& path, const std::string& data) {
    std::string part = path + ".part";
    HANDLE h = CreateFileA(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD put = 0;
    bool ok = WriteFile(h, data.data(), (DWORD)data.size(), &put, nullptr) && put == data.size();
    CloseHandle(h);
    if (ok) ok = MoveFileExA(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileA(part.c_str());
}

DWORD WINAPI IconWorker(void*) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CreateDirectoryA((std::string(g_dir) + "FromDust.CommunityPatch.cache").c_str(), nullptr);
    CreateDirectoryA(IconDir().c_str(), nullptr);
    int cached = 0, fetched = 0, failed = 0;
    for (int i = 0; i < ACH_COUNT; i++) {
        Guard([&] {
            char name[16];
            _snprintf(name, sizeof name - 1, "%x.png", kImage[i]);
            name[sizeof name - 1] = 0;
            std::string path = IconDir() + name, data;
            Icon a;
            bool have = ReadAll(path, data) && DecodePng(data, a);
            if (have) cached++;
            else if (HttpGetImage(kImage[i], data) && DecodePng(data, a)) { WriteAll(path, data); fetched++; have = true; }
            else failed++;
            if (!have) return;
            AcquireSRWLockExclusive(&g_iconLock);
            g_icon[i] = a;
            ReleaseSRWLockExclusive(&g_iconLock);
            InterlockedIncrement(&g_iconVersion);
        });
    }
    Log("[achievements] Xbox 360 icons: %d saved, %d fetched from Xbox Live%s", cached, fetched, failed ? ", some could not be fetched (a trophy is drawn instead)" : "");
    CoUninitialize();
    return 0;
}

// ---- the chime ------------------------------------------------------------------------------------
// A soft low swell, then a rising pair of bell tones with a short echo (16 bit WAV in memory), as in
// the TRG ports.
std::vector<uint8_t> g_wav;
int g_wavVolume = -1;

void MakeChime(float volume) {
    const int rate = 44100;
    const double pi = 3.14159265358979323846;
    std::vector<float> mix((size_t)(rate * 1.6), 0.0f);
    auto bell = [&](double start, double freq, double gain, double decay) {
        size_t s0 = (size_t)(start * rate);
        for (size_t i = s0; i < mix.size(); ++i) {
            double t = (double)(i - s0) / rate;
            double env = (t / 0.006 < 1 ? t / 0.006 : 1) * exp(-t / decay);
            double v = sin(2 * pi * freq * t) + 0.45 * sin(2 * pi * freq * 2.0 * t) * exp(-t / 0.15) + 0.18 * sin(2 * pi * freq * 3.01 * t) * exp(-t / 0.08);
            mix[i] += (float)(gain * env * v);
        }
    };
    bell(0.00, 392.00, 0.22, 0.30);
    bell(0.02, 783.99, 0.55, 0.40);
    bell(0.13, 1174.66, 0.60, 0.55);
    bell(0.13, 1567.98, 0.18, 0.30);
    size_t delay = (size_t)(0.17 * rate);
    for (size_t i = mix.size(); i-- > delay;) mix[i] += 0.28f * mix[i - delay];
    float peak = 1e-6f;
    for (float v : mix) peak = fabsf(v) > peak ? fabsf(v) : peak;
    float scale = 0.70f * (volume < 0 ? 0 : volume > 1 ? 1 : volume) / peak;
    uint32_t bytes = (uint32_t)(mix.size() * 2);
    g_wav.assign(44 + bytes, 0);
    auto put32 = [&](size_t o, uint32_t v) { memcpy(&g_wav[o], &v, 4); };
    auto put16 = [&](size_t o, uint16_t v) { memcpy(&g_wav[o], &v, 2); };
    memcpy(&g_wav[0], "RIFF", 4);
    put32(4, 36 + bytes);
    memcpy(&g_wav[8], "WAVEfmt ", 8);
    put32(16, 16);
    put16(20, 1);
    put16(22, 1);
    put32(24, rate);
    put32(28, rate * 2);
    put16(32, 2);
    put16(34, 16);
    memcpy(&g_wav[36], "data", 4);
    put32(40, bytes);
    for (size_t i = 0; i < mix.size(); ++i) {
        float v = mix[i] * scale;
        v = v < -1 ? -1 : v > 1 ? 1 : v;
        put16(44 + i * 2, (uint16_t)(int16_t)(v * 32767.0f));
    }
}

}  // namespace

const AchInfo* AchievementsList(int* n) { *n = ACH_COUNT; return kAch; }
uint32_t AchievementsMask() { return (uint32_t)g_mask; }
uint32_t AchievementWhen(int i) {
    if (i < 0 || i >= ACH_COUNT || !g_ready) return 0;
    EnterCriticalSection(&g_cs);
    uint32_t w = g_when[i];
    LeaveCriticalSection(&g_cs);
    return w;
}
bool AchievementsMenuOn() { return IniInt("Interface", "AchievementsMenu", 1) != 0; }

LONG AchievementsIconVersion() { return g_iconVersion; }
void AchievementsIconLock() { AcquireSRWLockShared(&g_iconLock); }
void AchievementsIconUnlock() { ReleaseSRWLockShared(&g_iconLock); }
bool AchievementsIcon(int i, bool locked, const uint32_t** px, int* w, int* h) {
    if (i < 0 || i >= ACH_COUNT || !g_icon[i].px) return false;
    *px = locked ? g_icon[i].grey : g_icon[i].px;
    *w = g_icon[i].w;
    *h = g_icon[i].h;
    return true;
}

void AchievementsChime() {
    if (!g_sound || g_volume <= 0) return;
    // PlaySound reads the buffer while it plays: it is made again only when the volume changes,
    // after stopping the sound.
    if (g_volume != g_wavVolume) {
        PlaySoundA(nullptr, nullptr, 0);
        MakeChime(g_volume / 100.0f);
        g_wavVolume = g_volume;
    }
    if (!PlaySoundA((LPCSTR)g_wav.data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT)) Log("[achievements] the chime could not be played");
}

// The notification to draw now: its achievement and how long it has been shown (seconds). The first
// call for one starts it and plays the chime.
bool AchievementsToast(int* id, float* t) {
    if (!g_ready) return false;
    bool chime = false, any = false;
    EnterCriticalSection(&g_cs);
    DWORD now = GetTickCount();
    if (!g_queue.empty() && g_shownAt && now - g_shownAt > (DWORD)(ACH_TOAST_SECONDS * 1000)) {
        g_queue.erase(g_queue.begin());
        g_shownAt = 0;
    }
    if (!g_queue.empty()) {
        if (!g_shownAt) { g_shownAt = now | 1; chime = true; }
        *id = g_queue[0].id;
        *t = (now - g_shownAt) / 1000.0f;
        any = true;
    }
    LeaveCriticalSection(&g_cs);
    if (chime) AchievementsChime();
    return any;
}
bool AchievementsToastPending() { return g_ready && !g_queue.empty(); }

void AchievementsReload() {
    g_popups = IniInt("Achievements", "Popups", 1) != 0;
    g_sound = IniInt("Achievements", "Sound", 1) != 0;
    g_volume = IniInt("Achievements", "Volume", 80);
    if (g_volume < 0) g_volume = 0;
    if (g_volume > 100) g_volume = 100;
}

void AchievementsInit() {
    InitializeCriticalSection(&g_cs);
    AchievementsReload();
    Load();
    g_ready = true;
    // award::Manager::Unlock(user, id): push -1; push handler; mov eax, fs:[0]
    oUnlock = (UnlockT)Hook("achievement unlock", 0x836370, "6a ff 68 c3 55 89 00 64 a1 00 00 00 00", 7, (void*)hUnlock);
    int n = 0, pts = 0;
    for (int i = 0; i < ACH_COUNT; i++) if (g_mask & (1 << i)) n++, pts += kAch[i].points;
    Log("[achievements] %d of %d unlocked (%d G)%s", n, ACH_COUNT, pts, oUnlock ? "" : "; the game's unlock was not found, only the profile is read");
}

void AchievementsFrame() {
    if (!g_ready) return;
    if (!g_iconStarted && IniInt("Achievements", "Icons", 1) && !InterlockedExchange(&g_iconStarted, 1)) {
        HANDLE t = CreateThread(nullptr, 0, IconWorker, nullptr, 0, nullptr);
        if (t) { SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL); CloseHandle(t); }
    }
    DWORD now = GetTickCount();
    if (now - g_pollAt < 500) return;
    g_pollAt = now;
    if (DWORD c = Guard([] { Poll(); })) { g_shapeBad = true; Log("[achievements] reading the game's set raised %08x, not read", c); }
}

void AchievementsDustLoaded() {
    g_shapeBad = false;
    memset(g_doneSince, 0, sizeof g_doneSince);
}

// Test harness: "ach <id>" through the game's own path (the achievement's unlock in the gameplay
// DLL, 2011 build), "ach <id> direct" straight to the list, "ach <id> flag" only the profile's flag.
void AchievementsTest(int id, int how) {
    if (id < 0 || id >= ACH_COUNT) return;
    if (how == 1) { Unlock(id, true, "test"); return; }
    if (!g_dust || !g_dust2011) { Log("[achievements] test: needs the 2011 gameplay DLL"); return; }
    Guard([&] {
        uintptr_t game = Game(), set = game ? At<uintptr_t>(game + 0x2c8) : 0, data = set ? At<uintptr_t>(set + 0x14) : 0;
        uintptr_t a = data ? At<uintptr_t>(data + id * 4) : 0;
        if (!a) { Log("[achievements] test: no achievement set yet"); return; }
        if (how == 2) { At<uint8_t>(a + 4) = 1; Log("[achievements] test: %d flagged in the profile only", id); return; }
        At<uint8_t>(a + 4) = 0;
        // Achievement::Unlock(bool) (10131230): sets "done", then award::Manager::Unlock(user, id)
        ((void(__fastcall*)(uintptr_t, void*, int))(g_dust + 0x131230))(a, nullptr, 1);
        Log("[achievements] test: %d through the game, done %d", id, At<uint8_t>(a + 4));
    });
}

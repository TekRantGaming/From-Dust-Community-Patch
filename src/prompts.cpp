// Button prompts for current controllers: Xbox Series or PlayStation 5 instead of Xbox 360.
//
// The game shows controller buttons in two ways:
//  1. The Flash HUD (SandBox_HUD_*.feu: power tooltips, tutorials, pause menu) turns
//     <img src='bouton_A'/> tags into clips whose frame is the platform ("xbox360", "ps3", "pc").
//     The gameplay DLL sets it with the Flash event ev_2Int("2", platform, "0"), where platform is
//     0 PS3, 1 Xbox 360, 2 PC, from the PC options handler (pad: "1", keyboard and mouse: "2").
//     The movie has PlayStation artwork of its own, so for PlayStation prompts that "1" is patched
//     to "0", and the event is sent again whenever the style or the control scheme changes (the
//     automatic switching in pad.cpp changes the scheme without the options menu).
//  2. The engine's sprite font draws button glyphs from the texture XNA_ButtonPad (_GLOBAL world,
//     BinPC\Tex_BD00993D.lin.bf, key a9200314): 256x256 DXT5, 9 mips, stored upside down. Its
//     pixels are replaced when the engine fills the texture (IDirect3DTexture9::LockRect and
//     UnlockRect, recognised by a hash of the original level 0) with artwork drawn by
//     tools/prompts/gen_glyphs.py in the same layout: FromDust.CommunityPatch.prompts-xbox.dds and
//     FromDust.CommunityPatch.prompts-playstation.dds next to the DLL. Without these files the texture
//     stays as it is.
//  3. The HUD's own artwork in (1) comes from its texture atlas SandBox_HUD_*_0_NOMIP (1024x1024
//     DXT5, one level, the same for all three screen shapes). Its Xbox 360 and PS3 glyphs are
//     redrawn as Xbox Series and PlayStation 5 ones from FromDust.CommunityPatch.prompts-hud.bin
//     (tools/prompts/gen_hud.py): rectangles and the DXT5 blocks that cover them. Blocks inside a
//     rectangle are copied; blocks on its edge are decoded, merged per pixel and encoded again.
//     The same file redraws the Control settings screen's controller pictures (keyConfigMenu_0_NOMIP,
//     2048x2048): an Xbox Series pad for the Xbox 360 one, a DualSense for the PlayStation 3 one
//     (tools/prompts/gen_pads.py).
#include "common.h"
#include <d3d9.h>
#include <math.h>

static int g_style = PROMPTS_XBOX360;            // wanted style
static volatile LONG g_dirty;                     // texture contents must be rewritten

// ---- 1. Flash HUD platform ---------------------------------------------------------------
// Code of the PC options handler that sends ev_2Int("2", pad ? "1" : "2", "0") (2011 build at
// 10011c5a; the same bytes are looked for in any build).
static const char kSender[] =
    "c7 44 24 10 32 00 00 00 c7 44 24 24 31 00 00 00 84 c9 75 0a b8 32 00 00 00 66 89 44 24 24 "
    "8d 44 24 28 89 44 24 34 8d 44 24 2c 50 8d 4c 24 14 89 4c 24 30 8b 0d ?? ?? ?? ?? 8d 54 24 28 "
    "6a 03 89 54 24 38 c7 44 24 30 30 00 00 00 8b 11 8b 52 0c 68 ?? ?? ?? ?? 6a 00 ff d2";
static uintptr_t g_sender;                        // address of the code above, 0 if not found
static uintptr_t g_uiGlobal;                      // holds the Flash event interface
static const wchar_t* g_evName;                   // L"ev_2Int"
static int g_sent = -1;                           // platform last sent
static DWORD g_resendAt[2];                       // ticks for sends after a map starts
static int g_lastFlow = -1;

static bool Matches(const uint8_t* p, const char* pat) {
    for (; *pat; ) {
        while (*pat == ' ') pat++;
        if (!*pat) break;
        if (*pat == '?') { pat += 2; p++; continue; }
        char h[3] = { pat[0], pat[1], 0 };
        if (*p++ != (uint8_t)strtoul(h, nullptr, 16)) return false;
        pat += 2;
    }
    return true;
}
static uintptr_t FindCode(uintptr_t base, const char* pat) {
    auto nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    uintptr_t found = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        auto p = (const uint8_t*)(base + sec->VirtualAddress);
        size_t n = sec->Misc.VirtualSize;
        for (size_t o = 0; o + 96 < n; o++) {
            if (p[o] != 0xc7 || !Matches(p + o, pat)) continue;
            if (found) return 0;                  // must be unique
            found = (uintptr_t)(p + o);
        }
    }
    return found;
}

static int PadPlatform() { return g_style == PROMPTS_PLAYSTATION ? 0 : 1; }

// The platform the options handler sends for a gamepad.
static void PatchSender() {
    if (!g_sender) return;
    uint8_t want = (uint8_t)('0' + PadPlatform());
    if (At<uint8_t>(g_sender + 0x0c) != want) WriteMem(g_sender + 0x0c, &want, 1);
}

static bool SendPlatform(int platform) {
    if (!g_sender || !g_uiGlobal || !g_evName) return false;
    bool ok = false;
    DWORD code = Guard([&] {
        auto ui = At<uintptr_t>(g_uiGlobal);
        if (!ui || !At<uintptr_t>(ui)) return;
        wchar_t f[2] = { L'2', 0 }, p[2] = { (wchar_t)(L'0' + platform), 0 }, m[2] = { L'0', 0 };
        const wchar_t* argv[3] = { f, p, m };
        typedef void(__thiscall * SendT)(uintptr_t, int, const wchar_t*, int, const wchar_t**);
        At<SendT>(At<uintptr_t>(ui) + 0xc)(ui, 0, g_evName, 3, argv);
        ok = true;
    });
    if (code) {
        Log("[prompts] HUD platform event raised %08x, off", code);
        g_sender = 0;
    }
    return ok;
}

// The Control settings screen shows the Xbox 360 or the PlayStation 3 picture as the engine's flags
// say (UpdateBindingsFromEngine: 32 Xbox 360, 64 PlayStation 3); the engine says Xbox for every
// XInput controller. With the PlayStation style the flags say PlayStation. The engine's events to the
// movies go through the UI object's method +c, patched in its vtable.
typedef void(__fastcall* UiSendT)(uintptr_t, void*, int, const wchar_t*, int, const wchar_t**);
static UiSendT oUiSend;
static uintptr_t g_uiVtable;
static void __fastcall hUiSend(uintptr_t self, void* edx, int a, const wchar_t* name, int argc, const wchar_t** argv) {
    // ev_dustpc "0", bindings, flags, ...: the key settings for the Control settings screen
    if (g_style == PROMPTS_PLAYSTATION && argc >= 3 && argc <= 8 && argv && name && !wcscmp(name, L"ev_dustpc") && argv[0] && !wcscmp(argv[0], L"0") && argv[2]) {
        wchar_t* end = nullptr;
        long flags = wcstol(argv[2], &end, 10);
        if (end && !*end && end != argv[2] && (flags & 32)) {
            static wchar_t text[16];
            _snwprintf(text, 15, L"%ld", (flags & ~32L) | 64);
            text[15] = 0;
            const wchar_t* args[8];
            for (int i = 0; i < argc; i++) args[i] = i == 2 ? text : argv[i];
            oUiSend(self, edx, a, name, argc, args);
            return;
        }
    }
    oUiSend(self, edx, a, name, argc, argv);
}
static void HookUiSend() {
    if (oUiSend || !g_uiGlobal) return;
    Guard([&] {
        auto ui = At<uintptr_t>(g_uiGlobal);
        auto vt = ui ? At<uintptr_t>(ui) : 0;
        if (!vt) return;
        g_uiVtable = vt;
        oUiSend = At<UiSendT>(vt + 0xc);
        uintptr_t to = (uintptr_t)hUiSend;
        WriteMem(vt + 0xc, &to, 4);
        Log("[prompts] UI events hooked");
    });
}

void PromptsDustLoaded() {
    if (oUiSend && g_uiVtable) { uintptr_t back = (uintptr_t)oUiSend; WriteMem(g_uiVtable + 0xc, &back, 4); }
    oUiSend = nullptr;
    g_uiVtable = 0;
    g_sender = g_uiGlobal = 0;
    g_evName = nullptr;
    g_sent = g_lastFlow = -1;
    g_resendAt[0] = g_resendAt[1] = 0;
    if (!g_dust) return;
    g_sender = FindCode(g_dust, kSender);
    if (!g_sender) { Log("[prompts] HUD platform code not found, HUD keeps its prompts"); return; }
    g_uiGlobal = At<uintptr_t>(g_sender + 0x35);
    g_evName = At<const wchar_t*>(g_sender + 0x51);
    if (IsBadReadPtr(g_evName, 16) || wcscmp(g_evName, L"ev_2Int")) {
        Log("[prompts] HUD platform event differs, HUD keeps its prompts");
        g_sender = 0;
        return;
    }
    PatchSender();
    Log("[prompts] HUD platform code at %08x ok", (unsigned)g_sender);
}

// ---- 2. sprite font texture --------------------------------------------------------------
enum { SIDE = 256, LEVELS = 9 };
static const uint32_t kOriginalHash = 0x7209bb46;   // FNV-1a of level 0 of XNA_ButtonPad.PC.tdt
static uint8_t* g_art[3];                           // replacement mip chains (DXT5), by style
static uint8_t* g_orig;                             // the original chain, captured from the game
static bool g_haveOrig[LEVELS];
static int g_artCount;

static int LevelSide(int l) { return SIDE >> l > 0 ? SIDE >> l : 1; }
static int LevelBlocks(int l) { int b = (LevelSide(l) + 3) / 4; return b; }    // blocks per row
static int LevelBytes(int l) { return LevelBlocks(l) * LevelBlocks(l) * 16; }
static int LevelOffset(int l) { int o = 0; for (int i = 0; i < l; i++) o += LevelBytes(i); return o; }
static const int kChain = LevelOffset(LEVELS);

static uint8_t* LoadArt(const char* name) {
    char path[MAX_PATH];
    _snprintf(path, MAX_PATH - 1, "%sFromDust.CommunityPatch.prompts-%s.dds", g_dir, name);
    path[MAX_PATH - 1] = 0;
    FILE* f = fopen(path, "rb");
    if (!f) return nullptr;
    uint8_t hdr[128];
    uint8_t* data = nullptr;
    if (fread(hdr, 1, 128, f) == 128 && !memcmp(hdr, "DDS ", 4) && *(uint32_t*)(hdr + 12) == SIDE && *(uint32_t*)(hdr + 16) == SIDE &&
        *(uint32_t*)(hdr + 28) >= LEVELS && !memcmp(hdr + 84, "DXT5", 4)) {
        data = (uint8_t*)malloc(kChain);
        if (data && fread(data, 1, kChain, f) != (size_t)kChain) { free(data); data = nullptr; }
    }
    fclose(f);
    if (!data) Log("[prompts] %s is not a 256x256 DXT5 DDS with 9 mipmaps, ignored", path);
    return data;
}

static uint32_t HashLevel0(const uint8_t* bits, int pitch) {
    uint32_t h = 0x811c9dc5;
    int row = LevelBlocks(0) * 16;
    for (int y = 0; y < LevelBlocks(0); y++) {
        const uint8_t* p = bits + y * pitch;
        for (int i = 0; i < row; i++) h = (h ^ p[i]) * 0x01000193;
    }
    return h;
}
// ---- 3. HUD atlas --------------------------------------------------------------------------
struct HudRect { uint16_t x0, y0, x1, y1; };
#pragma pack(push, 1)
struct HudBlock { uint16_t bx, by; uint8_t inside, data[16]; };
#pragma pack(pop)
// The atlases of FromDust.CommunityPatch.prompts-hud.bin: the HUD's (1024) and the Control settings screen's (2048).
struct Atlas {
    uint32_t hash;
    int side, row, bytes;                           // DXT5, one level
    HudRect* rects;
    int nRects;
    HudBlock* blocks;
    int nBlocks;
    uint8_t *orig, *art;                            // level 0: the game's, and with the new art
    bool haveOrig;
    const char* name;
};
static Atlas g_atlas[4];
static int g_atlasCount;

static bool ReadAtlas(FILE* f, Atlas& a) {
    uint16_t side = 0, nr = 0;
    uint32_t nb = 0;
    if (fread(&a.hash, 4, 1, f) != 1 || fread(&side, 2, 1, f) != 1 || fread(&nr, 2, 1, f) != 1) return false;
    if ((side != 1024 && side != 2048) || !nr || nr >= 256) return false;
    a.side = side;
    a.row = side / 4 * 16;
    a.bytes = side / 4 * a.row;
    a.rects = (HudRect*)malloc(nr * sizeof(HudRect));
    if (!a.rects || fread(a.rects, sizeof(HudRect), nr, f) != nr || fread(&nb, 4, 1, f) != 1 || !nb || nb > 262144) return false;
    a.blocks = (HudBlock*)malloc(nb * sizeof(HudBlock));
    if (!a.blocks || fread(a.blocks, sizeof(HudBlock), nb, f) != nb) return false;
    for (uint32_t i = 0; i < nb; i++)
        if (a.blocks[i].bx >= side / 4 || a.blocks[i].by >= side / 4) return false;
    a.nRects = nr;
    a.nBlocks = (int)nb;
    a.orig = (uint8_t*)malloc(a.bytes);
    a.art = (uint8_t*)malloc(a.bytes);
    a.name = side == 1024 ? "HUD atlas" : "Control settings atlas";
    return a.orig && a.art;
}
static bool LoadHud() {
    char path[MAX_PATH];
    _snprintf(path, MAX_PATH - 1, "%sFromDust.CommunityPatch.prompts-hud.bin", g_dir);
    path[MAX_PATH - 1] = 0;
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    char magic[4];
    uint16_t n = 0;
    bool ok = fread(magic, 1, 4, f) == 4 && !memcmp(magic, "SKH2", 4) && fread(&n, 2, 1, f) == 1 && n && n <= 4;
    for (int i = 0; ok && i < n; i++) {
        ok = ReadAtlas(f, g_atlas[i]);
        if (ok) g_atlasCount = i + 1;
    }
    fclose(f);
    if (!ok) {
        Log("[prompts] %s is damaged or old, HUD glyphs unchanged", path);
        for (auto& a : g_atlas) { free(a.rects); free(a.blocks); free(a.orig); free(a.art); a = {}; }
        g_atlasCount = 0;
    }
    return ok;
}
static Atlas* AtlasOfSide(UINT side) {
    for (int i = 0; i < g_atlasCount; i++) if (g_atlas[i].side == (int)side) return &g_atlas[i];
    return nullptr;
}

// DXT5 blocks, for the edges: 16 pixels RGBA.
static void DecodeBlock(const uint8_t* b, uint8_t px[16][4]) {
    int a[8] = { b[0], b[1] };
    if (a[0] > a[1]) for (int k = 1; k < 7; k++) a[k + 1] = ((7 - k) * a[0] + k * a[1]) / 7;
    else { for (int k = 1; k < 5; k++) a[k + 1] = ((5 - k) * a[0] + k * a[1]) / 5; a[6] = 0; a[7] = 255; }
    uint64_t ai = 0;
    for (int k = 0; k < 6; k++) ai |= (uint64_t)b[2 + k] << (8 * k);
    int c[4][3];
    for (int e = 0; e < 2; e++) {
        int v = b[8 + 2 * e] | b[9 + 2 * e] << 8, r = v >> 11 & 31, g = v >> 5 & 63, bl = v & 31;
        c[e][0] = r << 3 | r >> 2; c[e][1] = g << 2 | g >> 4; c[e][2] = bl << 3 | bl >> 2;
    }
    for (int k = 0; k < 3; k++) { c[2][k] = (2 * c[0][k] + c[1][k]) / 3; c[3][k] = (c[0][k] + 2 * c[1][k]) / 3; }
    uint32_t ci = b[12] | b[13] << 8 | b[14] << 16 | (uint32_t)b[15] << 24;
    for (int p = 0; p < 16; p++) {
        int k = ci >> (2 * p) & 3;
        px[p][0] = (uint8_t)c[k][0]; px[p][1] = (uint8_t)c[k][1]; px[p][2] = (uint8_t)c[k][2];
        px[p][3] = (uint8_t)a[ai >> (3 * p) & 7];
    }
}
static int To565(const float* c) {
    int r = (int)(c[0] + 0.5f), g = (int)(c[1] + 0.5f), b = (int)(c[2] + 0.5f);
    r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3;
}
static void EncodeBlock(const uint8_t px[16][4], uint8_t* out) {
    int a0 = 0, a1 = 255;
    for (int p = 0; p < 16; p++) { if (px[p][3] > a0) a0 = px[p][3]; if (px[p][3] < a1) a1 = px[p][3]; }
    if (a0 == a1) { if (a0 > 0) a1 = a0 - 1; else a0 = 1; }
    float pal[8] = { (float)a0, (float)a1 };
    for (int k = 1; k < 7; k++) pal[k + 1] = ((7 - k) * a0 + k * a1) / 7.0f;
    uint64_t ai = 0;
    for (int p = 0; p < 16; p++) {
        int best = 0;
        for (int k = 1; k < 8; k++) if (fabsf(px[p][3] - pal[k]) < fabsf(px[p][3] - pal[best])) best = k;
        ai |= (uint64_t)best << (3 * p);
    }
    out[0] = (uint8_t)a0; out[1] = (uint8_t)a1;
    for (int k = 0; k < 6; k++) out[2 + k] = (uint8_t)(ai >> (8 * k));
    // colour: the extremes of the visible pixels along the diagonal of their bounding box
    bool any = false;
    for (int p = 0; p < 16; p++) any |= px[p][3] > 16;
    float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f };
    for (int p = 0; p < 16; p++)
        if (!any || px[p][3] > 16)
            for (int k = 0; k < 3; k++) { if (px[p][k] < lo[k]) lo[k] = px[p][k]; if (px[p][k] > hi[k]) hi[k] = px[p][k]; }
    float axis[3], mid[3], pmax = -1e30f, pmin = 1e30f;
    int imax = 0, imin = 0;
    for (int k = 0; k < 3; k++) { axis[k] = hi[k] - lo[k]; mid[k] = (hi[k] + lo[k]) / 2; }
    for (int p = 0; p < 16; p++) {
        if (any && px[p][3] <= 16) continue;
        float d = 0;
        for (int k = 0; k < 3; k++) d += (px[p][k] - mid[k]) * axis[k];
        if (d > pmax) { pmax = d; imax = p; }
        if (d < pmin) { pmin = d; imin = p; }
    }
    float c0[3], c1[3];
    for (int k = 0; k < 3; k++) {
        float in = (px[imax][k] - px[imin][k]) / 32.0f;
        c0[k] = px[imax][k] - in; c1[k] = px[imin][k] + in;
    }
    int e0 = To565(c0), e1 = To565(c1);
    float cp[4][3];
    int ee[2] = { e0, e1 };
    for (int e = 0; e < 2; e++) {
        int r = ee[e] >> 11 & 31, g = ee[e] >> 5 & 63, b = ee[e] & 31;
        cp[e][0] = (float)(r << 3 | r >> 2); cp[e][1] = (float)(g << 2 | g >> 4); cp[e][2] = (float)(b << 3 | b >> 2);
    }
    for (int k = 0; k < 3; k++) { cp[2][k] = (2 * cp[0][k] + cp[1][k]) / 3; cp[3][k] = (cp[0][k] + 2 * cp[1][k]) / 3; }
    uint32_t ci = 0;
    for (int p = 0; p < 16; p++) {
        int best = 0;
        float bd = 1e30f;
        for (int k = 0; k < 4; k++) {
            float d = 0;
            for (int j = 0; j < 3; j++) d += (px[p][j] - cp[k][j]) * (px[p][j] - cp[k][j]);
            if (d < bd) { bd = d; best = k; }
        }
        ci |= (uint32_t)best << (2 * p);
    }
    out[8] = (uint8_t)e0; out[9] = (uint8_t)(e0 >> 8); out[10] = (uint8_t)e1; out[11] = (uint8_t)(e1 >> 8);
    for (int k = 0; k < 4; k++) out[12 + k] = (uint8_t)(ci >> (8 * k));
}
static bool InRect(const Atlas& a, int x, int y) {
    for (int i = 0; i < a.nRects; i++) {
        auto& r = a.rects[i];
        if (x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1) return true;
    }
    return false;
}
// The game's level with the new art.
static void BuildArtInto(const Atlas& a, const uint8_t* orig, uint8_t* art) {
    memcpy(art, orig, a.bytes);
    for (int i = 0; i < a.nBlocks; i++) {
        auto& b = a.blocks[i];
        uint8_t* dst = art + b.by * a.row + b.bx * 16;
        if (b.inside) { memcpy(dst, b.data, 16); continue; }
        uint8_t o[16][4], n[16][4];
        DecodeBlock(dst, o);
        DecodeBlock(b.data, n);
        for (int p = 0; p < 16; p++)
            if (InRect(a, b.bx * 4 + (p & 3), b.by * 4 + (p >> 2))) memcpy(o[p], n[p], 4);
        EncodeBlock(o, dst);
    }
}
static void BuildArt(Atlas& a) { BuildArtInto(a, a.orig, a.art); }
static uint32_t HashAtlas(const Atlas& a, const uint8_t* bits, int pitch) {
    uint32_t h = 0x811c9dc5;
    for (int y = 0; y < a.side / 4; y++) {
        const uint8_t* p = bits + y * pitch;
        for (int i = 0; i < a.row; i++) h = (h ^ p[i]) * 0x01000193;
    }
    return h;
}
static void CopyRows(uint8_t* bits, int pitch, uint8_t* data, int row, int rows, bool toTexture) {
    for (int y = 0; y < rows; y++) {
        if (toTexture) memcpy(bits + y * pitch, data + y * row, row);
        else memcpy(data + y * row, bits + y * pitch, row);
    }
}

static void CopyLevel(uint8_t* bits, int pitch, int l, const uint8_t* chain, bool toTexture) {
    int row = LevelBlocks(l) * 16;
    const uint8_t* src = chain + LevelOffset(l);
    for (int y = 0; y < LevelBlocks(l); y++) {
        if (toTexture) memcpy(bits + y * pitch, src + y * row, row);
        else memcpy((uint8_t*)src + y * row, bits + y * pitch, row);
    }
}
// What a known texture should hold at level l now, or null to leave it.
static const uint8_t* Wanted(int l) {
    if (g_style != PROMPTS_XBOX360 && g_art[g_style]) return g_art[g_style];
    return g_haveOrig[l] ? g_orig : nullptr;
}

// Textures recognised as the button atlas. A system memory copy the engine uploads with
// UpdateTexture is remembered with its destination.
struct Known { IDirect3DTexture9 *tex, *dest; Atlas* atlas; };   // atlas null: the button font
static Known g_known[8];
static int g_knownCount;
static CRITICAL_SECTION g_lock;
static volatile LONG g_inside;                     // our own LockRect/UnlockRect calls

struct Locked { IDirect3DTexture9* tex; UINT level; uint8_t* bits; int pitch; };
static Locked g_locked[16];

typedef HRESULT(STDMETHODCALLTYPE* LockT)(IDirect3DTexture9*, UINT, D3DLOCKED_RECT*, const RECT*, DWORD);
typedef HRESULT(STDMETHODCALLTYPE* UnlockT)(IDirect3DTexture9*, UINT);
typedef HRESULT(STDMETHODCALLTYPE* UpdateT)(IDirect3DDevice9*, IDirect3DBaseTexture9*, IDirect3DBaseTexture9*);
static LockT oLock;
static UnlockT oUnlock;
static UpdateT oUpdate;

static int FindKnown(IDirect3DTexture9* t) {
    for (int i = 0; i < g_knownCount; i++) if (g_known[i].tex == t) return i;
    return -1;
}
static bool IsAtlasLevel(IDirect3DTexture9* t, UINT l) {
    D3DSURFACE_DESC d;
    if (FAILED(t->GetLevelDesc(l, &d)) || d.Format != D3DFMT_DXT5) return false;
    if (l == 0 && d.Width == d.Height && AtlasOfSide(d.Width)) return true;
    return g_artCount && l < LEVELS && (int)d.Width == LevelSide(l) && (int)d.Height == LevelSide(l) && t->GetLevelCount() >= (DWORD)LEVELS;
}
static Atlas* AtlasOf(IDirect3DTexture9* t) {
    D3DSURFACE_DESC d;
    return SUCCEEDED(t->GetLevelDesc(0, &d)) && d.Width == d.Height ? AtlasOfSide(d.Width) : nullptr;
}
// An atlas's level as it should be now, or null.
static uint8_t* WantedAtlas(const Atlas& a) {
    if (!a.haveOrig) return nullptr;
    return g_style != PROMPTS_XBOX360 ? a.art : a.orig;
}

static HRESULT STDMETHODCALLTYPE hLock(IDirect3DTexture9* t, UINT l, D3DLOCKED_RECT* r, const RECT* rect, DWORD flags) {
    HRESULT hr = oLock(t, l, r, rect, flags);
    if (SUCCEEDED(hr) && !g_inside) TexturesLock(t, l, r, rect, flags);
    if (FAILED(hr) || g_inside || rect || (flags & D3DLOCK_READONLY) || !r || !r->pBits) return hr;
    if (!g_artCount && !g_atlasCount) return hr;    // nothing to do, ever
    EnterCriticalSection(&g_lock);
    if ((l == 0 || FindKnown(t) >= 0) && IsAtlasLevel(t, l)) {
        for (auto& k : g_locked)
            if (!k.tex) { k = { t, l, (uint8_t*)r->pBits, r->Pitch }; break; }
    }
    LeaveCriticalSection(&g_lock);
    return hr;
}

static HRESULT STDMETHODCALLTYPE hUnlock(IDirect3DTexture9* t, UINT l) {
    if (g_inside) return oUnlock(t, l);
    TexturesUnlock(t, l);                          // the game's level, before it is redrawn here
    EnterCriticalSection(&g_lock);
    Locked k = {};
    for (auto& x : g_locked)
        if (x.tex == t && x.level == l) { k = x; x.tex = nullptr; break; }
    bool fresh = false;
    if (k.tex) {
        int i = FindKnown(t);
        Atlas* atlas = AtlasOf(t);
        if (i < 0 && l == 0) {
            uint32_t h = atlas ? HashAtlas(*atlas, k.bits, k.pitch) : HashLevel0(k.bits, k.pitch);
            static int told;
            if (h == (atlas ? atlas->hash : kOriginalHash) && g_knownCount < 8) {
                t->AddRef();                     // kept: its pointer must stay valid
                g_known[g_knownCount++] = { t, nullptr, atlas };
                i = g_knownCount - 1;
                fresh = true;
                Log("[prompts] %s found (%p)", atlas ? atlas->name : "button texture", t);
            } else if (!atlas && told++ < 8) Log("[prompts] a 256x256 DXT5 texture, hash %08x, is not the button texture", h);
        }
        if (i >= 0 && g_known[i].atlas) {
            auto& a = *g_known[i].atlas;
            if (!a.haveOrig) {
                CopyRows(k.bits, k.pitch, a.orig, a.row, a.side / 4, false);
                a.haveOrig = true;
                BuildArt(a);
            }
            if (auto src = WantedAtlas(a)) CopyRows(k.bits, k.pitch, src, a.row, a.side / 4, true);
        } else if (i >= 0) {
            if (!g_haveOrig[l]) { CopyLevel(k.bits, k.pitch, l, g_orig, false); g_haveOrig[l] = true; }
            if (auto src = Wanted(l)) CopyLevel(k.bits, k.pitch, l, src, true);
        }
    }
    LeaveCriticalSection(&g_lock);
    HRESULT hr = oUnlock(t, l);
    if (fresh) InterlockedExchange(&g_dirty, 1);  // levels filled before level 0
    return hr;
}

static HRESULT STDMETHODCALLTYPE hUpdate(IDirect3DDevice9* dev, IDirect3DBaseTexture9* src, IDirect3DBaseTexture9* dst) {
    if (!g_inside) TexturesUpdate(src, dst);
    if (!g_inside && src && dst && g_knownCount) {
        EnterCriticalSection(&g_lock);
        int i = FindKnown((IDirect3DTexture9*)src);
        if (i >= 0 && g_known[i].dest != (IDirect3DTexture9*)dst) {
            if (g_known[i].dest) g_known[i].dest->Release();
            dst->AddRef();
            g_known[i].dest = (IDirect3DTexture9*)dst;
            Log("[prompts] button texture uploaded to %p", dst);
        }
        LeaveCriticalSection(&g_lock);
    }
    return oUpdate(dev, src, dst);
}

// Writes the wanted contents into every known texture. Needs the engine's device lock.
static void Rewrite() {
    EnterCriticalSection(&g_lock);
    InterlockedIncrement(&g_inside);
    for (int i = 0; i < g_knownCount; i++) {
        auto t = g_known[i].tex;
        DWORD code = Guard([&] {
            if (auto a = g_known[i].atlas) {
                D3DLOCKED_RECT r;
                auto src = WantedAtlas(*a);
                if (src && SUCCEEDED(oLock(t, 0, &r, nullptr, 0))) {
                    CopyRows((uint8_t*)r.pBits, r.Pitch, src, a->row, a->side / 4, true);
                    oUnlock(t, 0);
                }
            } else
            for (int l = 0; l < LEVELS; l++) {
                D3DLOCKED_RECT r;
                if (FAILED(oLock(t, l, &r, nullptr, 0))) continue;
                if (!g_haveOrig[l]) { CopyLevel((uint8_t*)r.pBits, r.Pitch, l, g_orig, false); g_haveOrig[l] = true; }
                if (auto src = Wanted(l)) CopyLevel((uint8_t*)r.pBits, r.Pitch, l, src, true);
                oUnlock(t, l);
            }
            IDirect3DDevice9* dev = nullptr;
            if (g_known[i].dest && oUpdate && SUCCEEDED(t->GetDevice(&dev))) {
                oUpdate(dev, t, g_known[i].dest);
                dev->Release();
            }
        });
        if (code) Log("[prompts] rewriting the %s raised %08x", g_known[i].atlas ? g_known[i].atlas->name : "button texture", code);
        else {
            static int said;
            if (said++ < 16) Log("[prompts] %s %p rewritten, style %d%s", g_known[i].atlas ? g_known[i].atlas->name : "button texture", t, g_style, g_known[i].dest ? " (uploaded)" : "");
        }
    }
    InterlockedDecrement(&g_inside);
    LeaveCriticalSection(&g_lock);
}

// Texture and device methods are shared by all objects of the runtime: patched in the vtables.
static void HookTextures(IDirect3DDevice9* dev) {
    if (oLock || !dev) return;
    IDirect3DTexture9* probe = nullptr;
    if (FAILED(dev->CreateTexture(4, 4, 1, 0, D3DFMT_DXT5, D3DPOOL_SYSTEMMEM, &probe, nullptr)) || !probe) {
        Log("[prompts] no probe texture, button texture left alone");
        return;
    }
    auto tvt = *reinterpret_cast<uintptr_t**>(probe);
    auto dvt = *reinterpret_cast<uintptr_t**>(dev);
    oLock = (LockT)tvt[19];                      // IDirect3DTexture9::LockRect
    oUnlock = (UnlockT)tvt[20];                  // IDirect3DTexture9::UnlockRect
    oUpdate = (UpdateT)dvt[31];                  // IDirect3DDevice9::UpdateTexture
    uintptr_t a = (uintptr_t)hLock, b = (uintptr_t)hUnlock, c = (uintptr_t)hUpdate;
    WriteMem((uintptr_t)&tvt[20], &b, 4);
    WriteMem((uintptr_t)&tvt[19], &a, 4);
    WriteMem((uintptr_t)&dvt[31], &c, 4);
    probe->Release();
    Log("[prompts] texture hooks ok");
}

typedef HRESULT(STDMETHODCALLTYPE* CreateT)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
static CreateT oCreate;
static HRESULT STDMETHODCALLTYPE hCreate(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags,
                                         D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) {
    HRESULT hr = oCreate(d3d, adapter, type, focus, flags, pp, out);
    if (SUCCEEDED(hr) && out && *out && type == D3DDEVTYPE_HAL) HookTextures(*out);
    return hr;
}
typedef IDirect3D9*(WINAPI* Create9T)(UINT);
static Create9T oCreate9;
static IDirect3D9* WINAPI hCreate9(UINT version) {
    auto d3d = oCreate9(version);
    if (!d3d || oCreate) return d3d;
    auto vt = *reinterpret_cast<uintptr_t**>(d3d);
    oCreate = (CreateT)vt[16];
    uintptr_t to = (uintptr_t)hCreate;
    WriteMem((uintptr_t)&vt[16], &to, 4);
    return d3d;
}

// ---- interface -----------------------------------------------------------------------------
void PromptsInit() {
    InitializeCriticalSection(&g_lock);
    // the texture hooks serve the upscaled textures too (textures.cpp)
    oCreate9 = (Create9T)HookIAT(GetModuleHandleA(nullptr), "d3d9.dll", "Direct3DCreate9", (void*)hCreate9);
    if (!IniInt("Controller", "PromptArtwork", 1)) { Log("[prompts] artwork off"); return; }
    g_art[PROMPTS_XBOX] = LoadArt("xbox");
    g_art[PROMPTS_PLAYSTATION] = LoadArt("playstation");
    g_artCount = (g_art[PROMPTS_XBOX] != nullptr) + (g_art[PROMPTS_PLAYSTATION] != nullptr);
    g_orig = (uint8_t*)calloc(1, kChain);
    if (!g_orig) g_artCount = 0;
    bool hud = LoadHud();
    Log("[prompts] HUD glyphs and controller pictures %s", hud ? "ok" : "file missing, unchanged");
    if (!g_artCount && !hud) { Log("[prompts] no artwork files, prompts unchanged"); return; }
    Log("[prompts] artwork: xbox %s, playstation %s", g_art[PROMPTS_XBOX] ? "ok" : "missing", g_art[PROMPTS_PLAYSTATION] ? "ok" : "missing");
}

// For the texture builder: the level 0 a prompt texture shows with a look (PROMPTS_XBOX or
// PROMPTS_PLAYSTATION), from the game's own (packed rows). False for other textures, and when the
// look leaves the texture as it is. `bytes`: the size of level 0 (both kinds are DXT5).
bool PromptsStyled(const uint8_t* level0, int w, int h, int bytes, int style, uint8_t* out) {
    if (style == PROMPTS_XBOX360 || style > PROMPTS_PLAYSTATION || w != h || bytes != w / 4 * (h / 4) * 16) return false;
    bool ok = false;
    EnterCriticalSection(&g_lock);
    if (w == SIDE && bytes == LevelBytes(0) && g_art[style] && HashLevel0(level0, LevelBlocks(0) * 16) == kOriginalHash) {
        memcpy(out, g_art[style], LevelBytes(0));
        ok = true;
    } else if (Atlas* a = AtlasOfSide(w)) {
        if (a->bytes == bytes && HashAtlas(*a, level0, a->row) == a->hash) { BuildArtInto(*a, level0, out); ok = true; }
    }
    LeaveCriticalSection(&g_lock);
    return ok;
}
// The look shown now, for the upscaled textures.
int PromptsStyle() { return g_artCount || g_atlasCount ? g_style : PROMPTS_XBOX360; }

void PromptsSetStyle(int style) {
    if (style < PROMPTS_XBOX360 || style > PROMPTS_PLAYSTATION) style = PROMPTS_XBOX;
    if (style != PROMPTS_XBOX360 && !g_art[style]) Log("[prompts] no artwork for this style, sprite font unchanged");
    g_style = style;
    PatchSender();
    InterlockedExchange(&g_dirty, 1);
}

// Main thread, every frame (message pump).
void PromptsFrame() {
    if (g_sender && !oUiSend) HookUiSend();
    // HUD: the platform follows the control scheme and the style.
    if (g_sender) {
        int kbm = KbmMode();
        int state = -1;
        Guard([&] {
            auto g = Game();
            auto flow = g ? At<uintptr_t>(g + 0x74) : 0;
            state = flow ? At<int>(flow + 4) : -1;
        });
        DWORD now = GetTickCount();
        if (state != g_lastFlow) {
            if (state == 7) { g_resendAt[0] = now + 500; g_resendAt[1] = now + 3000; }   // a map is in play: its HUD is new
            g_lastFlow = state;
        }
        if (kbm >= 0) {
            int want = kbm ? 2 : PadPlatform();
            bool due = false;
            for (auto& t : g_resendAt)
                if (t && (int)(now - t) >= 0) { t = 0; due = true; }
            if ((want != g_sent || due) && SendPlatform(want)) {
                if (want != g_sent) Log("[prompts] HUD platform %s", want == 0 ? "PlayStation" : want == 1 ? "Xbox" : "keyboard and mouse");
                g_sent = want;
            }
        }
    }
}

// Render thread, before each Present (pointer.cpp hPre): the texture is rewritten where the
// engine itself makes its Direct3D calls.
void PromptsPresent(IDirect3DDevice9* dev) {
    if (!oLock && dev && (g_artCount || g_atlasCount)) HookTextures(dev);  // when the device was made before PromptsInit
    if (g_dirty && g_knownCount) {
        auto cs = (CRITICAL_SECTION*)0x92b500;   // the engine's device lock, shared with its loading threads
        EnterCriticalSection(cs);
        InterlockedExchange(&g_dirty, 0);
        Rewrite();
        LeaveCriticalSection(cs);
    }
}

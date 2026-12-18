// UI scale. The menus and the HUD are Flash movies played by the engine's embedded Flash player
// (Macromedia core). The player's movie size setter clamps a width or height above 2880 (Flash's
// authoring limit) back to the movie's authored size, so at 3840x2160 every full-screen movie is laid
// out on a small stage and the whole UI comes out tiny. UnclampStage (on by default) raises the limit
// to 8192; the menus and HUD then keep the proportions they have at 1080p. This is the actual fix.
//
// ScaleUI (off by default, experimental): for movies using Stage.scaleMode = "noScale" the factor in
// DisplayList::SetCamera (twips * 1/20) becomes S/20 and the Stage size the scripts see becomes the
// window size / S. None of the menu or HUD movies were seen using noScale in testing, so this has no
// visible effect as tested. Only movies as large as the screen are scaled.
//
// Exe addresses (From_Dust.exe, same for Steam and Ubisoft Connect):
//   78ff50  Player::UpdateStageSize   client rect -> Stage.width/height (+9c0/+9c4), +9bc = scale mode
//   7804a0  DisplayList::SetCamera    (frame twips, window px, aa shift, scale mode|align<<4)
//   76c730  movie size setter          clamps width and height above 2880 to the movie's default
//   921760  graphics object, +2870 = main viewport, +a4/+a8 = width/height (u16)
#include "common.h"

static float g_scale = 1.0f;         // fixed scale, or 0 = auto
static float g_refH = 720.0f;        // auto: screen height that gets scale 1 (the Xbox 360 UI)
static bool g_on;

static void Screen(int& w, int& h) {
    w = h = 0;
    auto gfx = At<uintptr_t>(0x921760);
    auto vp = gfx ? At<uintptr_t>(gfx + 0x2870) : 0;
    if (!vp) return;
    w = At<uint16_t>(vp + 0xa4);
    h = At<uint16_t>(vp + 0xa8);
}

// Scale for a movie with this client size: only movies that cover the screen.
static float ScaleFor(int w, int h) {
    int sw, sh;
    Screen(sw, sh);
    if (sw < 64 || sh < 64) return 1;
    if (w != sw && h != sh) return 1;
    float s = g_scale;
    if (!(s > 0)) {
        float byH = sh / g_refH, byW = sw / (g_refH * 16.0f / 9.0f);   // keep a 16:9 stage of refH inside
        s = byH < byW ? byH : byW;
        if (s < 1) s = 1;
    }
    return s < 0.25f ? 0.25f : s > 8 ? 8 : s;
}

// ---- Stage size --------------------------------------------------------------------------
// In UpdateStageSize, noScale branch: ecx = client width, eax = client height. Replaces
// mov edi, [esi+9c0] (6 bytes); dl = scale mode, esi = player.
static void __cdecl StageSize(int* w, int* h, uintptr_t player) {
    float s = ScaleFor(*w, *h);
    static int lastW, lastH;
    static float lastS;
    static int logged;
    if ((*w != lastW || *h != lastH || s != lastS) && logged < 40) {
        logged++;
        lastW = *w; lastH = *h; lastS = s;
        int fw = (At<int>(player + 0x2a4) - At<int>(player + 0x2a0)) / 20, fh = (At<int>(player + 0x2ac) - At<int>(player + 0x2a8)) / 20;
        Log("[ui] noScale movie %dx%d (authored %dx%d, align %x): scale %.2f, stage %dx%d", *w, *h, fw, fh,
            (At<unsigned>(player + 0x9bc) >> 4) & 0xf, s, (int)(*w / s + 0.5f), (int)(*h / s + 0.5f));
    }
    if (s == 1) return;
    *w = (int)(*w / s + 0.5f);
    *h = (int)(*h / s + 0.5f);
}
static __declspec(naked) void StageStub() {
    __asm {
        cmp dl, 3
        jne done
        sub esp, 8
        mov [esp], ecx
        mov [esp + 4], eax
        push edx
        push esi
        lea eax, [esp + 0xc]
        push eax
        lea eax, [esp + 0xc]
        push eax
        call StageSize
        add esp, 0xc
        pop edx
        mov ecx, [esp]
        mov eax, [esp + 4]
        add esp, 8
    done:
        mov edi, dword ptr [esi + 0x9c0]
        ret
    }
}

// ---- camera ------------------------------------------------------------------------------
// SetCamera, noScale branch: eax = (aa << 16) / 20, the 16.16 pixels per twip. The window rect
// (times aa) is at the caller's esp+20 (xmin, xmax, ymin, ymax), ebx = aa. ecx must survive.
static int __cdecl CamScale(int w, int h, int aa) {
    if (aa < 1) aa = 1;
    float s = ScaleFor(w / aa, h / aa);
    return (int)(aa * 65536.0f * s / 20.0f + 0.5f);
}
static __declspec(naked) void CamStub() {
    __asm {
        push ecx
        mov eax, [esp + 8 + 0x24]
        sub eax, [esp + 8 + 0x20]
        mov edx, [esp + 8 + 0x2c]
        sub edx, [esp + 8 + 0x28]
        push ebx
        push edx
        push eax
        call CamScale
        add esp, 0xc
        pop ecx
        ret
    }
}

static bool CallPatch(const char* name, uintptr_t va, const char* expect, void* stub, const uint8_t* tail, int tailN, int total) {
    if (!BytesMatch(va, expect)) { Log("[ui] %s differs, skipped", name); return false; }
    uint8_t b[32];
    memset(b, 0x90, sizeof b);
    b[0] = 0xE8;
    *(int32_t*)(b + 1) = (int32_t)((uintptr_t)stub - (va + 5));
    if (tailN) memcpy(b + 5, tail, tailN);
    bool ok = WriteMem(va, b, total);
    Log("[ui] %s at %08x %s", name, (unsigned)va, ok ? "ok" : "failed");
    return ok;
}

void UiScaleInit() {
    float scale = IniFloat("Interface", "UIScale", 0);           // 0 or "auto" -> auto
    g_scale = scale;
    g_refH = IniFloat("Interface", "UIReferenceHeight", 720.0f);
    if (!(g_refH >= 240)) g_refH = 720;
    bool on = IniInt("Interface", "ScaleUI", 0) != 0 && !(scale > 0.999f && scale < 1.001f);
    // The movie size is clamped to 2880 (Flash's authoring limit); a wider screen falls back to the
    // movie's own size. Allow up to 8192.
    if (IniInt("Interface", "UnclampStage", 1)) {
        Patch("stage width limit", 0x76c74d, "ba 40 0b 00 00 66 3b c2 76 04 0f b7 46 10", "ba 00 20 00 00");
        Patch("stage height limit", 0x76c75b, "ba 40 0b 00 00 66 3b ca 76 04 0f b7 4e 12", "ba 00 20 00 00");
    }
    if (!on) return;
    if (!BytesMatch(0x78ffa1, "8b 96 bc 09 00 00 83 e2 0f 80 fa 03 75 10 8b 4c 24 14 8b 44 24 1c 2b 4c 24 10 2b 44 24 18") ||
        !BytesMatch(0x780648, "8b 54 24 60 83 e2 0f 83 ea 00 89 44 24 44 74 28 83 ea 01 74 1d 83 ea 02 75 2c")) {
        Log("[ui] code differs, skipped");
        return;
    }
    if (!CallPatch("stage size", 0x78ffbf, "8b be c0 09 00 00 33 db", (void*)StageStub, nullptr, 0, 6)) return;
    static const uint8_t jmp[2] = { 0xEB, 0x1D };   // to 780686, which stores eax as both scales
    if (!CallPatch("noScale camera", 0x780662, "8b d3 c1 e2 10 b8 67 66 66 66 f7 ea c1 fa 03 8b c2 c1 e8 1f 03 c2 eb 0c",
                   (void*)CamStub, jmp, 2, 24)) {
        uint8_t orig[6] = { 0x8b, 0xbe, 0xc0, 0x09, 0x00, 0x00 };          // keep both or neither
        WriteMem(0x78ffbf, orig, 6);
        return;
    }
    g_on = true;
    if (g_scale > 0) Log("[ui] scale %.2f", g_scale);
    else Log("[ui] scale auto (reference height %.0f)", g_refH);
}

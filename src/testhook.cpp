// Test harness, for development only. Inactive unless the environment variable FD_TEST_DIR names a
// folder. The game then reads commands from FD_TEST_DIR\cmd.txt (the file is removed once read):
//   pad <buttons hex> [lx ly rx ry lt rt]   scripted gamepad (sticks and triggers -1..1 / 0..1)
//   pad off                                  no scripted gamepad
//   wait <ms>                                pause before the next command
//   shot <name>                              screenshot to FD_TEST_DIR\<name>.bmp (half size)
//   state                                    control scheme, cursor and camera to the log
//   kbm <0|1>                                set the control scheme
// The game runs in the background without disturbing the desktop: its window stays hidden, it does
// not pause without the focus, does not clip the Windows pointer, and no input is sent to Windows.
// With FD_TEST_VISIBLE set the window is left as it is (a screen of its own, such as gamescope).
#include "common.h"
#include <math.h>
#include <d3d9.h>
#include <xinput.h>

static char g_testDir[MAX_PATH];
static bool g_test;
static XINPUT_GAMEPAD g_fake;
static bool g_fakeOn;
static volatile LONG g_shot;
static char g_shotName[64];
static bool g_shotFull;
// burst <frames> <name>: small consecutive frames with their times, to measure motion.
enum { BW = 480, BH = 270 };
static volatile LONG g_burst;                // frames still to capture
static int g_burstN;
static char g_burstName[64];
static uint8_t* g_burstData;                 // BW*BH*3 per frame
static double* g_burstTime;                  // real time (s)
static float* g_burstGame;                   // game clock 929748
static void BurstSave();
static DWORD g_waitUntil;
static char g_queue[64][128];
static int g_qHead, g_qCount;

static void Activate();

bool TestPad(XINPUT_GAMEPAD* out) {
    if (!g_test || !g_fakeOn) return false;
    *out = g_fake;
    return true;
}

static SHORT Stick(const char* s) {
    float v = s ? (float)atof(s) : 0;
    v = v < -1 ? -1 : v > 1 ? 1 : v;
    return (SHORT)(v * 32767);
}
static BYTE Trig(const char* s) {
    float v = s ? (float)atof(s) : 0;
    v = v < 0 ? 0 : v > 1 ? 1 : v;
    return (BYTE)(v * 255);
}

static void State() {
    auto g = Game();
    auto ctl = Controls();
    auto cur = g_dust ? At<uintptr_t>(Dust(0x1018d5d0)) : 0;
    auto flow = g ? At<uintptr_t>(g + 0x74) : 0;
    Log("[test] state: game %08x flow %d pad index %d controls %08x kbm %d look %d move %d scroll %d sens %.2f",
        (unsigned)g, flow ? At<int>(flow + 4) : -1, g ? At<int>(g + 0x14) : -1, (unsigned)ctl, ctl ? At<uint8_t>(ctl + 0x10) : -1,
        ctl ? At<uint8_t>(ctl + 0x11) : -1, ctl ? At<uint8_t>(ctl + 0x12) : -1, ctl ? At<uint8_t>(ctl + 0x13) : -1, ctl ? At<float>(ctl + 0x18) : 0.f);
    RECT rc = {}, wr = {};
    GetClientRect(At<HWND>(0x921500), &rc);
    GetWindowRect(At<HWND>(0x921500), &wr);
    Log("[test] window client %ldx%ld, at %ld,%ld %ldx%ld, visible %d", rc.right, rc.bottom, wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top,
        IsWindowVisible(At<HWND>(0x921500)));
    if (cur) Log("[test] cursor %.2f %.2f", At<float>(cur + Off(0x6d8, 0x6d0)), At<float>(cur + Off(0x6dc, 0x6d4)));
}

// The pointer and keys of the person using this PC are not the game's: the harness has its own.
static POINT g_mouse = { 4, 4 };                 // client pixels
static bool g_mouseDown;
static volatile LONG g_key;                      // a key press for the settings page, once
static BOOL WINAPI hCursor(LPPOINT p) {
    if (!p) return FALSE;
    *p = g_mouse;
    ClientToScreen(At<HWND>(0x921500), p);
    return TRUE;
}
bool TestMouse(POINT* client, bool* down) {
    if (!g_test) return false;
    *client = g_mouse;
    *down = g_mouseDown;
    return true;
}
static volatile LONG g_wheel, g_kbm;
bool TestKbmUsed() { return g_test && InterlockedExchange(&g_kbm, 0) != 0; }
int TestWheel() { return g_test ? (int)InterlockedExchange(&g_wheel, 0) : 0; }
int TestKey() { return g_test ? (int)InterlockedExchange(&g_key, 0) : 0; }

static void Run(char* line) {
    char* a[10] = {};
    int n = 0;
    for (char* s = strtok(line, " \t\r\n"); s && n < 10; s = strtok(nullptr, " \t\r\n")) a[n++] = s;
    if (!n) return;
    Log("[test] %s %s %s %s", a[0], a[1] ? a[1] : "", a[2] ? a[2] : "", a[3] ? a[3] : "");
    if (!_stricmp(a[0], "chars") && a[1]) {             // typed text, as the window gets it
        for (const char* c = a[1]; *c; c++) PostMessageA(At<HWND>(0x921500), WM_CHAR, (WPARAM)(uint8_t)*c, 1);
        return;
    }
    if (!_stricmp(a[0], "pad")) {
        if (a[1] && !_stricmp(a[1], "off")) { g_fakeOn = false; return; }
        g_fake.wButtons = (WORD)strtoul(a[1] ? a[1] : "0", nullptr, 16);
        g_fake.sThumbLX = Stick(a[2]);
        g_fake.sThumbLY = Stick(a[3]);
        g_fake.sThumbRX = Stick(a[4]);
        g_fake.sThumbRY = Stick(a[5]);
        g_fake.bLeftTrigger = Trig(a[6]);
        g_fake.bRightTrigger = Trig(a[7]);
        g_fakeOn = true;
    } else if (!_stricmp(a[0], "mouse") && a[2]) {   // mouse x y [down]: x and y from 0 to 1 of the window
        RECT rc = {};
        GetClientRect(At<HWND>(0x921500), &rc);
        g_mouse.x = (LONG)(atof(a[1]) * rc.right);
        g_mouse.y = (LONG)(atof(a[2]) * rc.bottom);
        g_mouseDown = a[3] && !_stricmp(a[3], "down");
    } else if (!_stricmp(a[0], "key") && a[1]) {      // key <virtual key, hex>: one press for the settings page
        InterlockedExchange(&g_key, (LONG)strtoul(a[1], nullptr, 16));
    } else if (!_stricmp(a[0], "cams")) {             // engine cameras: focal (+b0) and the first floats
        auto base = At<uintptr_t>(0x91c0d4);
        for (int i = 0; base && i < 8; i++) {
            uintptr_t c = base + 0x79c4 + i * 0x168;
            if (IsBadReadPtr((void*)c, 0x168)) break;
            char line[1400];
            int k = 0;
            for (int o = 0; o < 0x168; o += 4) k += _snprintf(line + k, sizeof line - k - 1, "%x:%g ", o, At<float>(c + o));
            if (i == 0) Log("[test] cam %d focal %g pos %g %g %g fwd %g %g %g: %s", i, At<float>(c + 0xb0), At<float>(c + 0x5c), At<float>(c + 0x60),
                            At<float>(c + 0x64), At<float>(c + 0x4c), At<float>(c + 0x50), At<float>(c + 0x54), a[1] ? line : "");
        }
    } else if (!_stricmp(a[0], "proj")) {             // project points at known angles from camera 0
        auto base = At<uintptr_t>(0x91c0d4);
        if (!base) return;
        uintptr_t c = base + 0x79c4;
        struct V { float x, y, z; };
        V pos = At<V>(c + 0x5c), r[3] = { At<V>(c + 0x2c), At<V>(c + 0x3c), At<V>(c + 0x4c) };
        float f = At<float>(c + 0xb0), t = tanf(f / 2);
        for (int ax = 0; ax < 3; ax++)
            for (int sg = -1; sg <= 1; sg += 2)
                for (int side = 0; side < 3; side++) {   // forward = axis ax * sg; offset along another axis by tan(f/2)
                    if (side == ax) continue;
                    V w = { pos.x + 100 * sg * r[ax].x + 100 * t * r[side].x, pos.y + 100 * sg * r[ax].y + 100 * t * r[side].y,
                            pos.z + 100 * sg * r[ax].z + 100 * t * r[side].z };
                    V o = {};
                    ((void(__cdecl*)(int, const V*, V*))0x619440)(0, &w, &o);
                    V w0 = { pos.x + 100 * sg * r[ax].x, pos.y + 100 * sg * r[ax].y, pos.z + 100 * sg * r[ax].z }, o0 = {};
                    ((void(__cdecl*)(int, const V*, V*))0x619440)(0, &w0, &o0);
                    Log("[test] proj fwd %c%d side %d: centre %g %g %g, offset %g %g %g", sg < 0 ? '-' : '+', ax, side, o0.x, o0.y, o0.z, o.x, o.y, o.z);
                }
    } else if (!_stricmp(a[0], "textest") && a[1]) {   // textest <texture name>: the network on one texture
        TexturesTest(a[1], g_testDir);
    } else if (!_stricmp(a[0], "texbuild") && a[1]) {  // texbuild start|pause|cancel|status
        if (!_stricmp(a[1], "start")) TexturesStart();
        else if (!_stricmp(a[1], "pause")) TexturesPause();
        else if (!_stricmp(a[1], "cancel")) TexturesCancel();
        TexStatus st;
        TexturesStatusGet(&st);
        char stats[64];
        TexturesStats(stats, sizeof stats);
        Log("[test] texbuild state %d, %d of %d, %.1f%%, %s %s; loader: %s", st.state, st.done, st.total, st.fraction * 100, st.current, st.error, stats);
    } else if (!_stricmp(a[0], "upscaler") && a[1]) {  // upscaler 0|1|2, live
        RenderTestUpscaler(atoi(a[1]));
    } else if (!_stricmp(a[0], "rtrace")) {           // rtrace [frames]: every render target change, draw count
        RenderTrace(a[1] ? atoi(a[1]) : 1);
    } else if (!_stricmp(a[0], "ach") && a[1]) {      // ach <id> [direct|flag]: through the game, straight to the list, or the profile's flag
        AchievementsTest(atoi(a[1]), !a[2] ? 0 : !_stricmp(a[2], "direct") ? 1 : !_stricmp(a[2], "flag") ? 2 : 0);
    } else if (!_stricmp(a[0], "achopen")) {          // the Achievements page
        AchievementsOpen();
    } else if (!_stricmp(a[0], "kbm")) {              // counts as keyboard and mouse use once (controls switch)
        InterlockedExchange(&g_kbm, 1);
    } else if (!_stricmp(a[0], "wheel") && a[1]) {    // wheel <steps>: mouse wheel, 120 per step, + away from you
        InterlockedExchangeAdd(&g_wheel, (LONG)(atoi(a[1]) * 120));
    } else if (!_stricmp(a[0], "wait")) {
        g_waitUntil = GetTickCount() + (a[1] ? atoi(a[1]) : 0);
    } else if (!_stricmp(a[0], "shot")) {
        _snprintf(g_shotName, sizeof g_shotName - 1, "%s", a[1] ? a[1] : "shot");
        g_shotFull = a[1] && a[2] && !_stricmp(a[2], "full");   // shot <name> full: every pixel
        InterlockedExchange(&g_shot, 1);
    } else if (!_stricmp(a[0], "burst") && a[1]) {
        int n = atoi(a[1]);
        if (n < 2 || n > 600 || g_burst) return;
        _snprintf(g_burstName, sizeof g_burstName - 1, "%s", a[2] ? a[2] : "burst");
        free(g_burstData); free(g_burstTime); free(g_burstGame);
        g_burstData = (uint8_t*)malloc((size_t)n * BW * BH * 3);
        g_burstTime = (double*)malloc(n * sizeof(double));
        g_burstGame = (float*)malloc(n * sizeof(float));
        if (!g_burstData || !g_burstTime || !g_burstGame) return;
        g_burstN = n;
        InterlockedExchange(&g_burst, n);
    } else if (!_stricmp(a[0], "fps") && a[1]) {
        FrameSetFps(atoi(a[1]));
    } else if (!_stricmp(a[0], "state")) {
        if (DWORD c = Guard([&] { State(); })) Log("[test] state raised %08x", c);
    } else if (!_stricmp(a[0], "kbm") && a[1]) {
        if (auto c = Controls()) At<uint8_t>(c + 0x10) = (uint8_t)atoi(a[1]);
    }
}

void TestFrame() {
    if (!g_test) return;
    Activate();
    char path[MAX_PATH];
    _snprintf(path, MAX_PATH - 1, "%s\\cmd.txt", g_testDir);
    if (FILE* f = fopen(path, "r")) {
        char line[128];
        while (fgets(line, sizeof line, f) && g_qCount < 64) {
            strcpy(g_queue[(g_qHead + g_qCount) % 64], line);
            g_qCount++;
        }
        fclose(f);
        DeleteFileA(path);
    }
    if (g_burstN && !g_burst) { BurstSave(); g_burstN = 0; }
    while (g_qCount && (int)(GetTickCount() - g_waitUntil) >= 0 && !g_shot && !g_burst && !g_burstN) {
        char line[128];
        strcpy(line, g_queue[g_qHead]);
        g_qHead = (g_qHead + 1) % 64;
        g_qCount--;
        Run(line);
    }
}

bool TestShotPending() { return g_test && (g_shot || g_burst); }

static void BurstFrame(IDirect3DDevice9* dev) {
    static IDirect3DSurface9 *full, *small, *sys;
    IDirect3DSurface9* bb = nullptr;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    D3DSURFACE_DESC d;
    bb->GetDesc(&d);
    if (!full) dev->CreateRenderTarget(d.Width, d.Height, d.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &full, nullptr);
    if (!small) dev->CreateRenderTarget(BW, BH, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &small, nullptr);
    if (!sys) dev->CreateOffscreenPlainSurface(BW, BH, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, nullptr);
    int i = g_burstN - g_burst;
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    if (full && small && sys && SUCCEEDED(dev->StretchRect(bb, nullptr, full, nullptr, D3DTEXF_NONE)) &&
        SUCCEEDED(dev->StretchRect(full, nullptr, small, nullptr, D3DTEXF_LINEAR)) && SUCCEEDED(dev->GetRenderTargetData(small, sys))) {
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            uint8_t* o = g_burstData + (size_t)i * BW * BH * 3;
            for (int y = 0; y < BH; y++)
                for (int x = 0; x < BW; x++) memcpy(o + (y * BW + x) * 3, (const uint8_t*)lr.pBits + y * lr.Pitch + x * 4, 3);
            sys->UnlockRect();
        }
    }
    g_burstTime[i] = (double)t.QuadPart / f.QuadPart;
    g_burstGame[i] = At<float>(0x929748);
    bb->Release();
    InterlockedDecrement(&g_burst);
}
static void BurstSave() {
    char path[MAX_PATH];
    _snprintf(path, MAX_PATH - 1, "%s\\%s.burst", g_testDir, g_burstName);
    if (FILE* f = fopen(path, "wb")) {
        int hdr[3] = { g_burstN, BW, BH };
        fwrite(hdr, sizeof hdr, 1, f);
        fwrite(g_burstTime, sizeof(double), g_burstN, f);
        fwrite(g_burstGame, sizeof(float), g_burstN, f);
        fwrite(g_burstData, (size_t)BW * BH * 3, g_burstN, f);
        fclose(f);
    }
    Log("[test] burst %s: %d frames over %.3f s, game clock %.3f s", path, g_burstN, g_burstTime[g_burstN - 1] - g_burstTime[0],
        g_burstGame[g_burstN - 1] - g_burstGame[0]);
}

// On the presenting thread, with the engine's device lock held.
void TestPresent(IDirect3DDevice9* dev) {
    if (g_burst > 0) { BurstFrame(dev); return; }
    if (!g_shot) return;
    InterlockedExchange(&g_shot, 0);
    IDirect3DSurface9 *bb = nullptr, *rt = nullptr, *sys = nullptr;
    D3DSURFACE_DESC d;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    bb->GetDesc(&d);
    IDirect3DSurface9* src = bb;
    if (d.MultiSampleType != D3DMULTISAMPLE_NONE &&
        SUCCEEDED(dev->CreateRenderTarget(d.Width, d.Height, d.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) &&
        SUCCEEDED(dev->StretchRect(bb, nullptr, rt, nullptr, D3DTEXF_NONE)))
        src = rt;
    if (SUCCEEDED(dev->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)) &&
        SUCCEEDED(dev->GetRenderTargetData(src, sys))) {
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            int k = d.Width > 2000 && !g_shotFull ? 2 : 1;
            int w = d.Width / k, h = d.Height / k, stride = (w * 3 + 3) & ~3;
            char path[MAX_PATH];
            _snprintf(path, MAX_PATH - 1, "%s\\%s.bmp", g_testDir, g_shotName);
            if (FILE* f = fopen(path, "wb")) {
                BITMAPFILEHEADER fh = {};
                BITMAPINFOHEADER ih = {};
                fh.bfType = 0x4d42;
                fh.bfOffBits = sizeof fh + sizeof ih;
                fh.bfSize = fh.bfOffBits + stride * h;
                ih.biSize = sizeof ih;
                ih.biWidth = w;
                ih.biHeight = h;
                ih.biPlanes = 1;
                ih.biBitCount = 24;
                fwrite(&fh, sizeof fh, 1, f);
                fwrite(&ih, sizeof ih, 1, f);
                auto row = (uint8_t*)calloc(stride, 1);
                for (int y = h - 1; y >= 0; y--) {
                    auto s = (const uint8_t*)lr.pBits + (size_t)y * k * lr.Pitch;
                    for (int x = 0; x < w; x++) memcpy(row + x * 3, s + x * k * 4, 3);
                    fwrite(row, stride, 1, f);
                }
                free(row);
                fclose(f);
                Log("[test] screenshot %s (%ux%u, format %d)", path, d.Width, d.Height, (int)d.Format);
            }
            sys->UnlockRect();
        }
    }
    if (sys) sys->Release();
    if (rt) rt->Release();
    bb->Release();
}

// ---- a window that stays out of the way ---------------------------------------------------------------
typedef HWND(WINAPI* CreateT)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
typedef BOOL(WINAPI* ShowT)(HWND, int);
typedef BOOL(WINAPI* ClipT)(const RECT*);
typedef BOOL(WINAPI* PosT)(HWND, HWND, int, int, int, int, UINT);
static CreateT oCreate;
static ShowT oShow;
static PosT oPos;
// The window procedure is told that the game is active, and never that it is not.
static WNDPROC g_proc;
static HWND g_window;
static LRESULT CALLBACK Proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_ACTIVATEAPP) wp = TRUE;
    if (m == WM_ACTIVATE) wp = WA_ACTIVE;
    if (m == WM_KILLFOCUS) return 0;
    return CallWindowProcA(g_proc, w, m, wp, lp);
}
static HWND WINAPI hCreate(DWORD ex, LPCSTR cls, LPCSTR name, DWORD style, int x, int y, int w, int h, HWND parent, HMENU menu, HINSTANCE inst, LPVOID p) {
    HWND r = oCreate(ex | WS_EX_NOACTIVATE, cls, name, style & ~WS_VISIBLE, x, y, w, h, parent, menu, inst, p);
    if (r && !parent && !g_window) {
        g_window = r;
        g_proc = (WNDPROC)SetWindowLongPtrA(r, GWLP_WNDPROC, (LONG_PTR)Proc);
        Log("[test] window %p subclassed", r);
    }
    return r;
}
static void Activate() {
    static DWORD first;
    static int done;
    if (!g_window || done >= 2) return;
    if (!first) first = GetTickCount();
    if (GetTickCount() - first < (done ? 4000u : 1000u)) return;
    SendMessageA(g_window, WM_ACTIVATEAPP, TRUE, 0);
    SendMessageA(g_window, WM_ACTIVATE, WA_ACTIVE, 0);
    SendMessageA(g_window, WM_SETFOCUS, 0, 0);
    done++;
    Log("[test] activation sent");
}
static BOOL WINAPI hShow(HWND, int) { return TRUE; }
static BOOL WINAPI hClip(const RECT*) { return TRUE; }
static BOOL WINAPI hPos(HWND w, HWND, int x, int y, int cx, int cy, UINT f) {
    return oPos(w, HWND_BOTTOM, x, y, cx, cy, (f | SWP_NOACTIVATE | SWP_HIDEWINDOW) & ~SWP_SHOWWINDOW);
}

// The game believes it has the focus.
static HWND WINAPI hFocus() { return At<HWND>(0x921500); }

bool TestActive() { return g_test; }


// After the other hooks, so that these wrap them.
void TestInit() {
    DWORD n = GetEnvironmentVariableA("FD_TEST_DIR", g_testDir, MAX_PATH);
    g_test = n > 0 && n < MAX_PATH;
    if (!g_test) return;
    Log("[test] harness on, commands from %s\\cmd.txt", g_testDir);
    HMODULE exe = GetModuleHandleA(nullptr);
    // FD_TEST_VISIBLE: the game's window as usual, for a screen of its own (gamescope on Linux), where a
    // hidden window stops it.
    if (GetEnvironmentVariableA("FD_TEST_VISIBLE", nullptr, 0)) { Log("[test] window left visible"); return; }
    oCreate = (CreateT)HookIAT(exe, "USER32.dll", "CreateWindowExA", (void*)hCreate);
    oShow = (ShowT)HookIAT(exe, "USER32.dll", "ShowWindow", (void*)hShow);
    HookIAT(exe, "USER32.dll", "ClipCursor", (void*)hClip);
    oPos = (PosT)HookIAT(exe, "USER32.dll", "SetWindowPos", (void*)hPos);
    HookIAT(exe, "USER32.dll", "GetForegroundWindow", (void*)hFocus);
    HookIAT(exe, "USER32.dll", "GetActiveWindow", (void*)hFocus);
    HookIAT(exe, "USER32.dll", "GetFocus", (void*)hFocus);
    HookIAT(exe, "USER32.dll", "GetCursorPos", (void*)hCursor);
}

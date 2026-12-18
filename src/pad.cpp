// Controllers.
//
// The game polls XInput user 0 only (the PC build fixes the player's pad index at 0), so a
// controller that Windows put in another slot was ignored, and PlayStation controllers worked only
// through Steam Input or DS4Windows. Here the game's XInput imports are replaced: its user 0 is the
// controller in use, from any XInput slot or a DualSense, DualSense Edge or DualShock 4 read
// directly over USB or Bluetooth. The other users are reported as not connected.
//
// The game also has two control schemes ("use keyboard and mouse", an option in its menu). With
// AutoSwitch the scheme follows the device last used, as in current games: the gamepad's sticks and
// buttons select the gamepad scheme, the mouse or a key the keyboard one. The game's HUD changes its
// button prompts by itself when the scheme changes.
#include "common.h"
#include <xinput.h>
#include <setupapi.h>
extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}
#include <math.h>
#include <wchar.h>
#include <wctype.h>

void PromptsSetStyle(int style);     // prompts.cpp
bool TestPad(XINPUT_GAMEPAD* out);   // testhook.cpp: scripted gamepad for tests

namespace {

typedef DWORD(WINAPI* GetStateT)(DWORD, XINPUT_STATE*);
typedef DWORD(WINAPI* SetStateT)(DWORD, XINPUT_VIBRATION*);
typedef DWORD(WINAPI* GetCapsT)(DWORD, DWORD, XINPUT_CAPABILITIES*);
GetStateT oGetState;
SetStateT oSetState;
GetCapsT oGetCaps;

struct {
    int any = 1;                     // any slot, last used
    int sony = 2;                    // PlayStation controllers: 0 off, 1 on, 2 when no XInput controller
    int rumble = 1;
    int autoSwitch = 1;
    int prompts = -1;                // -1 auto, else PROMPTS_*
} cfgPad;

// ---- PlayStation controllers over HID ---------------------------------------------------------------
enum { DS4, DS5 };
struct Hid {
    HANDLE h = INVALID_HANDLE_VALUE;
    int type = DS4;
    bool bt = false;
    volatile bool alive = false;
    int inLen = 0, outLen = 0;
    wchar_t path[260] = {};
    CRITICAL_SECTION lock;
    XINPUT_GAMEPAD pad = {};
    DWORD packet = 0;
    uint8_t seq = 0;
    volatile LONG motorL = -1, motorR = -1;   // wanted, 0..255
    int sentL = -1, sentR = -1;
    HANDLE wake = nullptr;
};
Hid g_hid[4];
CRITICAL_SECTION g_hidList;
volatile bool g_sonySeen, g_xboxHidSeen;      // controllers present, for the prompts

uint32_t Crc32(const uint8_t* p, int n, uint32_t crc = 0xffffffff) {
    for (int i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
    }
    return crc;
}

SHORT Axis(uint8_t v, bool invert) {
    int x = ((int)v - 128) * 258;
    if (invert) x = -x - 1;
    return (SHORT)(x < -32768 ? -32768 : x > 32767 ? 32767 : x);
}

// b0: hat in the low nibble, then square, cross, circle, triangle. b1: L1 R1 L2 R2 share/create
// options L3 R3. b2: PS, touchpad.
void Translate(Hid& d, const uint8_t* s, uint8_t b0, uint8_t b1, uint8_t b2, uint8_t l2, uint8_t r2) {
    static const WORD hat[9] = { XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT,
                                 XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN,
                                 XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT,
                                 XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_UP, 0 };
    XINPUT_GAMEPAD p = {};
    p.wButtons = hat[(b0 & 15) < 8 ? b0 & 15 : 8];
    if (b0 & 0x10) p.wButtons |= XINPUT_GAMEPAD_X;
    if (b0 & 0x20) p.wButtons |= XINPUT_GAMEPAD_A;
    if (b0 & 0x40) p.wButtons |= XINPUT_GAMEPAD_B;
    if (b0 & 0x80) p.wButtons |= XINPUT_GAMEPAD_Y;
    if (b1 & 0x01) p.wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
    if (b1 & 0x02) p.wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
    if (b1 & 0x10) p.wButtons |= XINPUT_GAMEPAD_BACK;
    if (b1 & 0x20) p.wButtons |= XINPUT_GAMEPAD_START;
    if (b1 & 0x40) p.wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
    if (b1 & 0x80) p.wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;
    if (b2 & 0x02) p.wButtons |= XINPUT_GAMEPAD_BACK;      // touchpad click, as on most PC games
    p.bLeftTrigger = l2;
    p.bRightTrigger = r2;
    p.sThumbLX = Axis(s[0], false);
    p.sThumbLY = Axis(s[1], true);
    p.sThumbRX = Axis(s[2], false);
    p.sThumbRY = Axis(s[3], true);
    EnterCriticalSection(&d.lock);
    if (memcmp(&p, &d.pad, sizeof p)) {
        d.pad = p;
        d.packet++;
    }
    LeaveCriticalSection(&d.lock);
}

void Parse(Hid& d, const uint8_t* r, int n) {
    if (n < 10) return;
    if (d.type == DS5) {
        if (r[0] == 0x01 && n >= 11 && !d.bt) Translate(d, r + 1, r[8], r[9], r[10], r[5], r[6]);     // USB
        else if (r[0] == 0x31 && n >= 12) Translate(d, r + 2, r[9], r[10], r[11], r[6], r[7]);       // Bluetooth
        else if (r[0] == 0x01) Translate(d, r + 1, r[5], r[6], r[7], r[8], r[9]);                    // Bluetooth, simple
    } else {
        if (r[0] == 0x01) Translate(d, r + 1, r[5], r[6], r[7], r[8], r[9]);                         // USB, Bluetooth simple
        else if (r[0] == 0x11 && n >= 12) Translate(d, r + 3, r[7], r[8], r[9], r[10], r[11]);       // Bluetooth
    }
}

bool Write(Hid& d, uint8_t* buf, int n) {
    OVERLAPPED o = {};
    o.hEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    DWORD done = 0;
    BOOL ok = WriteFile(d.h, buf, n, nullptr, &o);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(o.hEvent, 100) == WAIT_OBJECT_0) ok = GetOverlappedResult(d.h, &o, &done, FALSE);
        else { CancelIo(d.h); ok = FALSE; }
    }
    CloseHandle(o.hEvent);
    return ok != 0;
}

// Vibration: left is the large, slow motor, right the small one, as in XInput.
void Rumble(Hid& d, int left, int right) {
    uint8_t b[80] = {};
    int n = d.outLen;
    if (n <= 0 || n > (int)sizeof b) return;
    if (d.type == DS5) {
        int o = d.bt ? 3 : 1;
        b[0] = d.bt ? 0x31 : 0x02;
        if (d.bt) { b[1] = (uint8_t)(d.seq++ << 4); b[2] = 0x10; }
        b[o] = 0x03;                       // compatible vibration, haptics select
        b[o + 2] = (uint8_t)right;
        b[o + 3] = (uint8_t)left;
    } else {
        int o = d.bt ? 3 : 1;
        b[0] = d.bt ? 0x11 : 0x05;
        if (d.bt) b[1] = 0xc0;             // HID, with CRC
        b[o] = 0x01;                       // motors only, the light bar keeps its colour
        b[o + 3] = (uint8_t)right;
        b[o + 4] = (uint8_t)left;
    }
    if (d.bt && n >= 78) {
        uint8_t a2 = 0xa2;
        uint32_t crc = ~Crc32(b, 74, Crc32(&a2, 1));
        memcpy(b + 74, &crc, 4);
    }
    Write(d, b, n);
}

DWORD WINAPI Reader(void* arg) {
    Hid& d = *(Hid*)arg;
    uint8_t buf[600];
    OVERLAPPED o = {};
    o.hEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    // Over Bluetooth the full report needs a read of the calibration first.
    if (d.bt) {
        uint8_t f[64] = { (uint8_t)(d.type == DS5 ? 0x05 : 0x02) };
        HidD_GetFeature(d.h, f, d.type == DS5 ? 41 : 37);
    }
    int fails = 0;
    while (fails < 20) {
        ResetEvent(o.hEvent);
        DWORD got = 0;
        BOOL ok = ReadFile(d.h, buf, d.inLen, nullptr, &o);
        if (!ok && GetLastError() == ERROR_IO_PENDING) {
            HANDLE w[2] = { o.hEvent, d.wake };
            DWORD r = WaitForMultipleObjects(2, w, FALSE, 1000);
            if (r == WAIT_OBJECT_0) ok = GetOverlappedResult(d.h, &o, &got, FALSE);
            else {
                CancelIo(d.h);
                GetOverlappedResult(d.h, &o, &got, TRUE);
                if (r == WAIT_TIMEOUT) { fails += 5; ok = FALSE; }   // asleep or gone: a few seconds
                else ok = TRUE, got = 0;                             // woken for vibration
            }
        } else if (ok) GetOverlappedResult(d.h, &o, &got, FALSE);
        if (!ok) { fails++; Sleep(50); continue; }
        if (got) { fails = 0; Parse(d, buf, (int)got); }
        int l = d.motorL, r = d.motorR;
        if (cfgPad.rumble && l >= 0 && (l != d.sentL || r != d.sentR)) {
            Rumble(d, l, r);
            d.sentL = l;
            d.sentR = r;
        }
    }
    Log("[pad] %s %s disconnected", d.type == DS5 ? "DualSense" : "DualShock 4", d.bt ? "(Bluetooth)" : "(USB)");
    EnterCriticalSection(&g_hidList);
    d.alive = false;
    CloseHandle(d.h);
    d.h = INVALID_HANDLE_VALUE;
    LeaveCriticalSection(&g_hidList);
    CloseHandle(o.hEvent);
    return 0;
}

int SonyType(USHORT pid) {
    switch (pid) {
    case 0x05c4: case 0x09cc: case 0x0ba0: return DS4;
    case 0x0ce6: case 0x0df2: return DS5;
    }
    return -1;
}

void Scan() {
    GUID guid;
    HidD_GetHidGuid(&guid);
    HDEVINFO set = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return;
    bool sony = false, xbox = false;
    SP_DEVICE_INTERFACE_DATA it = { sizeof it };
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &guid, i, &it); i++) {
        union { SP_DEVICE_INTERFACE_DETAIL_DATA_W d; uint8_t raw[1024]; } det;
        det.d.cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &it, &det.d, sizeof det, nullptr, nullptr)) continue;
        const wchar_t* path = det.d.DevicePath;
        // Cheap filter on the path before opening: vid_054c (Sony), vid_045e (Microsoft).
        wchar_t low[260];
        int k = 0;
        for (; path[k] && k < 259; k++) low[k] = towlower(path[k]);
        low[k] = 0;
        if (wcsstr(low, L"vid_045e") || wcsstr(low, L"045e_pid")) xbox = true;
        if (!wcsstr(low, L"vid_054c") && !wcsstr(low, L"054c_pid")) continue;
        bool open = false;
        for (auto& d : g_hid) open |= d.alive && !_wcsicmp(d.path, path);
        if (open) { sony = true; continue; }
        HANDLE h = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES a = { sizeof a };
        PHIDP_PREPARSED_DATA pp = nullptr;
        HIDP_CAPS caps = {};
        int type = -1;
        if (HidD_GetAttributes(h, &a) && a.VendorID == 0x054c) type = SonyType(a.ProductID);
        if (type >= 0 && HidD_GetPreparsedData(h, &pp)) {
            if (HidP_GetCaps(pp, &caps) != HIDP_STATUS_SUCCESS || caps.UsagePage != 1 || caps.Usage != 5) type = -1;
            HidD_FreePreparsedData(pp);
        }
        if (type < 0 || caps.InputReportByteLength < 10) { CloseHandle(h); continue; }
        sony = true;
        Hid* slot = nullptr;
        EnterCriticalSection(&g_hidList);
        for (auto& d : g_hid) if (!d.alive && d.h == INVALID_HANDLE_VALUE) { slot = &d; break; }
        if (slot) {
            slot->h = h;
            slot->type = type;
            slot->inLen = caps.InputReportByteLength;
            slot->outLen = caps.OutputReportByteLength;
            slot->bt = caps.InputReportByteLength != 64;
            wcsncpy(slot->path, path, 259);
            memset(&slot->pad, 0, sizeof slot->pad);
            slot->motorL = slot->motorR = -1;
            slot->sentL = slot->sentR = -1;
            slot->alive = true;
        }
        LeaveCriticalSection(&g_hidList);
        if (!slot) { CloseHandle(h); continue; }
        Log("[pad] %s found %s, pid %04x, reports %d/%d", type == DS5 ? "DualSense" : "DualShock 4", slot->bt ? "over Bluetooth" : "on USB",
            a.ProductID, caps.InputReportByteLength, caps.OutputReportByteLength);
        if (HANDLE t = CreateThread(nullptr, 0, Reader, slot, 0, nullptr)) CloseHandle(t);
    }
    SetupDiDestroyDeviceInfoList(set);
    g_sonySeen = sony;
    g_xboxHidSeen = xbox;
}

DWORD WINAPI Scanner(void*) {
    for (;;) {
        Scan();
        Sleep(2000);
    }
}

// ---- sources: XInput slots 0..3, then the HID controllers, then the test pad ------------------------
enum { SRC_XINPUT = 0, SRC_HID = 4, SRC_TEST = 8, SRC_NONE = -1 };
int g_active = SRC_NONE;
DWORD g_packet;
XINPUT_GAMEPAD g_last;
XINPUT_GAMEPAD g_seen;               // what the game would have read, for the settings page
DWORD g_checked[4];                  // last poll of an empty XInput slot; those polls are slow

bool Busy(const XINPUT_GAMEPAD& p) {
    auto big = [](int v) { return v > 16000 || v < -16000; };
    return p.wButtons || p.bLeftTrigger > 60 || p.bRightTrigger > 60 || big(p.sThumbLX) || big(p.sThumbLY) || big(p.sThumbRX) || big(p.sThumbRY);
}

bool Read(int src, XINPUT_GAMEPAD& out) {
    if (src >= SRC_XINPUT && src < SRC_HID) {
        int slot = src - SRC_XINPUT;
        if (src != g_active && g_checked[slot] && GetTickCount() - g_checked[slot] < 1000) return false;
        XINPUT_STATE s = {};
        if (!oGetState || oGetState(slot, &s) != ERROR_SUCCESS) { g_checked[slot] = GetTickCount() | 1; return false; }
        g_checked[slot] = 0;
        out = s.Gamepad;
        return true;
    }
    if (src >= SRC_HID && src < SRC_TEST) {
        Hid& d = g_hid[src - SRC_HID];
        if (!d.alive) return false;
        EnterCriticalSection(&d.lock);
        out = d.pad;
        LeaveCriticalSection(&d.lock);
        return true;
    }
    if (src == SRC_TEST) return TestPad(&out);
    return false;
}

bool SonyAllowed(bool xinputConnected) {
    return cfgPad.sony == 1 || (cfgPad.sony == 2 && !xinputConnected);
}

int g_style = -2;
void UpdatePrompts() {
    int style = cfgPad.prompts;
    if (style < 0) {
        // A PlayStation controller read here, or one that Steam Input or DS4Windows presents as an
        // Xbox controller (a Sony device is present and no Microsoft one).
        bool sony = g_active >= SRC_HID && g_active < SRC_TEST;
        if (g_active >= SRC_XINPUT && g_active < SRC_HID && g_sonySeen && !g_xboxHidSeen) sony = true;
        style = sony ? PROMPTS_PLAYSTATION : PROMPTS_XBOX;
    }
    if (style == g_style) return;
    g_style = style;
    static const char* names[] = { "Xbox 360", "Xbox", "PlayStation" };
    Log("[pad] button prompts: %s", names[style]);
    PromptsSetStyle(style);
}

// Polled by the game every frame for its user 0, and when devices change for all four.
DWORD WINAPI hGetState(DWORD user, XINPUT_STATE* st) {
    if (!cfgPad.any) {
        XINPUT_GAMEPAD p;
        DWORD r;
        if (user == 0 && Read(SRC_TEST, p)) { st->dwPacketNumber = ++g_packet; st->Gamepad = p; r = ERROR_SUCCESS; }
        else r = oGetState ? oGetState(user, st) : ERROR_DEVICE_NOT_CONNECTED;
        if (user == 0 && st) {
            g_seen = r == ERROR_SUCCESS ? st->Gamepad : XINPUT_GAMEPAD{};
            if (r == ERROR_SUCCESS && SettingsBlocking()) memset(&st->Gamepad, 0, sizeof st->Gamepad);
        }
        return r;
    }
    if (user != 0 || !st) return ERROR_DEVICE_NOT_CONNECTED;
    XINPUT_GAMEPAD pads[SRC_TEST + 1];
    bool have[SRC_TEST + 1] = {}, xinput = false;
    for (int s = 0; s <= SRC_TEST; s++) {
        if (s >= SRC_HID && s < SRC_TEST && !SonyAllowed(xinput)) continue;
        have[s] = Read(s, pads[s]);
        if (s < SRC_HID) xinput |= have[s];
    }
    // Keep the controller in use while it is connected and in use; another takes over when used.
    bool keep = g_active != SRC_NONE && have[g_active];
    if (!keep || !Busy(pads[g_active]))
        for (int s = 0; s <= SRC_TEST; s++)
            if (have[s] && s != g_active && (Busy(pads[s]) || !keep)) {
                static const char* kind[] = { "XInput", "PlayStation", "test" };
                Log("[pad] using %s controller %d", kind[s < SRC_HID ? 0 : s < SRC_TEST ? 1 : 2], s < SRC_HID ? s : s < SRC_TEST ? s - SRC_HID : 0);
                g_active = s;
                keep = true;
                if (Busy(pads[s])) break;
            }
    if (!keep) {
        g_active = SRC_NONE;
        return ERROR_DEVICE_NOT_CONNECTED;
    }
    const XINPUT_GAMEPAD& p = pads[g_active];
    if (memcmp(&p, &g_last, sizeof p)) {
        g_last = p;
        g_packet++;
    }
    st->dwPacketNumber = g_packet;
    st->Gamepad = p;
    g_seen = p;
    if (SettingsBlocking()) memset(&st->Gamepad, 0, sizeof st->Gamepad);   // the settings page has it
    return ERROR_SUCCESS;
}


DWORD WINAPI hGetCaps(DWORD user, DWORD flags, XINPUT_CAPABILITIES* c) {
    if (!cfgPad.any) return oGetCaps ? oGetCaps(user, flags, c) : ERROR_DEVICE_NOT_CONNECTED;
    if (user != 0 || !c) return ERROR_DEVICE_NOT_CONNECTED;
    if (g_active >= SRC_XINPUT && g_active < SRC_HID && oGetCaps) return oGetCaps(g_active, flags, c);
    if (g_active == SRC_NONE) {
        XINPUT_STATE s;
        if (hGetState(0, &s) != ERROR_SUCCESS) return ERROR_DEVICE_NOT_CONNECTED;
    }
    memset(c, 0, sizeof *c);
    c->Type = XINPUT_DEVTYPE_GAMEPAD;
    c->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
    c->Gamepad.wButtons = 0xf3ff;
    c->Gamepad.bLeftTrigger = c->Gamepad.bRightTrigger = 255;
    c->Gamepad.sThumbLX = c->Gamepad.sThumbLY = c->Gamepad.sThumbRX = c->Gamepad.sThumbRY = (SHORT)0xffc0;
    c->Vibration.wLeftMotorSpeed = c->Vibration.wRightMotorSpeed = 0xffff;
    return ERROR_SUCCESS;
}

DWORD WINAPI hSetState(DWORD user, XINPUT_VIBRATION* v) {
    if (!cfgPad.any) return oSetState ? oSetState(user, v) : ERROR_DEVICE_NOT_CONNECTED;
    if (user != 0 || !v) return ERROR_DEVICE_NOT_CONNECTED;
    XINPUT_VIBRATION none = {};
    if (!cfgPad.rumble) v = &none;
    if (g_active >= SRC_XINPUT && g_active < SRC_HID) return oSetState ? oSetState(g_active, v) : ERROR_DEVICE_NOT_CONNECTED;
    if (g_active >= SRC_HID && g_active < SRC_TEST) {
        Hid& d = g_hid[g_active - SRC_HID];
        d.motorL = v->wLeftMotorSpeed >> 8;
        d.motorR = v->wRightMotorSpeed >> 8;
        if (d.motorL != d.sentL || d.motorR != d.sentR) SetEvent(d.wake);
        return ERROR_SUCCESS;
    }
    return g_active == SRC_NONE ? ERROR_DEVICE_NOT_CONNECTED : ERROR_SUCCESS;
}

// ---- the engine's controller list ---------------------------------------------------------------------
// The input manager (exe 815640, every frame) builds its controller objects for the four XInput users
// when its data (+a8) has the flag +141, which device changes set. A controller that appears later (a
// PlayStation controller, one moved between slots) needs that flag; the object for user 0 is at +38.
typedef void(__fastcall* ScanT)(uintptr_t, void*);
ScanT oScan;
volatile uintptr_t g_input;
volatile bool g_rescan;
void __fastcall hScan(uintptr_t self, void* edx) {
    g_input = self;
    if (g_rescan) {
        g_rescan = false;
        if (auto d = At<uintptr_t>(self + 0xa8)) {
            At<uint8_t>(d + 0x141) = 1;
            Log("[pad] controller list refreshed");
        }
    }
    oScan(self, edx);
}
void CheckList() {
    static DWORD last;
    DWORD now = GetTickCount();
    if (!oScan || !g_input || now - last < 500) return;
    last = now;
    auto d = At<uintptr_t>(g_input + 0xa8);
    if (!d || At<uintptr_t>(d + 0x38)) return;       // the game has its controller
    XINPUT_STATE s;
    if (hGetState(0, &s) == ERROR_SUCCESS) g_rescan = true;
}

// ---- automatic switching of the control scheme --------------------------------------------------------
volatile LONG g_mouseCounts;         // mouse.cpp adds the counts of each poll
DWORD g_padUsed, g_kbmUsed;

bool KeyboardOrMouseUsed() {
    static bool was[256];
    static POINT last;
    static bool haveLast;
    bool used = false;
    for (int vk = 1; vk < 256; vk++) {
        if (vk == VK_PACKET) continue;
        bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        if (down && !was[vk]) used = true;
        was[vk] = down;
    }
    // Movement: the game's mouse counts, or the Windows pointer when the game does not hold it.
    static LONG acc;
    static DWORD accStart;
    LONG c = InterlockedExchange(&g_mouseCounts, 0);
    POINT p;
    if (GetCursorPos(&p)) {
        if (haveLast) c += labs(p.x - last.x) + labs(p.y - last.y);
        last = p;
        haveLast = true;
    }
    DWORD now = GetTickCount();
    if (now - accStart > 250) { acc = 0; accStart = now; }
    acc += c;
    if (acc > 24) { used = true; acc = 0; }               // not a nudge of the desk
    return used;
}

} // namespace

// The controller as the person holds it, also while the settings page keeps it from the game.
bool PadPeek(XINPUT_GAMEPAD* out) {
    *out = g_seen;
    return g_active != SRC_NONE || !cfgPad.any;
}
void PadSetVibration(bool on) { cfgPad.rumble = on; }
void PadSetPrompts(int style) {
    cfgPad.prompts = style >= PROMPTS_XBOX360 && style <= PROMPTS_PLAYSTATION ? style : -1;
    g_style = -2;
    UpdatePrompts();
}
int PadPromptStyle() { return g_style < 0 ? PROMPTS_XBOX : g_style; }

const XINPUT_GAMEPAD* PadLast() { return g_active != SRC_NONE ? &g_last : nullptr; }
int PadLastUsed() { return !g_padUsed && !g_kbmUsed ? -1 : (int)(g_padUsed - g_kbmUsed) > 0 ? 1 : 0; }
void PadMouseCounts(int dx, int dy) { InterlockedExchangeAdd(&g_mouseCounts, labs(dx) + labs(dy)); }

// Every frame, from the message pump.
void PadFrame(bool fg) {
    if (cfgPad.any) {
        UpdatePrompts();
        CheckList();
    }
    // The test harness runs the game in the background: the keyboard and mouse are someone else's.
    if (TestActive()) fg = Foreground() ? false : true;
    bool kbm = fg && (TestActive() ? TestKbmUsed() : KeyboardOrMouseUsed());
    bool pad = fg && g_active != SRC_NONE && Busy(g_last);
    DWORD now = GetTickCount();
    if (pad) g_padUsed = now;
    if (kbm) g_kbmUsed = now;
    if (!cfgPad.autoSwitch) return;
    auto ctl = Controls();
    if (!ctl || !fg) return;
    int mode = At<uint8_t>(ctl + 0x10) != 0;
    // The latest device wins; a gamepad still held (stick at an angle) does not undo a mouse move.
    if (mode && pad && (int)(g_padUsed - g_kbmUsed) > 0) {
        At<uint8_t>(ctl + 0x10) = 0;
        Log("[pad] gamepad controls");
    } else if (!mode && kbm && (int)(g_kbmUsed - g_padUsed) > 300) {
        At<uint8_t>(ctl + 0x10) = 1;
        Log("[pad] keyboard and mouse controls");
    }
}

static void* HookOrdinal(HMODULE mod, const char* dll, WORD ord, void* to) {
    auto b = (uint8_t*)mod;
    auto nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    auto imp = (IMAGE_IMPORT_DESCRIPTOR*)(b + nt->OptionalHeader.DataDirectory[1].VirtualAddress);
    for (; imp->Name; imp++) {
        if (_stricmp((char*)b + imp->Name, dll)) continue;
        auto names = (uintptr_t*)(b + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        auto iat = (uintptr_t*)(b + imp->FirstThunk);
        for (; *names; names++, iat++) {
            if (!(*names & 0x80000000) || (WORD)*names != ord) continue;
            void* old = (void*)*iat;
            WriteMem((uintptr_t)iat, &to, 4);
            Log("[iat] %s!#%u ok", dll, ord);
            return old;
        }
    }
    Log("[iat] %s!#%u not found", dll, ord);
    return nullptr;
}

static int IniChoice(const char* section, const char* key, const char* def, const char* const* names, int n, int fallback) {
    char b[64];
    GetPrivateProfileStringA(section, key, def, b, sizeof b, IniPath());
    for (char* s = b; *s; s++) if (*s == ';' || *s == ' ' || *s == '\t') { *s = 0; break; }
    for (int i = 0; i < n; i++) if (!_stricmp(b, names[i])) return i;
    if (b[0] >= '0' && b[0] <= '9') return atoi(b);
    Log("[ini] %s: unknown value \"%s\"", key, b);
    return fallback;
}

void PadInit() {
    cfgPad.any = IniInt("Controller", "AnyController", 1);
    static const char* const sony[] = { "0", "1", "auto" };
    cfgPad.sony = IniChoice("Controller", "PlayStation", "auto", sony, 3, 2);
    cfgPad.rumble = IniInt("Controller", "Vibration", 1);
    cfgPad.autoSwitch = IniInt("Controller", "AutoSwitch", 1);
    static const char* const prompts[] = { "xbox360", "xbox", "playstation", "auto" };
    int p = IniChoice("Controller", "ButtonPrompts", "auto", prompts, 4, 3);
    cfgPad.prompts = p >= 0 && p < 3 ? p : -1;
    InitializeCriticalSection(&g_hidList);
    for (auto& d : g_hid) {
        InitializeCriticalSection(&d.lock);
        d.wake = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    }
    HMODULE exe = GetModuleHandleA(nullptr);
    oGetState = (GetStateT)HookOrdinal(exe, "XINPUT1_3.dll", 2, (void*)hGetState);
    oSetState = (SetStateT)HookOrdinal(exe, "XINPUT1_3.dll", 3, (void*)hSetState);
    oGetCaps = (GetCapsT)HookOrdinal(exe, "XINPUT1_3.dll", 4, (void*)hGetCaps);
    if (cfgPad.any) oScan = (ScanT)Hook("controller list", 0x815640, "83 ec 10 57 8b f9 8b 87 a8 00 00 00", 6, (void*)hScan);
    if (cfgPad.any && cfgPad.sony) {
        if (HANDLE t = CreateThread(nullptr, 0, Scanner, nullptr, 0, nullptr)) CloseHandle(t);
    }
    Log("[pad] any controller %s, PlayStation controllers %s, vibration %s, automatic switching %s", cfgPad.any ? "on" : "off",
        cfgPad.sony == 2 ? "auto" : cfgPad.sony ? "on" : "off", cfgPad.rumble ? "on" : "off", cfgPad.autoSwitch ? "on" : "off");
}

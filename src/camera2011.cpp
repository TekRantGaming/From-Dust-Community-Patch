// Mouse camera for the 2011 gameplay DLL (Steam). That build has no mouse camera: the ground cursor
// pushes the camera once it is far from the centre, the centre stays within a radius of the cursor
// and glides to it when the cursor stops, and the pan keys move the cursor. With the screen-space
// cursor the camera would chase the pointer. These rules are switched off and the centre is moved
// here instead, as in the 2012 build: by the pan keys and by the pointer at the screen edges.
// Addresses in this file are those of the 2011 build.
#include "common.h"
#include <math.h>

bool g_cam2011;
bool CursorScreen(float* x, float* y);   // cursor.cpp: pointer on screen, 0..1, y down

static uintptr_t D11(uintptr_t va) { return g_dust + (va - 0x10000000); }

struct V3 { float x, y, z; };
static V3 Project(const V3& p) {
    V3 o = { 0, 0, 0 };
    ((void(__cdecl*)(int, const V3*, V3*))0x619440)(0, &p, &o);
    return o;
}
static V3 Unproject(float x, float y, float depth) {
    V3 in = { x, y, depth }, o = { 0, 0, 0 };
    ((void(__cdecl*)(int, const V3*, V3*))0x619410)(0, &in, &o);
    return o;
}
static float Surface(V3 p) { return ((float(__cdecl*)(V3*))D11(0x10142e30))(&p); }

static int g_edge, g_fastKey;
static float g_fast;
static const float kEdge = 0.05f;          // edge zone, part of the screen
static const float kSpeed = 0.5f;          // screen widths per second
static const float kField = 290.0f;        // playable area, +-units from the middle

// Pan keys, map+1a8 + i*18: forward, back, left, right.
static void Keys(uintptr_t ctl, float& vx, float& vy) {
    static const float dx[4] = { 0, 0, -1, 1 }, dy[4] = { 1, -1, 0, 0 };
    auto map = At<uintptr_t>(ctl), api = At<uintptr_t>(Dust(0x1019aec0));
    if (!map || !api) return;
    auto down = At<int(__cdecl*)(int)>(api + 0x920);
    for (int i = 0; i < 4; i++)
        if (down(At<int>(map + i * 0x18 + 0x1a8))) { vx += dx[i]; vy += dy[i]; }
}

static void Pan(uintptr_t cam, float dt) {
    auto g = Game();
    auto im = g ? At<uintptr_t>(g + 0x48) : 0;
    auto ctl = im ? At<uintptr_t>(im + 0x11c) : 0;
    if (!ctl || !(dt > 0 && dt < 0.25f)) return;
    // Keyboard and mouse with mouse movement, in play, no cinematic, as the 2011 push.
    if (!At<uint8_t>(ctl + 0x10) || !At<uint8_t>(ctl + 0x12)) return;
    auto flow = At<uintptr_t>(g + 0x74), scene = At<uintptr_t>(g + 0x64), view = At<uintptr_t>(g + 0x44);
    if (!flow || At<int>(flow + 4) != 7 || !scene || !view) return;
    auto player = At<uintptr_t>(scene + 0x3ac);
    if ((player && At<int>(player) >= 0) || At<float>(view + 0x1844) > 0) return;

    float vx = 0, vy = 0;
    if (Foreground()) {
        Keys(ctl, vx, vy);
        float x, y;
        if (g_edge && !At<int>(im + 0x34) && CursorScreen(&x, &y)) {
            if (x > 1 - kEdge) vx += 1;
            if (x < kEdge) vx -= 1;
            if (y < kEdge) vy += 1;
            if (y > 1 - kEdge) vy -= 1;
        }
    }
    if (vx == 0 && vy == 0) return;
    float len = sqrtf(vx * vx + vy * vy);
    if (len > 1) { vx /= len; vy /= len; }

    V3& c = At<V3>(cam + 0x28);
    // Ground directions of the screen: forward is the view direction, right its normal.
    V3 a = Unproject(0.5f, 0.5f, 1.0f), b = Unproject(0.5f, 0.5f, 101.0f);
    float fx = b.x - a.x, fy = b.y - a.y, fl = sqrtf(fx * fx + fy * fy);
    if (!(fl > 1e-4f)) return;
    fx /= fl; fy /= fl;
    float rx = fy, ry = -fx;
    V3 p0 = Project(c), p1 = Project({ c.x + rx, c.y + ry, c.z });
    if (!(p0.z > 0.1f)) return;
    if (p1.x < p0.x) { rx = -rx; ry = -ry; }
    // Screen width in world units at the centre's depth along the view ray (as Cast in cursor.cpp).
    float dx = (b.x - a.x) / 100, dy = (b.y - a.y) / 100, dz = (b.z - a.z) / 100;
    float dl2 = dx * dx + dy * dy + dz * dz;
    if (!(dl2 > 1e-8f)) return;
    float depth = 1 + ((c.x - a.x) * dx + (c.y - a.y) * dy + (c.z - a.z) * dz) / dl2;
    if (!(depth > 1)) return;
    V3 l = Unproject(0.0f, 0.5f, depth), r = Unproject(1.0f, 0.5f, depth);
    float w = sqrtf((r.x - l.x) * (r.x - l.x) + (r.y - l.y) * (r.y - l.y));
    if (!(w > 0.1f && w < 10000.0f)) return;
    float speed = w * kSpeed;
    if (g_fastKey && (GetAsyncKeyState(g_fastKey) & 0x8000)) speed *= g_fast;
    float step = speed * dt;
    float nx = c.x + (rx * vx + fx * vy) * step, ny = c.y + (ry * vx + fy * vy) * step;
    c.x = nx < -kField ? -kField : nx > kField ? kField : nx;
    c.y = ny < -kField ? -kField : ny > kField ? kField : ny;
    float k = 5 * dt;                      // height eases to the ground, as the 2012 pan
    c.z += (Surface(c) - c.z) * (k < 1 ? k : 1);
    g_panned = 1;
}

// For two seconds of play after a map starts (+40 counts them) the centre glides from +15c to the
// ground cursor, which the screen-space cursor keeps moving. Ends the glide at once instead: centre
// on the cursor and mark it done, as the game does at its end.
static void Arrive(uintptr_t cam) {
    if (!(At<float>(cam + 0x40) < 2.0f)) return;
    auto g = Game();
    auto im = g ? At<uintptr_t>(g + 0x48) : 0;
    auto ctl = im ? At<uintptr_t>(im + 0x11c) : 0;
    auto scene = g ? At<uintptr_t>(g + 0x64) : 0, view = g ? At<uintptr_t>(g + 0x44) : 0;
    auto cur = At<uintptr_t>(Dust(0x1018d5d0));
    if (!ctl || !scene || !view || !cur) return;
    // When the game would run it.
    if (!At<uint8_t>(ctl + 0x10) || !At<uint8_t>(ctl + 0x13) || At<uint8_t>(ctl + 0x14)) return;
    auto player = At<uintptr_t>(scene + 0x3ac);
    if ((player && At<int>(player) >= 0) || At<float>(view + 0x1844) > 0) return;
    V3 t = At<V3>(cur + 0x6d0);
    At<V3>(cam + 0x10) = t;
    At<V3>(cam + 0x28) = t;
    At<V3>(cam + 0x15c) = t;
    At<float>(cam + 0x16c) = 0;
    At<float>(cam + 0x40) = 2.0f;
    Log("[camera] arrival at %.1f %.1f", t.x, t.y);
}

typedef void(__fastcall* PanT)(uintptr_t, void*, float);
static PanT oPan;
static bool g_bad;
static void __fastcall hPan(uintptr_t cam, void* edx, float dt) {
    if (!g_bad) {
        if (DWORD seh_code = Guard([&] {
            Arrive(cam);
            Pan(cam, dt);
        })) {
            g_bad = true;
            Log("[camera] pan raised %08x, off", seh_code);
        }
    }
    oPan(cam, edx, dt);
}

void Camera2011DustLoaded() {
    g_cam2011 = false;
    if (!g_dust2011 || !IniInt("Mouse", "ScreenSpaceCursor", 1) || IniInt("Mouse", "EdgePushBack", 0)) return;
    g_edge = IniInt("Mouse", "EdgePan", 1);
    g_fastKey = 0;
    int key = 0;
    if (IniKeys("Mouse", "FastPanKey", "Ctrl", &key, 1)) g_fastKey = key;
    g_fast = IniFloat("Mouse", "FastPanSpeed", 2.0f);
    if (!(g_fast > 0)) g_fast = 1;
    static const struct { uintptr_t va; const char *expect, *bytes, *name; } p[] = {
        { 0x1011d521, "0f 86 91 02 00 00 a1", "90 e9", "push by the cursor" },
        { 0x1011d7c1, "76 5a f3 0f 10 44 24 3c", "eb", "radius around the cursor" },
        { 0x1011d82f, "74 74 8b 15", "eb", "keys pan with the cursor" },
        { 0x1011d962, "0f 85 58 01 00 00 f3 0f 10 96 6c 01", "90 e9", "glide to the cursor" },
        { 0x101171e5, "0f 84 54 01 00 00 f3 0f 10 05", "90 e9", "keys move the cursor" },
    };
    for (auto& x : p)
        if (!BytesMatch(D11(x.va), x.expect)) { Log("[camera] 2011 code differs at %08x, left alone", (unsigned)x.va); return; }
    if (!BytesMatch(D11(0x10142e30), "55 8b ec 83 e4 f0 83 ec 74")) { Log("[camera] 2011 surface differs, left alone"); return; }
    g_bad = false;
    oPan = (PanT)Hook("camera pan 2011", D11(0x1011cea0), "55 8b ec 83 e4 f0 83 ec 54 f3 0f 10 05", 6, (void*)hPan);
    if (!oPan) return;
    for (auto& x : p) KbmPatch(x.name, D11(x.va), x.expect, x.bytes);
    g_cam2011 = true;
    g_rotateInPlace = true;
    Log("[camera] 2011 mouse camera on");
}

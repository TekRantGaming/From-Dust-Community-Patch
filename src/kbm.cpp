// Patches that are only right for keyboard and mouse.
//
// The game has two control schemes, chosen by the "use keyboard and mouse" option (controls+10).
// Several of the mouse patches change code that both schemes share: on Steam the 2011 camera keeps its
// centre within a radius of the cursor and glides to it, which is how a gamepad moves the camera;
// the pull towards objects and the minimum cursor step are gamepad aids. Applied for good, they left
// the gamepad able to move the cursor but not the camera. Here such patches are registered once and
// written or restored whenever the scheme changes.
#include "common.h"

namespace {
struct Entry {
    const char* name;
    uintptr_t va;
    int n;
    uint8_t orig[16], patched[16];
};
Entry g_list[24];
int g_count;
int g_state = -1;                     // -1 unknown, 0 gamepad, 1 keyboard and mouse
}

static int Parse(const char* s, uint8_t* out, int max) {
    int n = 0;
    while (*s && n < max) {
        while (*s == ' ') s++;
        if (!*s) break;
        char h[3] = { s[0], s[1], 0 };
        out[n++] = (uint8_t)strtoul(h, nullptr, 16);
        s += 2;
    }
    return n;
}

uintptr_t Controls() {
    auto g = Game();
    auto im = g ? At<uintptr_t>(g + 0x48) : 0;
    return im ? At<uintptr_t>(im + 0x11c) : 0;
}

int KbmMode() {
    auto c = Controls();
    return c ? At<uint8_t>(c + 0x10) != 0 : -1;
}

void KbmReset() {
    g_count = 0;
    g_state = -1;
}

bool KbmPatch(const char* name, uintptr_t va, const char* expect, const char* bytes) {
    if (!va || !BytesMatch(va, expect)) { Log("[patch] %s at %08x: bytes differ, skipped", name, (unsigned)va); return false; }
    if (g_count == (int)(sizeof g_list / sizeof *g_list)) { Log("[kbm] too many patches, %s skipped", name); return false; }
    Entry& e = g_list[g_count];
    e.name = name;
    e.va = va;
    e.n = Parse(bytes, e.patched, sizeof e.patched);
    memcpy(e.orig, (void*)va, e.n);
    g_count++;
    // Until a frame shows the scheme, keep the keyboard and mouse patches on.
    bool ok = g_state == 0 || WriteMem(va, e.patched, e.n);
    Log("[patch] %s at %08x %s (keyboard and mouse only)", name, (unsigned)va, ok ? "ok" : "failed");
    return ok;
}

// Every frame: brings the patches in line with the current scheme.
void KbmSync() {
    int m = KbmMode();
    if (m < 0 || m == g_state) return;
    g_state = m;
    for (int i = 0; i < g_count; i++) WriteMem(g_list[i].va, m ? g_list[i].patched : g_list[i].orig, g_list[i].n);
    if (g_count) Log("[kbm] %s: %d patches %s", m ? "keyboard and mouse" : "gamepad", g_count, m ? "on" : "off");
}

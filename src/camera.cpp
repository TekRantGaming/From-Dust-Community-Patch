// Camera: field of view and how far the camera zooms out.
//
// The gameplay camera copies its settings from the camera manager every frame (dustai 10119740:
// manager, mode, out). Mode 1 is the camera you play with. Its copy holds, among others:
//   +30  height of the zoomed-in view (controller zoom)       +58  height of the zoomed-out view
//   +3c  distance of the zoomed-in view (mouse wheel zoom)    +c4  distance of the zoomed-out view
//                                                             +c0  highest the camera goes (wheel
//                                                                  zoomed out, global view)
//   +38  field of view, zoomed in (1.2)                       +bc, +d0  field of view of the far and
//                                                                      global views (1.5)
// The field of view is horizontal, in radians (the engine camera's focal at +b0, measured: a point
// tan(f/2) to the side lands on the screen's edge). So the original is 69 degrees across and 41 up
// and down at 16:9, and less up and down on wider screens. Each angle is scaled by the same factor
// in tan(f/2), so the views keep their proportions; nothing builds up, as the copy is made afresh
// each frame. Cutscenes set their own camera and are left alone.
#include "common.h"
#include <math.h>

static const float kOriginalFov = 1.2f;            // the zoomed-in view's, radians
static float g_zoomOut = 1.5f;                     // [Mouse] ZoomOut, kept there for older files
static int g_fovDeg;                               // 0: the game's
static bool g_wide = true;

typedef void(__fastcall* SettingsT)(uintptr_t, void*, int, uintptr_t);
static SettingsT oSettings;

// tan(f/2) factor: the chosen angle, and on screens wider than 16:9 the same height as at 16:9.
static float FovFactor() {
    float k = g_fovDeg ? tanf(g_fovDeg * 3.14159265f / 360) / tanf(kOriginalFov / 2) : 1;
    if (g_wide) {
        RECT rc = {};
        if (GetClientRect(At<HWND>(0x921500), &rc) && rc.right > 0 && rc.bottom > 0) {
            float a = (float)rc.right / rc.bottom;
            if (a > 16.0f / 9 + 0.01f) k *= a / (16.0f / 9);
        }
    }
    return k;
}

static void __fastcall hSettings(uintptr_t cm, void* edx, int mode, uintptr_t out) {
    oSettings(cm, edx, mode, out);
    if (mode != 1 || !out) return;
    static bool logged;
    if (!logged) Log("[camera] zoomed out: height %.0f, distance %.0f, ceiling %.0f; field of view %.2f", At<float>(out + 0x58), At<float>(out + 0xc4),
                     At<float>(out + 0xc0), At<float>(out + 0x38));
    logged = true;
    if (g_zoomOut > 0 && g_zoomOut != 1) {
        At<float>(out + 0xc4) *= g_zoomOut;
        At<float>(out + 0x58) *= g_zoomOut;
        At<float>(out + 0xc0) *= g_zoomOut;
    }
    float k = FovFactor();
    if (k != 1) {
        static const int fov[] = { 0x38, 0xbc, 0xd0 };
        for (int o : fov) {
            float& f = At<float>(out + o);
            if (f > 0.05f && f < 2.8f) f = fminf(2 * atanf(tanf(f / 2) * k), 2.6f);
        }
    }
}

static void Read() {
    g_zoomOut = IniFloat("Mouse", "ZoomOut", 1.5f);
    if (g_zoomOut < 1) g_zoomOut = 1;
    if (g_zoomOut > 3) g_zoomOut = 3;
    g_fovDeg = IniInt("Camera", "FieldOfView", 0);
    if (g_fovDeg && (g_fovDeg < 50 || g_fovDeg > 110)) g_fovDeg = 0;
    g_wide = IniInt("Camera", "WidescreenFov", 1) != 0;
}

void CameraInit() { Read(); }
void CameraReload() { Read(); }   // the settings page: takes effect next frame

void CameraDustLoaded() {
    oSettings = (SettingsT)Hook("camera settings", Dust(0x10119740), "8b 44 24 04 48 83 f8 03 77 38 ff 24 85", 8, (void*)hSettings);
    char fov[32] = "original";
    if (g_fovDeg) _snprintf(fov, sizeof fov - 1, "%d degrees across at 16:9", g_fovDeg);
    Log("[camera] zoom out x%.2f, field of view %s%s", g_zoomOut, fov, g_wide ? ", same height on wide screens" : "");
}

// Community Patch Settings: the page that "Community Patch Settings" in Help & Options opens (menu.cpp).
//
// Drawn by this DLL over the game's menu, in the style of the game's own settings pages: a title,
// tabs, a dark rounded panel with one row per setting (name on the left, value between arrows on the
// right), a line that explains the setting in focus, and Back, Defaults and Apply.
// It works with a controller, the keyboard and the mouse. While it is open the game receives a
// neutral controller, no keys and no mouse buttons, so the menu underneath does not move.
// Apply writes FromDust.CommunityPatch.ini; a few settings also apply at once, the others when the game
// next starts (the line in focus says which).
//
// The same overlay draws the on-screen keyboard (page 2): where the game asks for text ("Enter profile
// name") it has no way to type with a controller. menu.cpp tells when a text box is shown or hidden.
// While the controller is in use the keyboard opens at the bottom of the screen, under the game's own
// text box; letters reach the game as the window's WM_CHAR, as typed ones do, and Delete and Done as
// Backspace and Enter on the game's DirectInput keyboard, where its text box reads them. A key on the
// real keyboard closes it; B hides it and Y brings it back.
#include "common.h"
#include "update.h"
#include <d3d9.h>
#include <xinput.h>
#include <math.h>
#include <vector>

void FrameSetFps(int fps);

namespace {

// ---- the settings ------------------------------------------------------------------------------
enum Kind { K_BOOL, K_LIST, K_NUM, K_KEY, K_ACTION, K_PROGRESS };   // K_KEY: key names; hi = how many keys at most
// K_ACTION: a command (apply is called with its key); K_PROGRESS: the texture builder's progress. Neither is saved.
struct Opt { const char* value; const char* label; };
typedef void (*ApplyFn)(const char* value);

struct Item {
    int tab;
    Kind kind;
    const char *section, *key, *label, *help, *def;
    const Opt* opts;
    int nOpts;
    float lo, hi, step;
    const char *show, *store;          // number formats: on screen, in the file
    ApplyFn apply;                     // applies at once; null: when the game next starts
};

static void ApplyFps(const char* v) { int f = atoi(v); if (f >= 30) FrameSetFps(f); }
static void ApplyVibration(const char* v) { PadSetVibration(atoi(v) != 0); }
static void ApplyPrompts(const char* v) {
    PadSetPrompts(!_stricmp(v, "xbox360") ? PROMPTS_XBOX360 : !_stricmp(v, "xbox") ? PROMPTS_XBOX : !_stricmp(v, "playstation") ? PROMPTS_PLAYSTATION : -1);
}
static void ApplyCursorSize(const char* v) { PointerSetSize(atoi(v)); }
static void ApplyCamera(const char*) { CameraReload(); }
static void ApplyUpscale(const char*) { RenderReload(); }
static void ApplyTextures(const char*) { TexturesReload(); }
void Note(const char* s);
static DWORD g_deleteAsked;
static void TextureAction(const char* what) {
    TexStatus st;
    TexturesStatusGet(&st);
    bool busy = st.state == TEX_RUNNING || st.state == TEX_PAUSED || st.state == TEX_STOPPING;
    if (!strcmp(what, "Build")) {
        if (st.state == TEX_RUNNING) { TexturesPause(); Note("Paused. Resume goes on from here."); }
        else if (st.state == TEX_STOPPING) {}
        else {
            TexturesStart();
            Note(st.state == TEX_PAUSED ? "Resumed." : "Building. It goes on if you leave this page; the game may run slower until it is done.");
        }
    } else if (!strcmp(what, "Cancel")) {
        if (busy && st.state != TEX_STOPPING) { TexturesCancel(); Note("Cancelled. The textures built so far are kept: Start goes on from there."); }
        else Note("Nothing is being built.");
    } else if (!strcmp(what, "Delete")) {
        if (busy) { Note("Cancel the build first."); return; }
        if (!TexturesBuiltCount()) { Note("No textures are built."); return; }
        if (!g_deleteAsked || GetTickCount() - g_deleteAsked > 5000) {
            g_deleteAsked = GetTickCount() | 1;
            Note("Press again to delete the built textures. They can be built again at any time.");
            return;
        }
        g_deleteAsked = 0;
        char m[96];
        _snprintf(m, sizeof m - 1, "%d files deleted. Textures already shown stay until the game restarts.", TexturesDelete());
        m[sizeof m - 1] = 0;
        Note(m);
    }
}
static void ApplySkipKeys(const char*) {
    int k[8] = {};
    IniKeys("Cutscenes", "SkipKeys", "Space, Enter", k, 8);
    memcpy(cfg.skipKeys, k, sizeof k);
}

static const Opt kShadowDistance[] = { { "0", "Original" }, { "600", "600" }, { "900", "900" }, { "1200", "1200" }, { "1600", "1600" }, { "2000", "2000" } };
static const Opt kShadowResolution[] = { { "1", "Original" }, { "2", "Double" }, { "4", "Four times" } };
static const Opt kFps[] = { { "30", "30" }, { "60", "60" }, { "75", "75" }, { "90", "90" }, { "100", "100" }, { "120", "120" }, { "0", "The game's own limiter" } };
static const Opt kSony[] = { { "auto", "When no Xbox controller is connected" }, { "1", "Always" }, { "0", "Never" } };
static const Opt kPrompts[] = { { "auto", "Automatic" }, { "xbox", "Xbox Series" }, { "playstation", "PlayStation 5" }, { "xbox360", "Xbox 360 (original)" } };
static const Opt kSkipKeys[] = { { "Space, Enter", "" }, { "Space, Enter, Escape", "" }, { "Space", "" }, { "Enter", "" }, { "Escape", "" }, { "None", "" } };
static const Opt kFastKey[] = { { "Ctrl", "" }, { "Shift", "" }, { "Alt", "" }, { "Space", "" }, { "Tab", "" }, { "None", "" } };
static const Opt kToggleKey[] = { { "F2", "" }, { "F5", "" }, { "F6", "" }, { "F7", "" }, { "F8", "" }, { "F9", "" }, { "F12", "" }, { "Insert", "" }, { "Home", "" } };
#define KEYS(o, most) o, (int)(sizeof o / sizeof *o), 0, most, 0, nullptr, nullptr
static const Opt kFov[] = { { "0", "Original (69 degrees)" }, { "75", "75 degrees" }, { "80", "80 degrees" }, { "85", "85 degrees" }, { "90", "90 degrees" }, { "95", "95 degrees" }, { "100", "100 degrees" } };
static const Opt kUpscaler[] = { { "0", "Off" }, { "1", "AMD FSR 1" }, { "2", "NVIDIA NIS" } };
static const Opt kUpscaleMode[] = { { "0", "Native (100%, sharpening only)" }, { "1", "Quality (67%)" }, { "2", "Balanced (59%)" },
                                    { "3", "Performance (50%)" }, { "4", "Ultra performance (33%)" } };
static const Opt kBloom[] = { { "1", "Original" }, { "0.5", "Half" }, { "0", "Off" } };
static const Opt kOffline[] = { { "2", "Always" }, { "1", "When saved games work offline" }, { "0", "Never" } };
#define LIST(o) o, (int)(sizeof o / sizeof *o), 0, 0, 0, nullptr, nullptr
#define NUM(lo, hi, step, show, store) nullptr, 0, lo, hi, step, show, store
#define BOOL_ nullptr, 0, 0, 0, 0, nullptr, nullptr

static const char* const kTabs[] = { "Graphics", "Upscaling", "Textures", "Frame rate", "Controller", "Mouse", "Camera", "Cutscenes", "Extras" };
enum { TABS = 9 };

static const Item kItems[] = {
    { 0, K_BOOL, "Graphics", "Borderless", "Borderless full screen", "Full screen as a window without a frame: switching with Alt+Tab is instant.", "1", BOOL_ },
    { 0, K_BOOL, "Graphics", "BestModels", "Best models at any distance", "Trees, bushes, objects and villagers keep their best model at any distance.", "1", BOOL_ },
    { 0, K_LIST, "Graphics", "ShadowDistance", "Shadow distance", "How far sun shadows reach. The game uses 200 to 300; a whole map is about 1100 across.", "1200", LIST(kShadowDistance) },
    { 0, K_LIST, "Graphics", "ShadowResolution", "Shadow sharpness", "Resolution of sun shadows.", "4", LIST(kShadowResolution) },
    { 0, K_BOOL, "Graphics", "ShadowAllCasters", "Shadows from small objects", "Small and distant things cast shadows too.", "1", BOOL_ },
    { 0, K_BOOL, "Graphics", "ImprovedWater", "Improved water", "Smoother waves, finer ripples, reflections, sun glitter and crisper foam.", "1", BOOL_ },
    { 0, K_NUM, "Graphics", "WaterShimmerSpeed", "Calm water shimmer speed", "Speed of the shimmer on calm water: 1.00 is the original speed, 0.50 half.", "0.5", NUM(0.25f, 1.0f, 0.05f, "%.2f", "%.2f") },
    { 0, K_LIST, "Graphics", "Bloom", "Glow (bloom)", "The soft glow around bright parts of the picture. Half or Off gives a crisper picture.", "1", LIST(kBloom) },
    { 0, K_BOOL, "Graphics", "DepthOfField", "Depth of field blur", "The blur the game adds by distance. Off keeps the whole picture sharp.", "1", BOOL_ },
    { 0, K_BOOL, "Interface", "UnclampStage", "Full-size menus at 4K", "Menus and HUD at the right size above 2880 pixels wide or high. Without it they look tiny.", "1", BOOL_ },

    { 1, K_LIST, "Upscale", "Upscaler", "Upscaler", "Draws the 3D scene at a lower resolution and enlarges it before the menus and HUD, which stay sharp. FSR 1 and NIS have no anti-aliasing of their own, and the game has none to turn off.", "0", LIST(kUpscaler), ApplyUpscale },
    { 1, K_LIST, "Upscale", "Mode", "Resolution of the 3D scene", "Share of the screen's width and height the scene is drawn at. A new resolution needs a restart; the upscaler and sharpness change at once.", "1", LIST(kUpscaleMode), ApplyUpscale },
    { 1, K_NUM, "Upscale", "Sharpness", "Sharpness", "0 is none. FSR 1: 0.90 is AMD's usual amount, 1.00 the most. NIS: 0.50 is NVIDIA's default.", "0.5", NUM(0.0f, 1.0f, 0.05f, "%.2f", "%.2f"), ApplyUpscale },

    { 2, K_BOOL, "Textures", "Upscaled", "Upscaled textures", "Shows the textures built below, at twice the game's resolution. Applies to textures the game loads from now on: start a map after Apply.", "1", BOOL_, ApplyTextures },
    { 2, K_BOOL, "Textures", "Interface", "Menus and HUD too", "Also builds and shows sharper menus, HUD, fonts and icons.", "1", BOOL_, ApplyTextures },
    { 2, K_ACTION, "Textures", "Build", "Build upscaled textures", "Enlarges every texture of the game 2x: AI on your graphics card for colour and interface textures, smoothing for normal maps and masks. "
      "THIS CAN TAKE A LONG TIME and uses your graphics card and processor heavily: a few minutes on a fast graphics card, much longer on a slow one. "
      "Pause, resume or cancel at any time; what is built stays built. About 300 MB of disk space.", "", nullptr, 0, 0, 0, 0, nullptr, nullptr, TextureAction },
    { 2, K_PROGRESS, "Textures", "Progress", "Progress", "", "", nullptr, 0, 0, 0, 0, nullptr, nullptr, nullptr },
    { 2, K_ACTION, "Textures", "Cancel", "Cancel building", "Stops the build. Textures built so far are kept, and Start goes on from there.", "", nullptr, 0, 0, 0, 0, nullptr, nullptr, TextureAction },
    { 2, K_ACTION, "Textures", "Delete", "Built textures", "Deletes the built textures (the FromDust.CommunityPatch.textures folder next to the game). Press twice.", "", nullptr, 0, 0, 0, 0, nullptr, nullptr, TextureAction },

    { 3, K_LIST, "Frame", "TargetFps", "Frames per second", "Water and terrain keep their original speed at any rate. Above 60 needs a screen that fast (or V-Sync off). 30 to 120 apply at once.", "60", kFps, 7, 0, 0, 0, nullptr, nullptr, ApplyFps },
    { 3, K_BOOL, "Frame", "DeferSimulation", "Smoother simulation", "Work on water and terrain while waiting for the next frame. Makes the game smoother.", "1", BOOL_ },
    { 3, K_BOOL, "Frame", "RateFixes", "Effects at their original speed", "Keeps effects at their original speed above 30 frames per second. Leave this on.", "1", BOOL_ },

    { 4, K_BOOL, "Controller", "AnyController", "Any controller slot", "Use a controller in any of the four XInput slots; the one you last used is the one the game reads.", "1", BOOL_ },
    { 4, K_LIST, "Controller", "PlayStation", "Read PlayStation controllers", "DualShock 4, DualSense and DualSense Edge, by USB or Bluetooth, without Steam Input or DS4Windows.", "auto", LIST(kSony) },
    { 4, K_BOOL, "Controller", "Vibration", "Vibration", "Controller vibration, also for PlayStation controllers read directly.", "1", nullptr, 0, 0, 0, 0, nullptr, nullptr, ApplyVibration },
    { 4, K_BOOL, "Controller", "AutoSwitch", "Switch controls automatically", "Switch between controller and keyboard and mouse controls as soon as you use one or the other.", "1", BOOL_ },
    { 4, K_LIST, "Controller", "ButtonPrompts", "Button prompts", "Automatic shows PlayStation prompts for a PlayStation controller, otherwise Xbox.", "auto", kPrompts, 4, 0, 0, 0, nullptr, nullptr, ApplyPrompts },
    { 4, K_BOOL, "Controller", "OnScreenKeyboard", "On-screen keyboard", "A keyboard on the screen for the controller where the game asks for text, such as a profile name.", "1", BOOL_ },
    { 4, K_BOOL, "Controller", "PromptArtwork", "New button artwork", "Xbox Series or PlayStation 5 pictures in place of the game's Xbox 360 buttons.", "1", BOOL_ },

    { 5, K_BOOL, "Mouse", "NormalCursor", "Normal mouse pointer", "An ordinary pointer instead of the worm. Matter you carry is still shown.", "1", BOOL_ },
    { 5, K_NUM, "Mouse", "NormalCursorSize", "Pointer size", "Size of the pointer, in pixels on a screen 1080 pixels high.", "40", nullptr, 0, 16, 96, 4, "%.0f", "%.0f", ApplyCursorSize },
    { 5, K_BOOL, "Mouse", "ScreenSpaceCursor", "Pointer moves across the screen", "The mouse moves the pointer across the screen, as on the desktop. Off: across the ground.", "1", BOOL_ },
    { 5, K_NUM, "Mouse", "CursorSpeed", "Pointer speed", "On top of the sensitivity in the game's options.", "1.0", NUM(0.25f, 3.0f, 0.05f, "%.2f", "%.2f") },
    { 5, K_NUM, "Mouse", "CameraSpeed", "Camera rotation speed", "On top of the sensitivity in the game's options.", "1.0", NUM(0.25f, 3.0f, 0.05f, "%.2f", "%.2f") },
    { 5, K_KEY, "Mouse", "FastPanKey", "Fast camera key", "Hold this key to move the camera faster. None turns it off.", "Ctrl", KEYS(kFastKey, 1) },
    { 5, K_NUM, "Mouse", "FastPanSpeed", "Fast camera speed", "How much faster the camera moves while you hold the fast camera key.", "2.0", NUM(1.0f, 4.0f, 0.25f, "%.2f", "%.2f") },
    { 5, K_BOOL, "Mouse", "EdgePan", "Edge panning", "Move the camera when the pointer is at the edge of the screen.", "1", BOOL_ },
    { 5, K_BOOL, "Mouse", "EdgePushBack", "Push the pointer from the edge", "Push the pointer away from the edge while the camera moves, as in the original. Off needs Pointer moves across the screen.", "0", BOOL_ },
    { 5, K_BOOL, "Mouse", "HoldPointerWhilePanning", "Hold the pointer while panning", "The pointer stays where it is on screen while you move the camera with the keyboard (needs Pointer moves across the screen).", "1", BOOL_ },
    { 5, K_BOOL, "Mouse", "DirectResponse", "Direct pointer response", "Pointer movement without the game's smoothing and minimum step.", "1", BOOL_ },
    { 5, K_BOOL, "Mouse", "DirectCamera", "Direct camera rotation", "Camera rotation in any direction, at the same speed sideways and up or down.", "1", BOOL_ },
    { 5, K_BOOL, "Mouse", "RecenterWhileRotating", "Recenter while rotating", "The camera moves to the pointer while you rotate it, as in the original.", "0", BOOL_ },
    { 5, K_BOOL, "Mouse", "FollowPointerOffField", "Follow the pointer off the field", "The camera moves to the pointer when it is outside the playing field, as in the original.", "0", BOOL_ },
    { 5, K_BOOL, "Mouse", "SnapToObjects", "Snap to objects", "Pull the pointer towards objects, as for controllers.", "0", BOOL_ },
    { 5, K_BOOL, "Mouse", "IgnoreTerrainSlope", "Ignore terrain slope", "The pointer is not slowed by slopes, water or lava (when it moves across the ground).", "1", BOOL_ },
    { 5, K_BOOL, "Mouse", "SmoothEdgeScroll", "Smooth edge scrolling", "No jump when the pointer reaches the edge of the screen (with pushing from the edge).", "1", BOOL_ },
    { 5, K_BOOL, "Mouse", "BreathLag", "Worm follows with a delay", "With the worm as pointer: it follows the cursor with a delay.", "1", BOOL_ },
    { 5, K_BOOL, "Mouse", "BreathIdle", "Worm moves while still", "With the worm as pointer: it keeps moving while the mouse is still.", "1", BOOL_ },

    { 6, K_LIST, "Camera", "FieldOfView", "Field of view", "How wide the view is, across the screen at 16:9. The game's own is 69 degrees (41 up and down); the global view widens with it. Cutscenes keep theirs.", "0", LIST(kFov), ApplyCamera },
    { 6, K_BOOL, "Camera", "WidescreenFov", "Same view height on wide screens", "On screens wider than 16:9, such as ultrawide, see more at the sides instead of less at the top and bottom.", "1", BOOL_, ApplyCamera },
    { 6, K_NUM, "Mouse", "ZoomOut", "Zoom out", "How far the camera can zoom out with the mouse wheel or the right stick, and how high the global view goes: 1.0 is the original, 1.5 half as far again.", "1.5", NUM(1.0f, 3.0f, 0.1f, "%.1f", "%.1f"), ApplyCamera },

    { 7, K_KEY, "Cutscenes", "SkipKeys", "Skip keys", "Keys that skip videos and cutscenes.", "Space, Enter", kSkipKeys, 6, 0, 8, 0, nullptr, nullptr, ApplySkipKeys },
    { 7, K_BOOL, "Cutscenes", "SkipVideos", "Skip videos", "Skip keys and buttons work on videos.", "1", BOOL_ },
    { 7, K_BOOL, "Cutscenes", "SkipCinematics", "Skip cutscenes", "Skip keys and buttons work on cutscenes. Those the story depends on play at high speed instead.", "1", BOOL_ },
    { 7, K_BOOL, "Cutscenes", "SkipIntro", "Skip the logos at start", "Skip the logos when the game starts, without pressing anything (needs Skip videos).", "1", BOOL_ },
    { 7, K_BOOL, "Cutscenes", "AutoSkipCinematics", "Never play cutscenes", "Never play cutscenes made with the game's graphics.", "0", BOOL_ },
    { 7, K_BOOL, "Cutscenes", "SkipButtons", "Controller buttons skip", "A, B, Start and Back (Cross, Circle, Options and Create on PlayStation) also skip.", "1", BOOL_ },

    { 8, K_BOOL, "Sandbox", "Sandbox", "Sandbox mode", "Story and challenge maps without goals, with all powers: Play > Sandbox in the main menu, then a map. In a map the D-pad works the sandbox panel.", "1", BOOL_ },
    { 8, K_BOOL, "Sandbox", "DevSandbox", "Developers' world editor", "Press the world editor key (or Back on a controller) in a level to open the developers' editor.", "1", BOOL_ },
    { 8, K_KEY, "Sandbox", "ToggleKey", "World editor key", "The key that opens and closes the developers' world editor in a level.", "F2", KEYS(kToggleKey, 1) },
    { 8, K_BOOL, "Editor", "UnlockMaps", "Unlock all maps", "Every story map and challenge available in the menus. Your progress is not changed.", "0", BOOL_ },
    { 8, K_BOOL, "Editor", "EditorKeys", "World editing keys", "Number pad keys change the world at the cursor, on any map (experimental).", "0", BOOL_ },
    { 8, K_BOOL, "Editor", "RaiseLimits", "Raise limits", "Allow more of each with the world editing keys.", "1", BOOL_ },
    { 8, K_LIST, "General", "Offline", "Start without Ubisoft Connect", "Always: Ubisoft Connect is never needed. Saved games kept only in Ubisoft's cloud are not loaded: to get them, choose When saved games work offline and sign in once.", "2", LIST(kOffline) },
    { 8, K_BOOL, "General", "PerformanceCores", "Fast cores only", "On processors with fast and slow cores, use only the fast ones (if there are at least four).", "1", BOOL_ },
    { 8, K_BOOL, "General", "WorkerPriority", "Normal thread priority", "Run the simulation's threads at normal priority instead of below normal.", "1", BOOL_ },
    { 8, K_BOOL, "General", "UpdateCheck", "Check for updates", "At every start, ask GitHub whether a newer version of the patch is out, and offer to install it from the main menu. Nothing else is sent.", "1", BOOL_ },
    { 8, K_BOOL, "General", "Log", "Write a log", "Write FromDust.CommunityPatch.log next to the game.", "1", BOOL_ },
    { 8, K_BOOL, "General", "Diagnostics", "Diagnostics", "Add a summary to the log every ten seconds. F10 shows the pointer, F11 switches 30 and 60 FPS.", "0", BOOL_ },
    { 8, K_BOOL, "General", "HangDump", "Save a dump when the game hangs", "After 8 seconds without response. These files can contain your Windows user name.", "0", BOOL_ },
    { 8, K_BOOL, "Interface", "MoreFromTrg", "More from TRG Studios", "The main menu entry with TRG Studios' other game projects. Takes effect the next time the main menu loads.", "1", BOOL_ },
    { 8, K_BOOL, "Interface", "SettingsMenu", "This page in Help & Options", "Off removes Community Patch Settings from the menu. To bring it back, set SettingsMenu=1 in FromDust.CommunityPatch.ini.", "1", BOOL_ },
};
enum { ITEMS = sizeof kItems / sizeof *kItems, VAL = 96 };

// ---- state (main thread) -------------------------------------------------------------------------
enum { A_TABS, A_ROWS, A_BUTTONS };
enum { B_BACK, B_DEFAULTS, B_APPLY };
enum { VISIBLE = 13 };                              // rows in the panel

bool g_enabled, g_open, g_release;
int g_page;                                         // 0 Community Patch Settings, 1 More from TRG Studios, 2 keyboard, 4 update, 5 achievements
int g_pfocus, g_pcol;                               // the projects page: 0 featured, 1.. grid, then banner and Back; the grid column                  // release: blocking until everything is let go
DWORD g_closedAt;
char g_cur[ITEMS][VAL], g_saved[ITEMS][VAL];
int g_tab, g_area = A_ROWS, g_row, g_btn = B_APPLY, g_scroll;
bool g_confirm;                                     // "Save your changes?"
int g_confirmSel;                                   // 0 yes, 1 no
char g_note[120];
DWORD g_noteAt;
bool g_padHints;
POINT g_frozen;                                     // the game's pointer while the page is open
int g_wheel;
int g_keys[16], g_nKeys;                            // key presses from the window's messages (bit 16: a repeat)
int g_capture = -1;                                 // the key setting waiting for a key press
int g_captured;                                     // its key: repeats of it are not commands

// The view, for the presenting thread.
struct Row { char label[48], value[100]; bool changed, arrows; float progress; };   // progress: -1 none
struct View {
    int tab, area, row, btn, scroll, nRows, total;
    Row rows[VISIBLE];
    bool confirm, padHints;
    int confirmSel, prompts;
    int page, pfocus;                               // page 2 the keyboard (pfocus its key), 3 its hint
    int shift;                                      // the keyboard: 0, 1 the next letter, 2 all
    LONG artVersion;
    char help[600], note[120];
    UpdateStatus upd;                               // page 4
    uint32_t achMask;                               // page 5: the achievements unlocked
};
CRITICAL_SECTION g_cs;
View g_view;
volatile LONG g_viewVersion;
volatile LONG g_bbW, g_bbH;

int TabItems(int tab, int* idx) {
    int n = 0;
    for (int i = 0; i < ITEMS; i++) if (kItems[i].tab == tab) idx[n++] = i;
    return n;
}

void Read(int i, char* out) {
    const Item& it = kItems[i];
    if (it.kind >= K_ACTION) { *out = 0; return; }
    GetPrivateProfileStringA(it.section, it.key, it.def, out, VAL, IniPath());
    char* e = out + strlen(out);
    while (e > out && (e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
}

// Key names as the ini reads them (main.cpp Key()).
bool VkName(int vk, char* out, size_t n) {
    static const struct { int vk; const char* name; } names[] = {
        { VK_SPACE, "Space" }, { VK_RETURN, "Enter" }, { VK_ESCAPE, "Escape" }, { VK_TAB, "Tab" }, { VK_BACK, "Backspace" },
        { VK_SHIFT, "Shift" }, { VK_LSHIFT, "Shift" }, { VK_RSHIFT, "Shift" }, { VK_CONTROL, "Ctrl" }, { VK_LCONTROL, "Ctrl" },
        { VK_RCONTROL, "Ctrl" }, { VK_MENU, "Alt" }, { VK_LMENU, "Alt" }, { VK_RMENU, "Alt" }, { VK_INSERT, "Insert" },
        { VK_DELETE, "Delete" }, { VK_HOME, "Home" }, { VK_END, "End" }, { VK_PRIOR, "PageUp" }, { VK_NEXT, "PageDown" },
        { VK_UP, "Up" }, { VK_DOWN, "Down" }, { VK_LEFT, "Left" }, { VK_RIGHT, "Right" }, { VK_PAUSE, "Pause" },
        { VK_SCROLL, "ScrollLock" }, { VK_MBUTTON, "MouseMiddle" }, { VK_XBUTTON1, "Mouse4" }, { VK_XBUTTON2, "Mouse5" } };
    for (auto& k : names) if (k.vk == vk) { _snprintf(out, n, "%s", k.name); return true; }
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) { _snprintf(out, n, "%c", vk); return true; }
    if (vk >= VK_F1 && vk <= VK_F24) { _snprintf(out, n, "F%d", vk - VK_F1 + 1); return true; }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) { _snprintf(out, n, "Numpad%d", vk - VK_NUMPAD0); return true; }
    return false;
}

// "space,ENTER" and "Space, Enter" are the same keys.
void KeyNorm(const char* v, char* out, size_t n) {
    size_t o = 0;
    for (; *v && o + 1 < n; v++) if (*v != ' ' && *v != '\t') out[o++] = (char)tolower((unsigned char)*v);
    out[o] = 0;
    if (!o || !strcmp(out, "none")) _snprintf(out, n, "none");
}
bool KeySame(const char* a, const char* b) {
    char x[VAL], y[VAL];
    KeyNorm(a, x, sizeof x);
    KeyNorm(b, y, sizeof y);
    return !strcmp(x, y);
}

// The texture builder's rows.
void ShowBuild(const Item& it, char* out, size_t n, float* progress) {
    TexStatus st;
    TexturesStatusGet(&st);
    int built = TexturesBuiltCount();
    bool busy = st.state == TEX_RUNNING || st.state == TEX_PAUSED || st.state == TEX_STOPPING;
    if (!strcmp(it.key, "Build"))
        _snprintf(out, n, "%s", st.state == TEX_RUNNING ? "Pause" : st.state == TEX_PAUSED ? "Resume" : st.state == TEX_STOPPING ? "Stopping..."
                                : st.state == TEX_DONE ? "Done (start checks again)" : built ? "Start (goes on)" : "Start");
    else if (!strcmp(it.key, "Cancel")) _snprintf(out, n, "%s", busy && st.state != TEX_STOPPING ? "Cancel" : "-");
    else if (!strcmp(it.key, "Delete")) { if (built) _snprintf(out, n, "Delete %d", built); else _snprintf(out, n, "None"); }
    else {                                              // progress
        if (busy && st.total) {
            *progress = st.fraction;
            float gained = st.fraction - st.startFraction;
            DWORD ran = st.runStart ? GetTickCount() - st.runStart - st.pausedMs : 0;
            char eta[48] = "";
            if (st.state == TEX_PAUSED) _snprintf(eta, sizeof eta, ", paused");
            else if (gained > 0.02f && ran > 5000) {
                int left = (int)(ran / 1000.0 * (1 - st.fraction) / gained);
                if (left < 60) _snprintf(eta, sizeof eta, ", under a minute left");
                else _snprintf(eta, sizeof eta, ", about %d min left", (left + 59) / 60);
            }
            _snprintf(out, n, "%d%% done%s", (int)(st.fraction * 100), eta);
        } else if (busy) { *progress = 0; _snprintf(out, n, "Looking for the game's textures..."); }
        else if (st.state == TEX_DONE) { *progress = 1; _snprintf(out, n, "All %d built", st.done); }
        else if (st.state == TEX_FAILED) _snprintf(out, n, "Stopped: see below");
        else if (built) _snprintf(out, n, "%d built", built);
        else _snprintf(out, n, "Not built yet");
    }
    out[n - 1] = 0;
}

void Show(int i, const char* v, char* out, size_t n) {
    const Item& it = kItems[i];
    if (it.kind >= K_ACTION) { float p; ShowBuild(it, out, n, &p); return; }
    if (it.kind == K_KEY) {
        if (g_capture == i) _snprintf(out, n, "Press a key...");
        else _snprintf(out, n, "%s", *v ? v : "None");
        return;
    }
    if (it.kind == K_BOOL) { _snprintf(out, n, "%s", atoi(v) ? "On" : "Off"); return; }
    if (it.kind == K_LIST) {
        for (int k = 0; k < it.nOpts; k++)
            if (!_stricmp(v, it.opts[k].value)) { _snprintf(out, n, "%s", it.opts[k].label); return; }
        _snprintf(out, n, "%s", v);
        return;
    }
    _snprintf(out, n, it.show, atof(v));
    if (!strcmp(it.key, "NormalCursorSize")) strncat(out, " px", n - strlen(out) - 1);
}

void Step(int i, int dir) {
    const Item& it = kItems[i];
    char* v = g_cur[i];
    if (it.kind == K_ACTION) { if (it.apply) it.apply(it.key); return; }
    if (it.kind == K_PROGRESS) return;
    if (it.kind == K_BOOL) { strcpy(v, atoi(v) ? "0" : "1"); return; }
    if (it.kind == K_LIST || it.kind == K_KEY) {
        int k = -1;
        for (int j = 0; j < it.nOpts; j++)
            if (it.kind == K_KEY ? KeySame(v, it.opts[j].value) : !_stricmp(v, it.opts[j].value)) k = j;
        k = k < 0 ? 0 : (k + dir + it.nOpts) % it.nOpts;
        _snprintf(v, VAL, "%s", it.opts[k].value);
        return;
    }
    float x = (float)atof(v);
    x = it.lo + floorf((x - it.lo) / it.step + 0.5f) * it.step + dir * it.step;
    if (x < it.lo - 1e-4f) x = it.hi;                   // wraps, as the lists do
    else if (x > it.hi + 1e-4f) x = it.lo;
    _snprintf(v, VAL, it.store, x);
}

bool Same(int i) {
    if (kItems[i].kind >= K_ACTION) return true;
    if (kItems[i].kind == K_NUM) return fabs(atof(g_cur[i]) - atof(g_saved[i])) < 1e-4;
    if (kItems[i].kind == K_BOOL) return (atoi(g_cur[i]) != 0) == (atoi(g_saved[i]) != 0);
    if (kItems[i].kind == K_KEY) return KeySame(g_cur[i], g_saved[i]);
    return !_stricmp(g_cur[i], g_saved[i]);
}
bool Dirty() {
    for (int i = 0; i < ITEMS; i++) if (!Same(i)) return true;
    return false;
}

void Note(const char* s) {
    _snprintf(g_note, sizeof g_note - 1, "%s", s);
    g_noteAt = GetTickCount() | 1;
}

void Capture(int vk) {
    int i = g_capture;
    g_capture = -1;
    if (i < 0) return;
    g_captured = vk;
    char name[24];
    if (!VkName(vk, name, sizeof name)) { Note("That key cannot be used here."); return; }
    const Item& it = kItems[i];
    if (it.hi <= 1) { _snprintf(g_cur[i], VAL, "%s", name); return; }
    // A list: the key is added, or taken out if it is in it already.
    char list[VAL], out[VAL] = "";
    _snprintf(list, sizeof list, "%s", g_cur[i]);
    bool had = false;
    int count = 0;
    for (char* t = strtok(list, ", \t"); t; t = strtok(nullptr, ", \t")) {
        if (!_stricmp(t, "None")) continue;
        bool same = !_stricmp(t, name) || ((!_stricmp(t, "Esc") || !_stricmp(t, "Escape")) && !strcmp(name, "Escape"));
        if (same) { had = true; continue; }
        if (count++) strncat(out, ", ", sizeof out - strlen(out) - 1);
        strncat(out, t, sizeof out - strlen(out) - 1);
    }
    if (!had) {
        if (count >= (int)it.hi) { Note("There can be at most 8 skip keys."); return; }
        if (count) strncat(out, ", ", sizeof out - strlen(out) - 1);
        strncat(out, name, sizeof out - strlen(out) - 1);
    }
    _snprintf(g_cur[i], VAL, "%s", *out ? out : "None");
}

void PublishView(const View& v);
void PublishProjects() {
    View v = {};
    v.page = 1;
    v.pfocus = g_pfocus;
    v.artVersion = ProjectsArtVersion();
    v.padHints = g_padHints;
    v.prompts = PadPromptStyle();
    if (g_noteAt && GetTickCount() - g_noteAt < 5000) _snprintf(v.note, sizeof v.note - 1, "%s", g_note);
    PublishView(v);
}

void PublishKeyboard();
void PublishUpdate();
void PublishAch();
void Publish() {
    if (g_page == 5) { PublishAch(); return; }
    if (g_page == 1) { PublishProjects(); return; }
    if (g_page == 4) { PublishUpdate(); return; }
    if (g_page == 2) { PublishKeyboard(); return; }
    View v = {};
    int idx[ITEMS], n = TabItems(g_tab, idx);
    v.tab = g_tab; v.area = g_area; v.row = g_row; v.btn = g_btn; v.scroll = g_scroll; v.total = n;
    v.nRows = n - g_scroll < VISIBLE ? n - g_scroll : VISIBLE;
    for (int r = 0; r < v.nRows; r++) {
        int i = idx[g_scroll + r];
        _snprintf(v.rows[r].label, sizeof v.rows[r].label - 1, "%s", kItems[i].label);
        v.rows[r].progress = -1;
        if (kItems[i].kind >= K_ACTION) ShowBuild(kItems[i], v.rows[r].value, sizeof v.rows[r].value, &v.rows[r].progress);
        else Show(i, g_cur[i], v.rows[r].value, sizeof v.rows[r].value);
        v.rows[r].changed = !Same(i);
        v.rows[r].arrows = kItems[i].kind < K_ACTION;
    }
    v.confirm = g_confirm;
    v.confirmSel = g_confirmSel;
    v.padHints = g_padHints;
    v.prompts = PadPromptStyle();
    if (g_area == A_ROWS && g_row < n) {
        const Item& it = kItems[idx[g_row]];
        if (g_capture == idx[g_row])
            _snprintf(v.help, sizeof v.help - 1, "%s", it.hi > 1 ? "Press a key to add it, or a key in the list to take it out. Esc or B cancels."
                                                                 : "Press the key to use. Esc or B cancels.");
        else if (it.kind == K_PROGRESS) {
            TexStatus st;
            TexturesStatusGet(&st);
            if (st.state == TEX_FAILED) _snprintf(v.help, sizeof v.help - 1, "The build stopped: %s.", st.error);
            else if (st.state == TEX_RUNNING || st.state == TEX_PAUSED)
                _snprintf(v.help, sizeof v.help - 1, "Now: %s. %d of %d textures built; the small ones go first, so the bar shows the work, not the count.",
                          st.current[0] ? st.current : "starting", st.done, st.total);
            else _snprintf(v.help, sizeof v.help - 1, "%s", "Textures built so far. Cube and volume textures (a few animated effects) keep their size.");
        } else
            _snprintf(v.help, sizeof v.help - 1, "%s%s%s", it.help, it.kind == K_KEY ? "  Select it, then press a key; left and right give common choices." : "",
                      it.apply || it.kind >= K_ACTION ? "" : "  Takes effect the next time the game starts.");
    } else if (g_area == A_TABS) _snprintf(v.help, sizeof v.help - 1, "Choose a group of settings.");
    else {
        static const char* const h[] = { "Leave this page. Changes that were not applied are lost.", "Put the settings of this tab back to the patch's defaults.",
                                         "Save the settings to FromDust.CommunityPatch.ini." };
        _snprintf(v.help, sizeof v.help - 1, "%s", h[g_btn]);
    }
    if (g_noteAt && GetTickCount() - g_noteAt < 5000) _snprintf(v.note, sizeof v.note - 1, "%s", g_note);
    PublishView(v);
}

void PublishView(const View& v) {
    EnterCriticalSection(&g_cs);
    if (memcmp(&v, &g_view, sizeof v)) {
        g_view = v;
        g_viewVersion++;
    }
    LeaveCriticalSection(&g_cs);
}

// ---- actions ---------------------------------------------------------------------------------------
void Close() {
    g_open = false;
    g_confirm = false;
    g_release = true;
    g_closedAt = GetTickCount();
    Log("[settings] closed");
}

void Apply() {
    int restart = 0, saved = 0;
    for (int i = 0; i < ITEMS; i++) {
        if (Same(i)) continue;
        const Item& it = kItems[i];
        if (!WritePrivateProfileStringA(it.section, it.key, g_cur[i], IniPath())) { Log("[settings] could not write %s", it.key); continue; }
        Log("[settings] %s.%s = %s", it.section, it.key, g_cur[i]);
        if (it.apply) it.apply(g_cur[i]);
        else restart++;
        strcpy(g_saved[i], g_cur[i]);
        saved++;
    }
    WritePrivateProfileStringA(nullptr, nullptr, nullptr, IniPath());   // flush
    if (!saved) Note("Nothing to save.");
    else if (restart || RenderNeedsRestart()) Note("Saved. Restart the game for all changes to take effect.");
    else Note("Saved and applied.");
}

void Defaults() {
    int idx[ITEMS], n = TabItems(g_tab, idx);
    for (int k = 0; k < n; k++) strcpy(g_cur[idx[k]], kItems[idx[k]].def);
    char s[96];
    _snprintf(s, sizeof s - 1, "%s: defaults restored. Apply to save them.", kTabs[g_tab]);
    Note(s);
}

void Back() {
    if (g_page == 1) { Close(); return; }
    if (Dirty()) { g_confirm = true; g_confirmSel = 0; return; }
    Close();
}

void SetTab(int t) {
    g_tab = (t + TABS) % TABS;
    g_row = g_scroll = 0;
}

void Visible() {
    int idx[ITEMS], n = TabItems(g_tab, idx);
    if (g_row >= n) g_row = n - 1;
    if (g_row < 0) g_row = 0;
    if (g_row < g_scroll) g_scroll = g_row;
    if (g_row >= g_scroll + VISIBLE) g_scroll = g_row - VISIBLE + 1;
    int maxScroll = n > VISIBLE ? n - VISIBLE : 0;
    if (g_scroll > maxScroll) g_scroll = maxScroll;
    if (g_scroll < 0) g_scroll = 0;
}

enum Cmd { C_NONE, C_UP, C_DOWN, C_LEFT, C_RIGHT, C_OK, C_BACK, C_PREVTAB, C_NEXTTAB, C_APPLY, C_DEFAULTS };

// ---- the projects page ---------------------------------------------------------------------------
const char* const kFeaturedLine = "The Xbox 360 classic running natively on PC, with its online multiplayer restored";
const char* const kLauncherUrl = "https://github.com/TekRantGaming/trg-launcher";
enum { P_COLS = 8 };
int ProjCount() { int n; ProjectsList(&n); return n - 1; }      // in the grid
int PBanner() { return ProjCount() + 1; }
int PBack() { return ProjCount() + 2; }
int PRows() { return (ProjCount() + P_COLS - 1) / P_COLS; }

void ProjUrl(int f, char* out, size_t n) {
    int count;
    const ProjectInfo* p = ProjectsList(&count);
    if (f >= 0 && f < count) _snprintf(out, n - 1, "https://github.com/%s", p[f].repo);
    else if (f == PBanner()) _snprintf(out, n - 1, "%s", kLauncherUrl);
    else *out = 0;
    out[n - 1] = 0;
}

void ProjOk(int f) {
    if (f == PBack()) { Close(); return; }
    char url[160];
    ProjUrl(f, url, sizeof url);
    if (!*url) return;
    ProjectsOpenUrl(url);
    Note("Opened in your web browser.");
}

void ProjDo(Cmd c) {
    int n = ProjCount(), rows = PRows(), f = g_pfocus;
    switch (c) {
    case C_UP:
        if (f >= 1 && f <= n) f = (f - 1) / P_COLS == 0 ? 0 : f - P_COLS;
        else if (f == PBanner()) { int i = (rows - 1) * P_COLS + g_pcol; f = (i < n ? i : n - 1) + 1; }
        else if (f == PBack()) f = PBanner();
        break;
    case C_DOWN:
        if (f == 0) f = 1 + (g_pcol < n ? g_pcol : n - 1);
        else if (f >= 1 && f <= n) f = f + P_COLS <= n ? f + P_COLS : (f - 1) / P_COLS < rows - 1 ? n : PBanner();
        else if (f == PBanner()) f = PBack();
        break;
    case C_LEFT: if (f > 1 && f <= n) f--; break;
    case C_RIGHT: if (f >= 1 && f < n) f++; break;
    case C_OK: ProjOk(f); break;
    case C_BACK: Close(); break;
    default: break;
    }
    if (f >= 1 && f <= n) g_pcol = (f - 1) % P_COLS;
    g_pfocus = f;
}

// ---- the update page ---------------------------------------------------------------------------
// Offered once the main menu is up (SettingsFrame): Update now, Later, Skip this version; then the
// download's progress; then Restart the game.
int g_ufocus;
bool g_uShown;                                      // offered once a session

int UpdButtons(const UpdateStatus& u, const char** labels) {
    static const char* const avail[] = { "Update now", "Later", "Skip this version" }, *ready[] = { "Restart the game", "Later" },
                             *failed[] = { "Try again", "Close" };
    const char* const* l = u.state == UPD_AVAILABLE ? avail : u.state == UPD_READY ? ready : u.state == UPD_FAILED ? failed : nullptr;
    int n = u.state == UPD_AVAILABLE ? 3 : l ? 2 : 0;
    for (int i = 0; i < n; i++) labels[i] = l[i];
    return n;
}

void UpdPress(int b) {
    UpdateStatus u;
    UpdateStatusGet(&u);
    if (u.state == UPD_AVAILABLE) {
        if (b == 0) UpdateInstall();
        else { if (b == 2) UpdateSkip(); Close(); }
    } else if (u.state == UPD_READY) {
        if (b == 0) UpdateRestart();
        else Close();
    } else if (u.state == UPD_FAILED) {
        if (b == 0) UpdateInstall();
        else Close();
    }
    g_ufocus = 0;
}

void UpdDo(Cmd c) {
    UpdateStatus u;
    UpdateStatusGet(&u);
    const char* l[3];
    int n = UpdButtons(u, l);
    if (!n) return;                                 // downloading: nothing to choose
    if (g_ufocus >= n) g_ufocus = 0;
    if (c == C_LEFT || c == C_UP) g_ufocus = (g_ufocus + n - 1) % n;
    else if (c == C_RIGHT || c == C_DOWN) g_ufocus = (g_ufocus + 1) % n;
    else if (c == C_OK) UpdPress(g_ufocus);
    else if (c == C_BACK) UpdPress(1);              // Later, Close
}

void PublishUpdate() {
    View v = {};
    v.page = 4;
    v.pfocus = g_ufocus;
    UpdateStatusGet(&v.upd);
    v.upd.progress = (int)(v.upd.progress * 200) / 200.f;  // a new picture every half per cent, not every packet
    v.padHints = g_padHints;
    v.prompts = PadPromptStyle();
    PublishView(v);
}

// ---- the on-screen keyboard ---------------------------------------------------------------------
// 40 character keys in four rows of ten, then Shift, Space, Delete and Done, two, four, two and two
// keys wide.
enum { KB_CHARS = 40, KB_SHIFT = 40, KB_SPACE, KB_DELETE, KB_DONE, KB_KEYS };
const char* const kKbLo[4] = { "1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm,.-" };
const char* const kKbHi[4] = { "!@#$%&*()?", "QWERTYUIOP", "ASDFGHJKL\"", "ZXCVBNM;:_" };
const LPARAM kInjected = 0x0fdc0001;               // our WM_CHAR, let through to the game
enum { DIK_BACKSPACE = 0x0e, DIK_ENTER = 0x1c };

bool g_kbOn;                                        // [Controller] OnScreenKeyboard
volatile LONG g_boxEvent;                           // from the movies: 1 shown, 2 hidden
bool g_box;                                         // a text box is shown
bool g_kbDismissed;                                 // hidden by the player while this box is shown
bool g_hint;                                        // "Y: on-screen keyboard", while it is hidden
WORD g_hintPrev;
int g_kfocus, g_kcol, g_kshift;
bool g_kfresh = true;                               // the next opening starts over

void KbRowCol(int k, int* row, int* col, int* span) {
    if (k < KB_CHARS) { *row = k / 10; *col = k % 10; *span = 1; return; }
    static const int c[] = { 0, 2, 6, 8 }, w[] = { 2, 4, 2, 2 };
    *row = 4; *col = c[k - KB_SHIFT]; *span = w[k - KB_SHIFT];
}
int KbAt(int row, int col) {
    if (row < 4) return row * 10 + col;
    return col < 2 ? KB_SHIFT : col < 6 ? KB_SPACE : col < 8 ? KB_DELETE : KB_DONE;
}
char KbChar(int k, int shift) { return (shift ? kKbHi : kKbLo)[k / 10][k % 10]; }

// Backspace and Enter for the game's DirectInput keyboard: pressed for 70 ms, then let go for 70 ms.
// The main thread queues them; the thread that reads the keyboard plays them.
BYTE g_taps[16];
volatile LONG g_tapHead, g_tapTail;
BYTE g_tapKey;
int g_tapStage;                                     // 0 none, 1 down, 2 up
DWORD g_tapAt;
bool g_tapDownEvent, g_tapUpEvent;                  // for buffered reads
void* g_kbdDev;                                     // the game's keyboard device
bool g_tapLogged;

void Tap(BYTE dik) {
    if (g_tapHead - g_tapTail >= 16) return;
    g_taps[g_tapHead & 15] = dik;
    InterlockedIncrement(&g_tapHead);
}
void TapStep() {
    DWORD now = GetTickCount();
    if (g_tapStage == 0 && g_tapTail != g_tapHead) {
        g_tapKey = g_taps[g_tapTail & 15];
        InterlockedIncrement(&g_tapTail);
        g_tapStage = 1;
        g_tapAt = now;
        g_tapDownEvent = true;
    } else if (g_tapStage == 1 && now - g_tapAt >= 70) {
        g_tapStage = 2;
        g_tapAt = now;
        g_tapUpEvent = true;
    } else if (g_tapStage == 2 && now - g_tapAt >= 70) g_tapStage = 0;
}

void SendChar(char ch) {
    HWND w = At<HWND>(0x921500);
    if (w) PostMessageA(w, WM_CHAR, (BYTE)ch, kInjected);
}

void KbClose(bool release, const char* why) {
    g_open = false;
    g_release = release;
    g_closedAt = GetTickCount();
    g_kbDismissed = true;
    Log("[keyboard] closed (%s)", why);
}

void KbPress(int k) {
    if (k < KB_CHARS) {
        SendChar(KbChar(k, g_kshift));
        if (g_kshift == 1) g_kshift = 0;
    } else if (k == KB_SHIFT) g_kshift = (g_kshift + 1) % 3;
    else if (k == KB_SPACE) SendChar(' ');
    else if (k == KB_DELETE) Tap(DIK_BACKSPACE);
    else if (k == KB_DONE) {
        Tap(DIK_ENTER);
        KbClose(true, "done");
    }
}

void KbDo(Cmd c) {
    int row, col, span;
    KbRowCol(g_kfocus, &row, &col, &span);
    if (g_kfocus < KB_CHARS) g_kcol = col;
    else if (g_kcol < col || g_kcol >= col + span) g_kcol = col;
    switch (c) {
    case C_UP: g_kfocus = KbAt((row + 4) % 5, g_kcol); break;
    case C_DOWN: g_kfocus = KbAt((row + 1) % 5, g_kcol); break;
    case C_LEFT:
    case C_RIGHT: {
        int d = c == C_LEFT ? -1 : 1;
        int next = row < 4 ? KbAt(row, (col + d + 10) % 10) : KbAt(4, d < 0 ? (col + 10 - 1) % 10 : (col + span) % 10);
        g_kfocus = next;
        KbRowCol(next, &row, &col, &span);
        g_kcol = col;
        break;
    }
    case C_OK: KbPress(g_kfocus); break;
    case C_BACK: KbClose(true, "hidden"); break;
    default: break;
    }
}

void PublishKeyboard() {
    View v = {};
    v.page = 2;
    v.pfocus = g_kfocus;
    v.shift = g_kshift;
    v.padHints = g_padHints;
    v.prompts = PadPromptStyle();
    PublishView(v);
}
void PublishHint() {
    View v = {};
    v.page = 3;
    v.prompts = PadPromptStyle();
    PublishView(v);
}

// ---- the achievements page (page 5) ---------------------------------------------------------------
enum { A_COLS = 2 };
int g_afocus, g_acol;                               // 0.. the achievements, ACH_COUNT Back; the column
void PublishAch() {
    View v = {};
    v.page = 5;
    v.pfocus = g_afocus;
    v.artVersion = AchievementsIconVersion();           // redrawn when an icon arrives
    v.padHints = g_padHints;
    v.prompts = PadPromptStyle();
    v.achMask = AchievementsMask();
    PublishView(v);
}
void AchDo(Cmd c) {
    int f = g_afocus, rows = (ACH_COUNT + A_COLS - 1) / A_COLS;
    switch (c) {
    case C_UP:
        if (f == ACH_COUNT) f = (rows - 1) * A_COLS + g_acol;
        else if (f >= A_COLS) f -= A_COLS;
        break;
    case C_DOWN:
        if (f < ACH_COUNT) f = f + A_COLS < ACH_COUNT ? f + A_COLS : ACH_COUNT;
        break;
    case C_LEFT:
    case C_RIGHT:
        if (f < ACH_COUNT) f = f / A_COLS * A_COLS + (f % A_COLS + (c == C_RIGHT ? 1 : A_COLS - 1)) % A_COLS;
        break;
    case C_OK:
        if (f == ACH_COUNT) Close();
        break;
    case C_BACK: Close(); return;
    default: break;
    }
    g_afocus = f > ACH_COUNT ? ACH_COUNT : f;
    if (g_afocus < ACH_COUNT) g_acol = g_afocus % A_COLS;
}

void Do(Cmd c) {
    if (c == C_NONE) return;
    if (g_page == 5) { AchDo(c); return; }
    if (g_page == 1) { ProjDo(c); return; }
    if (g_page == 2) { KbDo(c); return; }
    if (g_page == 4) { UpdDo(c); return; }
    int idx[ITEMS], n = TabItems(g_tab, idx);
    if (g_capture >= 0) {                                // waiting for a key: B cancels, nothing else
        if (c == C_BACK) g_capture = -1;
        return;
    }
    if (g_confirm) {
        if (c == C_LEFT || c == C_RIGHT || c == C_UP || c == C_DOWN) g_confirmSel ^= 1;
        else if (c == C_BACK) g_confirm = false;
        else if (c == C_OK || c == C_APPLY) {
            if (g_confirmSel == 0) Apply();
            Close();
        }
        return;
    }
    switch (c) {
    case C_UP:
        if (g_area == A_ROWS) { if (g_row > 0) g_row--; else g_area = A_TABS; }
        else if (g_area == A_BUTTONS) { g_area = A_ROWS; g_row = n - 1; }
        else g_area = A_BUTTONS;
        break;
    case C_DOWN:
        if (g_area == A_ROWS) { if (g_row < n - 1) g_row++; else g_area = A_BUTTONS; }
        else if (g_area == A_TABS) { g_area = A_ROWS; g_row = 0; }
        else { g_area = A_TABS; }
        break;
    case C_LEFT:
    case C_RIGHT: {
        int d = c == C_LEFT ? -1 : 1;
        if (g_area == A_TABS) SetTab(g_tab + d);
        else if (g_area == A_ROWS && kItems[idx[g_row]].kind < K_ACTION) Step(idx[g_row], d);
        else g_btn = (g_btn + d + 3) % 3;
        break;
    }
    case C_OK:
        if (g_area == A_TABS) SetTab(g_tab + 1);
        else if (g_area == A_ROWS && kItems[idx[g_row]].kind == K_KEY) g_capture = idx[g_row];
        else if (g_area == A_ROWS) Step(idx[g_row], 1);
        else if (g_btn == B_BACK) Back();
        else if (g_btn == B_DEFAULTS) Defaults();
        else Apply();
        break;
    case C_BACK: Back(); break;
    case C_PREVTAB: SetTab(g_tab - 1); if (g_area == A_TABS) break; g_area = A_ROWS; break;
    case C_NEXTTAB: SetTab(g_tab + 1); if (g_area == A_TABS) break; g_area = A_ROWS; break;
    case C_APPLY: Apply(); break;
    case C_DEFAULTS: Defaults(); break;
    default: break;
    }
    Visible();
}

// ---- layout (shared by drawing and the mouse) ----------------------------------------------------
struct Layout {
    float s, cx, oy;
    void init(int w, int h) {
        s = h / 1080.0f;
        if (w / 1920.0f < s) s = w / 1920.0f;
        cx = w * 0.5f;
        oy = (h - 1080 * s) * 0.5f;
    }
    float X(float u) const { return cx + u * s; }
    float Y(float u) const { return oy + u * s; }
};
struct RectF { float x0, y0, x1, y1; bool in(float x, float y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; } };
const float kPanelTop = 212, kRowH = 46, kRowsTop = 228;
RectF TabRect(const Layout& l, int t) { float w = 1440.0f / TABS, x = -w * TABS / 2 + t * w; return { l.X(x), l.Y(146), l.X(x + w), l.Y(194) }; }
RectF RowRect(const Layout& l, int r) { float y = kRowsTop + r * kRowH; return { l.X(-720), l.Y(y), l.X(720), l.Y(y + kRowH) }; }
RectF BarRect(const Layout& l, int r) { float y = kRowsTop + r * kRowH + 4; return { l.X(10), l.Y(y), l.X(600), l.Y(y + 38) }; }
RectF ButtonRect(const Layout& l, int b) {
    float x = b == B_BACK ? -720 : b == B_DEFAULTS ? -120 : 480;
    return { l.X(x), l.Y(962), l.X(x + 240), l.Y(1016) };
}
// the projects page
RectF PFeatured(const Layout& l) { return { l.X(-720), l.Y(166), l.X(720), l.Y(406) }; }
RectF PFeaturedPic(const Layout& l) { return { l.X(-700), l.Y(186), l.X(-344), l.Y(386) }; }   // 16:9
RectF PTilePic(const Layout& l, int i) {
    const float gap = 16, w = (1440 - gap * (P_COLS - 1)) / P_COLS, h = w * 9 / 16;   // 16:9 tiles
    float x = -720 + (i % P_COLS) * (w + gap), y = 436 + (i / P_COLS) * 186.0f;
    return { l.X(x), l.Y(y), l.X(x + w), l.Y(y + h) };
}
RectF PTile(const Layout& l, int i) { RectF r = PTilePic(l, i); r.y1 += 80 * l.s; return r; }
// the achievements page: two columns of six cards
RectF ACard(const Layout& l, int i) {
    float x = i % A_COLS ? 20.f : -720.f, y = 196.f + (i / A_COLS) * 124.f;
    return { l.X(x), l.Y(y), l.X(x + 700), l.Y(y + 110) };
}
RectF PBannerRect(const Layout& l) { return { l.X(-720), l.Y(832), l.X(720), l.Y(914) }; }
RectF ConfirmButton(const Layout& l, int k) { float x = k == 0 ? -250 : 30; return { l.X(x), l.Y(588), l.X(x + 220), l.Y(640) }; }
// the update page
RectF UPanel(const Layout& l) { return { l.X(-600), l.Y(230), l.X(600), l.Y(850) }; }
RectF UButton(const Layout& l, int i, int n) {
    const float w = 330, gap = 30, x = -(n * w + (n - 1) * gap) / 2 + i * (w + gap);
    return { l.X(x), l.Y(752), l.X(x + w), l.Y(808) };
}
RectF UBar(const Layout& l) { return { l.X(-500), l.Y(680), l.X(500), l.Y(716) }; }
// the keyboard: at the bottom of the screen, under the game's text box
Layout KbLayout(int w, int h) { Layout l; l.init(w, h); l.oy = h - 1080 * l.s; return l; }
const float kKbTop = 664, kKbPitch = 74, kKbKeyH = 64, kKbColW = 108;
RectF KbPanel(const Layout& l) { return { l.X(-580), l.Y(640), l.X(580), l.Y(1068) }; }
RectF KbRect(const Layout& l, int k) {
    int row, col, span;
    KbRowCol(k, &row, &col, &span);
    float x = -540 + col * kKbColW, y = kKbTop + row * kKbPitch;
    return { l.X(x), l.Y(y), l.X(x + span * kKbColW - 10), l.Y(y + kKbKeyH) };
}

// ---- input -------------------------------------------------------------------------------------------
struct Repeat {
    bool was;
    DWORD next;
    bool step(bool down) {                              // press, then repeats while held
        DWORD now = GetTickCount();
        bool fire = false;
        if (down && !was) { fire = true; next = now + 380; }
        else if (down && (int)(now - next) >= 0) { fire = true; next = now + 85; }
        was = down;
        return fire;
    }
};
Repeat g_rep[4];                                        // up, down, left, right on the controller
Repeat g_repX;                                          // the keyboard's X: delete, repeating
WORD g_padPrev;
bool g_mousePrev, g_haveMouse;
POINT g_mouseLast;

bool Mouse(POINT* p, bool* down) {
    if (TestMouse(p, down)) return true;
    HWND w = At<HWND>(0x921500);
    if (!w || !Foreground() || !GetCursorPos(p) || !ScreenToClient(w, p)) return false;
    *down = (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
    return true;
}

void HandleMouse() {
    POINT p;
    bool down;
    if (!Mouse(&p, &down)) { g_mousePrev = false; return; }
    RECT rc;
    HWND w = At<HWND>(0x921500);
    int bw = g_bbW, bh = g_bbH;
    if (!w || !bw || !GetClientRect(w, &rc) || rc.right <= 0 || rc.bottom <= 0) return;
    float x = p.x * (float)bw / rc.right, y = p.y * (float)bh / rc.bottom;
    // The page covers the game's own pointer (and the game sees a held one): draw ours on top,
    // unless a controller is what is in use.
    if (PadLastUsed() != 1) PointerShow(p.x / (float)rc.right, p.y / (float)rc.bottom);
    Layout l;
    l.init(bw, bh);
    if (g_page == 2) l = KbLayout(bw, bh);
    bool moved = !g_haveMouse || p.x != g_mouseLast.x || p.y != g_mouseLast.y;
    bool click = down && !g_mousePrev;
    g_mouseLast = p;
    g_haveMouse = true;
    g_mousePrev = down;
    if (!moved && !click) return;
    if (click) g_padHints = false;
    if (g_page == 2) {                                  // the keyboard; a click elsewhere hides it
        for (int k = 0; k < KB_KEYS; k++)
            if (KbRect(l, k).in(x, y)) {
                g_kfocus = k;
                if (click) KbPress(k);
                return;
            }
        if (click && !KbPanel(l).in(x, y)) KbClose(true, "clicked outside");
        return;
    }
    if (g_page == 5) {
        int hit = -1;
        for (int i = 0; i < ACH_COUNT; i++) if (ACard(l, i).in(x, y)) hit = i;
        if (ButtonRect(l, B_BACK).in(x, y)) hit = ACH_COUNT;
        if (hit < 0) return;
        g_afocus = hit;
        if (hit < ACH_COUNT) g_acol = hit % A_COLS;
        if (click && hit == ACH_COUNT) Close();
        return;
    }
    if (g_page == 4) {
        UpdateStatus u;
        UpdateStatusGet(&u);
        const char* lb[3];
        int n = UpdButtons(u, lb);
        for (int b = 0; b < n; b++)
            if (UButton(l, b, n).in(x, y)) {
                g_ufocus = b;
                if (click) UpdPress(b);
            }
        return;
    }
    if (g_page == 1) {
        int n = ProjCount(), hit = -1;
        if (PFeatured(l).in(x, y)) hit = 0;
        for (int i = 0; i < n; i++) if (PTile(l, i).in(x, y)) hit = i + 1;
        if (PBannerRect(l).in(x, y)) hit = PBanner();
        if (ButtonRect(l, B_BACK).in(x, y)) hit = PBack();
        if (hit < 0) return;
        g_pfocus = hit;
        if (hit >= 1 && hit <= n) g_pcol = (hit - 1) % P_COLS;
        if (click) ProjOk(hit);
        return;
    }
    if (g_capture >= 0) {                               // waiting for a key: a click cancels
        if (click) g_capture = -1;
        return;
    }
    if (g_confirm) {
        for (int k = 0; k < 2; k++)
            if (ConfirmButton(l, k).in(x, y)) {
                g_confirmSel = k;
                if (click) Do(C_OK);
            }
        return;
    }
    int idx[ITEMS], n = TabItems(g_tab, idx);
    for (int t = 0; t < TABS; t++)
        if (TabRect(l, t).in(x, y)) {
            if (click) { SetTab(t); g_area = A_TABS; }
            return;
        }
    for (int r = 0; r < VISIBLE && g_scroll + r < n; r++)
        if (RowRect(l, r).in(x, y)) {
            g_area = A_ROWS;
            g_row = g_scroll + r;
            if (click) {
                RectF b = BarRect(l, r);
                int i = idx[g_row];
                float edge = 70 * l.s;                  // keys: the arrows step, the middle waits for a key
                if (kItems[i].kind == K_KEY && b.in(x, y) && x > b.x0 + edge && x < b.x1 - edge) g_capture = i;
                else Step(i, b.in(x, y) && x < (b.x0 + b.x1) / 2 ? -1 : 1);
            }
            return;
        }
    for (int b = 0; b < 3; b++)
        if (ButtonRect(l, b).in(x, y)) {
            g_area = A_BUTTONS;
            g_btn = b;
            if (click) Do(C_OK);
            return;
        }
}

void HandlePad() {
    XINPUT_GAMEPAD p;
    if (!PadPeek(&p)) memset(&p, 0, sizeof p);
    WORD b = p.wButtons, press = b & ~g_padPrev;
    g_padPrev = b;
    bool up = (b & XINPUT_GAMEPAD_DPAD_UP) || p.sThumbLY > 16000, dn = (b & XINPUT_GAMEPAD_DPAD_DOWN) || p.sThumbLY < -16000;
    bool lf = (b & XINPUT_GAMEPAD_DPAD_LEFT) || p.sThumbLX < -16000, rt = (b & XINPUT_GAMEPAD_DPAD_RIGHT) || p.sThumbLX > 16000;
    bool any = press || up || dn || lf || rt;
    if (any) g_padHints = true;
    if (g_page == 2) {                                  // A type, X delete, Y space, LB shift, Menu done, B hide
        if (g_rep[0].step(up)) Do(C_UP);
        if (g_rep[1].step(dn)) Do(C_DOWN);
        if (g_rep[2].step(lf)) Do(C_LEFT);
        if (g_rep[3].step(rt)) Do(C_RIGHT);
        if (press & XINPUT_GAMEPAD_A) Do(C_OK);
        if (g_open && g_repX.step((b & XINPUT_GAMEPAD_X) != 0)) KbPress(KB_DELETE);
        if (g_open && (press & XINPUT_GAMEPAD_Y)) KbPress(KB_SPACE);
        if (g_open && (press & XINPUT_GAMEPAD_LEFT_SHOULDER)) KbPress(KB_SHIFT);
        if (g_open && (press & XINPUT_GAMEPAD_START)) KbPress(KB_DONE);
        if (g_open && (press & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_BACK))) Do(C_BACK);
        return;
    }
    if (g_rep[0].step(up)) Do(C_UP);
    if (g_rep[1].step(dn)) Do(C_DOWN);
    if (g_rep[2].step(lf)) Do(C_LEFT);
    if (g_rep[3].step(rt)) Do(C_RIGHT);
    if (press & XINPUT_GAMEPAD_A) Do(C_OK);
    if (press & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_BACK)) Do(C_BACK);
    if (press & XINPUT_GAMEPAD_LEFT_SHOULDER) Do(C_PREVTAB);
    if (press & XINPUT_GAMEPAD_RIGHT_SHOULDER) Do(C_NEXTTAB);
    if (press & XINPUT_GAMEPAD_START) Do(C_APPLY);
    if (press & XINPUT_GAMEPAD_Y) Do(C_DEFAULTS);
}

void HandleKey(int key) {
    int vk = key & 0xffff;
    bool repeat = (key >> 16) != 0;
    g_padHints = false;
    if (g_capture >= 0) {
        if (repeat) return;
        if (vk == VK_ESCAPE) g_capture = -1;
        else Capture(vk);
        return;
    }
    if (repeat && vk == g_captured) return;             // the key just chosen, still held
    if (!repeat) g_captured = 0;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    switch (vk) {
    case VK_UP: Do(C_UP); break;
    case VK_DOWN: Do(C_DOWN); break;
    case VK_LEFT: Do(C_LEFT); break;
    case VK_RIGHT: Do(C_RIGHT); break;
    case VK_RETURN: case VK_SPACE: Do(C_OK); break;
    case VK_ESCAPE: case VK_BACK: Do(C_BACK); break;
    case VK_TAB: Do(shift ? C_PREVTAB : C_NEXTTAB); break;
    case VK_PRIOR: Do(C_PREVTAB); break;
    case VK_NEXT: Do(C_NEXTTAB); break;
    case VK_HOME: if (g_area == A_ROWS) { g_row = 0; Visible(); } break;
    case VK_END: if (g_area == A_ROWS) { g_row = ITEMS; Visible(); } break;
    }
}

bool AnythingHeld() {
    XINPUT_GAMEPAD p;
    if (PadPeek(&p) && (p.wButtons || abs(p.sThumbLX) > 16000 || abs(p.sThumbLY) > 16000)) return true;
    static const int keys[] = { VK_ESCAPE, VK_RETURN, VK_SPACE, VK_BACK, VK_LBUTTON, VK_RBUTTON, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT };
    if (Foreground()) for (int k : keys) if (GetAsyncKeyState(k) & 0x8000) return true;
    return false;
}

// ---- the game's input while the page is open -----------------------------------------------------
typedef BOOL(WINAPI* CursorPosT)(LPPOINT);
CursorPosT oCursorPos;
BOOL WINAPI hCursorPos(LPPOINT p) {
    if (p && SettingsBlocking()) { *p = g_frozen; return TRUE; }
    return oCursorPos(p);
}

typedef HRESULT(WINAPI* DIStateT)(void*, DWORD, void*);
typedef HRESULT(WINAPI* DIDataT)(void*, DWORD, void*, DWORD*, DWORD);
DIStateT oDIState;
DIDataT oDIData;
// While the keyboard is shown the game keeps the real keyboard (a key closes ours); Backspace and Enter
// from ours are added to what it reads.
bool KbShown() { return g_open && g_page == 2; }
HRESULT WINAPI hDIState(void* self, DWORD cb, void* data) {
    HRESULT r = oDIState(self, cb, data);
    if (SUCCEEDED(r) && data) {
        bool kb = g_kbdDev ? self == g_kbdDev : cb == 256;
        if (SettingsBlocking() && !(kb && KbShown())) memset(data, 0, cb);
        if (kb && cb >= 256) {
            TapStep();
            if (g_tapStage == 1) {
                ((BYTE*)data)[g_tapKey] = 0x80;
                if (!g_tapLogged) { g_tapLogged = true; Log("[keyboard] keys reach the game through its keyboard state"); }
            }
        }
    }
    return r;
}
HRESULT WINAPI hDIData(void* self, DWORD cbObj, void* buf, DWORD* inOut, DWORD flags) {
    DWORD room = inOut ? *inOut : 0;
    HRESULT r = oDIData(self, cbObj, buf, inOut, flags);
    if (SUCCEEDED(r) && inOut) {
        bool kb = g_kbdDev && self == g_kbdDev;
        if (SettingsBlocking() && !(kb && KbShown())) *inOut = 0;
        if (kb && buf && !(flags & 1) && cbObj >= 16) {          // not DIGDD_PEEK
            TapStep();
            static DWORD seq = 0x40000000;
            for (int e = 0; e < 2; e++) {
                bool& pending = e == 0 ? g_tapDownEvent : g_tapUpEvent;
                if (!pending || *inOut >= room) continue;
                pending = false;
                DWORD* o = (DWORD*)((uint8_t*)buf + (size_t)*inOut * cbObj);
                memset(o, 0, cbObj);
                o[0] = g_tapKey;
                o[1] = e == 0 ? 0x80 : 0;
                o[2] = GetTickCount();
                o[3] = seq++;
                (*inOut)++;
                if (!g_tapLogged) { g_tapLogged = true; Log("[keyboard] keys reach the game through its keyboard buffer"); }
            }
        }
    }
    return r;
}
typedef HRESULT(WINAPI* CreateDevT)(void*, REFGUID, void**, void*);
CreateDevT oCreateDev;
const GUID kSysKeyboard = { 0x6F1D2B61, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
HRESULT WINAPI hCreateDev(void* di, REFGUID g, void** dev, void* outer) {
    HRESULT r = oCreateDev(di, g, dev, outer);
    if (SUCCEEDED(r) && dev && *dev && !memcmp(&g, &kSysKeyboard, sizeof g)) {
        g_kbdDev = *dev;
        Log("[keyboard] the game's keyboard device");
    }
    return r;
}

// ---- drawing ----------------------------------------------------------------------------------------
struct Canvas {
    uint32_t* px;
    int w, h;
    static uint32_t Pm(int r, int g, int b, float a) {   // premultiplied
        int A = (int)(a * 255 + 0.5f);
        return (uint32_t)A << 24 | (uint32_t)(r * A / 255) << 16 | (uint32_t)(g * A / 255) << 8 | (uint32_t)(b * A / 255);
    }
    static uint32_t Over(uint32_t s, uint32_t d, int cov) {   // cov 0..256
        if (cov <= 0) return d;
        uint32_t sa = (s >> 24) * cov >> 8, inv = 255 - sa;
        uint32_t r = (((s >> 16) & 255) * cov >> 8) + (((d >> 16) & 255) * inv + 127) / 255;
        uint32_t g = (((s >> 8) & 255) * cov >> 8) + (((d >> 8) & 255) * inv + 127) / 255;
        uint32_t b = ((s & 255) * cov >> 8) + ((d & 255) * inv + 127) / 255;
        uint32_t a = sa + ((d >> 24) * inv + 127) / 255;
        return (a > 255 ? 255 : a) << 24 | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
    }
    void Fill(uint32_t c) { for (int i = 0; i < w * h; i++) px[i] = c; }
    void RoundRect(RectF r, float rad, uint32_t c) {
        int x0 = (int)floorf(r.x0), x1 = (int)ceilf(r.x1), y0 = (int)floorf(r.y0), y1 = (int)ceilf(r.y1);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
        for (int y = y0; y < y1; y++) {
            float fy = y + 0.5f, dy = fy < r.y0 + rad ? r.y0 + rad - fy : fy > r.y1 - rad ? fy - (r.y1 - rad) : 0;
            float ey = fminf(fminf(fy - r.y0 + 0.5f, r.y1 - fy + 0.5f), 1.f);
            for (int x = x0; x < x1; x++) {
                float fx = x + 0.5f, dx = fx < r.x0 + rad ? r.x0 + rad - fx : fx > r.x1 - rad ? fx - (r.x1 - rad) : 0;
                float cov = fminf(fminf(fx - r.x0 + 0.5f, r.x1 - fx + 0.5f), 1.f) * ey;
                if (dx > 0 && dy > 0) cov = fminf(cov, rad + 0.5f - sqrtf(dx * dx + dy * dy));
                if (cov > 0) px[y * w + x] = Over(c, px[y * w + x], (int)(fminf(cov, 1.f) * 256));
            }
        }
    }
    // A picture filling r (cropped to its shape), bilinear, with rounded corners. s: premultiplied BGRA.
    void Image(RectF r, const uint32_t* s, int sw, int sh, float rad) {
        float rw = r.x1 - r.x0, rh = r.y1 - r.y0;
        if (rw <= 0 || rh <= 0 || sw < 1 || sh < 1) return;
        float ratio = (rw / rh) / ((float)sw / sh);
        bool contain = ratio > 1.3f || ratio < 1 / 1.3f;      // far from the frame's shape: shown whole
        if (contain) RoundRect(r, rad, Pm(12, 13, 16, 1));
        float k = contain ? fminf(rw / sw, rh / sh) : fmaxf(rw / sw, rh / sh), ox = (sw - rw / k) * 0.5f, oy = (sh - rh / k) * 0.5f;
        int x0 = (int)floorf(r.x0), x1 = (int)ceilf(r.x1), y0 = (int)floorf(r.y0), y1 = (int)ceilf(r.y1);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
        for (int y = y0; y < y1; y++) {
            float fy = y + 0.5f, dy = fy < r.y0 + rad ? r.y0 + rad - fy : fy > r.y1 - rad ? fy - (r.y1 - rad) : 0;
            float ey = fminf(fminf(fy - r.y0 + 0.5f, r.y1 - fy + 0.5f), 1.f);
            float v = (fy - r.y0) / k + oy - 0.5f;
            int v0 = (int)floorf(v);
            float fv = v - v0;
            int va = v0 < 0 ? 0 : v0 >= sh ? sh - 1 : v0, vb = v0 + 1 < 0 ? 0 : v0 + 1 >= sh ? sh - 1 : v0 + 1;
            for (int x = x0; x < x1; x++) {
                float fx = x + 0.5f, dx = fx < r.x0 + rad ? r.x0 + rad - fx : fx > r.x1 - rad ? fx - (r.x1 - rad) : 0;
                float cov = fminf(fminf(fx - r.x0 + 0.5f, r.x1 - fx + 0.5f), 1.f) * ey;
                if (dx > 0 && dy > 0) cov = fminf(cov, rad + 0.5f - sqrtf(dx * dx + dy * dy));
                if (cov <= 0) continue;
                float u = (fx - r.x0) / k + ox - 0.5f;
                if (contain && (u < -0.5f || u > sw - 0.5f || v < -0.5f || v > sh - 0.5f)) continue;
                int u0 = (int)floorf(u);
                float fu = u - u0;
                int ua = u0 < 0 ? 0 : u0 >= sw ? sw - 1 : u0, ub = u0 + 1 < 0 ? 0 : u0 + 1 >= sw ? sw - 1 : u0 + 1;
                uint32_t p00 = s[va * sw + ua], p01 = s[va * sw + ub], p10 = s[vb * sw + ua], p11 = s[vb * sw + ub], c = 0;
                for (int sh_ = 0; sh_ < 32; sh_ += 8) {
                    float a = ((p00 >> sh_) & 255) * (1 - fu) + ((p01 >> sh_) & 255) * fu;
                    float b = ((p10 >> sh_) & 255) * (1 - fu) + ((p11 >> sh_) & 255) * fu;
                    int q = (int)(a * (1 - fv) + b * fv + 0.5f);
                    c |= (uint32_t)(q > 255 ? 255 : q) << sh_;
                }
                px[y * w + x] = Over(c, px[y * w + x], (int)(fminf(cov, 1.f) * 256));
            }
        }
    }
    void Triangle(float ax, float ay, float bx, float by, float cx, float cy, uint32_t c) {
        int x0 = (int)floorf(fminf(ax, fminf(bx, cx))), x1 = (int)ceilf(fmaxf(ax, fmaxf(bx, cx)));
        int y0 = (int)floorf(fminf(ay, fminf(by, cy))), y1 = (int)ceilf(fmaxf(ay, fmaxf(by, cy)));
        auto edge = [](float px_, float py, float x0_, float y0_, float x1_, float y1_) { return (x1_ - x0_) * (py - y0_) - (y1_ - y0_) * (px_ - x0_); };
        float area = edge(cx, cy, ax, ay, bx, by);
        for (int y = y0 < 0 ? 0 : y0; y < y1 && y < h; y++)
            for (int x = x0 < 0 ? 0 : x0; x < x1 && x < w; x++) {
                int in = 0;
                for (int sy = 0; sy < 4; sy++)
                    for (int sx = 0; sx < 4; sx++) {
                        float qx = x + (sx + 0.5f) / 4, qy = y + (sy + 0.5f) / 4;
                        float e0 = edge(qx, qy, ax, ay, bx, by), e1 = edge(qx, qy, bx, by, cx, cy), e2 = edge(qx, qy, cx, cy, ax, ay);
                        if (area > 0 ? (e0 >= 0 && e1 >= 0 && e2 >= 0) : (e0 <= 0 && e1 <= 0 && e2 <= 0)) in++;
                    }
                if (in) px[y * w + x] = Over(c, px[y * w + x], in * 16);
            }
    }
};

wchar_t g_face[32] = L"Segoe UI";
bool g_bahnschrift;
int CALLBACK FontFound(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) { *(bool*)p = true; return 0; }
void ChooseFont() {
    // Under Wine (Linux, Proton) the Windows faces are drawn with a serif stand-in; its Arial is a sans.
    if (GetProcAddress(GetModuleHandleA("ntdll.dll"), "wine_get_version")) { wcscpy(g_face, L"Arial"); return; }
    HDC dc = GetDC(nullptr);
    LOGFONTW lf = {};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy(lf.lfFaceName, L"Bahnschrift");
    bool found = false;
    EnumFontFamiliesExW(dc, &lf, FontFound, (LPARAM)&found, 0);
    ReleaseDC(nullptr, dc);
    if (found) wcscpy(g_face, L"Bahnschrift");
    g_bahnschrift = found;
}

// Text through GDI: drawn white on black, then laid on the canvas in its colour.
// align: 0 left, 1 centre, 2 right of x; y is the middle of the first line. wrap: width, or 0.
float TextWidth(const char* s, float size, int weight);
void Text(Canvas& cv, const char* s, float x, float y, float size, int weight, uint32_t color, int align, float wrap = 0) {
    if (!s || !*s) return;
    wchar_t ws[256];
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, ws, 256);
    if (n <= 1) return;
    n--;
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT f = CreateFontW(-(int)(size + 0.5f), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, 0, g_face);
    auto of = SelectObject(dc, f);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    RECT rc = { 0, 0, wrap > 0 ? (LONG)wrap : 8192, 0 };
    UINT fmt = DT_NOPREFIX | (wrap > 0 ? DT_WORDBREAK : DT_SINGLELINE) | (align == 1 ? DT_CENTER : align == 2 ? DT_RIGHT : DT_LEFT);
    DrawTextW(dc, ws, n, &rc, fmt | DT_CALCRECT);
    int tw = rc.right + 4 + (int)(size * 0.3f), th = rc.bottom + 2;   // room for overhangs the measure leaves out
    if (wrap > 0) tw = (int)wrap + 4;
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = tw;
    bi.bmiHeader.biHeight = -th;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits) {
        auto ob = SelectObject(dc, bmp);
        memset(bits, 0, (size_t)tw * th * 4);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        RECT dr = { 2, 0, tw - 2, th };
        if (wrap <= 0) dr.right = tw - 2;
        DrawTextW(dc, ws, n, &dr, fmt);
        GdiFlush();
        int left = (int)(align == 1 ? x - tw / 2.f : align == 2 ? x - tw + 2 : x - 2);
        int top = (int)(y - tm.tmHeight / 2.f + 0.5f);
        for (int j = 0; j < th; j++) {
            int yy = top + j;
            if (yy < 0 || yy >= cv.h) continue;
            const uint32_t* src = (const uint32_t*)bits + j * tw;
            for (int i = 0; i < tw; i++) {
                int xx = left + i;
                if (xx < 0 || xx >= cv.w) continue;
                int cov = (src[i] >> 8) & 255;
                if (cov) cv.px[yy * cv.w + xx] = Canvas::Over(color, cv.px[yy * cv.w + xx], cov + (cov >> 7));
            }
        }
        SelectObject(dc, ob);
    }
    if (bmp) DeleteObject(bmp);
    SelectObject(dc, of);
    DeleteObject(f);
    DeleteDC(dc);
}

void Arrow(Canvas& cv, float x, float y, float size, int dir, uint32_t c) {
    float hx = size * 0.55f, hy = size;
    if (dir < 0) cv.Triangle(x - hx, y, x + hx, y - hy, x + hx, y + hy, c);
    else cv.Triangle(x + hx, y, x - hx, y - hy, x - hx, y + hy, c);
}

void Button(Canvas& cv, const Layout& l, RectF r, const char* label, bool focus) {
    cv.RoundRect(r, 12 * l.s, focus ? Canvas::Pm(255, 255, 255, 0.85f) : Canvas::Pm(70, 70, 72, 0.55f));
    RectF in = { r.x0 + 2 * l.s, r.y0 + 2 * l.s, r.x1 - 2 * l.s, r.y1 - 2 * l.s };
    cv.RoundRect(in, 10 * l.s, focus ? Canvas::Pm(58, 58, 60, 1.f) : Canvas::Pm(18, 18, 20, 0.92f));
    Text(cv, label, (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2, 27 * l.s, g_bahnschrift ? FW_SEMIBOLD : FW_SEMIBOLD,
         focus ? Canvas::Pm(255, 255, 255, 1) : Canvas::Pm(205, 205, 205, 1), 1);
}

// A project's picture, or its initials on a coloured tile until the picture arrives.
void ProjPicture(Canvas& cv, RectF r, int i, float rad, float initialsSize) {
    const uint32_t* px;
    int w, h;
    if (ProjectsArt(i, &px, &w, &h)) { cv.Image(r, px, w, h, rad); return; }
    static const int pal[][3] = { { 64, 98, 158 }, { 150, 74, 60 }, { 62, 122, 92 }, { 128, 86, 150 }, { 160, 118, 48 }, { 56, 120, 130 }, { 140, 64, 104 }, { 90, 100, 112 } };
    const int* c = pal[i % 8];
    cv.RoundRect(r, rad, Canvas::Pm(c[0], c[1], c[2], 1));
    int n;
    const ProjectInfo* p = ProjectsList(&n);
    Text(cv, p[i].initials, (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2, initialsSize, FW_BOLD, Canvas::Pm(255, 255, 255, 0.92f), 1);
}

void RenderProjects(const View& v, Canvas& cv) {
    Layout l;
    l.init(cv.w, cv.h);
    const float s = l.s;
    const uint32_t white = Canvas::Pm(255, 255, 255, 1), grey = Canvas::Pm(190, 190, 190, 1), dim = Canvas::Pm(140, 140, 140, 1);
    const uint32_t gold = Canvas::Pm(255, 200, 96, 1);
    int n;
    const ProjectInfo* p = ProjectsList(&n);
    cv.Fill(Canvas::Pm(4, 6, 10, 0.92f));
    Text(cv, "More from TRG Studios", l.X(0), l.Y(74), 60 * s, FW_SEMIBOLD, white, 1);
    Text(cv, "Open-source game projects by TRG Studios. Choose one to open its page on GitHub.", l.X(0), l.Y(126), 24 * s, FW_NORMAL, grey, 1);
    auto outline = [&](RectF r, float rad) { cv.RoundRect({ r.x0 - 5 * s, r.y0 - 5 * s, r.x1 + 5 * s, r.y1 + 5 * s }, rad + 5 * s, gold); };
    ProjectsArtLock();

    RectF card = PFeatured(l);                        // featured
    if (v.pfocus == 0) outline(card, 22 * s);
    cv.RoundRect(card, 22 * s, Canvas::Pm(22, 24, 30, 1));
    ProjPicture(cv, PFeaturedPic(l), 0, 14 * s, 64 * s);
    Text(cv, "FEATURED", l.X(-310), l.Y(222), 22 * s, FW_SEMIBOLD, gold, 0);
    Text(cv, p[0].name, l.X(-310), l.Y(272), 46 * s, FW_SEMIBOLD, white, 0);
    Text(cv, kFeaturedLine, l.X(-310), l.Y(324), 26 * s, FW_NORMAL, grey, 0);
    const char* ok = !v.padHints ? "Enter" : v.prompts == PROMPTS_PLAYSTATION ? "Cross" : "A";
    char view[48];
    _snprintf(view, sizeof view - 1, "%s:  View on GitHub", ok);
    view[sizeof view - 1] = 0;
    Text(cv, view, l.X(-310), l.Y(370), 22 * s, FW_NORMAL, v.pfocus == 0 ? white : dim, 0);

    for (int i = 0; i + 1 < n; i++) {                 // the grid
        RectF pic = PTilePic(l, i);
        bool focus = v.pfocus == i + 1;
        if (focus) outline(pic, 12 * s);
        ProjPicture(cv, pic, i + 1, 12 * s, 40 * s);
        Text(cv, p[i + 1].name, (pic.x0 + pic.x1) / 2, pic.y1 + 19 * s, 18 * s, focus ? FW_SEMIBOLD : FW_NORMAL, focus ? white : grey, 1, (pic.x1 - pic.x0) + 6 * s);
    }

    RectF ban = PBannerRect(l);                       // TRG Launcher
    if (v.pfocus == PBanner()) outline(ban, 18 * s);
    cv.RoundRect(ban, 18 * s, Canvas::Pm(22, 24, 30, 1));
    Text(cv, "TRG Launcher", l.X(-690), l.Y(859), 32 * s, FW_SEMIBOLD, white, 0);
    Text(cv, "Free for anyone to use in their own projects", l.X(-690), l.Y(892), 22 * s, FW_NORMAL, grey, 0);
    Text(cv, "github.com/TekRantGaming/trg-launcher", l.X(690), l.Y(873), 24 * s, FW_NORMAL, v.pfocus == PBanner() ? gold : grey, 2);
    ProjectsArtUnlock();

    char url[160];
    ProjUrl(v.pfocus, url, sizeof url);
    if (v.note[0]) Text(cv, v.note, l.X(0), l.Y(942), 23 * s, FW_SEMIBOLD, gold, 1);
    else if (*url) Text(cv, url + 8, l.X(0), l.Y(942), 22 * s, FW_NORMAL, dim, 1);
    Button(cv, l, ButtonRect(l, B_BACK), "Back", v.pfocus == PBack());
    const char* hint;
    if (!v.padHints) hint = "Arrows: choose      Enter: view on GitHub      Esc: back";
    else if (v.prompts == PROMPTS_PLAYSTATION) hint = "D-pad: choose      Cross: view on GitHub      Circle: back";
    else hint = "D-pad: choose      A: view on GitHub      B: back";
    Text(cv, hint, l.X(0), l.Y(1050), 20 * s, FW_NORMAL, dim, 1);
}

// The keyboard, over the game: nothing else of the screen is covered.
void RenderKeyboard(const View& v, Canvas& cv) {
    Layout l = KbLayout(cv.w, cv.h);
    const float s = l.s;
    const uint32_t white = Canvas::Pm(255, 255, 255, 1), grey = Canvas::Pm(205, 205, 205, 1), dim = Canvas::Pm(150, 150, 150, 1);
    const uint32_t gold = Canvas::Pm(255, 214, 140, 1);
    cv.Fill(0);
    cv.RoundRect(KbPanel(l), 26 * s, Canvas::Pm(6, 8, 12, 0.9f));
    static const char* const labels[] = { "Shift", "Space", "Delete", "Done" };
    for (int k = 0; k < KB_KEYS; k++) {
        RectF r = KbRect(l, k);
        bool focus = k == v.pfocus, special = k >= KB_CHARS;
        if (focus) cv.RoundRect({ r.x0 - 4 * s, r.y0 - 4 * s, r.x1 + 4 * s, r.y1 + 4 * s }, 16 * s, gold);
        uint32_t bg = focus ? Canvas::Pm(64, 64, 68, 1) : special ? Canvas::Pm(30, 32, 36, 0.98f) : Canvas::Pm(44, 46, 52, 0.98f);
        if (k == KB_SHIFT && v.shift) bg = focus ? Canvas::Pm(110, 92, 52, 1) : Canvas::Pm(90, 74, 40, 1);
        if (k == KB_DONE && !focus) bg = Canvas::Pm(70, 58, 30, 0.98f);
        cv.RoundRect(r, 12 * s, bg);
        char ch[2] = { k < KB_CHARS ? KbChar(k, v.shift) : 0, 0 };
        const char* label = k < KB_CHARS ? ch : k == KB_SHIFT && v.shift == 2 ? "Caps" : labels[k - KB_CHARS];
        Text(cv, label, (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2, (special ? 26 : 32) * s, special ? FW_SEMIBOLD : FW_NORMAL, focus ? white : grey, 1);
    }
    const char* hint;
    if (!v.padHints) hint = "Click a key to type it      Done: finish      a key on your keyboard: type with it instead";
    else if (v.prompts == PROMPTS_PLAYSTATION) hint = "Cross: type      Square: delete      Triangle: space      L1: shift      Options: done      Circle: hide";
    else if (v.prompts == PROMPTS_XBOX360) hint = "A: type      X: delete      Y: space      LB: shift      Start: done      B: hide";
    else hint = "A: type      X: delete      Y: space      LB: shift      Menu: done      B: hide";
    Text(cv, hint, l.X(0), l.Y(1044), 19 * s, FW_NORMAL, dim, 1);
}

// While the keyboard is hidden and the text box shown: how to bring it back.
void RenderHint(const View& v, Canvas& cv) {
    Layout l = KbLayout(cv.w, cv.h);
    const float s = l.s;
    cv.Fill(0);
    const char* text = v.prompts == PROMPTS_PLAYSTATION ? "Triangle: on-screen keyboard" : "Y: on-screen keyboard";
    cv.RoundRect({ l.X(-190), l.Y(1004), l.X(190), l.Y(1052) }, 24 * s, Canvas::Pm(6, 8, 12, 0.85f));
    Text(cv, text, l.X(0), l.Y(1028), 22 * s, FW_SEMIBOLD, Canvas::Pm(235, 235, 235, 1), 1);
}

void RenderUpdate(const View& v, Canvas& cv) {
    Layout l;
    l.init(cv.w, cv.h);
    const float s = l.s;
    const uint32_t white = Canvas::Pm(255, 255, 255, 1), grey = Canvas::Pm(200, 200, 200, 1), dim = Canvas::Pm(140, 140, 140, 1);
    const uint32_t gold = Canvas::Pm(255, 214, 140, 1);
    const UpdateStatus& u = v.upd;
    cv.Fill(Canvas::Pm(4, 6, 10, 0.78f));
    cv.RoundRect(UPanel(l), 28 * s, Canvas::Pm(14, 16, 20, 0.96f));
    const char* title = u.state == UPD_READY ? "Update installed" : u.state == UPD_FAILED ? "The update did not work"
                      : u.state == UPD_AVAILABLE ? "An update is available" : "Updating";
    Text(cv, title, l.X(0), l.Y(300), 50 * s, FW_SEMIBOLD, white, 1);
    char line[200];
    if (u.state == UPD_READY) _snprintf(line, sizeof line - 1, "Community Patch %s is installed. Restart the game to use it.", u.version);
    else if (u.state == UPD_FAILED) _snprintf(line, sizeof line - 1, "Nothing was changed: %s.", u.error);
    else _snprintf(line, sizeof line - 1, "Community Patch %s is out. You have %s.", u.version, u.current);
    line[sizeof line - 1] = 0;
    Text(cv, line, l.X(0), l.Y(370), 27 * s, FW_NORMAL, u.state == UPD_FAILED ? gold : grey, 1, 1080 * s);
    if (u.nNotes && u.state != UPD_FAILED) {
        Text(cv, "What's new", l.X(-500), l.Y(440), 24 * s, FW_SEMIBOLD, gold, 0);
        float y = 487, wrapW = 1010;                      // a note takes one or two lines, wrapped in the panel
        for (int i = 0; i < u.nNotes; i++) {
            int lines = TextWidth(u.notes[i], 22, FW_NORMAL) > wrapW - 8 ? 2 : 1;
            if (y + (lines - 1) * 30 > 650) break;          // no room above the buttons
            cv.RoundRect({ l.X(-494), l.Y(y - 4), l.X(-486), l.Y(y + 4) }, 4 * s, grey);
            Text(cv, u.notes[i], l.X(-470), l.Y(y), 22 * s, FW_NORMAL, grey, 0, wrapW * s);
            y += lines * 30 + 10;
        }
    }
    if (u.state == UPD_DOWNLOADING || u.state == UPD_INSTALLING || u.state == UPD_READY) {
        RectF bar = UBar(l);
        cv.RoundRect(bar, 18 * s, Canvas::Pm(0, 0, 0, 0.6f));
        float wd = (bar.x1 - bar.x0) * u.progress;
        if (wd > 0) cv.RoundRect({ bar.x0, bar.y0, bar.x0 + (wd < 36 * s ? 36 * s : wd), bar.y1 }, 18 * s, Canvas::Pm(214, 160, 60, 0.9f));
        char p[64];
        _snprintf(p, sizeof p - 1, u.state == UPD_DOWNLOADING ? "Downloading... %d%%" : u.state == UPD_INSTALLING ? "Installing... %d%%" : "Done", (int)(u.progress * 100));
        p[sizeof p - 1] = 0;
        Text(cv, p, l.X(0), (bar.y0 + bar.y1) / 2, 22 * s, FW_SEMIBOLD, white, 1);
    }
    const char* lb[3];
    int n = UpdButtons(u, lb);
    for (int b = 0; b < n; b++) Button(cv, l, UButton(l, b, n), lb[b], v.pfocus == b);
    if (u.state == UPD_AVAILABLE)
        Text(cv, "Your settings are kept. The update is downloaded from the patch's GitHub page.", l.X(0), l.Y(830 - 4), 19 * s, FW_NORMAL, dim, 1);
    const char* hint;
    if (!n) hint = "";
    else if (!v.padHints) hint = "Arrows: choose      Enter: select      Esc: later";
    else if (v.prompts == PROMPTS_PLAYSTATION) hint = "D-pad: choose      Cross: select      Circle: later";
    else hint = "D-pad: choose      A: select      B: later";
    Text(cv, hint, l.X(0), l.Y(1050), 20 * s, FW_NORMAL, dim, 1);
}

// ---- achievements: the page and the notification --------------------------------------------------
// The notification and the orb follow the TRG ports' achievement toast (TRG Launcher).
RectF Circle(float cx, float cy, float r) { return { cx - r, cy - r, cx + r, cy + r }; }
float RCov(const RectF& r, float rad, float fx, float fy) {        // RoundRect's coverage of a pixel
    float dx = fx < r.x0 + rad ? r.x0 + rad - fx : fx > r.x1 - rad ? fx - (r.x1 - rad) : 0;
    float dy = fy < r.y0 + rad ? r.y0 + rad - fy : fy > r.y1 - rad ? fy - (r.y1 - rad) : 0;
    float cov = fminf(fminf(fx - r.x0 + 0.5f, r.x1 - fx + 0.5f), 1.f) * fminf(fminf(fy - r.y0 + 0.5f, r.y1 - fy + 0.5f), 1.f);
    if (dx > 0 && dy > 0) cov = fminf(cov, rad + 0.5f - sqrtf(dx * dx + dy * dy));
    return cov < 0 ? 0 : cov > 1 ? 1 : cov;
}
// The outline of a rounded rectangle, wd wide, inside r.
void RoundRing(Canvas& cv, RectF r, float rad, float wd, uint32_t c) {
    RectF in = { r.x0 + wd, r.y0 + wd, r.x1 - wd, r.y1 - wd };
    float ir = rad > wd ? rad - wd : 0;
    int x0 = (int)floorf(r.x0), x1 = (int)ceilf(r.x1), y0 = (int)floorf(r.y0), y1 = (int)ceilf(r.y1);
    for (int y = y0 < 0 ? 0 : y0; y < y1 && y < cv.h; y++)
        for (int x = x0 < 0 ? 0 : x0; x < x1 && x < cv.w; x++) {
            float fx = x + 0.5f, fy = y + 0.5f, cov = RCov(r, rad, fx, fy) - RCov(in, ir, fx, fy);
            if (cov > 0) cv.px[y * cv.w + x] = Canvas::Over(c, cv.px[y * cv.w + x], (int)(cov * 256));
        }
}
void Trophy(Canvas& cv, float cx, float cy, float k, uint32_t c) {
    RoundRing(cv, Circle(cx - 0.5f * k, cy - 0.28f * k, 0.24f * k), 0.24f * k, 0.09f * k, c);   // handles
    RoundRing(cv, Circle(cx + 0.5f * k, cy - 0.28f * k, 0.24f * k), 0.24f * k, 0.09f * k, c);
    cv.RoundRect({ cx - 0.5f * k, cy - 0.6f * k, cx + 0.5f * k, cy + 0.2f * k }, 0.5f * k, c);   // the cup
    cv.RoundRect({ cx - 0.5f * k, cy - 0.6f * k, cx + 0.5f * k, cy - 0.2f * k }, 0.06f * k, c);
    cv.RoundRect({ cx - 0.1f * k, cy + 0.1f * k, cx + 0.1f * k, cy + 0.44f * k }, 0, c);         // stem and base
    cv.RoundRect({ cx - 0.36f * k, cy + 0.42f * k, cx + 0.36f * k, cy + 0.6f * k }, 0.06f * k, c);
}
void Padlock(Canvas& cv, float cx, float cy, float k, uint32_t c) {
    RoundRing(cv, { cx - 0.3f * k, cy - 0.62f * k, cx + 0.3f * k, cy + 0.1f * k }, 0.3f * k, 0.12f * k, c);
    cv.RoundRect({ cx - 0.46f * k, cy - 0.08f * k, cx + 0.46f * k, cy + 0.58f * k }, 0.12f * k, c);
}
// The orb: green with the achievement's Xbox 360 icon when unlocked, grey with the icon greyed and a
// padlock when not. Without the icon: a trophy, or a padlock.
void Orb(Canvas& cv, float cx, float cy, float rr, float s, bool on, int id) {
    cv.RoundRect(Circle(cx, cy, rr + 2 * s), rr + 2 * s, Canvas::Pm(0, 0, 0, 80 / 255.f));
    cv.RoundRect(Circle(cx, cy, rr), rr, on ? Canvas::Pm(124, 194, 66, 1) : Canvas::Pm(76, 78, 84, 1));
    float d = rr * 0.86f;
    cv.RoundRect(Circle(cx, cy, d), d, on ? Canvas::Pm(18, 22, 18, 1) : Canvas::Pm(22, 23, 26, 1));
    const uint32_t* px;
    int w, h;
    AchievementsIconLock();
    bool icon = AchievementsIcon(id, !on, &px, &w, &h);
    if (icon) {
        float ir = rr * 0.80f;
        cv.Image(Circle(cx, cy, ir), px, w, h, ir);
    }
    AchievementsIconUnlock();
    if (icon && !on) {                                   // a padlock badge at the bottom right
        float bx = cx + rr * 0.68f, by = cy + rr * 0.68f, br = rr * 0.44f;
        cv.RoundRect(Circle(bx, by, br + 1.5f * s), br + 1.5f * s, Canvas::Pm(110, 112, 120, 1));
        cv.RoundRect(Circle(bx, by, br), br, Canvas::Pm(34, 36, 40, 1));
        Padlock(cv, bx, by + br * 0.04f, br * 0.66f, Canvas::Pm(225, 227, 232, 1));
    } else if (!icon && on) Trophy(cv, cx, cy, rr * 0.52f, Canvas::Pm(124, 194, 66, 1));
    else if (!icon) Padlock(cv, cx, cy, rr * 0.5f, Canvas::Pm(118, 120, 128, 1));
    float rg = rr + 0.75f * s;
    RoundRing(cv, Circle(cx, cy, rg), rg, 1.5f * s, on ? Canvas::Pm(190, 240, 140, 180 / 255.f) : Canvas::Pm(150, 150, 158, 0.5f));
}

void RenderAch(const View& v, Canvas& cv) {
    Layout l;
    l.init(cv.w, cv.h);
    const float s = l.s;
    const uint32_t white = Canvas::Pm(255, 255, 255, 1), grey = Canvas::Pm(190, 190, 190, 1), dim = Canvas::Pm(140, 140, 140, 1);
    const uint32_t gold = Canvas::Pm(255, 200, 96, 1), green = Canvas::Pm(150, 214, 96, 1);
    int n;
    const AchInfo* a = AchievementsList(&n);
    int got = 0, pts = 0, total = 0;
    for (int i = 0; i < n; i++) {
        total += a[i].points;
        if (v.achMask >> i & 1) got++, pts += a[i].points;
    }
    cv.Fill(Canvas::Pm(4, 6, 10, 0.92f));
    Text(cv, "Achievements", l.X(0), l.Y(74), 60 * s, FW_SEMIBOLD, white, 1);
    char line[128];
    _snprintf(line, sizeof line - 1, "%d of %d unlocked      %d of %d G", got, n, pts, total);
    line[sizeof line - 1] = 0;
    Text(cv, line, l.X(0), l.Y(124), 24 * s, FW_NORMAL, grey, 1);
    RectF bar = { l.X(-300), l.Y(150), l.X(300), l.Y(160) };
    cv.RoundRect(bar, 5 * s, Canvas::Pm(255, 255, 255, 0.12f));
    if (pts && total) cv.RoundRect({ bar.x0, bar.y0, bar.x0 + (bar.x1 - bar.x0) * pts / total, bar.y1 }, 5 * s, Canvas::Pm(124, 194, 66, 1));
    for (int i = 0; i < n; i++) {
        RectF c = ACard(l, i);
        bool on = (v.achMask >> i & 1) != 0, focus = v.pfocus == i;
        if (focus) cv.RoundRect({ c.x0 - 5 * s, c.y0 - 5 * s, c.x1 + 5 * s, c.y1 + 5 * s }, 23 * s, gold);
        cv.RoundRect(c, 18 * s, on ? Canvas::Pm(26, 33, 24, 1) : Canvas::Pm(20, 22, 27, 1));
        Orb(cv, c.x0 + 58 * s, (c.y0 + c.y1) / 2, 36 * s, s, on, i);
        Text(cv, a[i].name, c.x0 + 114 * s, c.y0 + 32 * s, 27 * s, FW_SEMIBOLD, on ? white : Canvas::Pm(205, 205, 205, 1), 0);
        Text(cv, a[i].desc, c.x0 + 114 * s, c.y0 + 64 * s, 19 * s, FW_NORMAL, on ? grey : dim, 0, 440 * s);
        char g[16];
        _snprintf(g, sizeof g - 1, "%d G", a[i].points);
        g[sizeof g - 1] = 0;
        Text(cv, g, c.x1 - 24 * s, c.y0 + 32 * s, 25 * s, FW_SEMIBOLD, on ? green : dim, 2);
        char when[32] = "Locked";
        if (on) {
            ULARGE_INTEGER u;
            u.QuadPart = (ULONGLONG)AchievementWhen(i) * 10000000ull + 116444736000000000ull;
            FILETIME ft = { u.LowPart, u.HighPart }, lt;
            SYSTEMTIME st;
            static const char* const mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
            if (AchievementWhen(i) > 1 && FileTimeToLocalFileTime(&ft, &lt) && FileTimeToSystemTime(&lt, &st) && st.wMonth >= 1 && st.wMonth <= 12)
                _snprintf(when, sizeof when - 1, "%d %s %d", st.wDay, mon[st.wMonth - 1], st.wYear);
            else strcpy(when, "Unlocked");
        }
        Text(cv, when, c.x1 - 24 * s, c.y0 + 66 * s, 18 * s, FW_NORMAL, dim, 2);
    }
    Button(cv, l, ButtonRect(l, B_BACK), "Back", v.pfocus == ACH_COUNT);
    const char* hint;
    if (!v.padHints) hint = "Arrows: choose      Esc: back";
    else if (v.prompts == PROMPTS_PLAYSTATION) hint = "D-pad: choose      Circle: back";
    else hint = "D-pad: choose      B: back";
    Text(cv, hint, l.X(0), l.Y(1050), 20 * s, FW_NORMAL, dim, 1);
}

void Render(const View& v, Canvas& cv) {
    if (v.page == 5) { RenderAch(v, cv); return; }
    if (v.page == 1) { RenderProjects(v, cv); return; }
    if (v.page == 4) { RenderUpdate(v, cv); return; }
    if (v.page == 2) { RenderKeyboard(v, cv); return; }
    if (v.page == 3) { RenderHint(v, cv); return; }
    Layout l;
    l.init(cv.w, cv.h);
    const float s = l.s;
    const uint32_t white = Canvas::Pm(255, 255, 255, 1), grey = Canvas::Pm(178, 178, 178, 1), dim = Canvas::Pm(140, 140, 140, 1);
    const uint32_t gold = Canvas::Pm(255, 214, 140, 1);
    cv.Fill(Canvas::Pm(4, 6, 10, 0.9f));

    Text(cv, "Community Patch Settings", l.X(0), l.Y(92), 60 * s, FW_SEMIBOLD, white, 1);

    for (int t = 0; t < TABS; t++) {
        RectF r = TabRect(l, t);
        bool sel = t == v.tab, focus = sel && v.area == A_TABS;
        if (focus) cv.RoundRect({ r.x0 + 6 * s, r.y0, r.x1 - 6 * s, r.y1 }, 22 * s, Canvas::Pm(255, 255, 255, 0.16f));
        Text(cv, kTabs[t], (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2, 27 * s, sel ? FW_SEMIBOLD : FW_NORMAL, sel ? white : dim, 1);
        if (sel) cv.RoundRect({ (r.x0 + r.x1) / 2 - 40 * s, r.y1 - 5 * s, (r.x0 + r.x1) / 2 + 40 * s, r.y1 - 1 * s }, 2 * s, white);
    }

    RectF panel = { l.X(-760), l.Y(kPanelTop), l.X(760), l.Y(kRowsTop + VISIBLE * kRowH + 16) };
    cv.RoundRect(panel, 26 * s, Canvas::Pm(0, 0, 0, 0.55f));

    for (int r = 0; r < v.nRows; r++) {
        const Row& row = v.rows[r];
        bool focus = v.area == A_ROWS && v.scroll + r == v.row;
        RectF rr = RowRect(l, r), bar = BarRect(l, r);
        float my = (rr.y0 + rr.y1) / 2;
        if (focus) cv.RoundRect({ l.X(-740), rr.y0 + 1 * s, l.X(740), rr.y1 - 1 * s }, 20 * s, Canvas::Pm(255, 255, 255, 0.07f));
        Text(cv, row.label, l.X(-30), my, 27 * s, FW_NORMAL, focus ? white : grey, 2);
        cv.RoundRect(bar, 19 * s, focus ? Canvas::Pm(255, 255, 255, 0.17f) : Canvas::Pm(0, 0, 0, 0.5f));
        if (row.progress > 0) {
            float p = row.progress > 1 ? 1 : row.progress, wd = (bar.x1 - bar.x0) * p;
            if (wd < 38 * s) wd = 38 * s;               // the rounded ends
            cv.RoundRect({ bar.x0, bar.y0, bar.x0 + wd, bar.y1 }, 19 * s, Canvas::Pm(214, 160, 60, 0.75f));
        }
        uint32_t vc = row.changed ? gold : focus || row.progress >= 0 ? white : grey;
        Text(cv, row.value, (bar.x0 + bar.x1) / 2, my, 26 * s, FW_NORMAL, vc, 1);
        uint32_t ac = focus ? white : Canvas::Pm(120, 120, 120, 1);
        if (row.arrows) {
            Arrow(cv, bar.x0 + 22 * s, my, 8 * s, -1, ac);
            Arrow(cv, bar.x1 - 22 * s, my, 8 * s, 1, ac);
        }
    }
    if (v.scroll > 0) Arrow(cv, l.X(735), l.Y(kRowsTop + 14), 0, 0, 0),
        cv.Triangle(l.X(735), l.Y(kRowsTop + 4), l.X(727), l.Y(kRowsTop + 16), l.X(743), l.Y(kRowsTop + 16), grey);
    if (v.scroll + v.nRows < v.total) {
        float y = kRowsTop + VISIBLE * kRowH;
        cv.Triangle(l.X(735), l.Y(y + 4), l.X(727), l.Y(y - 8), l.X(743), l.Y(y - 8), grey);
    }

    float helpY = kRowsTop + VISIBLE * kRowH + 56;
    if (v.note[0]) Text(cv, v.note, l.X(0), l.Y(helpY), 25 * s, FW_SEMIBOLD, gold, 1, 1480 * s);
    else Text(cv, v.help, l.X(0), l.Y(helpY), 24 * s, FW_NORMAL, Canvas::Pm(215, 215, 215, 1), 1, 1480 * s);

    static const char* const labels[] = { "Back", "Defaults", "Apply" };
    for (int b = 0; b < 3; b++) Button(cv, l, ButtonRect(l, b), labels[b], !v.confirm && v.area == A_BUTTONS && v.btn == b);

    const char* hint;
    if (!v.padHints) hint = "Arrows: choose and change      Tab: next group      Enter: select      Esc: back";
    else if (v.prompts == PROMPTS_PLAYSTATION) hint = "L1 / R1: group      Cross: change      Triangle: defaults      Options: apply      Circle: back";
    else if (v.prompts == PROMPTS_XBOX360) hint = "LB / RB: group      A: change      Y: defaults      Start: apply      B: back";
    else hint = "LB / RB: group      A: change      Y: defaults      Menu: apply      B: back";
    Text(cv, hint, l.X(0), l.Y(1050), 20 * s, FW_NORMAL, dim, 1);

    if (v.confirm) {
        cv.RoundRect({ 0, 0, (float)cv.w, (float)cv.h }, 0, Canvas::Pm(0, 0, 0, 0.45f));
        RectF box = { l.X(-330), l.Y(430), l.X(330), l.Y(670) };
        cv.RoundRect(box, 24 * s, Canvas::Pm(10, 10, 12, 0.94f));
        Text(cv, "Save your changes?", l.X(0), l.Y(500), 36 * s, FW_SEMIBOLD, white, 1);
        Button(cv, l, ConfirmButton(l, 0), "Yes", v.confirmSel == 0);
        Button(cv, l, ConfirmButton(l, 1), "No", v.confirmSel == 1);
    }
}

IDirect3DTexture9* g_tex;
IDirect3DDevice9* g_texDev;
int g_texW, g_texH, g_w, g_h;
LONG g_drawn = -1;
uint32_t* g_px;
size_t g_pxCap;
bool g_broken;

bool Upload(IDirect3DDevice9* d, int w, int h) {
    View v;
    EnterCriticalSection(&g_cs);
    v = g_view;
    g_drawn = g_viewVersion;
    LeaveCriticalSection(&g_cs);
    size_t need = (size_t)w * h;
    if (need > g_pxCap) {
        free(g_px);
        g_px = (uint32_t*)malloc(need * 4);
        g_pxCap = g_px ? need : 0;
        if (!g_px) return false;
    }
    Canvas cv = { g_px, w, h };
    Render(v, cv);
    if (!g_tex || g_texDev != d || g_w != w || g_h != h) {
        if (g_tex && g_texDev == d) g_tex->Release();
        g_tex = nullptr;
        g_texDev = d;
        g_texW = w;
        g_texH = h;
        if (FAILED(d->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_tex, nullptr))) {
            for (g_texW = 64; g_texW < w;) g_texW *= 2;
            for (g_texH = 64; g_texH < h;) g_texH *= 2;
            if (FAILED(d->CreateTexture(g_texW, g_texH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_tex, nullptr))) { g_tex = nullptr; return false; }
        }
        g_w = w;
        g_h = h;
    }
    D3DLOCKED_RECT lr;
    if (FAILED(g_tex->LockRect(0, &lr, nullptr, 0))) return false;
    for (int y = 0; y < h; y++) memcpy((uint8_t*)lr.pBits + (size_t)y * lr.Pitch, g_px + (size_t)y * w, (size_t)w * 4);
    g_tex->UnlockRect(0);
    return true;
}

void Draw(IDirect3DDevice9* d) {
    IDirect3DSurface9 *bb = nullptr, *rt = nullptr, *ds = nullptr;
    IDirect3DStateBlock9* sb = nullptr;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    D3DSURFACE_DESC desc;
    bb->GetDesc(&desc);
    InterlockedExchange(&g_bbW, (LONG)desc.Width);
    InterlockedExchange(&g_bbH, (LONG)desc.Height);
    if ((g_drawn != g_viewVersion || !g_tex || g_texDev != d || g_w != (int)desc.Width || g_h != (int)desc.Height) && !Upload(d, desc.Width, desc.Height)) {
        bb->Release();
        g_broken = true;
        Log("[settings] the page could not be drawn");
        return;
    }
    if (SUCCEEDED(d->CreateStateBlock(D3DSBT_ALL, &sb))) {
        d->GetRenderTarget(0, &rt);
        d->GetDepthStencilSurface(&ds);
        d->SetRenderTarget(0, bb);
        d->SetDepthStencilSurface(nullptr);
        bool began = SUCCEEDED(d->BeginScene());
        for (int i = 1; i < 8; i++) d->SetTexture(i, nullptr);
        d->SetVertexShader(nullptr);
        d->SetPixelShader(nullptr);
        d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
        d->SetStreamSourceFreq(0, 1);
        d->SetStreamSourceFreq(1, 1);
        static const DWORD rs[][2] = {
            { D3DRS_ZENABLE, 0 }, { D3DRS_ZWRITEENABLE, 0 }, { D3DRS_ALPHATESTENABLE, 0 }, { D3DRS_CULLMODE, D3DCULL_NONE },
            { D3DRS_ALPHABLENDENABLE, 1 }, { D3DRS_SRCBLEND, D3DBLEND_ONE }, { D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA },
            { D3DRS_BLENDOP, D3DBLENDOP_ADD }, { D3DRS_SEPARATEALPHABLENDENABLE, 0 }, { D3DRS_STENCILENABLE, 0 },
            { D3DRS_SCISSORTESTENABLE, 0 }, { D3DRS_FOGENABLE, 0 }, { D3DRS_LIGHTING, 0 }, { D3DRS_SRGBWRITEENABLE, 0 },
            { D3DRS_COLORWRITEENABLE, 0xF }, { D3DRS_MULTISAMPLEMASK, 0xFFFFFFFF }, { D3DRS_FILLMODE, D3DFILL_SOLID }, { D3DRS_CLIPPLANEENABLE, 0 } };
        for (auto& r : rs) d->SetRenderState((D3DRENDERSTATETYPE)r[0], r[1]);
        d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
        d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, 0);
        d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        d->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        d->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, 0);
        d->SetTexture(0, g_tex);
        float w = (float)desc.Width, h = (float)desc.Height, u = w / g_texW, v = h / g_texH;
        struct Vtx { float x, y, z, w; DWORD c; float u, v; } q[4] = {
            { -0.5f, -0.5f, 0, 1, 0xFFFFFFFF, 0, 0 }, { w - 0.5f, -0.5f, 0, 1, 0xFFFFFFFF, u, 0 },
            { -0.5f, h - 0.5f, 0, 1, 0xFFFFFFFF, 0, v }, { w - 0.5f, h - 0.5f, 0, 1, 0xFFFFFFFF, u, v } };
        d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(Vtx));
        if (began) d->EndScene();
        if (rt) { d->SetRenderTarget(0, rt); rt->Release(); }
        d->SetDepthStencilSurface(ds);
        if (ds) ds->Release();
        sb->Apply();
        sb->Release();
    }
    bb->Release();
}

// ---- the achievement notification -----------------------------------------------------------------
// Bottom centre, over everything: drawn on its own texture, made again only while it moves.
IDirect3DTexture9* g_ttex;
IDirect3DDevice9* g_ttexDev;
int g_ttW, g_ttH, g_tcw, g_tch;                        // the texture, and the canvas in it
uint32_t* g_tpx;
size_t g_tpxCap;
long long g_tkey = -1;                                 // what the texture holds
bool g_tbroken;
int g_tid = -1, g_tH;                                  // the measured notification: id, screen height
float g_tfullW;
char g_tl2[96];

float EaseOutBack(float t) { const float c1 = 1.70158f, c3 = c1 + 1; return 1 + c3 * powf(t - 1, 3) + c1 * powf(t - 1, 2); }
float EaseInOut(float t) { return t < 0.5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2; }

float TextWidth(const char* s, float size, int weight) {
    wchar_t ws[256];
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, ws, 256);
    if (n <= 1) return 0;
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT f = CreateFontW(-(int)(size + 0.5f), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, 0, g_face);
    auto of = SelectObject(dc, f);
    SIZE sz = {};
    GetTextExtentPoint32W(dc, ws, n - 1, &sz);
    SelectObject(dc, of);
    DeleteObject(f);
    DeleteDC(dc);
    return (float)sz.cx;
}

void RenderToast(Canvas& cv, float orb, float unfold, float s, float pad) {
    cv.Fill(0);
    const float h = 70 * s, r = h * 0.5f, x0 = pad, y0 = pad, w = h + (g_tfullW - h) * unfold;
    if (unfold > 0) {
        RectF b = { x0, y0, x0 + w, y0 + h };
        cv.RoundRect({ b.x0 + 3 * s, b.y0 + 5 * s, b.x1 + 3 * s, b.y1 + 5 * s }, r, Canvas::Pm(0, 0, 0, 90 / 255.f));
        cv.RoundRect(b, r, Canvas::Pm(30, 30, 34, 245 / 255.f));
        cv.RoundRect({ b.x0 + 2 * s, b.y0 + 2 * s, b.x1 - 2 * s, b.y0 + h * 0.5f }, r - 2 * s, Canvas::Pm(255, 255, 255, 16 / 255.f));
        RoundRing(cv, b, r, 1.2f * s, Canvas::Pm(255, 255, 255, 40 / 255.f));
        float alpha = (unfold - 0.6f) / 0.4f;
        if (alpha > 0) {
            if (alpha > 1) alpha = 1;
            // the text is cut at the bar's end while it unfolds: what lies past it is put back after
            int clip = (int)(b.x1 - 14 * s);
            if (clip < 0) clip = 0;
            std::vector<uint32_t> keep;
            if (clip < cv.w) {
                keep.resize((size_t)(cv.w - clip) * cv.h);
                for (int y = 0; y < cv.h; y++) memcpy(&keep[(size_t)y * (cv.w - clip)], cv.px + y * cv.w + clip, (cv.w - clip) * 4);
            }
            float tx = x0 + h + 18 * s;
            Text(cv, "Achievement unlocked", tx, y0 + 20 * s, 16 * s, FW_NORMAL, Canvas::Pm(200, 205, 210, alpha), 0);
            Text(cv, g_tl2, tx, y0 + 43 * s, 20 * s, FW_SEMIBOLD, Canvas::Pm(255, 255, 255, alpha), 0);
            if (!keep.empty())
                for (int y = 0; y < cv.h; y++) memcpy(cv.px + y * cv.w + clip, &keep[(size_t)y * (cv.w - clip)], (cv.w - clip) * 4);
        }
    }
    if (orb > 0) Orb(cv, x0 + r, y0 + r, (r + 4 * s) * orb, s, true, g_tid);
}

void ToastDraw(IDirect3DDevice9* d) {
    int id;
    float t;
    if (!AchievementsToast(&id, &t)) return;
    const float kOrbIn = 0.30f, kUnfold = 0.40f, kFold = 0.35f, kOrbOut = 0.25f, kTotal = ACH_TOAST_SECONDS;
    float orb = 1, unfold = 1;
    if (t < kOrbIn) { orb = EaseOutBack(t / kOrbIn); unfold = 0; }
    else if (t < kOrbIn + kUnfold) unfold = EaseInOut((t - kOrbIn) / kUnfold);
    else if (t > kTotal - kOrbOut) { unfold = 0; orb = 1 - EaseInOut((t - (kTotal - kOrbOut)) / kOrbOut); }
    else if (t > kTotal - kOrbOut - kFold) unfold = 1 - EaseInOut((t - (kTotal - kOrbOut - kFold)) / kFold);
    if (orb < 0) orb = 0;
    IDirect3DSurface9* bb = nullptr;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    D3DSURFACE_DESC desc;
    bb->GetDesc(&desc);
    const float W = (float)desc.Width, H = (float)desc.Height, s = H / 900 > 0.75f ? H / 900 : 0.75f;
    const float h = 70 * s, r = h * 0.5f, pad = 14 * s;
    if (id != g_tid || (int)desc.Height != g_tH) {       // measure it once
        int n;
        const AchInfo* a = AchievementsList(&n);
        _snprintf(g_tl2, sizeof g_tl2 - 1, "%dG   %s", a[id].points, a[id].name);
        g_tl2[sizeof g_tl2 - 1] = 0;
        float tw = fmaxf(TextWidth("Achievement unlocked", 16 * s, FW_NORMAL), TextWidth(g_tl2, 20 * s, FW_SEMIBOLD));
        g_tfullW = h + 22 * s + tw + 34 * s;
        g_tid = id;
        g_tH = (int)desc.Height;
        g_tkey = -1;
    }
    int cw = (int)ceilf(g_tfullW + 2 * pad), ch = (int)ceilf(h + 2 * pad);
    long long key = ((long long)AchievementsIconVersion() << 48) | ((long long)id << 40) | ((long long)desc.Height << 20) | ((long long)(orb * 400) << 10) |
                    (long long)(unfold * 400);
    if (key != g_tkey || !g_ttex || g_ttexDev != d) {
        size_t need = (size_t)cw * ch;
        if (need > g_tpxCap) {
            free(g_tpx);
            g_tpx = (uint32_t*)malloc(need * 4);
            g_tpxCap = g_tpx ? need : 0;
        }
        if (!g_tpx) { bb->Release(); return; }
        Canvas cv = { g_tpx, cw, ch };
        RenderToast(cv, orb, unfold, s, pad);
        if (!g_ttex || g_ttexDev != d || g_tcw != cw || g_tch != ch) {
            if (g_ttex && g_ttexDev == d) g_ttex->Release();
            g_ttex = nullptr;
            g_ttexDev = d;
            for (g_ttW = 64; g_ttW < cw;) g_ttW *= 2;
            for (g_ttH = 64; g_ttH < ch;) g_ttH *= 2;
            if (FAILED(d->CreateTexture(g_ttW, g_ttH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_ttex, nullptr))) { g_ttex = nullptr; bb->Release(); g_tbroken = true; return; }
            D3DLOCKED_RECT lr;
            if (SUCCEEDED(g_ttex->LockRect(0, &lr, nullptr, 0))) {
                for (int y = 0; y < g_ttH; y++) memset((uint8_t*)lr.pBits + (size_t)y * lr.Pitch, 0, (size_t)g_ttW * 4);
                g_ttex->UnlockRect(0);
            }
            g_tcw = cw;
            g_tch = ch;
        }
        D3DLOCKED_RECT lr;
        if (FAILED(g_ttex->LockRect(0, &lr, nullptr, 0))) { bb->Release(); return; }
        for (int y = 0; y < ch; y++) memcpy((uint8_t*)lr.pBits + (size_t)y * lr.Pitch, g_tpx + (size_t)y * cw, (size_t)cw * 4);
        g_ttex->UnlockRect(0);
        g_tkey = key;
    }
    IDirect3DSurface9 *rt = nullptr, *ds = nullptr;
    IDirect3DStateBlock9* sb = nullptr;
    if (SUCCEEDED(d->CreateStateBlock(D3DSBT_ALL, &sb))) {
        d->GetRenderTarget(0, &rt);
        d->GetDepthStencilSurface(&ds);
        d->SetRenderTarget(0, bb);
        d->SetDepthStencilSurface(nullptr);
        bool began = SUCCEEDED(d->BeginScene());
        for (int i = 1; i < 8; i++) d->SetTexture(i, nullptr);
        d->SetVertexShader(nullptr);
        d->SetPixelShader(nullptr);
        d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
        d->SetStreamSourceFreq(0, 1);
        d->SetStreamSourceFreq(1, 1);
        static const DWORD rs[][2] = {
            { D3DRS_ZENABLE, 0 }, { D3DRS_ZWRITEENABLE, 0 }, { D3DRS_ALPHATESTENABLE, 0 }, { D3DRS_CULLMODE, D3DCULL_NONE },
            { D3DRS_ALPHABLENDENABLE, 1 }, { D3DRS_SRCBLEND, D3DBLEND_ONE }, { D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA },
            { D3DRS_BLENDOP, D3DBLENDOP_ADD }, { D3DRS_SEPARATEALPHABLENDENABLE, 0 }, { D3DRS_STENCILENABLE, 0 },
            { D3DRS_SCISSORTESTENABLE, 0 }, { D3DRS_FOGENABLE, 0 }, { D3DRS_LIGHTING, 0 }, { D3DRS_SRGBWRITEENABLE, 0 },
            { D3DRS_COLORWRITEENABLE, 0xF }, { D3DRS_MULTISAMPLEMASK, 0xFFFFFFFF }, { D3DRS_FILLMODE, D3DFILL_SOLID }, { D3DRS_CLIPPLANEENABLE, 0 } };
        for (auto& q : rs) d->SetRenderState((D3DRENDERSTATETYPE)q[0], q[1]);
        d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
        d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, 0);
        d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        d->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        d->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, 0);
        d->SetTexture(0, g_ttex);
        float x = floorf(W * 0.5f - g_tfullW * 0.5f - pad), y = floorf(H * 0.86f - r - pad);
        float u = (float)cw / g_ttW, v = (float)ch / g_ttH;
        struct Vtx { float x, y, z, w; DWORD c; float u, v; } q[4] = {
            { x - 0.5f, y - 0.5f, 0, 1, 0xFFFFFFFF, 0, 0 }, { x + cw - 0.5f, y - 0.5f, 0, 1, 0xFFFFFFFF, u, 0 },
            { x - 0.5f, y + ch - 0.5f, 0, 1, 0xFFFFFFFF, 0, v }, { x + cw - 0.5f, y + ch - 0.5f, 0, 1, 0xFFFFFFFF, u, v } };
        d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(Vtx));
        if (began) d->EndScene();
        if (rt) { d->SetRenderTarget(0, rt); rt->Release(); }
        d->SetDepthStencilSurface(ds);
        if (ds) ds->Release();
        sb->Apply();
        sb->Release();
    }
    bb->Release();
}

}  // namespace

// ---- interface -------------------------------------------------------------------------------------
void SettingsInit() {
    InitializeCriticalSection(&g_cs);
    g_kbOn = SettingsKeyboardOn();
    g_enabled = IniInt("Interface", "SettingsMenu", 1) != 0 || IniInt("Interface", "MoreFromTrg", 1) != 0 || g_kbOn || IniInt("General", "UpdateCheck", 1) != 0 ||
                AchievementsMenuOn();
    if (!g_enabled) return;
    ChooseFont();
    HMODULE exe = GetModuleHandleA(nullptr);
    oCursorPos = (CursorPosT)HookIAT(exe, "USER32.dll", "GetCursorPos", (void*)hCursorPos);
    Log("[settings] page ready, font %s", g_bahnschrift ? "Bahnschrift" : "Segoe UI");
}

void SettingsHookInput(void* di) {
    static bool done;
    if (done || !g_enabled || !di) return;
    done = true;
    Guard([&] {
        auto vt = *(void***)di;
        typedef HRESULT(WINAPI * CreateT)(void*, const GUID&, void**, void*);
        static const GUID keyboard = { 0x6F1D2B61, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
        void* dev = nullptr;
        if (FAILED(((CreateT)vt[3])(di, keyboard, &dev, nullptr)) || !dev) { Log("[settings] no keyboard device, keys reach the game"); return; }
        auto dvt = *(void***)dev;
        oDIState = (DIStateT)dvt[9];
        oDIData = (DIDataT)dvt[10];
        void* h[2] = { (void*)hDIState, (void*)hDIData };
        bool ok = WriteMem((uintptr_t)&dvt[9], h, sizeof h);
        ((ULONG(WINAPI*)(void*))dvt[2])(dev);
        if (g_kbOn) {                                    // which device is the game's keyboard
            oCreateDev = (CreateDevT)vt[3];
            void* c = (void*)hCreateDev;
            if (!WriteMem((uintptr_t)&vt[3], &c, sizeof c)) oCreateDev = nullptr;
        }
        Log("[settings] DirectInput devices %s", ok ? "hooked" : "not hooked");
    });
}

static void OpenCommon() {
    g_noteAt = 0;
    g_nKeys = 0;
    g_wheel = 0;
    g_capture = -1;
    g_captured = 0;
    XINPUT_GAMEPAD p;
    g_padPrev = PadPeek(&p) ? p.wButtons : 0;            // the press that opened the page is not one here
    for (auto& r : g_rep) r.was = true, r.next = GetTickCount() + 100000;
    g_haveMouse = false;
    g_mousePrev = true;
    g_padHints = PadLast() != nullptr && KbmMode() != 1;
    if (!oCursorPos || !oCursorPos(&g_frozen)) g_frozen = {};
    g_confirm = false;
    g_open = true;
    g_release = false;
    Publish();
}

void AchievementsOpen() {
    if (!g_enabled || g_open) return;
    g_page = 5;
    g_afocus = 0;
    g_acol = 0;
    OpenCommon();
}

// The achievement notification, over the game and the pages.
void AchievementsPresent(IDirect3DDevice9* dev) {
    if (g_tbroken || !AchievementsToastPending()) return;
    auto cs = (CRITICAL_SECTION*)0x92b500;               // the engine's device lock
    if (!TryEnterCriticalSection(cs)) return;
    DWORD inner = Guard([&] { if (dev->TestCooperativeLevel() == D3D_OK) ToastDraw(dev); });
    LeaveCriticalSection(cs);
    if (inner) {
        g_tbroken = true;
        Log("[achievements] drawing the notification raised %08x, notifications off", inner);
    }
}

void ProjectsOpen() {
    if (!g_enabled || g_open) return;
    g_page = 1;
    g_pfocus = 0;
    g_pcol = 0;
    ProjectsArtStart();
    OpenCommon();
}

void SettingsOpen() {
    if (!g_enabled || g_open) return;
    g_page = 0;
    for (int i = 0; i < ITEMS; i++) { Read(i, g_cur[i]); strcpy(g_saved[i], g_cur[i]); }
    g_tab = 0;
    g_area = A_ROWS;
    g_row = g_scroll = 0;
    g_btn = B_APPLY;
    OpenCommon();
}

static void KeyboardOpen(const char* why) {
    if (!g_enabled || g_open) return;
    g_page = 2;
    if (g_kfresh) {                                      // a new text box: on q, a capital first
        g_kfocus = 10;
        g_kcol = 0;
        g_kshift = 1;
        g_kfresh = false;
    }
    g_repX.was = true;
    g_repX.next = GetTickCount() + 100000;
    OpenCommon();
    g_padHints = true;
    g_hint = false;
    Publish();
    Log("[keyboard] shown (%s)", why);
}

bool SettingsKeyboardOn() {
    static int on = -1;
    if (on < 0) on = IniInt("Controller", "OnScreenKeyboard", 1) != 0;
    return on != 0;
}
void SettingsTextBox(bool shown) { InterlockedExchange(&g_boxEvent, shown ? 1 : 2); }
bool SettingsDrawn() { return g_open || g_hint; }
bool SettingsActive() { return g_open; }
bool SettingsBlocking() { return g_open || g_release; }

bool SettingsMessage(MSG* m) {
    if (m->message == WM_CHAR && m->lParam == kInjected) return false;   // from the keyboard: for the game
    if (!g_open && !g_release) return false;
    UINT msg = m->message;
    if (g_open && g_page == 2) {                         // the keyboard: the real one closes it and works
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
            KbClose(false, "a key was pressed");
            return false;
        }
        if (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) return false;
        return msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST;
    }
    auto add = [](int vk, bool repeat) { if (g_open && g_nKeys < 16) g_keys[g_nKeys++] = vk | (repeat ? 0x10000 : 0); };
    if (msg == WM_KEYDOWN) {
        add((int)m->wParam, (m->lParam & (1 << 30)) != 0);
        return true;
    }
    // Alt and F10 come as system keys; they are taken only while a key setting waits for one, so
    // that Alt+F4 and Alt+Tab keep working.
    if (msg == WM_SYSKEYDOWN && g_open && g_capture >= 0) { add((int)m->wParam, (m->lParam & (1 << 30)) != 0); return true; }
    if (msg == WM_SYSKEYUP && g_open && g_capture >= 0) return true;
    if (msg == WM_MBUTTONDOWN && g_capture >= 0) add(VK_MBUTTON, false);
    if (msg == WM_XBUTTONDOWN && g_capture >= 0) add(GET_XBUTTON_WPARAM(m->wParam) == XBUTTON2 ? VK_XBUTTON2 : VK_XBUTTON1, false);
    if (msg == WM_KEYUP || msg == WM_CHAR || msg == WM_DEADCHAR) return true;
    if (msg == WM_MOUSEWHEEL) { if (g_open) g_wheel += GET_WHEEL_DELTA_WPARAM(m->wParam); return true; }
    if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) return true;
    return false;
}

// The text box events, and the keyboard opening by itself while the controller is in use.
static void KeyboardFrame() {
    LONG ev = InterlockedExchange(&g_boxEvent, 0);
    if (ev == 1) {
        if (!g_box) Log("[keyboard] a text box is shown");
        g_box = true;
        g_kbDismissed = false;
        g_kfresh = true;
    } else if (ev == 2) {
        if (g_box) Log("[keyboard] the text box is hidden");
        g_box = false;
        if (g_open && g_page == 2) KbClose(true, "text box hidden");
    }
    bool hint = false;
    if (g_box && !g_open && !g_release) {
        XINPUT_GAMEPAD p;
        WORD b = PadPeek(&p) ? p.wButtons : 0, press = b & ~g_hintPrev;
        g_hintPrev = b;
        int last = PadLastUsed();
        bool pad = last == 1 || (last < 0 && PadLast());
        if (press & XINPUT_GAMEPAD_Y) KeyboardOpen("Y");
        else if (pad && !g_kbDismissed) KeyboardOpen("controller in use");
        else hint = pad || PadLast() != nullptr;
    } else g_hintPrev = 0xffff;                          // a button held when the box appears is not a press
    if (hint && !g_hint) PublishHint();
    g_hint = hint;
}

// The update page opens by itself, once, two seconds after the main menu is shown.
static void UpdateFrame() {
    if (g_uShown || g_open || g_release) return;
    DWORD menu = UpdateMainMenuAt();
    if (!menu || GetTickCount() - menu < 2000) return;
    UpdateStatus u;
    UpdateStatusGet(&u);
    if (u.state != UPD_AVAILABLE) return;
    g_uShown = true;
    g_page = 4;
    g_ufocus = 0;
    OpenCommon();
    Log("[update] page shown");
}

void SettingsFrame() {
    if (!g_enabled) return;
    if (g_kbOn) KeyboardFrame();
    UpdateFrame();
    if (!g_open) {
        if (g_release && (!AnythingHeld() || GetTickCount() - g_closedAt > 1500)) {
            g_release = false;
            Log("[settings] input back to the game after %u ms", (unsigned)(GetTickCount() - g_closedAt));
        }
        return;
    }
    DWORD c = Guard([&] {
        HandlePad();
        for (int i = 0; i < g_nKeys && g_open; i++) HandleKey(g_keys[i]);
        g_nKeys = 0;
        if (int k = TestKey()) HandleKey(k);
        if (g_open) HandleMouse();
        while (g_open && g_wheel >= 120) { g_wheel -= 120; if (!g_confirm && g_scroll > 0) g_scroll--; }
        while (g_open && g_wheel <= -120) {
            g_wheel += 120;
            int idx[ITEMS], n = TabItems(g_tab, idx);
            if (!g_confirm && g_scroll + VISIBLE < n) g_scroll++;
        }
        if (g_open && g_area == A_ROWS) {                // keep the focus on a visible row after scrolling
            if (g_row < g_scroll) g_row = g_scroll;
            if (g_row >= g_scroll + VISIBLE) g_row = g_scroll + VISIBLE - 1;
        }
        if (g_open) Publish();
    });
    if (c) {
        Log("[settings] raised %08x, page closed", c);
        Close();
    }
}

void SettingsPresent(IDirect3DDevice9* dev) {
    if ((!g_open && !g_hint) || g_broken) return;
    auto cs = (CRITICAL_SECTION*)0x92b500;               // the engine's device lock
    if (!TryEnterCriticalSection(cs)) return;
    DWORD inner = Guard([&] { if (dev->TestCooperativeLevel() == D3D_OK) Draw(dev); });
    LeaveCriticalSection(cs);
    if (inner) {
        g_broken = true;
        Log("[settings] drawing raised %08x, page off", inner);
    }
}

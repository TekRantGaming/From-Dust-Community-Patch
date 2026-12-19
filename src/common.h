#pragma once
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <type_traits>

struct Config {
    int offline = 1, debug = 0;
    int skipVideos = 1, skipCinematics = 1, autoSkipCinematics = 0;
    int skipKeys[8] = {};
    int skipButtons = 1;
};
extern Config cfg;
extern char g_dir[MAX_PATH];

void Log(const char* fmt, ...);
bool Foreground();                                              // the game has the focus
int IniInt(const char* section, const char* key, int def);
int IniKeys(const char* section, const char* key, const char* def, int* out, int max);
int IniKeyName(const char* name);                               // "F5" to a key code, 0 if unknown
const char* IniPath();   // "Space, F5" to key codes
float IniFloat(const char* section, const char* key, float def);

// ---- patching ---------------------------------------------------------------
bool BytesMatch(uintptr_t va, const char* hexPattern);          // "55 8b ?? ec"
bool WriteMem(uintptr_t va, const void* src, size_t n);
// Writes `bytes` if the current bytes match `expect`.
bool Patch(const char* name, uintptr_t va, const char* expect, const char* bytes);
// Inline hook over `n` bytes (whole, position independent instructions). Returns a trampoline,
// or null if the current bytes do not match `expect`.
void* Hook(const char* name, uintptr_t va, const char* expect, int n, void* to);
// Import hook on a module; returns the previous pointer.
void* HookIAT(HMODULE mod, const char* dll, const char* fn, void* to);

template <class T> inline T& At(uintptr_t a) { return *reinterpret_cast<T*>(a); }

// ---- structured exceptions ------------------------------------------------------
// Runs fn(ctx). Returns 0, or the code of the exception it raised (the rest of fn is skipped).
// Works with MSVC (__try) and with clang/MinGW (a hand-made SEH frame, seh.cpp).
extern "C" DWORD __cdecl SehGuarded(void(__cdecl* fn)(void*), void* ctx);
template <class F> inline DWORD Guard(F&& f) {
    typedef typename std::remove_reference<F>::type L;
    return SehGuarded([](void* c) { (*static_cast<L*>(c))(); }, (void*)&f);
}

// ---- gameplay DLL (dustai.win32.f.dll), relocatable ---------------------------
// Addresses are those of the 27 Feb 2012 build. The Steam version has the 5 Sep 2011 build.
extern uintptr_t g_dust;                                          // actual base or 0
extern bool g_dust2011;
uintptr_t Dust(uintptr_t va);                                     // 0 if the loaded build lacks it
inline int Off(int y2012, int y2011) { return g_dust2011 ? y2011 : y2012; }   // field offset
inline uintptr_t Game() { return g_dust ? At<uintptr_t>(Dust(0x1017a89c)) : 0; }

// ---- features -----------------------------------------------------------------
void CutscenesInit();
void CutscenesFrame(bool foreground);
void CutscenesDustLoaded();
void MouseInit();
void MouseFrame();
void MousePreFrame();
void CursorInit();
void PointerInit();
void PointerToggle();
bool PointerReady();
void PointerShow(float x, float y);
void CursorDustLoaded();
extern volatile int g_curOver;
extern volatile float g_curDx, g_curDy;
void MouseDustLoaded();
void CameraInit();
void CameraReload();
void CameraDustLoaded();
void FrameInit();
void RatesInit();
void HangInit();
void QualityInit();
void QualityDustLoaded();
void WaterInit();
void DisplayInit();
void JobsInit(uintptr_t kernel);
void JobsUnloaded();
void JobStats(char* out, int size);
extern volatile LONG g_beat;
extern const char* volatile g_doing;
void RatesDustLoaded();
void RatesPreFrame();
void FrameDustLoaded();
extern bool g_rotateInPlace;                                      // the camera does not turn around the cursor
void Camera2011DustLoaded();                                      // after MouseDustLoaded, before CursorDustLoaded
extern bool g_cam2011;                                            // the 2011 camera is panned by camera2011.cpp
extern volatile int g_panned;
void __cdecl PanPointer(float* out);
void EditorInit();
void EditorFrame(bool foreground);
void EditorDustLoaded();
void SandboxInit();
void SandboxFrame(bool foreground);
void SandboxDustLoaded();
bool SandboxActive();
enum { PANEL_TEXT, PANEL_HEAD, PANEL_ON, PANEL_DIM, PANEL_SEL, PANEL_SEL_ON };     // SEL: the row chosen with the D-pad
struct PanelLine { int style; char key[12], text[52]; };          // zeroed before filling
void PanelInit();
void PanelShow(const PanelLine* lines, int n);                    // visible for half a second
void PanelHide();
bool PanelVisible();
void PanelDraw(struct IDirect3DDevice9* d, int width, int height);
void FreeplayInit();
// kbm.cpp: patches for keyboard and mouse only, restored while a gamepad is in use
uintptr_t Controls();                                             // the game's control settings, or 0
int KbmMode();                                                    // 1 keyboard and mouse, 0 gamepad, -1 unknown
void KbmReset();
bool KbmPatch(const char* name, uintptr_t va, const char* expect, const char* bytes);
void KbmSync();
// pad.cpp: XInput for the game from any slot, PlayStation controllers, automatic control scheme
enum { PROMPTS_XBOX360, PROMPTS_XBOX, PROMPTS_PLAYSTATION };
void PadInit();
void PadFrame(bool foreground);
void PadMouseCounts(int dx, int dy);
const struct _XINPUT_GAMEPAD* PadLast();                          // the controller in use, or null
int PadLastUsed();                                                // 1 the controller was used last, 0 the keyboard or mouse, -1 neither yet
// prompts.cpp: Xbox Series / PlayStation button prompts
void PromptsInit();
void PromptsDustLoaded();
void PromptsSetStyle(int style);
void PromptsFrame();
void PromptsPresent(struct IDirect3DDevice9* dev);
// testhook.cpp: development harness, only with the FD_TEST_DIR environment variable
void RenderHookDevice(struct IDirect3DDevice9* dev);                // render.cpp
void RenderTrace(int frames);
void RenderTestUpscaler(int u);                                   // test: 0 off (the engine's stretch), 1 FSR, 2 NIS
void RenderInit();
bool LargeAddressAware();
void RenderReload();                                              // settings page
bool RenderNeedsRestart();                                        // a new scene size waits for a restart
void RenderLost();                                                // before Reset
void RenderReset(struct IDirect3DDevice9* dev);                   // after it
// textures.cpp: the upscaled texture builder and loader
enum { TEX_IDLE, TEX_RUNNING, TEX_PAUSED, TEX_STOPPING, TEX_DONE, TEX_FAILED };
struct TexStatus { int state; int done, total; float fraction, startFraction; DWORD started, runStart, pausedMs; char current[64]; char error[160]; };
void TexturesInit();
void TexturesReload();                                            // settings page
void TexturesStart();                                             // start, or go on after a pause
void TexturesPause();
void TexturesCancel();
void TexturesStatusGet(TexStatus* out);
int TexturesBuiltCount();
int TexturesDelete();                                             // -1 while building
void TexturesStats(char* out, int size);
void TexturesTest(const char* name, const char* dir);
void TexturesLock(struct IDirect3DTexture9* t, UINT level, const struct _D3DLOCKED_RECT* r, const RECT* rect, DWORD flags);
void TexturesUnlock(struct IDirect3DTexture9* t, UINT level);     // before prompts.cpp changes the level
void TexturesUpdate(struct IDirect3DBaseTexture9* src, struct IDirect3DBaseTexture9* dst);
struct IDirect3DBaseTexture9* TexturesSwap(struct IDirect3DBaseTexture9* t);
int PromptsStyle();                                               // prompts.cpp: the look shown now
bool PromptsStyled(const uint8_t* level0, int w, int h, int bytes, int style, uint8_t* out);
void UiScaleInit();                                               // uiscale.cpp
void MenuInit();                                                  // menu.cpp
void MenuDustLoaded();
void SettingsInit();                                              // settings.cpp
void SettingsOpen();
void ProjectsOpen();                                              // More from TRG Studios (settings.cpp draws it)
struct ProjectInfo { const char* name; const char* repo; const char* initials; const char* art; };   // projects.cpp
const ProjectInfo* ProjectsList(int* n);                          // [0] is the featured one
void ProjectsArtStart();
LONG ProjectsArtVersion();
void ProjectsArtLock();
void ProjectsArtUnlock();
bool ProjectsArt(int i, const uint32_t** px, int* w, int* h);     // premultiplied BGRA, under ProjectsArtLock
void ProjectsOpenUrl(const char* url);
// achievements.cpp: the Xbox 360 achievements, unlocked by the game's own rules
enum { ACH_COUNT = 12 };
#define ACH_TOAST_SECONDS 5.9f
struct AchInfo { const char* name; const char* desc; int points; };
void AchievementsInit();
void AchievementsReload();                                        // settings page
void AchievementsFrame();
void AchievementsDustLoaded();
const AchInfo* AchievementsList(int* n);
uint32_t AchievementsMask();                                      // bit i: unlocked
uint32_t AchievementWhen(int i);                                  // unix time, 0 locked
bool AchievementsMenuOn();                                        // [Interface] AchievementsMenu
bool AchievementsToast(int* id, float* t);                        // the notification to draw, seconds shown
bool AchievementsToastPending();
void AchievementsChime();
LONG AchievementsIconVersion();
void AchievementsIconLock();
void AchievementsIconUnlock();
bool AchievementsIcon(int i, bool locked, const uint32_t** px, int* w, int* h);   // premultiplied BGRA, under the lock
void AchievementsTest(int id, int how);                           // 0 the game, 1 the list, 2 the profile flag
void AchievementsOpen();                                          // the page (settings.cpp draws it)
void AchievementsPresent(struct IDirect3DDevice9* dev);           // the notification (settings.cpp)
bool SettingsActive();                                            // the page is shown
bool SettingsDrawn();                                             // the page or the keyboard hint is shown
void SettingsTextBox(bool shown);                                 // a text box is shown or hidden (menu.cpp)
bool SettingsKeyboardOn();                                        // [Controller] OnScreenKeyboard
bool SettingsBlocking();                                          // the game gets no input
void SettingsFrame();                                             // main thread, every frame
void SettingsPresent(struct IDirect3DDevice9* dev);
void SettingsHookInput(void* directInput8);                       // from DirectInput8Create
bool SettingsMessage(MSG* m);                                     // true: the page takes it
bool PadPeek(struct _XINPUT_GAMEPAD* out);                             // pad.cpp
void PadSetVibration(bool on);
void PadSetPrompts(int style);                                    // -1 auto
int PadPromptStyle();
void PointerSetSize(int px);
void TestInit();
void FrameSetFps(int fps);                                        // frame.cpp
bool TestActive();
bool TestKbmUsed();
int TestWheel();                                                 // the harness mouse wheel, once
bool TestMouse(POINT* client, bool* down);                        // the harness pointer, if on
int TestKey();
void TestFrame();
bool TestShotPending();
void TestPresent(struct IDirect3DDevice9* dev);
void FreeplayFrame(bool foreground);
void FreeplayDustLoaded();
bool FreeplayActive();
bool FreeplayOn();                                                // [Sandbox] Sandbox=1
void FreeplayMenu(bool sandbox);                                  // the challenge menu shows every map (Sandbox) or the challenges

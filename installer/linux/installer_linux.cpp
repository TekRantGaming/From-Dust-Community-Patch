// From Dust Community Patch by TRG: the Linux installer (an AppImage).
//
// The same job and look as installer.cpp on Windows: it finds From Dust in Steam's libraries (native,
// Flatpak, Snap) and in Wine prefixes where Ubisoft Connect put it (Lutris, Heroic, Bottles, Proton),
// or takes a folder chosen in its own folder browser, and installs, updates or removes the patch there.
// Proton loads the patch's dinput8.dll from the game's folder by itself, so nothing else is set.
//
// Its window is drawn by SDL2, loaded at run time (SteamOS, Bazzite and the usual desktops have it), its
// text from font.bin (Noto Sans, baked by tools/installer/bake_font.py), so the AppImage brings no
// libraries. It works with the mouse, a touch screen, the keyboard and a controller, also in Steam's
// game mode (gamescope), where it fills the screen.
//
//   (no arguments)                  the window
//   --install <dir> [--no-laa]      installs without the window, --uninstall <dir> removes, --detect lists
// For development: --test-render <dir> draws every screen to <dir>/screen-*.bmp; --log <file> writes what
// happened; --home <dir>, --steam-root <dir> say where to look; --payload <dir> where the files are
// (default: payload/ beside the program).
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>
#include "../../src/version.h"
#include "../../src/releases.h"

namespace {

typedef std::string S;
const char kExe[] = "From_Dust.exe";
const char kProduct[] = "From Dust: Community Patch";       // the DLL's ProductName

// ---- files --------------------------------------------------------------------------------------------
struct Payload { const char* name; bool keep; };              // keep: an existing file is the player's (settings)
const Payload kFiles[] = {
    { "dinput8.dll", false },
    { "FromDust.CommunityPatch.ini", true },
    { "FromDust.CommunityPatch.esrgan.bin", false },
    { "FromDust.CommunityPatch.prompts-xbox.dds", false },
    { "FromDust.CommunityPatch.prompts-playstation.dds", false },
    { "FromDust.CommunityPatch.prompts-hud.bin", false },
    { "FromDust.CommunityPatch.license.txt", false },
    { "FromDust.CommunityPatch.third-party.txt", false },
};
const int kFileCount = sizeof kFiles / sizeof *kFiles;

S Join(const S& a, const S& b) { return a.empty() ? b : a.back() == '/' ? a + b : a + "/" + b; }
bool Exists(const S& p) { struct stat st; return stat(p.c_str(), &st) == 0; }
bool IsDir(const S& p) { struct stat st; return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode); }
bool IsFile(const S& p) { struct stat st; return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode); }
S Real(const S& p) { char b[PATH_MAX]; return realpath(p.c_str(), b) ? S(b) : p; }
S Parent(const S& p) { size_t i = p.find_last_of('/'); return i == S::npos ? "" : i == 0 ? "/" : p.substr(0, i); }
S Lower(S s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
bool Read(const S& path, std::vector<uint8_t>& out, size_t cap = 64u << 20) {
    out.clear();
    int f = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (f < 0) return false;
    uint8_t buf[65536];
    for (;;) {
        ssize_t n = read(f, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        out.insert(out.end(), buf, buf + n);
        if (out.size() > cap) { close(f); return false; }
    }
    close(f);
    return true;
}
S ReadText(const S& path) { std::vector<uint8_t> b; Read(path, b, 8u << 20); return S(b.begin(), b.end()); }
std::vector<S> List(const S& dir, bool dirsOnly) {
    std::vector<S> out;
    DIR* d = opendir(dir.c_str());
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (dirsOnly && !IsDir(Join(dir, e->d_name))) continue;
        out.push_back(e->d_name);
    }
    closedir(d);
    return out;
}

S g_log;
void Say(const char* fmt, ...) {
    char b[2048];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    if (g_log.empty()) return;
    FILE* f = fopen(g_log.c_str(), "ab");
    if (f) { fprintf(f, "%s\n", b); fclose(f); }
}

// Writes through a .new file and a rename, so a failure leaves the old file whole.
int WriteAll(const S& path, const void* data, size_t size) {
    S tmp = path + ".new";
    int f = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (f < 0) return errno;
    const uint8_t* p = (const uint8_t*)data;
    size_t left = size;
    int e = 0;
    while (left) {
        ssize_t n = write(f, p, left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { e = n < 0 ? errno : EIO; break; }
        p += n;
        left -= (size_t)n;
    }
    if (!e && fsync(f)) e = errno;
    close(f);
    if (!e && rename(tmp.c_str(), path.c_str())) e = errno;
    if (e) unlink(tmp.c_str());
    return e;
}

// The version of the patch in a DLL, or "" when the DLL is not the patch's. The version resource
// holds UTF-16 strings: the product name, then "ProductVersion" and its value, 4-byte aligned.
std::vector<uint8_t> U16(const char* s) { std::vector<uint8_t> v; for (; *s; s++) { v.push_back((uint8_t)*s); v.push_back(0); } return v; }
S PatchVersion(const S& dll) {
    std::vector<uint8_t> b;
    if (!Read(dll, b, 32u << 20)) return "";
    auto name = U16(kProduct), key = U16("ProductVersion");
    if (std::search(b.begin(), b.end(), name.begin(), name.end()) == b.end()) return "";
    auto it = std::search(b.begin(), b.end(), key.begin(), key.end());
    if (it == b.end()) return "?";
    size_t i = (size_t)(it - b.begin()) + key.size() + 2;
    while (i % 4) i++;
    S v;
    for (; i + 1 < b.size() && (b[i] || b[i + 1]) && v.size() < 32; i += 2) v += (char)b[i];
    return v.empty() ? "?" : v;
}

// ---- finding the game -----------------------------------------------------------------------------------
struct Install { S kind, dir, version; };
S g_home, g_steamRoot;

std::vector<S> SteamLibraries(const S& root) {
    std::vector<S> out = { root };
    S vdf = ReadText(Join(root, "steamapps/libraryfolders.vdf"));
    for (size_t at = 0; (at = vdf.find("\"path\"", at)) != S::npos; at += 6) {
        size_t a = vdf.find('"', at + 6);
        if (a == S::npos) break;
        S v;
        for (size_t b = a + 1; b < vdf.size() && vdf[b] != '"'; b++) {
            if (vdf[b] == '\\' && b + 1 < vdf.size()) b++;
            v += vdf[b];
        }
        if (!v.empty()) out.push_back(v);
    }
    return out;
}

const char kUbiGame[] = "drive_c/Program Files (x86)/Ubisoft/Ubisoft Game Launcher/games/From Dust";

std::vector<Install> Detect() {
    std::vector<Install> found;
    std::vector<S> seen;
    auto add = [&](const S& kind, const S& dir) {
        if (!IsFile(Join(dir, kExe))) return;
        S r = Real(dir);
        for (auto& s : seen) if (s == r) return;
        seen.push_back(r);
        found.push_back({ kind, r, PatchVersion(Join(r, "dinput8.dll")) });
    };
    struct Root { S path, kind; };
    std::vector<Root> roots;
    if (!g_steamRoot.empty()) roots.push_back({ g_steamRoot, "Steam" });
    const S& h = g_home;
    roots.push_back({ h + "/.local/share/Steam", "Steam" });
    roots.push_back({ h + "/.steam/steam", "Steam" });
    roots.push_back({ h + "/.steam/root", "Steam" });
    roots.push_back({ h + "/.var/app/com.valvesoftware.Steam/.local/share/Steam", "Steam (Flatpak)" });
    roots.push_back({ h + "/.var/app/com.valvesoftware.Steam/data/Steam", "Steam (Flatpak)" });
    roots.push_back({ h + "/snap/steam/common/.local/share/Steam", "Steam (Snap)" });
    std::vector<S> libsSeen;
    for (auto& r : roots) {
        if (!IsDir(r.path)) continue;
        for (auto& lib : SteamLibraries(r.path)) {
            S rl = Real(lib);
            if (std::find(libsSeen.begin(), libsSeen.end(), rl) != libsSeen.end()) continue;
            libsSeen.push_back(rl);
            add(r.kind, Join(rl, "steamapps/common/From Dust"));
            S cd = Join(rl, "steamapps/compatdata");                 // Ubisoft Connect added to Steam, under Proton
            for (auto& id : List(cd, true)) add("Ubisoft Connect (Proton)", Join(Join(Join(cd, id), "pfx"), kUbiGame));
        }
    }
    add("Ubisoft Connect (Wine)", Join(h + "/.wine", kUbiGame));
    for (auto& g : List(h + "/Games", true)) {                       // Lutris
        add("Ubisoft Connect (Lutris)", Join(Join(h + "/Games", g), kUbiGame));
    }
    for (const char* base : { "/Games/Heroic/Prefixes", "/Games/Heroic/Prefixes/default" })
        for (auto& p : List(h + base, true)) add("Ubisoft Connect (Heroic)", Join(Join(h + base, p), kUbiGame));
    S bottles = h + "/.local/share/bottles/bottles";
    for (auto& b : List(bottles, true)) add("Ubisoft Connect (Bottles)", Join(Join(bottles, b), kUbiGame));
    S fbottles = h + "/.var/app/com.usebottles.bottles/data/bottles/bottles";
    for (auto& b : List(fbottles, true)) add("Ubisoft Connect (Bottles)", Join(Join(fbottles, b), kUbiGame));
    return found;
}

// ---- installing -----------------------------------------------------------------------------------------
S g_payload;
struct Result { bool ok; S message; };
typedef void (*Progress)(float done, const char* step);

bool GameRunning() {
    for (auto& pid : List("/proc", false)) {
        if (pid.empty() || pid[0] < '0' || pid[0] > '9') continue;
        std::vector<uint8_t> b;
        if (!Read("/proc/" + pid + "/cmdline", b, 1 << 16)) continue;
        S c(b.begin(), b.end());
        if (c.find(kExe) != S::npos && c.find("--install") == S::npos) return true;
    }
    return false;
}

Result Fail(int e, const S& what) {
    Result r = { false, "" };
    if (e == EACCES || e == EPERM || e == EROFS) r.message = what + ": no permission to write in the game's folder.";
    else if (e == ENOSPC) r.message = what + ": the disk is full.";
    else r.message = what + " failed (" + strerror(e) + ").";
    Say("error: %s", r.message.c_str());
    return r;
}

// The PE header checksum, as the linker writes it: 16-bit sums with the carry folded in, plus the length.
uint32_t PeChecksum(const std::vector<uint8_t>& b, size_t at) {
    uint64_t sum = 0;
    for (size_t i = 0; i + 1 < b.size(); i += 2) {
        if (i == at || i == at + 2) continue;
        sum += (uint32_t)b[i] | (uint32_t)b[i + 1] << 8;
        sum = (sum & 0xffff) + (sum >> 16);
    }
    if (b.size() & 1) { sum += b.back(); sum = (sum & 0xffff) + (sum >> 16); }
    sum = (sum & 0xffff) + (sum >> 16);
    return (uint32_t)(sum + b.size());
}
// Large address aware: lets the 32-bit game use 4 GB instead of 2 (the upscaled textures need it).
// -1: not a PE file; else an errno, 0 when done. *changed says whether the flag was changed.
int SetLargeAddressAware(const S& exe, bool on, bool* changed) {
    *changed = false;
    std::vector<uint8_t> b;
    if (!Read(exe, b)) return errno ? errno : EIO;
    if (b.size() < 512) return -1;
    uint32_t pe;
    memcpy(&pe, &b[0x3c], 4);
    if (pe + 0x60 > b.size() || memcmp(&b[pe], "PE\0\0", 4)) return -1;
    uint16_t ch;
    memcpy(&ch, &b[pe + 0x16], 2);
    uint16_t want = on ? (ch | 0x20) : (ch & ~0x20);
    if (want == ch) return 0;
    memcpy(&b[pe + 0x16], &want, 2);
    uint32_t sum = PeChecksum(b, pe + 0x58);
    memcpy(&b[pe + 0x58], &sum, 4);
    struct stat st;
    stat(exe.c_str(), &st);
    int e = WriteAll(exe, b.data(), b.size());
    if (!e) { chmod(exe.c_str(), st.st_mode & 07777); *changed = true; }
    return e;
}
bool IsLargeAddressAware(const S& exe) {
    std::vector<uint8_t> b;
    if (!Read(exe, b, 1 << 20) && b.size() < 4096) return false;
    if (b.size() < 512) return false;
    uint32_t pe;
    memcpy(&pe, &b[0x3c], 4);
    if (pe + 0x18 > b.size()) return false;
    uint16_t ch;
    memcpy(&ch, &b[pe + 0x16], 2);
    return (ch & 0x20) != 0;
}
int CopyFile(const S& from, const S& to) {
    std::vector<uint8_t> b;
    if (!Read(from, b)) return errno ? errno : EIO;
    return WriteAll(to, b.data(), b.size());
}

Result DoInstall(const S& dir, bool laa, Progress progress) {
    Say("install to %s (4 GB: %s)", dir.c_str(), laa ? "yes" : "no");
    if (!IsFile(Join(dir, kExe))) return { false, "From_Dust.exe is not in this folder. Choose the folder the game is installed in." };
    if (GameRunning()) return { false, "From Dust is running. Close the game, then try again." };
    S dll = Join(dir, "dinput8.dll");
    if (Exists(dll) && PatchVersion(dll).empty()) {                 // someone else's dinput8.dll: kept beside it
        S keep = Join(dir, "dinput8.dll.backup");
        for (int i = 2; Exists(keep); i++) keep = Join(dir, "dinput8.dll.backup" + std::to_string(i));
        if (rename(dll.c_str(), keep.c_str())) return Fail(errno, "Keeping the other dinput8.dll");
        Say("another dinput8.dll moved to %s", keep.c_str());
    }
    for (int i = 0; i < kFileCount; i++) {
        const Payload& f = kFiles[i];
        S path = Join(dir, f.name);
        if (progress) progress((float)i / (kFileCount + 1), f.name);
        if (f.keep && Exists(path)) { Say("kept %s", f.name); continue; }
        std::vector<uint8_t> b;
        if (!Read(Join(g_payload, f.name), b) || b.empty()) return { false, S("This installer is damaged: ") + f.name + " is missing from it." };
        if (int e = WriteAll(path, b.data(), b.size())) return Fail(e, S("Writing ") + f.name);
        Say("wrote %s (%zu bytes)", f.name, b.size());
        usleep(30000);                                               // lets the bar be seen
    }
    if (progress) progress((float)kFileCount / (kFileCount + 1), "From_Dust.exe");
    S exe = Join(dir, kExe), marker = Join(dir, "FromDust.CommunityPatch.laa");
    if (laa) {
        if (!IsLargeAddressAware(exe)) {
            S backup = exe + ".backup";
            bool ours = !Exists(backup);                             // a backup that was there already is not ours to remove
            if (ours) if (int e = CopyFile(exe, backup)) return Fail(e, "Backing up From_Dust.exe");
            bool changed;
            int e = SetLargeAddressAware(exe, true, &changed);
            if (e == -1) return { false, "From_Dust.exe is not a Windows program. Choose the folder the game is installed in." };
            if (e) return Fail(e, "Setting From_Dust.exe to use 4 GB");
            if (changed) { WriteAll(marker, ours ? "2" : "1", 1); Say("From_Dust.exe set to use 4 GB (backup: From_Dust.exe.backup)"); }
        } else Say("From_Dust.exe already uses 4 GB");
    }
    if (progress) progress(1, "");
    return { true, "" };
}

void RemoveTree(const S& p) {
    struct stat st;
    if (lstat(p.c_str(), &st)) return;
    if (S_ISDIR(st.st_mode)) {
        for (auto& n : List(p, false)) RemoveTree(Join(p, n));
        rmdir(p.c_str());
    } else unlink(p.c_str());
}

Result DoUninstall(const S& dir, Progress progress) {
    Say("uninstall from %s", dir.c_str());
    if (GameRunning()) return { false, "From Dust is running. Close the game, then try again." };
    S dll = Join(dir, "dinput8.dll");
    if (progress) progress(0.1f, "dinput8.dll");
    if (Exists(dll) && !PatchVersion(dll).empty()) {
        if (unlink(dll.c_str())) return Fail(errno, "Removing dinput8.dll");
        Say("removed dinput8.dll");
        S keep = Join(dir, "dinput8.dll.backup");
        if (Exists(keep) && !rename(keep.c_str(), dll.c_str())) Say("the earlier dinput8.dll is back");
    }
    S exe = Join(dir, kExe), marker = Join(dir, "FromDust.CommunityPatch.laa");
    if (progress) progress(0.3f, "From_Dust.exe");
    if (Exists(marker)) {                                            // the 4 GB setting was the installer's: taken back
        bool changed;
        int e = SetLargeAddressAware(exe, false, &changed);
        if (e > 0) return Fail(e, "Putting From_Dust.exe back");
        if (ReadText(marker) == "2") unlink((exe + ".backup").c_str());
        Say("From_Dust.exe back to 2 GB");
    }
    if (progress) progress(0.5f, "FromDust.CommunityPatch files");
    auto names = List(dir, false);
    std::sort(names.begin(), names.end());
    for (auto& n : names) {
        if (n.compare(0, 24, "FromDust.CommunityPatch.") != 0) continue;
        RemoveTree(Join(dir, n));
        if (Exists(Join(dir, n))) return Fail(errno ? errno : EIO, "Removing " + n);
        Say("removed %s", n.c_str());
    }
    if (progress) progress(1, "");
    return { true, "" };
}

// ---- drawing ---------------------------------------------------------------------------------------------
struct RectF { float x0, y0, x1, y1; bool in(float x, float y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; } };

struct Canvas {
    uint32_t* px;
    int w, h;
    static uint32_t Pm(int r, int g, int b, float a) {
        int A = (int)(a * 255 + 0.5f);
        return (uint32_t)A << 24 | (uint32_t)(r * A / 255) << 16 | (uint32_t)(g * A / 255) << 8 | (uint32_t)(b * A / 255);
    }
    static uint32_t Over(uint32_t s, uint32_t d, int cov) {
        if (cov <= 0) return d;
        uint32_t sa = (s >> 24) * cov >> 8, inv = 255 - sa;
        uint32_t r = (((s >> 16) & 255) * cov >> 8) + (((d >> 16) & 255) * inv + 127) / 255;
        uint32_t g = (((s >> 8) & 255) * cov >> 8) + (((d >> 8) & 255) * inv + 127) / 255;
        uint32_t b = ((s & 255) * cov >> 8) + ((d & 255) * inv + 127) / 255;
        uint32_t a = sa + ((d >> 24) * inv + 127) / 255;
        return (a > 255 ? 255 : a) << 24 | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
    }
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
    void Ring(float cx, float cy, float rad, float width, uint32_t c) {
        int x0 = (int)(cx - rad - 2), x1 = (int)(cx + rad + 2), y0 = (int)(cy - rad - 2), y1 = (int)(cy + rad + 2);
        for (int y = y0 < 0 ? 0 : y0; y < y1 && y < h; y++)
            for (int x = x0 < 0 ? 0 : x0; x < x1 && x < w; x++) {
                float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
                float cov = fminf(fminf(d - (rad - width) + 0.5f, rad - d + 0.5f), 1.f);
                if (cov > 0) px[y * w + x] = Over(c, px[y * w + x], (int)(cov * 256));
            }
    }
    void Line(float ax, float ay, float bx, float by, float width, uint32_t c) {
        int x0 = (int)(fminf(ax, bx) - width - 1), x1 = (int)(fmaxf(ax, bx) + width + 2);
        int y0 = (int)(fminf(ay, by) - width - 1), y1 = (int)(fmaxf(ay, by) + width + 2);
        float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
        for (int y = y0 < 0 ? 0 : y0; y < y1 && y < h; y++)
            for (int x = x0 < 0 ? 0 : x0; x < x1 && x < w; x++) {
                float qx = x + 0.5f - ax, qy = y + 0.5f - ay, t = len2 > 0 ? fmaxf(0.f, fminf(1.f, (qx * dx + qy * dy) / len2)) : 0;
                float ex = qx - t * dx, ey = qy - t * dy, d = sqrtf(ex * ex + ey * ey);
                float cov = fminf(width / 2 - d + 0.5f, 1.f);
                if (cov > 0) px[y * w + x] = Over(c, px[y * w + x], (int)(cov * 256));
            }
    }
};

// font.bin: see bake_font.py.
struct Font {
    std::vector<uint8_t> d;
    uint32_t nw = 0, ns = 0, nc = 0;
    std::vector<uint16_t> sizes;
    std::vector<uint32_t> cps;
    size_t tables = 0;
    bool Load(const S& path) {
        if (!Read(path, d) || d.size() < 16 || memcmp(d.data(), "FDF1", 4)) return false;
        memcpy(&nw, &d[4], 4); memcpy(&ns, &d[8], 4); memcpy(&nc, &d[12], 4);
        size_t at = 16;
        sizes.resize(ns); memcpy(sizes.data(), &d[at], ns * 2); at += ns * 2;
        cps.resize(nc); memcpy(cps.data(), &d[at], nc * 4); at += nc * 4;
        tables = at;
        return d.size() >= tables + (size_t)nw * ns * (4 + nc * 14);
    }
    struct Glyph { uint16_t w, h; int16_t left, top; uint16_t adv; uint32_t off; };
    const uint8_t* Table(int weight, int size) const { return &d[tables + ((size_t)weight * ns + size) * (4 + nc * 14)]; }
    int Index(uint32_t cp) const {
        if (cp >= 32 && cp < 127) return (int)(cp - 32);
        for (uint32_t i = 95; i < nc; i++) if (cps[i] == cp) return (int)i;
        return '?' - 32;
    }
    Glyph Get(const uint8_t* t, int i) const {
        Glyph g;
        const uint8_t* p = t + 4 + i * 14;
        memcpy(&g.w, p, 2); memcpy(&g.h, p + 2, 2); memcpy(&g.left, p + 4, 2); memcpy(&g.top, p + 6, 2);
        memcpy(&g.adv, p + 8, 2); memcpy(&g.off, p + 10, 4);
        return g;
    }
} g_font;

std::vector<uint32_t> Utf8(const S& s) {
    std::vector<uint32_t> out;
    for (size_t i = 0; i < s.size();) {
        uint8_t c = (uint8_t)s[i];
        uint32_t cp = c;
        int n = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : 0;
        if (n) cp = c & (0x3f >> n);
        i++;
        for (int k = 0; k < n && i < s.size(); k++, i++) cp = cp << 6 | ((uint8_t)s[i] & 0x3f);
        out.push_back(cp);
    }
    return out;
}

enum { W_LIGHT = 0, W_NORMAL = 1, W_SEMIBOLD = 2 };
// align 0 left, 1 centre, 2 right; y is the middle of the first line. Returns the widest line's width.
float Text(Canvas& cv, const S& str, float x, float y, float size, int weight, uint32_t color, int align, float wrap = 0, float spacing = 0) {
    if (str.empty() || g_font.d.empty()) return 0;
    int si = (int)g_font.ns - 1;
    for (int i = 0; i < (int)g_font.ns; i++) if (g_font.sizes[i] >= size * 0.97f) { si = i; break; }
    const uint8_t* t = g_font.Table(weight, si);
    float k = size / g_font.sizes[si];
    int16_t asc, desc;
    memcpy(&asc, t, 2);
    memcpy(&desc, t + 2, 2);
    auto cps = Utf8(str);
    auto adv = [&](uint32_t cp) { return g_font.Get(t, g_font.Index(cp)).adv / 64.f * k + spacing; };
    std::vector<std::pair<size_t, size_t>> lines;                    // [begin, end) in cps
    if (wrap <= 0) lines.push_back({ 0, cps.size() });
    else {
        size_t start = 0, lastSpace = S::npos;
        float w = 0;
        for (size_t i = 0; i < cps.size(); i++) {
            if (cps[i] == '\n') { lines.push_back({ start, i }); start = i + 1; w = 0; lastSpace = S::npos; continue; }
            if (cps[i] == ' ') lastSpace = i;
            w += adv(cps[i]);
            if (w > wrap && lastSpace != S::npos && lastSpace > start) {
                lines.push_back({ start, lastSpace });
                start = lastSpace + 1;
                lastSpace = S::npos;
                w = 0;
                for (size_t j = start; j <= i; j++) w += adv(cps[j]);
            }
        }
        lines.push_back({ start, cps.size() });
    }
    float lineH = (asc + desc) * k, top = y - lineH / 2, widest = 0;
    for (size_t li = 0; li < lines.size(); li++) {
        float lw = 0;
        for (size_t i = lines[li].first; i < lines[li].second; i++) lw += adv(cps[i]);
        widest = fmaxf(widest, lw);
        float pen = align == 1 ? x - lw / 2 : align == 2 ? x - lw : x;
        float base = top + li * lineH + asc * k;
        for (size_t i = lines[li].first; i < lines[li].second; i++) {
            Font::Glyph g = g_font.Get(t, g_font.Index(cps[i]));
            if (g.w && g.h) {
                const uint8_t* bm = &g_font.d[g.off];
                float gx = pen + g.left * k, gy = base - g.top * k;
                int x0 = (int)floorf(gx), x1 = (int)ceilf(gx + g.w * k), y0 = (int)floorf(gy), y1 = (int)ceilf(gy + g.h * k);
                for (int yy = y0 < 0 ? 0 : y0; yy < y1 && yy < cv.h; yy++) {
                    float sy = (yy + 0.5f - gy) / k - 0.5f;
                    int iy = (int)floorf(sy);
                    float fy = sy - iy;
                    for (int xx = x0 < 0 ? 0 : x0; xx < x1 && xx < cv.w; xx++) {
                        float sx = (xx + 0.5f - gx) / k - 0.5f;
                        int ix = (int)floorf(sx);
                        float fx = sx - ix;
                        auto at = [&](int a, int b) -> float { return a < 0 || b < 0 || a >= g.w || b >= g.h ? 0.f : bm[b * g.w + a]; };
                        float c = (at(ix, iy) * (1 - fx) + at(ix + 1, iy) * fx) * (1 - fy) + (at(ix, iy + 1) * (1 - fx) + at(ix + 1, iy + 1) * fx) * fy;
                        int cov = (int)(c + 0.5f);
                        if (cov > 0) cv.px[yy * cv.w + xx] = Canvas::Over(color, cv.px[yy * cv.w + xx], cov + (cov >> 7));
                    }
                }
            }
            pen += g.adv / 64.f * k + spacing;
        }
    }
    return widest;
}

// ---- the window's state ------------------------------------------------------------------------------------
enum Screen { S_MAIN, S_BROWSE, S_WORK, S_DONE, S_ERROR, S_NEWER, S_FETCH };   // S_NEWER: a newer AppImage is out
enum Hit { H_NONE, H_CLOSE, H_ROW0 = 10, H_BROWSE = 40, H_LAA, H_UNINSTALL, H_PRIMARY, H_SECONDARY, H_HOME = 60, H_DRIVES, H_LIST0 = 100 };

const float LW = 1000, LH = 640;                                 // the layout, in units
Screen g_screen = S_MAIN;
std::vector<Install> g_installs;
int g_sel = -1, g_focus = H_NONE;
bool g_laa = true, g_uninstalling, g_padSeen, g_fullscreen;
float g_progress;
S g_step, g_error, g_doneDir, g_doneKind;
releases::Release g_newer;                                      // the check at start found a newer release
bool g_fetchFailed;                                             // S_ERROR is about downloading it
std::vector<uint32_t> g_bg;
int g_bgW, g_bgH;

// the folder browser
S g_bdir;
struct Entry { S name; bool game; };
std::vector<Entry> g_bents;
int g_bscroll;
const int kRows = 5;

const uint32_t kWhite = Canvas::Pm(255, 255, 255, 1), kGrey = Canvas::Pm(178, 182, 190, 1), kDim = Canvas::Pm(128, 134, 146, 1);
const uint32_t kGold = Canvas::Pm(240, 196, 120, 1), kSand = Canvas::Pm(214, 170, 104, 1);

void Background(int w, int h, float s) {
    if (g_bgW == w && g_bgH == h) return;
    g_bg.assign((size_t)w * h, 0);
    g_bgW = w; g_bgH = h;
    for (int y = 0; y < h; y++) {
        float t = (float)y / h;
        for (int x = 0; x < w; x++) {
            float fx = (float)x / w;
            float r = 14 - 10 * t, g = 34 - 24 * t, b = 66 - 46 * t;
            float g1 = expf(-((fx - 0.72f) * (fx - 0.72f) * 5 + (t - 0.12f) * (t - 0.12f) * 9));
            r += 30 * g1; g += 70 * g1; b += 120 * g1;
            float g2 = expf(-((fx - 0.15f) * (fx - 0.15f) * 6 + (t - 1.0f) * (t - 1.0f) * 7));
            r += 70 * g2; g += 48 * g2; b += 22 * g2;
            float v = 1 - 0.35f * ((fx - 0.5f) * (fx - 0.5f) * 2.2f + (t - 0.45f) * (t - 0.45f) * 1.6f);
            auto c = [](float a) { return (uint32_t)(a < 0 ? 0 : a > 255 ? 255 : a); };
            g_bg[(size_t)y * w + x] = 0xFF000000u | c(r * v) << 16 | c(g * v) << 8 | c(b * v);
        }
    }
    Canvas cv = { g_bg.data(), w, h };
    uint32_t seed = 1943;
    for (int i = 0; i < 140; i++) {
        seed = seed * 1664525 + 1013904223;
        float x = (seed >> 8) % 10000 / 10000.f * w;
        seed = seed * 1664525 + 1013904223;
        float y = (seed >> 8) % 10000 / 10000.f * h;
        seed = seed * 1664525 + 1013904223;
        float a = 0.08f + (seed >> 8) % 100 / 100.f * 0.35f, r = (0.6f + (seed >> 16) % 100 / 100.f * 1.4f) * s;
        cv.RoundRect({ x - r, y - r, x + r, y + r }, r, Canvas::Pm(200, 220, 255, a));
    }
}

struct L {                                                      // layout units to pixels, centred in the window
    float s, ox, oy;
    float X(float u) const { return ox + u * s; }
    float Y(float u) const { return oy + u * s; }
    RectF R(float x0, float y0, float x1, float y1) const { return { X(x0), Y(y0), X(x1), Y(y1) }; }
};
L Layout(int w, int h) {
    float s = fminf(w / LW, h / LH);
    return { s, (w - LW * s) / 2, (h - LH * s) / 2 };
}

int RowsShown() { return (int)std::min<size_t>(g_installs.size(), 3); }
RectF RowRect(const L& l, int i) { return l.R(64, 236 + i * 66.f, 936, 296 + i * 66.f); }
RectF BrowseRect(const L& l) { float y = 236 + RowsShown() * 66.f + (g_installs.empty() ? 70 : 0); return l.R(64, y, 380, y + 46); }
RectF LaaRect(const L& l) { return l.R(64, 470, 760, 516); }
RectF CloseRect(const L& l) { return l.R(940, 18, 980, 58); }
RectF PrimaryRect(const L& l) { return l.R(686, 562, 936, 612); }
RectF SecondaryRect(const L& l) { return l.R(466, 562, 666, 612); }
RectF UninstallRect(const L& l) { return l.R(64, 562, 284, 612); }
RectF ListRect(const L& l) { return l.R(64, 262, 936, 262 + kRows * 44.f); }
RectF ListRow(const L& l, int vis) { return l.R(64, 262 + vis * 44.f, 936, 262 + vis * 44.f + 42); }
RectF HomeRect(const L& l) { return l.R(696, 190, 806, 230); }
RectF DrivesRect(const L& l) { return l.R(816, 190, 936, 230); }

// A path as the person knows it: their home folder as ~ (on Bazzite and Silverblue /home is /var/home).
S Shown(const S& p) {
    for (S h : { g_home, Real(g_home) })
        if (!h.empty() && h != "/" && p.compare(0, h.size(), h) == 0 && (p.size() == h.size() || p[h.size()] == '/')) return "~" + p.substr(h.size());
    return p;
}

bool SelHasPatch() { return g_sel >= 0 && g_sel < (int)g_installs.size() && !g_installs[g_sel].version.empty(); }
bool BrowseHasGame() { return IsFile(Join(g_bdir, kExe)); }
bool IsSteam(const S& kind) { return kind.compare(0, 5, "Steam") == 0; }
S PrimaryLabel() {
    if (g_screen == S_BROWSE) return "Use this folder";
    if (g_screen == S_DONE) return g_uninstalling || !IsSteam(g_doneKind) ? "Close" : "Play From Dust";
    if (g_screen == S_ERROR) return "Back";
    if (g_screen == S_NEWER) return "Get " + g_newer.version;
    if (!SelHasPatch()) return "Install";
    return g_installs[g_sel].version == VERSION ? "Reinstall" : "Update";
}
bool PrimaryEnabled() { return g_screen == S_BROWSE ? BrowseHasGame() : g_screen == S_MAIN ? g_sel >= 0 : true; }
bool HasSecondary() { return g_screen == S_BROWSE || g_screen == S_NEWER || (g_screen == S_DONE && !g_uninstalling && IsSteam(g_doneKind)); }

// What can be focused or clicked on the current screen.
struct Item { int id; RectF r; };
std::vector<Item> Items(const L& l) {
    std::vector<Item> v;
    if (g_fullscreen) v.push_back({ H_CLOSE, CloseRect(l) });
    if (g_screen == S_MAIN) {
        for (int i = 0; i < RowsShown(); i++) v.push_back({ H_ROW0 + i, RowRect(l, i) });
        v.push_back({ H_BROWSE, BrowseRect(l) });
        v.push_back({ H_LAA, LaaRect(l) });
        if (SelHasPatch()) v.push_back({ H_UNINSTALL, UninstallRect(l) });
        if (PrimaryEnabled()) v.push_back({ H_PRIMARY, PrimaryRect(l) });
    } else if (g_screen == S_BROWSE) {
        v.push_back({ H_HOME, HomeRect(l) });
        v.push_back({ H_DRIVES, DrivesRect(l) });
        for (int i = 0; i < kRows && g_bscroll + i < (int)g_bents.size(); i++) v.push_back({ H_LIST0 + g_bscroll + i, ListRow(l, i) });
        v.push_back({ H_SECONDARY, SecondaryRect(l) });
        if (PrimaryEnabled()) v.push_back({ H_PRIMARY, PrimaryRect(l) });
    } else if (g_screen == S_DONE || g_screen == S_ERROR || g_screen == S_NEWER) {
        if (HasSecondary()) v.push_back({ H_SECONDARY, SecondaryRect(l) });
        v.push_back({ H_PRIMARY, PrimaryRect(l) });
    }
    return v;
}
int HitTest(const L& l, float x, float y) {
    for (auto& it : Items(l)) if (it.r.in(x, y)) return it.id;
    return H_NONE;
}

void Button(Canvas& cv, const L& l, RectF r, const S& label, bool focus, bool primary, bool enabled = true) {
    float s = l.s;
    uint32_t edge = !enabled ? Canvas::Pm(70, 74, 82, 0.5f) : primary ? (focus ? kGold : Canvas::Pm(214, 170, 104, 0.85f)) : focus ? Canvas::Pm(255, 255, 255, 0.85f) : Canvas::Pm(110, 116, 128, 0.6f);
    cv.RoundRect(r, 12 * s, edge);
    RectF in = { r.x0 + 2 * s, r.y0 + 2 * s, r.x1 - 2 * s, r.y1 - 2 * s };
    cv.RoundRect(in, 10 * s, primary ? (focus ? Canvas::Pm(96, 70, 34, 1) : Canvas::Pm(62, 46, 24, 0.96f)) : focus ? Canvas::Pm(58, 60, 66, 1) : Canvas::Pm(14, 18, 26, 0.92f));
    Text(cv, label, (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2, 24 * s, W_SEMIBOLD, !enabled ? kDim : focus || primary ? kWhite : Canvas::Pm(214, 214, 214, 1), 1);
}
void Mark(Canvas& cv, float cx, float cy, float r, uint32_t c, bool filled) {
    cv.Ring(cx, cy, r, 2.2f * (r / 11), c);
    if (filled) cv.RoundRect({ cx - r * 0.45f, cy - r * 0.45f, cx + r * 0.45f, cy + r * 0.45f }, r * 0.45f, c);
}
// A controller button as the hint bar shows it: a ring with its letter.
float PadHint(Canvas& cv, const L& l, float x, float y, const char* letter, uint32_t ring, const S& what) {
    float s = l.s;
    cv.Ring(x + 13 * s, y, 13 * s, 2 * s, ring);
    Text(cv, letter, x + 13 * s, y, 16 * s, W_SEMIBOLD, kWhite, 1);
    return x + 34 * s + Text(cv, what, x + 34 * s, y, 17 * s, W_NORMAL, kGrey, 0) + 26 * s;
}

void Render(Canvas& cv) {
    L l = Layout(cv.w, cv.h);
    float s = l.s;
    Background(cv.w, cv.h, s);
    memcpy(cv.px, g_bg.data(), g_bg.size() * 4);
    auto F = [&](int id) { return g_focus == id; };

    Text(cv, "From Dust", l.X(60), l.Y(78), 64 * s, W_LIGHT, kWhite, 0);
    float tw = Text(cv, "COMMUNITY PATCH", l.X(64), l.Y(130), 21 * s, W_SEMIBOLD, kSand, 0, 0, 4 * s);
    Text(cv, "by TRG", l.X(64) + tw + 16 * s, l.Y(130), 21 * s, W_NORMAL, kGrey, 0);
    Text(cv, "Version " VERSION, l.X(920), l.Y(130), 18 * s, W_NORMAL, kDim, 2);
    RectF cr = CloseRect(l);
    if (g_fullscreen) {
    if (F(H_CLOSE)) cv.RoundRect(cr, 10 * s, Canvas::Pm(255, 255, 255, 0.12f));
    float cx = (cr.x0 + cr.x1) / 2, cy = (cr.y0 + cr.y1) / 2, k = 8 * s;
    cv.Line(cx - k, cy - k, cx + k, cy + k, 2 * s, F(H_CLOSE) ? kWhite : kGrey);
    cv.Line(cx - k, cy + k, cx + k, cy - k, 2 * s, F(H_CLOSE) ? kWhite : kGrey);
    }

    cv.RoundRect(l.R(40, 168, 960, 540), 26 * s, Canvas::Pm(0, 0, 0, 0.5f));

    if (g_screen == S_MAIN) {
        Text(cv, "Choose your game", l.X(64), l.Y(204), 28 * s, W_SEMIBOLD, kWhite, 0);
        if (g_installs.empty())
            Text(cv, "From Dust was not found in Steam or in a Wine prefix with Ubisoft Connect. Choose the folder that has From_Dust.exe in it.", l.X(64), l.Y(256), 21 * s, W_NORMAL, kGrey, 0, 860 * s);
        for (int i = 0; i < RowsShown(); i++) {
            const Install& in = g_installs[i];
            RectF r = RowRect(l, i);
            bool sel = i == g_sel, foc = F(H_ROW0 + i);
            if (sel || foc) cv.RoundRect(r, 16 * s, Canvas::Pm(255, 255, 255, foc ? 0.14f : 0.08f));
            if (foc) { RectF o = { r.x0 - 2 * s, r.y0 - 2 * s, r.x1 + 2 * s, r.y1 + 2 * s }; (void)o; }
            float my = (r.y0 + r.y1) / 2;
            Mark(cv, r.x0 + 30 * s, my, 11 * s, sel ? kGold : kDim, sel);
            Text(cv, in.kind, r.x0 + 58 * s, my - 11 * s, 23 * s, W_SEMIBOLD, sel ? kWhite : kGrey, 0);
            Text(cv, Shown(in.dir), r.x0 + 58 * s, my + 14 * s, 17 * s, W_NORMAL, sel ? kGrey : kDim, 0);
            S st = in.version.empty() ? "Not installed" : "Patch " + in.version + " installed";
            Text(cv, st, r.x1 - 20 * s, my, 19 * s, W_NORMAL, in.version.empty() ? kDim : kSand, 2);
        }
        RectF br = BrowseRect(l);
        cv.RoundRect(br, 12 * s, F(H_BROWSE) ? Canvas::Pm(255, 255, 255, 0.14f) : Canvas::Pm(255, 255, 255, 0.06f));
        Text(cv, "Browse for the game folder...", (br.x0 + br.x1) / 2, (br.y0 + br.y1) / 2, 21 * s, W_NORMAL, F(H_BROWSE) ? kWhite : kGrey, 1);

        RectF lr = LaaRect(l);
        bool lf = F(H_LAA);
        if (lf) cv.RoundRect({ lr.x0 - 8 * s, lr.y0, lr.x1, lr.y1 + 4 * s }, 10 * s, Canvas::Pm(255, 255, 255, 0.08f));
        RectF box = { lr.x0 + 4 * s, lr.y0 + 10 * s, lr.x0 + 30 * s, lr.y0 + 36 * s };
        cv.RoundRect(box, 6 * s, lf ? Canvas::Pm(255, 255, 255, 0.85f) : Canvas::Pm(140, 146, 158, 0.8f));
        cv.RoundRect({ box.x0 + 2 * s, box.y0 + 2 * s, box.x1 - 2 * s, box.y1 - 2 * s }, 4 * s, g_laa ? Canvas::Pm(62, 46, 24, 1) : Canvas::Pm(10, 14, 22, 1));
        if (g_laa) {
            cv.Line(box.x0 + 7 * s, box.y0 + 13 * s, box.x0 + 11.5f * s, box.y0 + 18 * s, 2.6f * s, kGold);
            cv.Line(box.x0 + 11.5f * s, box.y0 + 18 * s, box.x0 + 19 * s, box.y0 + 8 * s, 2.6f * s, kGold);
        }
        Text(cv, "Let the game use 4 GB of memory (recommended)", lr.x0 + 44 * s, lr.y0 + 14 * s, 20 * s, W_NORMAL, lf ? kWhite : Canvas::Pm(220, 220, 224, 1), 0);
        Text(cv, "Needed for the upscaled textures. Changes From_Dust.exe; a backup is kept.", lr.x0 + 44 * s, lr.y0 + 37 * s, 16 * s, W_NORMAL, kDim, 0);
        if (SelHasPatch()) Button(cv, l, UninstallRect(l), "Uninstall", F(H_UNINSTALL), false);
        Button(cv, l, PrimaryRect(l), PrimaryLabel(), F(H_PRIMARY), true, PrimaryEnabled());
    } else if (g_screen == S_BROWSE) {
        Text(cv, "Choose the game folder", l.X(64), l.Y(204), 28 * s, W_SEMIBOLD, kWhite, 0);
        Text(cv, Shown(g_bdir), l.X(64), l.Y(240), 17 * s, W_NORMAL, kGrey, 0);
        for (int c = 0; c < 2; c++) {
            RectF r = c ? DrivesRect(l) : HomeRect(l);
            bool f = F(c ? H_DRIVES : H_HOME);
            cv.RoundRect(r, 10 * s, f ? Canvas::Pm(255, 255, 255, 0.16f) : Canvas::Pm(255, 255, 255, 0.06f));
            Text(cv, c ? "Drives" : "Home", (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2, 19 * s, W_NORMAL, f ? kWhite : kGrey, 1);
        }
        for (int i = 0; i < kRows && g_bscroll + i < (int)g_bents.size(); i++) {
            const Entry& e = g_bents[g_bscroll + i];
            RectF r = ListRow(l, i);
            bool f = F(H_LIST0 + g_bscroll + i);
            if (f) cv.RoundRect(r, 10 * s, Canvas::Pm(255, 255, 255, 0.14f));
            float my = (r.y0 + r.y1) / 2;
            bool up = e.name == "..";
            Text(cv, up ? "Up one folder" : e.name, r.x0 + 20 * s, my, 21 * s, up ? W_NORMAL : W_NORMAL, f ? kWhite : up ? kGrey : Canvas::Pm(214, 214, 220, 1), 0);
            if (e.game) Text(cv, "From Dust", r.x1 - 20 * s, my, 18 * s, W_SEMIBOLD, kSand, 2);
        }
        if (g_bents.size() > (size_t)kRows) {                     // scroll bar
            RectF lr = ListRect(l);
            float hgt = (lr.y1 - lr.y0) * kRows / g_bents.size(), top = lr.y0 + (lr.y1 - lr.y0) * g_bscroll / g_bents.size();
            cv.RoundRect({ lr.x1 + 6 * s, top, lr.x1 + 10 * s, top + hgt }, 2 * s, Canvas::Pm(255, 255, 255, 0.35f));
        }
        if (BrowseHasGame()) Text(cv, "From_Dust.exe is in this folder.", l.X(64), l.Y(508), 18 * s, W_NORMAL, kSand, 0);
        else Text(cv, "Open the folder that has From_Dust.exe in it.", l.X(64), l.Y(508), 18 * s, W_NORMAL, kDim, 0);
        Button(cv, l, SecondaryRect(l), "Cancel", F(H_SECONDARY), false);
        Button(cv, l, PrimaryRect(l), PrimaryLabel(), F(H_PRIMARY), true, PrimaryEnabled());
    } else if (g_screen == S_WORK) {
        Text(cv, g_uninstalling ? "Removing the patch" : "Installing the patch", l.X(500), l.Y(300), 34 * s, W_SEMIBOLD, kWhite, 1);
        Text(cv, Shown(g_doneDir), l.X(500), l.Y(344), 18 * s, W_NORMAL, kDim, 1);
        RectF bar = l.R(150, 392, 850, 424);
        cv.RoundRect(bar, 16 * s, Canvas::Pm(255, 255, 255, 0.10f));
        float p = g_progress < 0 ? 0 : g_progress > 1 ? 1 : g_progress, wd = (bar.x1 - bar.x0) * p;
        if (wd > 32 * s) cv.RoundRect({ bar.x0, bar.y0, bar.x0 + wd, bar.y1 }, 16 * s, Canvas::Pm(214, 160, 60, 0.85f));
        Text(cv, g_step, l.X(500), l.Y(462), 19 * s, W_NORMAL, kGrey, 1);
    } else if (g_screen == S_DONE) {
        float mx = l.X(500), my = l.Y(262);
        cv.Ring(mx, my, 34 * s, 3 * s, kGold);
        if (g_uninstalling) cv.Line(mx - 14 * s, my, mx + 14 * s, my, 4 * s, kGold);
        else {
            cv.Line(mx - 15 * s, my + 1 * s, mx - 4 * s, my + 12 * s, 4 * s, kGold);
            cv.Line(mx - 4 * s, my + 12 * s, mx + 16 * s, my - 12 * s, 4 * s, kGold);
        }
        Text(cv, g_uninstalling ? "The patch is removed" : "The patch is installed", l.X(500), l.Y(340), 36 * s, W_SEMIBOLD, kWhite, 1);
        Text(cv, Shown(g_doneDir), l.X(500), l.Y(380), 18 * s, W_NORMAL, kDim, 1);
        if (!g_uninstalling) {
            Text(cv, "Start the game. Its settings are in Help & Options > Community Patch Settings.", l.X(500), l.Y(424), 20 * s, W_NORMAL, kGrey, 1, 860 * s);
            Text(cv, "Nothing else to set up: no launch options, and no Ubisoft Connect sign-in. On a desktop scaled above 100 %, play in Steam's game mode or see HOW TO INSTALL.", l.X(500), l.Y(468), 17 * s, W_NORMAL, kDim, 1, 840 * s);
        } else
            Text(cv, "From Dust is back to how it was. Your saved games are not touched.", l.X(500), l.Y(436), 20 * s, W_NORMAL, kGrey, 1);
        if (HasSecondary()) Button(cv, l, SecondaryRect(l), "Close", F(H_SECONDARY), false);
        Button(cv, l, PrimaryRect(l), PrimaryLabel(), F(H_PRIMARY), true);
    } else if (g_screen == S_NEWER) {
        float mx = l.X(500), my = l.Y(250);
        cv.Ring(mx, my, 30 * s, 3 * s, kGold);
        cv.Line(mx, my - 14 * s, mx, my + 13 * s, 4 * s, kGold);
        cv.Line(mx - 11 * s, my + 2 * s, mx, my + 13 * s, 4 * s, kGold);
        cv.Line(mx + 11 * s, my + 2 * s, mx, my + 13 * s, 4 * s, kGold);
        Text(cv, "A newer version is out", l.X(500), l.Y(322), 36 * s, W_SEMIBOLD, kWhite, 1);
        Text(cv, "This installer has version " VERSION ". Version " + g_newer.version + " is on the patch's GitHub page.", l.X(500), l.Y(374), 21 * s, W_NORMAL, kGrey, 1, 820 * s);
        Text(cv, "Get the newest installer now? It is saved next to this one and starts when it is ready.", l.X(500), l.Y(414), 19 * s, W_NORMAL, kDim, 1, 820 * s);
        Button(cv, l, SecondaryRect(l), "Use this one", F(H_SECONDARY), false);
        Button(cv, l, PrimaryRect(l), PrimaryLabel(), F(H_PRIMARY), true);
    } else if (g_screen == S_FETCH) {
        Text(cv, "Downloading the newest installer", l.X(500), l.Y(300), 34 * s, W_SEMIBOLD, kWhite, 1);
        Text(cv, "Version " + g_newer.version + ", from github.com/TekRantGaming/From-Dust-Community-Patch", l.X(500), l.Y(344), 18 * s, W_NORMAL, kDim, 1);
        RectF bar = l.R(150, 392, 850, 424);
        cv.RoundRect(bar, 16 * s, Canvas::Pm(255, 255, 255, 0.10f));
        float p = g_progress < 0 ? 0 : g_progress > 1 ? 1 : g_progress, wd = (bar.x1 - bar.x0) * p;
        if (wd > 32 * s) cv.RoundRect({ bar.x0, bar.y0, bar.x0 + wd, bar.y1 }, 16 * s, Canvas::Pm(214, 160, 60, 0.85f));
        Text(cv, g_step, l.X(500), l.Y(462), 19 * s, W_NORMAL, kGrey, 1);
    } else {
        Text(cv, g_fetchFailed ? "The newest installer could not be downloaded" : g_uninstalling ? "The patch could not be removed" : "The patch could not be installed",
             l.X(500), l.Y(282), 34 * s, W_SEMIBOLD, kWhite, 1);
        Text(cv, g_error, l.X(500), l.Y(350), 21 * s, W_NORMAL, kGrey, 1, 820 * s);
        Button(cv, l, PrimaryRect(l), PrimaryLabel(), F(H_PRIMARY), true);
    }
    if (g_padSeen && g_screen != S_WORK && g_screen != S_FETCH) {
        float x = l.X(64), y = l.Y(587);
        if (g_screen == S_MAIN && SelHasPatch()) y = l.Y(626);
        x = PadHint(cv, l, x, y, "A", Canvas::Pm(110, 200, 90, 1), "Select");
        PadHint(cv, l, x, y, "B", Canvas::Pm(220, 90, 80, 1), g_screen == S_BROWSE ? "Up / back" : g_screen == S_MAIN ? "Quit" : g_screen == S_NEWER ? "Use this one" : "Back");
    } else
        Text(cv, "Not affiliated with Ubisoft. From Dust is a trademark of Ubisoft Entertainment.", l.X(500), l.Y(626), 14 * s, W_NORMAL, Canvas::Pm(120, 126, 140, 0.8f), 1);
}

// ---- actions --------------------------------------------------------------------------------------------------
std::atomic<bool> g_quit;

void Rescan(const S& prefer) {
    g_installs = Detect();
    g_sel = g_installs.empty() ? -1 : 0;
    if (!prefer.empty()) {
        S p = Real(prefer);
        int i = 0;
        for (; i < (int)g_installs.size(); i++) if (g_installs[i].dir == p) break;
        if (i == (int)g_installs.size()) { g_installs.insert(g_installs.begin(), { "Chosen folder", p, PatchVersion(Join(p, "dinput8.dll")) }); i = 0; }
        if (i >= 3) { Install x = g_installs[i]; g_installs.erase(g_installs.begin() + i); g_installs.insert(g_installs.begin(), x); i = 0; }
        g_sel = i;
    }
}

void OpenDir(const S& dir) {
    g_bdir = dir.empty() ? "/" : dir;
    g_bents.clear();
    if (g_bdir != "/") g_bents.push_back({ "..", false });
    auto names = List(g_bdir, true);
    std::sort(names.begin(), names.end(), [](const S& a, const S& b) {
        bool ha = a[0] == '.', hb = b[0] == '.';
        return ha != hb ? hb : Lower(a) < Lower(b);
    });
    for (auto& n : names) g_bents.push_back({ n, IsFile(Join(Join(g_bdir, n), kExe)) });
    g_bscroll = 0;
    g_focus = BrowseHasGame() ? H_PRIMARY : g_bents.empty() ? H_SECONDARY : H_LIST0;
}
S DrivesDir() {
    const char* u = getenv("USER");
    for (S d : { S("/run/media/") + (u ? u : ""), S("/media/") + (u ? u : ""), S("/run/media"), S("/media"), S("/mnt") })
        if (IsDir(d) && !List(d, true).empty()) return d;
    return "/";
}

std::mutex g_mx;
std::atomic<int> g_progressMilli;
std::atomic<bool> g_finished;
S g_stepName;
Result g_result;
void OnProgress(float p, const char* step) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_stepName = step;
    g_progressMilli = (int)(p * 1000);
}
void Start(const S& dir, const S& kind, bool uninstall) {
    g_screen = S_WORK;
    g_uninstalling = uninstall;
    g_progress = 0;
    g_progressMilli = 0;
    g_step.clear();
    g_doneDir = dir;
    g_doneKind = kind;
    g_finished = false;
    bool laa = g_laa;
    std::thread([dir, laa, uninstall] {
        Result r = uninstall ? DoUninstall(dir, OnProgress) : DoInstall(dir, laa, OnProgress);
        usleep(250000);
        { std::lock_guard<std::mutex> lk(g_mx); g_result = r; }
        g_finished = true;
    }).detach();
}

void Spawn(const std::vector<S>& argv) {                         // detached: it outlives the installer
    pid_t p = fork();
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int n = open("/dev/null", O_RDWR);
            dup2(n, 0); dup2(n, 1); dup2(n, 2);
            std::vector<char*> a;
            for (auto& s : argv) a.push_back((char*)s.c_str());
            a.push_back(nullptr);
            execvp(a[0], a.data());
            _exit(127);
        }
        _exit(0);
    }
    if (p > 0) waitpid(p, nullptr, 0);
}

// ---- a newer installer --------------------------------------------------------------------------------------
// At start (the window only), GitHub is asked for the latest release, with curl. When it is newer than
// this AppImage (someone kept an old copy, or got it elsewhere), the window says so and offers to get
// the newest one, which is saved next to this one ($APPIMAGE) or in ~/Downloads, and started.
S g_pretend;                                                    // tests: --pretend-version
S Version() { return g_pretend.empty() ? S(VERSION) : g_pretend; }
// Runs curl with these arguments; its output, or false.
bool Curl(std::vector<S> args, S* out) {
    int fd[2];
    if (pipe(fd)) return false;
    pid_t p = fork();
    if (p == 0) {
        close(fd[0]);
        dup2(fd[1], 1);
        int n = open("/dev/null", O_RDWR);
        dup2(n, 0); dup2(n, 2);
        args.insert(args.begin(), { "curl", "-fsSL", "--proto", "=https", "--proto-redir", "=https", "--max-redirs", "6", "-A", "FromDust-CommunityPatch" });
        std::vector<char*> a;
        for (auto& x : args) a.push_back((char*)x.c_str());
        a.push_back(nullptr);
        execvp(a[0], a.data());
        _exit(127);
    }
    close(fd[1]);
    if (p < 0) { close(fd[0]); return false; }
    char b[16384];
    for (ssize_t n; (n = read(fd[0], b, sizeof b)) > 0;) if (out && out->size() < (2u << 20)) out->append(b, n);
    close(fd[0]);
    int st = 0;
    waitpid(p, &st, 0);
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}
bool CheckNewer(releases::Release& r) {
    S j;
    if (!Curl({ "--max-time", "15", releases::kLatest }, &j) || !releases::Parse(j, releases::kLinuxSetup, r)) return false;
    return releases::Compare(r.version.c_str(), Version().c_str()) > 0 && r.size > 0;
}
std::atomic<bool> g_newerFound, g_fetched;
std::atomic<long long> g_fetchBytes;
S g_newPath;
// The newest AppImage into the folder of this one (or ~/Downloads, or ~); its path, or "" and `err`.
S Fetch(const releases::Release& r, S& err) {
    S name = r.url.substr(r.url.rfind('/') + 1);
    if (name.empty() || name.find_first_of("/\\") != S::npos || name[0] == '.') name = "FromDust.CommunityPatch-Automatic-Setup-Linux.AppImage";
    const char* ai = getenv("APPIMAGE");
    std::vector<S> dirs;
    if (ai && *ai) dirs.push_back(Parent(ai));
    dirs.push_back(Join(g_home, "Downloads"));
    dirs.push_back(g_home);
    for (auto& d : dirs) {
        if (!IsDir(d) || access(d.c_str(), W_OK)) continue;
        S path = Join(d, name), part = path + ".part";
        std::atomic<bool> done(false);
        std::thread watch([&] {                                     // the progress: the part's size
            while (!done) { struct stat st; if (!stat(part.c_str(), &st)) g_fetchBytes = st.st_size; usleep(100000); }
        });
        bool ok = Curl({ "--max-time", "600", "-o", part, r.url }, nullptr);
        done = true;
        watch.join();
        struct stat st;
        uint8_t magic[4] = {};
        if (FILE* f = fopen(part.c_str(), "rb")) { if (fread(magic, 1, 4, f) != 4) magic[0] = 0; fclose(f); }
        if (!ok || stat(part.c_str(), &st) || st.st_size != r.size || memcmp(magic, "\x7f" "ELF", 4)) {
            unlink(part.c_str());
            err = ok ? "The download is not the installer it should be." : "The download did not complete. Check your internet connection (and that curl is installed), then try again.";
            return "";
        }
        chmod(part.c_str(), 0755);
        if (rename(part.c_str(), path.c_str())) { unlink(part.c_str()); continue; }
        return path;
    }
    err = "The newest installer could not be saved.";
    return "";
}
void GetNewer() {
    g_screen = S_FETCH;
    g_progress = 0;
    g_fetchBytes = 0;
    g_step.clear();
    g_fetched = false;
    std::thread([] {
        S err, path = Fetch(g_newer, err);
        { std::lock_guard<std::mutex> lk(g_mx); g_newPath = path; g_error = err; }
        g_fetched = true;
    }).detach();
}

void Back() {
    if (g_screen == S_NEWER) { g_screen = S_MAIN; g_focus = g_sel >= 0 ? H_PRIMARY : H_BROWSE; return; }
    if (g_screen == S_ERROR && g_fetchFailed) { g_fetchFailed = false; g_screen = S_MAIN; g_focus = g_sel >= 0 ? H_PRIMARY : H_BROWSE; return; }
    if (g_screen == S_BROWSE) {
        if (g_bdir != "/" && !g_bents.empty() && g_focus >= H_LIST0) { OpenDir(Parent(g_bdir)); return; }
        g_screen = S_MAIN;
        g_focus = H_BROWSE;
    } else if (g_screen == S_MAIN) g_quit = true;
    else if (g_screen == S_DONE) g_quit = true;
    else if (g_screen == S_ERROR) { S d = g_doneDir; g_screen = S_MAIN; Rescan(d); g_focus = H_PRIMARY; }
}

void Click(int hit) {
    if (hit == H_CLOSE) { g_quit = true; return; }
    if (g_screen == S_NEWER) { if (hit == H_PRIMARY) GetNewer(); else if (hit == H_SECONDARY) Back(); return; }
    if (g_screen == S_MAIN) {
        if (hit >= H_ROW0 && hit < H_ROW0 + 3) g_sel = hit - H_ROW0;
        else if (hit == H_BROWSE) { g_screen = S_BROWSE; OpenDir(g_home); }
        else if (hit == H_LAA) g_laa = !g_laa;
        else if (hit == H_UNINSTALL) Start(g_installs[g_sel].dir, g_installs[g_sel].kind, true);
        else if (hit == H_PRIMARY && g_sel >= 0) Start(g_installs[g_sel].dir, g_installs[g_sel].kind, false);
    } else if (g_screen == S_BROWSE) {
        if (hit == H_HOME) OpenDir(g_home);
        else if (hit == H_DRIVES) OpenDir(DrivesDir());
        else if (hit >= H_LIST0) {
            const Entry& e = g_bents[hit - H_LIST0];
            OpenDir(e.name == ".." ? Parent(g_bdir) : Join(g_bdir, e.name));
        } else if (hit == H_SECONDARY) { g_screen = S_MAIN; g_focus = H_BROWSE; }
        else if (hit == H_PRIMARY && BrowseHasGame()) { S d = g_bdir; g_screen = S_MAIN; Rescan(d); g_focus = H_PRIMARY; }
    } else if (g_screen == S_DONE) {
        if (hit == H_PRIMARY && !g_uninstalling && IsSteam(g_doneKind)) Spawn({ "steam", "steam://rungameid/33460" });
        g_quit = true;
    } else if (g_screen == S_ERROR) Back();
}

// Moves the focus to the nearest item in a direction (dx, dy), as a controller's D-pad does.
void Nav(const L& l, int dx, int dy) {
    if (g_screen == S_BROWSE && g_focus >= H_LIST0 && dy) {    // the list scrolls under the focus
        int i = g_focus - H_LIST0 + dy;
        if (i >= 0 && i < (int)g_bents.size()) {
            g_focus = H_LIST0 + i;
            if (i < g_bscroll) g_bscroll = i;
            if (i >= g_bscroll + kRows) g_bscroll = i - kRows + 1;
            return;
        }
    }
    auto items = Items(l);
    RectF cur = { 0, 0, 0, 0 };
    bool have = false;
    for (auto& it : items) if (it.id == g_focus) { cur = it.r; have = true; }
    if (!have) { g_focus = items.size() > 1 ? items[1].id : items[0].id; return; }
    float cx = (cur.x0 + cur.x1) / 2, cy = (cur.y0 + cur.y1) / 2, best = 1e30f;
    int pick = g_focus;
    for (auto& it : items) {
        if (it.id == g_focus || it.id == H_CLOSE) continue;
        float ix = (it.r.x0 + it.r.x1) / 2, iy = (it.r.y0 + it.r.y1) / 2;
        float along = dx ? (ix - cx) * dx : (iy - cy) * dy;
        if (along <= 4 * l.s) continue;
        // Overlap in the other axis counts as straight ahead.
        float side = dx ? (it.r.y1 < cur.y0 ? cur.y0 - it.r.y1 : it.r.y0 > cur.y1 ? it.r.y0 - cur.y1 : 0)
                        : (it.r.x1 < cur.x0 ? cur.x0 - it.r.x1 : it.r.x0 > cur.x1 ? it.r.x0 - cur.x1 : 0);
        float d = along + side * 3;
        if (d < best) { best = d; pick = it.id; }
    }
    g_focus = pick;
}

// ---- SDL2, loaded at run time -------------------------------------------------------------------------------
struct SdlRect { int x, y, w, h; };
struct SdlMode { uint32_t format; int w, h, refresh; void* driver; };
struct {
    void* lib;
    int (*Init)(uint32_t);
    void (*Quit)();
    const char* (*GetError)();
    int (*SetHint)(const char*, const char*);
    void* (*CreateWindow)(const char*, int, int, int, int, uint32_t);
    void* (*CreateRenderer)(void*, int, uint32_t);
    void* (*CreateTexture)(void*, uint32_t, int, int, int);
    void (*DestroyTexture)(void*);
    int (*UpdateTexture)(void*, const SdlRect*, const void*, int);
    int (*RenderCopy)(void*, void*, const SdlRect*, const SdlRect*);
    void (*RenderPresent)(void*);
    int (*GetRendererOutputSize)(void*, int*, int*);
    void (*GetWindowSize)(void*, int*, int*);
    int (*WaitEventTimeout)(void*, int);
    int (*PollEvent)(void*);
    int (*IsGameController)(int);
    void* (*GameControllerOpen)(int);
    int (*GetDesktopDisplayMode)(int, SdlMode*);
    void (*ShowCursor)(int);
    void* (*CreateRGBSurfaceFrom)(void*, int, int, int, int, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*SetWindowIcon)(void*, void*);
    void (*FreeSurface)(void*);
} sdl;

bool LoadSdl() {
    for (const char* n : { "libSDL2-2.0.so.0", "libSDL2-2.0.so", "libSDL2.so" })
        if ((sdl.lib = dlopen(n, RTLD_NOW | RTLD_LOCAL))) break;
    if (!sdl.lib) return false;
    bool ok = true;
    auto sym = [&](auto& fn, const char* name) { fn = (std::remove_reference_t<decltype(fn)>)dlsym(sdl.lib, name); if (!fn) ok = false; };
    sym(sdl.Init, "SDL_Init"); sym(sdl.Quit, "SDL_Quit"); sym(sdl.GetError, "SDL_GetError"); sym(sdl.SetHint, "SDL_SetHint");
    sym(sdl.CreateWindow, "SDL_CreateWindow"); sym(sdl.CreateRenderer, "SDL_CreateRenderer");
    sym(sdl.CreateTexture, "SDL_CreateTexture"); sym(sdl.DestroyTexture, "SDL_DestroyTexture"); sym(sdl.UpdateTexture, "SDL_UpdateTexture");
    sym(sdl.RenderCopy, "SDL_RenderCopy"); sym(sdl.RenderPresent, "SDL_RenderPresent"); sym(sdl.GetRendererOutputSize, "SDL_GetRendererOutputSize");
    sym(sdl.GetWindowSize, "SDL_GetWindowSize"); sym(sdl.WaitEventTimeout, "SDL_WaitEventTimeout"); sym(sdl.PollEvent, "SDL_PollEvent");
    sym(sdl.IsGameController, "SDL_IsGameController"); sym(sdl.GameControllerOpen, "SDL_GameControllerOpen");
    sym(sdl.GetDesktopDisplayMode, "SDL_GetDesktopDisplayMode"); sym(sdl.ShowCursor, "SDL_ShowCursor");
    sym(sdl.CreateRGBSurfaceFrom, "SDL_CreateRGBSurfaceFrom"); sym(sdl.SetWindowIcon, "SDL_SetWindowIcon"); sym(sdl.FreeSurface, "SDL_FreeSurface");
    return ok;
}

// The window's icon: a gold ring with a trail of dust on deep blue (tools/installer/make_icon.py).
void DrawIcon(Canvas& cv) {
    float n = (float)cv.w;
    cv.RoundRect({ 0, 0, n, n }, n * 0.22f, Canvas::Pm(12, 30, 58, 1));
    cv.RoundRect({ n * 0.25f, n * 0.15f, n * 0.9f, n * 0.75f }, n * 0.32f, Canvas::Pm(70, 130, 210, 0.18f));
    float cx = n * 0.5f, cy = n * 0.47f, R = n * 0.25f, w = n * 0.075f;
    cv.Ring(cx, cy, R + w / 2, w, Canvas::Pm(240, 196, 120, 1));
    cv.RoundRect({ cx - R - w * 1.2f, cy - R * 0.36f, cx - R + w * 1.2f, cy + R * 0.36f }, 0, Canvas::Pm(12, 30, 58, 1));   // the ring's opening
    for (int i = 0; i < 9; i++) {
        float t = i / 8.f, a = (200 - t * 70) * 3.14159265f / 180, rr = R + n * 0.05f + t * n * 0.14f;
        float x = cx + cosf(a) * rr, y = cy + sinf(a) * rr + t * n * 0.08f, k = w * (0.55f - t * 0.4f);
        cv.RoundRect({ x - k, y - k, x + k, y + k }, k, Canvas::Pm(214, 170, 104, (230 - t * 150) / 255));
    }
}

template <class T> T At(const uint8_t* e, int off) { T v; memcpy(&v, e + off, sizeof v); return v; }

int RunWindow() {
    sdl.SetHint("SDL_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR", "0");
    sdl.SetHint("SDL_APP_NAME", "From Dust Community Patch");
    if (sdl.Init(0x20 | 0x2000 | 0x4000)) {                         // video, game controller, events
        fprintf(stderr, "SDL could not start: %s\n", sdl.GetError());
        return 2;
    }
    g_fullscreen = getenv("GAMESCOPE_WAYLAND_DISPLAY") || getenv("SteamGamepadUI") || getenv("SteamDeck");
    SdlMode m = {};
    float k = 1;
    if (!sdl.GetDesktopDisplayMode(0, &m) && m.w > 0) k = fmaxf(1.f, fminf(m.w * 0.62f / LW, m.h * 0.72f / LH));
    uint32_t flags = 0x20 | 0x2000 | (g_fullscreen ? 0x1001 : 0);   // resizable, high-DPI, fullscreen on the desktop's mode
    void* win = sdl.CreateWindow("From Dust Community Patch by TRG", 0x2FFF0000, 0x2FFF0000, (int)(LW * k), (int)(LH * k), flags);
    if (!win) { fprintf(stderr, "SDL could not open a window: %s\n", sdl.GetError()); return 2; }
    {
        std::vector<uint32_t> icon(64 * 64, 0);
        Canvas ic = { icon.data(), 64, 64 };
        DrawIcon(ic);
        if (void* surf = sdl.CreateRGBSurfaceFrom(icon.data(), 64, 64, 32, 64 * 4, 0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000)) {
            sdl.SetWindowIcon(win, surf);
            sdl.FreeSurface(surf);
        }
    }
    void* ren = sdl.CreateRenderer(win, -1, 0);
    if (!ren) { fprintf(stderr, "SDL could not draw: %s\n", sdl.GetError()); return 2; }
    void* tex = nullptr;
    int tw = 0, th = 0;
    std::vector<uint32_t> px;
    bool dirty = true;
    int lastAxisX = 0, lastAxisY = 0;
    Rescan("");
    g_focus = g_sel >= 0 ? H_PRIMARY : H_BROWSE;
    std::thread([] { releases::Release r; if (CheckNewer(r)) { g_newer = r; g_newerFound = true; } }).detach();
    uint8_t ev[128];
    while (!g_quit) {
        int got = sdl.WaitEventTimeout(ev, g_screen == S_WORK || g_screen == S_FETCH ? 33 : 250);
        int ow = 0, oh = 0, ww = 1, wh = 1;
        sdl.GetRendererOutputSize(ren, &ow, &oh);
        sdl.GetWindowSize(win, &ww, &wh);
        float ms = ww > 0 ? (float)ow / ww : 1;
        L l = Layout(ow, oh);
        for (; got; got = sdl.PollEvent(ev)) {
            uint32_t type = At<uint32_t>(ev, 0);
            bool busy = g_screen == S_WORK || g_screen == S_FETCH;
            if (type == 0x100) { if (!busy) g_quit = true; }
            else if (type == 0x200) dirty = true;                       // window: shown, resized, exposed
            else if (type == 0x300 && !busy) {                         // key
                int sym = At<int32_t>(ev, 20);
                if (sym == 27 || sym == 8) Back();
                else if (sym == 13 || sym == 32 || sym == 0x40000058) { if (g_focus != H_NONE) Click(g_focus); }
                else if (sym == 0x40000052) Nav(l, 0, -1);
                else if (sym == 0x40000051) Nav(l, 0, 1);
                else if (sym == 0x40000050) Nav(l, -1, 0);
                else if (sym == 0x4000004F) Nav(l, 1, 0);
                else if (sym == 9) Nav(l, 0, 1);
                dirty = true;
            } else if (type == 0x400) {                                // mouse motion
                int h = HitTest(l, At<int32_t>(ev, 20) * ms, At<int32_t>(ev, 24) * ms);
                if (h != H_NONE && h != g_focus) { g_focus = h; dirty = true; }
            } else if (type == 0x402 && !busy && At<uint8_t>(ev, 16) == 1) {   // left button up
                int h = HitTest(l, At<int32_t>(ev, 20) * ms, At<int32_t>(ev, 24) * ms);
                if (h != H_NONE) { g_focus = h; Click(h); }
                dirty = true;
            } else if (type == 0x403 && g_screen == S_BROWSE) {        // wheel
                int dy = At<int32_t>(ev, 20);
                g_bscroll = std::max(0, std::min(g_bscroll - dy, std::max(0, (int)g_bents.size() - kRows)));
                dirty = true;
            } else if (type == 0x653) {                                // controller added
                int idx = At<int32_t>(ev, 8);
                if (sdl.IsGameController(idx)) sdl.GameControllerOpen(idx);
            } else if (type == 0x651 && !busy) {                       // controller button
                if (!g_padSeen) { g_padSeen = true; }
                switch (At<uint8_t>(ev, 12)) {
                case 0: if (g_focus != H_NONE) Click(g_focus); break;
                case 1: Back(); break;
                case 11: Nav(l, 0, -1); break;
                case 12: Nav(l, 0, 1); break;
                case 13: Nav(l, -1, 0); break;
                case 14: Nav(l, 1, 0); break;
                }
                dirty = true;
            } else if (type == 0x650 && !busy) {                       // stick: one step per push
                uint8_t axis = At<uint8_t>(ev, 12);
                int v = At<int16_t>(ev, 16), dir = v > 16000 ? 1 : v < -16000 ? -1 : 0;
                int& last = axis == 0 ? lastAxisX : lastAxisY;
                if (axis <= 1 && dir != last) {
                    last = dir;
                    if (dir) { g_padSeen = true; axis ? Nav(l, 0, dir) : Nav(l, dir, 0); dirty = true; }
                }
            }
        }
        if (g_newerFound.exchange(false) && g_screen == S_MAIN) { g_screen = S_NEWER; g_focus = H_PRIMARY; dirty = true; }
        if (g_screen == S_FETCH) {
            float p = g_newer.size > 0 ? (float)((double)g_fetchBytes / g_newer.size) : 0;
            char b[64];
            snprintf(b, sizeof b, "%d%% of %.1f MB", (int)(p * 100), g_newer.size / 1048576.0);
            if (p != g_progress) { g_progress = p; g_step = b; dirty = true; }
            if (g_fetched) {
                S path;
                { std::lock_guard<std::mutex> lk(g_mx); path = g_newPath; }
                if (path.empty()) { g_screen = S_ERROR; g_fetchFailed = true; g_focus = H_PRIMARY; dirty = true; }
                else { Spawn({ path }); g_quit = true; }
            }
        }
        if (g_screen == S_WORK) {
            float p = g_progressMilli / 1000.f;
            S st;
            { std::lock_guard<std::mutex> lk(g_mx); st = g_stepName; }
            if (p != g_progress || st != g_step) { g_progress = p; g_step = st; dirty = true; }
            if (g_finished) {
                Result r;
                { std::lock_guard<std::mutex> lk(g_mx); r = g_result; }
                g_screen = r.ok ? S_DONE : S_ERROR;
                g_error = r.message;
                g_focus = H_PRIMARY;
                dirty = true;
            }
        }
        if (!dirty || ow <= 0 || oh <= 0) continue;
        dirty = false;
        if (ow != tw || oh != th || !tex) {
            if (tex) sdl.DestroyTexture(tex);
            tex = sdl.CreateTexture(ren, 0x16362004, 1, ow, oh);      // ARGB8888, streaming
            tw = ow; th = oh;
            px.assign((size_t)ow * oh, 0);
        }
        Canvas cv = { px.data(), ow, oh };
        Render(cv);
        sdl.UpdateTexture(tex, nullptr, px.data(), ow * 4);
        sdl.RenderCopy(ren, tex, nullptr, nullptr);
        sdl.RenderPresent(ren);
    }
    sdl.Quit();
    return 0;
}

// ---- development ------------------------------------------------------------------------------------------------
void SaveBmp(const S& path, const Canvas& cv) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    uint32_t bytes = (uint32_t)cv.w * cv.h * 4;
    uint8_t h[54] = { 'B', 'M' };
    uint32_t v;
    v = 54 + bytes; memcpy(h + 2, &v, 4);
    v = 54; memcpy(h + 10, &v, 4);
    v = 40; memcpy(h + 14, &v, 4);
    int32_t w = cv.w, hh = -cv.h; memcpy(h + 18, &w, 4); memcpy(h + 22, &hh, 4);
    uint16_t one = 1, bpp = 32; memcpy(h + 26, &one, 2); memcpy(h + 28, &bpp, 2);
    memcpy(h + 34, &bytes, 4);
    fwrite(h, 1, 54, f);
    fwrite(cv.px, 1, bytes, f);
    fclose(f);
}

void TestRender(const S& dir) {
    int w = 1920, h = 1080;                                         // the Ally's screen
    std::vector<uint32_t> px((size_t)w * h);
    Canvas cv = { px.data(), w, h };
    auto shot = [&](const char* name) { Render(cv); SaveBmp(Join(dir, name), cv); };
    Rescan("");
    g_padSeen = true;
    g_screen = S_MAIN;
    g_focus = H_PRIMARY;
    shot("screen-main.bmp");
    g_focus = H_ROW0;
    g_padSeen = false;
    shot("screen-main-mouse.bmp");
    g_padSeen = true;
    auto keep = g_installs;
    g_installs.clear(); g_sel = -1; g_focus = H_BROWSE;
    shot("screen-none.bmp");
    g_installs = keep; g_sel = g_installs.empty() ? -1 : 0;
    g_screen = S_BROWSE;
    OpenDir(g_home);
    g_focus = H_LIST0 + 2;
    shot("screen-browse.bmp");
    g_screen = S_WORK; g_progress = 0.55f; g_step = "FromDust.CommunityPatch.esrgan.bin";
    g_doneDir = g_installs.empty() ? g_home + "/.local/share/Steam/steamapps/common/From Dust" : g_installs[0].dir;
    g_doneKind = "Steam";
    shot("screen-work.bmp");
    g_screen = S_DONE; g_uninstalling = false; g_focus = H_PRIMARY;
    shot("screen-done.bmp");
    g_uninstalling = true;
    shot("screen-removed.bmp");
    g_uninstalling = false;
    g_screen = S_ERROR; g_error = "From Dust is running. Close the game, then try again.";
    shot("screen-error.bmp");
    g_newer.version = "1.0.4"; g_newer.size = 7340032;
    g_screen = S_NEWER; g_focus = H_PRIMARY;
    shot("screen-newer.bmp");
    g_screen = S_FETCH; g_progress = 0.4f; g_step = "40% of 7.0 MB";
    shot("screen-fetch.bmp");
    g_screen = S_ERROR; g_fetchFailed = true; g_error = "The download did not complete. Check your internet connection (and that curl is installed), then try again.";
    shot("screen-fetch-error.bmp");
    g_fetchFailed = false;
    std::vector<uint32_t> icon(256 * 256, 0);
    Canvas ic = { icon.data(), 256, 256 };
    DrawIcon(ic);
    SaveBmp(Join(dir, "icon.bmp"), ic);
}

S SelfDir() {
    char b[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", b, sizeof b - 1);
    if (n <= 0) return ".";
    b[n] = 0;
    return Parent(b);
}

}  // namespace

int main(int argc, char** argv) {
    signal(SIGPIPE, SIG_IGN);
    S render, install, uninstall;
    bool detect = false, fetch = false;
    const char* h = getenv("HOME");
    g_home = h ? h : "/";
    g_payload = Join(SelfDir(), "payload");
    for (int i = 1; i < argc; i++) {
        S a = argv[i], next = i + 1 < argc ? argv[i + 1] : "";
        if (a == "--test-render") render = next, i++;
        else if (a == "--detect") detect = true;
        else if (a == "--install") install = next, i++;
        else if (a == "--uninstall") uninstall = next, i++;
        else if (a == "--no-laa") g_laa = false;
        else if (a == "--log") g_log = next, i++;
        else if (a == "--home") g_home = next, i++;
        else if (a == "--steam-root") g_steamRoot = next, i++;
        else if (a == "--payload") g_payload = next, i++;
        else if (a == "--pretend-version") g_pretend = next, i++;        // tests: as if this were an older installer
        else if (a == "--test-fetch") fetch = true;                      // tests: check and download, start nothing
        else if (a == "--help" || a == "-h") {
            printf("From Dust Community Patch %s by TRG\n\n"
                   "  (no arguments)          the installer's window\n"
                   "  --detect                lists the From Dust installs found\n"
                   "  --install <folder>      installs the patch in the game's folder (--no-laa: leave From_Dust.exe as it is)\n"
                   "  --uninstall <folder>    removes it\n", VERSION);
            return 0;
        }
    }
    g_font.Load(Join(g_payload, "font.bin"));
    if (!render.empty()) { TestRender(render); return 0; }
    if (fetch) {
        releases::Release r;
        if (!CheckNewer(r)) { printf("no newer release than %s\n", Version().c_str()); return 0; }
        printf("newer: %s, %s (%lld bytes)\n", r.version.c_str(), r.url.c_str(), r.size);
        S err, path = Fetch(r, err);
        printf(path.empty() ? "failed: %s\n" : "saved: %s\n", path.empty() ? err.c_str() : path.c_str());
        return path.empty() ? 1 : 0;
    }
    if (detect) {
        for (auto& f : Detect()) {
            printf("%s\t%s\t%s\n", f.kind.c_str(), f.dir.c_str(), f.version.empty() ? "not installed" : ("patch " + f.version).c_str());
            Say("%s|%s|%s", f.kind.c_str(), f.dir.c_str(), f.version.empty() ? "-" : f.version.c_str());
        }
        Say("done");
        return 0;
    }
    if (!install.empty() || !uninstall.empty()) {
        Result r = !uninstall.empty() ? DoUninstall(Real(uninstall), nullptr) : DoInstall(Real(install), g_laa, nullptr);
        Say("result: %s %s", r.ok ? "ok" : "failed", r.message.c_str());
        if (r.ok) printf("%s\n", !uninstall.empty() ? "The patch is removed." : "The patch is installed.");
        else fprintf(stderr, "%s\n", r.message.c_str());
        return r.ok ? 0 : 1;
    }
    if (!LoadSdl()) {
        fprintf(stderr, "The installer's window needs SDL2 (libSDL2-2.0.so.0), which this system does not have.\n"
                        "Install without the window instead:\n\n");
        auto found = Detect();
        for (auto& f : found) fprintf(stderr, "  %s --install \"%s\"\n", argv[0], f.dir.c_str());
        if (found.empty()) fprintf(stderr, "  %s --install \"<the folder with From_Dust.exe>\"\n", argv[0]);
        fprintf(stderr, "\nOr copy the files from the zip by hand (HOW TO INSTALL.txt).\n");
        return 2;
    }
    return RunWindow();
}

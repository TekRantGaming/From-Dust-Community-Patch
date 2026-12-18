// More from TRG Studios: the list of TRG Studios' other projects, their pictures, and opening their pages.
// The page itself is drawn by settings.cpp (the same canvas and input as Community Patch Settings);
// its button in the main menu is added by swfpatch.cpp and caught by menu.cpp.
//
// Pictures are fetched the first time the page opens, on a worker thread, into
// FromDust.CommunityPatch.cache\projects\ next to the game, in this order:
//   1. a SteamGridDB picture, where one is chosen (a direct CDN link; never fetched again once cached);
//   2. else the first picture in the project's README.md (raw.githubusercontent.com, so no GitHub API
//      and no rate limit), without badges and SVGs, and only from GitHub's own hosts;
//   3. else the repository's social preview (opengraph.githubassets.com).
// Pictures from 2 and 3 are asked for again at most once a day. Until one arrives the page draws the
// project's initials on a coloured tile. Nothing is sent but the request for the picture.
#include "common.h"
#include <winhttp.h>
#include <wincodec.h>
#include <shellapi.h>
#include <algorithm>
#include <string>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#endif

namespace {

const ProjectInfo kProjects[] = {
    { "1943 Reborn", "TekRantGaming/Battlefield-1943-Reborn", "1943", "https://cdn2.steamgriddb.com/grid/1298349153e82f14d0794612be3be40c.png" },
    { "King Kong Remastered", "TekRantGaming/king-kong-recompiled", "KK", "https://cdn2.steamgriddb.com/icon/9638d91ecb50d03683088611e5e65d9f.png" },
    { "Point Blank Recompiled", "TekRantGaming/point-blank-recompiled", "PB", "https://cdn2.steamgriddb.com/grid/24f5d2bc2e14744b5bfd41a47c9d25f3.png" },
    { "Simpsons Wrestling Recompiled", "TekRantGaming/simpsons-wrestling-recompiled", "SW", "https://cdn2.steamgriddb.com/grid/63d36bef6780ab6f8195f0803b728ac4.jpg" },
    { "Earthworm Jim HD Recompiled", "TekRantGaming/earthworm-jim-hd-recompiled", "EJ", "https://cdn2.steamgriddb.com/grid/48019033f9941955c6348a063eeb09c9.png" },
    { "Outpost Kaloki X Recompiled", "TekRantGaming/outpost-kaloki-x-recompiled", "OK", nullptr },
    { "Super Mario Sunshine", "chasem-dev/sms-launcher", "SM", "https://cdn2.steamgriddb.com/grid/e05d8eb9513ddafd8f410d874077d1b8.png" },
    { "Dig Dug Native", "TekRantGaming/digdug-native", "DD", "https://cdn2.steamgriddb.com/grid/455a8d4a5cbf27ca5c8e480ea66c6a8f.png" },
    { "South Park: Tenorman's Revenge Recompiled", "TekRantGaming/south-park-tenormans-revenge-recompiled", "SP", "https://cdn2.steamgriddb.com/grid/a22997b93b15692ee45f7a9fb6778c8d.jpg" },
    { "South Park: Let's Go Tower Defense Play! Recompiled", "TekRantGaming/south-park-tower-defense-recompiled", "TD", "https://cdn2.steamgriddb.com/grid/e65e26a9a28ef7478d953cbec82be1b0.png" },
    { "AVP Evolution: PC Edition", "TekRantGaming/avp-evolution-pc-edition", "AVP", nullptr },
    { "Cartoon Network Racing Recompiled", "TekRantGaming/cartoon-network-racing-recompiled", "CN", nullptr },
    { "Muppet RaceMania Recompiled", "TekRantGaming/muppet-racemania-recompiled", "MR", nullptr },
    { "Trials: ReVolution Collection", "TekRantGaming/Trials-ReVolution-Collection", "TR", nullptr },
    { "Angry Birds: The Re-Hatched Collection", "TekRantGaming/angry-birds-re-hatched-collection", "AB", nullptr },
    { "The Whopping Recompilation Collection", "TekRantGaming/whopping-recompilation-collection", "WR", nullptr },
};
enum { COUNT = sizeof kProjects / sizeof *kProjects };

struct Art { uint32_t* px; int w, h; };
Art g_art[COUNT];
SRWLOCK g_artLock = SRWLOCK_INIT;
volatile LONG g_artVersion, g_started;

const char* const kAllowed[] = { "raw.githubusercontent.com", "github.com", "user-images.githubusercontent.com",
                                 "private-user-images.githubusercontent.com", "camo.githubusercontent.com",
                                 "repository-images.githubusercontent.com", "avatars.githubusercontent.com",
                                 "objects.githubusercontent.com", "opengraph.githubassets.com", "cdn2.steamgriddb.com" };

std::wstring Wide(const std::string& s) {
    std::wstring w(s.size(), 0);
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], (int)w.size());
    w.resize(n > 0 ? n : 0);
    return w;
}

std::string Host(const std::string& url) {
    size_t a = url.find("://");
    if (a == std::string::npos) return "";
    a += 3;
    size_t b = url.find_first_of("/?#:", a);
    std::string h = url.substr(a, b == std::string::npos ? std::string::npos : b - a);
    for (auto& c : h) c = (char)tolower((unsigned char)c);
    return h;
}

bool Allowed(const std::string& url) {
    if (url.compare(0, 8, "https://")) return false;
    std::string h = Host(url);
    for (auto a : kAllowed) if (h == a) return true;
    return false;
}

// GET over HTTPS; redirects are followed. At most `cap` bytes; false unless the answer is 200.
bool Get(const std::string& url, std::string& out, size_t cap) {
    out.clear();
    if (!Allowed(url)) return false;
    std::wstring w = Wide(url);
    URL_COMPONENTSW uc = { sizeof uc };
    wchar_t host[256], path[2048];
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    wchar_t extra[1024];
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 1024;
    if (!WinHttpCrackUrl(w.c_str(), 0, 0, &uc)) return false;
    std::wstring full = std::wstring(path, uc.dwUrlPathLength) + std::wstring(extra, uc.dwExtraInfoLength);
    bool ok = false;
    HINTERNET s = WinHttpOpen(L"FromDust-CommunityPatch", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET c = s ? WinHttpConnect(s, std::wstring(host, uc.dwHostNameLength).c_str(), uc.nPort, 0) : nullptr;
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", full.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (r) {
        WinHttpSetTimeouts(r, 8000, 8000, 10000, 15000);
        DWORD status = 0, len = sizeof status;
        if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr) &&
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX) &&
            status == 200) {
            ok = true;
            for (;;) {
                DWORD avail = 0, got = 0;
                if (!WinHttpQueryDataAvailable(r, &avail)) { ok = false; break; }
                if (!avail) break;
                if (out.size() + avail > cap) { ok = false; break; }
                size_t at = out.size();
                out.resize(at + avail);
                if (!WinHttpReadData(r, &out[at], avail, &got)) { ok = false; break; }
                out.resize(at + got);
            }
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    if (!ok) out.clear();
    return ok;
}

// PNG, JPEG, GIF or BMP to premultiplied BGRA, the longer side at most 512.
bool Decode(const std::string& data, Art& a) {
    static const GUID clsidFactory = { 0xcacaf262, 0x9370, 0x4615, { 0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a } };
    static const GUID iidFactory = { 0xec5ec8a9, 0xc395, 0x4314, { 0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70 } };
    static const GUID pbgra = { 0x6fddc324, 0x4e03, 0x4bfe, { 0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x10 } };
    a = {};
    if (data.size() < 16) return false;
    IWICImagingFactory* f = nullptr;
    IWICStream* st = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICBitmapScaler* sc = nullptr;
    IWICFormatConverter* cv = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(clsidFactory, nullptr, CLSCTX_INPROC_SERVER, iidFactory, (void**)&f)) &&
        SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromMemory((BYTE*)data.data(), (DWORD)data.size())) &&
        SUCCEEDED(f->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &dec)) && SUCCEEDED(dec->GetFrame(0, &fr))) {
        UINT w = 0, h = 0;
        fr->GetSize(&w, &h);
        if (w && h && w <= 16384 && h <= 16384) {
            IWICBitmapSource* src = fr;
            UINT tw = w, th = h, m = w > h ? w : h;
            if (m > 512) {
                tw = w * 512 / m; th = h * 512 / m;
                if (!tw) tw = 1;
                if (!th) th = 1;
                if (SUCCEEDED(f->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(fr, tw, th, WICBitmapInterpolationModeFant))) src = sc;
                else tw = w, th = h;
            }
            if (SUCCEEDED(f->CreateFormatConverter(&cv)) &&
                SUCCEEDED(cv->Initialize(src, pbgra, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
                a.px = (uint32_t*)malloc((size_t)tw * th * 4);
                if (a.px && SUCCEEDED(cv->CopyPixels(nullptr, tw * 4, tw * th * 4, (BYTE*)a.px))) { a.w = (int)tw; a.h = (int)th; ok = true; }
                else { free(a.px); a.px = nullptr; }
            }
        }
    }
    if (cv) cv->Release();
    if (sc) sc->Release();
    if (fr) fr->Release();
    if (dec) dec->Release();
    if (st) st->Release();
    if (f) f->Release();
    return ok;
}

void Publish(int i, Art a) {
    AcquireSRWLockExclusive(&g_artLock);
    Art old = g_art[i];
    g_art[i] = a;
    ReleaseSRWLockExclusive(&g_artLock);
    free(old.px);
    InterlockedIncrement(&g_artVersion);
}

std::string CacheDir() { return std::string(g_dir) + "FromDust.CommunityPatch.cache\\projects\\"; }
std::string RepoName(const ProjectInfo& p) { const char* s = strchr(p.repo, '/'); return s ? s + 1 : p.repo; }

bool ReadFileAll(const std::string& path, std::string& out, FILETIME* written) {
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER n;
    bool ok = GetFileSizeEx(h, &n) && n.QuadPart > 0 && n.QuadPart < (16 << 20);
    if (ok) {
        out.resize((size_t)n.QuadPart);
        DWORD got = 0;
        ok = ReadFile(h, &out[0], (DWORD)out.size(), &got, nullptr) && got == out.size();
    }
    if (ok && written) GetFileTime(h, nullptr, nullptr, written);
    CloseHandle(h);
    return ok;
}

void WriteFileAll(const std::string& path, const std::string& data) {
    std::string part = path + ".part";
    HANDLE h = CreateFileA(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD put = 0;
    bool ok = WriteFile(h, data.data(), (DWORD)data.size(), &put, nullptr) && put == data.size();
    CloseHandle(h);
    if (ok) ok = MoveFileExA(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileA(part.c_str());
}

// The candidates for the README's first picture, in the order they appear.
std::vector<std::string> ReadmePictures(const std::string& md, const ProjectInfo& p) {
    struct Hit { size_t at; std::string url; };
    std::vector<Hit> hits;
    for (size_t at = 0; (at = md.find("](", at)) != std::string::npos; at += 2) {
        size_t open = md.rfind("![", at);
        if (open == std::string::npos || md.find('\n', open) < at) continue;
        size_t a = at + 2;
        while (a < md.size() && md[a] == ' ') a++;
        if (a < md.size() && md[a] == '<') a++;
        size_t b = md.find_first_of(" )>\n", a);
        if (b == std::string::npos) continue;
        hits.push_back({ open, md.substr(a, b - a) });
    }
    for (size_t at = 0; (at = md.find("<img", at)) != std::string::npos; at += 4) {
        size_t end = md.find('>', at);
        size_t s = md.find("src=", at);
        if (s == std::string::npos || s > end) continue;
        s += 4;
        char q = md[s];
        if (q != '"' && q != '\'') continue;
        size_t e = md.find(q, s + 1);
        if (e == std::string::npos || e > end) continue;
        hits.push_back({ at, md.substr(s + 1, e - s - 1) });
    }
    std::sort(hits.begin(), hits.end(), [](const Hit& x, const Hit& y) { return x.at < y.at; });
    std::vector<std::string> out;
    for (auto& h : hits) {
        std::string u = h.url, low = u;
        for (auto& c : low) c = (char)tolower((unsigned char)c);
        std::string bare = low.substr(0, low.find_first_of("?#"));
        static const char* const skip[] = { "img.shields.io", "badgen.net", "badge.fury.io", "discord", "/badges/", "/badge/", "/workflows/" };
        bool bad = bare.size() > 4 && !bare.compare(bare.size() - 4, 4, ".svg");
        for (auto k : skip) bad |= low.find(k) != std::string::npos;
        if (bad || u.empty() || !u.compare(0, 2, "//") || !u.compare(0, 5, "data:")) continue;
        if (!low.compare(0, 7, "http://")) continue;
        if (low.compare(0, 8, "https://")) {                // relative: a file of the repository
            while (!u.compare(0, 2, "./")) u = u.substr(2);
            while (!u.empty() && u[0] == '/') u = u.substr(1);
            if (u.find("..") != std::string::npos) continue;
            u = std::string("https://raw.githubusercontent.com/") + p.repo + "/HEAD/" + u;
        } else if (Host(u) == "github.com") {                // github.com/o/r/blob/ref/path: the file itself
            size_t blob = u.find("/blob/");
            if (blob != std::string::npos) u = "https://raw.githubusercontent.com/" + u.substr(19, blob - 19) + "/" + u.substr(blob + 6);
        }
        if (Allowed(u)) out.push_back(u);
        if (out.size() == 3) break;
    }
    return out;
}

// The picture of project i: from the cache, then fetched if it is time to.
void Fetch(int i) {
    const ProjectInfo& p = kProjects[i];
    std::string path = CacheDir() + RepoName(p) + ".img", data;
    FILETIME ft = {};
    bool cached = ReadFileAll(path, data, &ft);
    Art a;
    if (cached && Decode(data, a)) Publish(i, a);
    else cached = false;
    ULARGE_INTEGER t, now;
    t.LowPart = ft.dwLowDateTime; t.HighPart = ft.dwHighDateTime;
    FILETIME nf;
    GetSystemTimeAsFileTime(&nf);
    now.LowPart = nf.dwLowDateTime; now.HighPart = nf.dwHighDateTime;
    bool fresh = cached && now.QuadPart - t.QuadPart < 24ull * 3600 * 10000000;
    std::string marker = CacheDir() + RepoName(p) + ".steamgriddb";
    if (cached && (fresh || (p.art && GetFileAttributesA(marker.c_str()) != INVALID_FILE_ATTRIBUTES))) return;

    std::string got, from;
    if (p.art && Get(p.art, got, 8 << 20) && Decode(got, a)) from = "SteamGridDB";
    else {
        std::string md;
        if (Get(std::string("https://raw.githubusercontent.com/") + p.repo + "/HEAD/README.md", md, 1 << 20))
            for (auto& u : ReadmePictures(md, p))
                if (Get(u, got, 8 << 20) && Decode(got, a)) { from = "README"; break; }
        if (from.empty() && Get(std::string("https://opengraph.githubassets.com/1/") + p.repo, got, 8 << 20) && Decode(got, a)) from = "social preview";
    }
    if (from.empty()) {
        Log("[projects] %s: no picture%s", p.name, cached ? " (the saved one stays)" : "");
        if (cached) {                                    // try again tomorrow, not at every start
            HANDLE h = CreateFileA(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h != INVALID_HANDLE_VALUE) { SetFileTime(h, nullptr, nullptr, &nf); CloseHandle(h); }
        }
        return;
    }
    WriteFileAll(path, got);
    if (from == "SteamGridDB") WriteFileAll(marker, "1");
    else DeleteFileA(marker.c_str());
    Publish(i, a);
    Log("[projects] %s: picture from %s, %dx%d", p.name, from.c_str(), a.w, a.h);
}

DWORD WINAPI Worker(void*) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CreateDirectoryA((std::string(g_dir) + "FromDust.CommunityPatch.cache").c_str(), nullptr);
    CreateDirectoryA(CacheDir().c_str(), nullptr);
    for (int i = 0; i < COUNT; i++) Guard([&] { Fetch(i); });
    CoUninitialize();
    return 0;
}

}  // namespace

const ProjectInfo* ProjectsList(int* n) { *n = COUNT; return kProjects; }

void ProjectsArtStart() {
    if (InterlockedExchange(&g_started, 1)) return;
    HANDLE t = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    if (t) { SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL); CloseHandle(t); }
}

LONG ProjectsArtVersion() { return g_artVersion; }

void ProjectsArtLock() { AcquireSRWLockShared(&g_artLock); }
void ProjectsArtUnlock() { ReleaseSRWLockShared(&g_artLock); }
bool ProjectsArt(int i, const uint32_t** px, int* w, int* h) {
    if (i < 0 || i >= COUNT || !g_art[i].px) return false;
    *px = g_art[i].px; *w = g_art[i].w; *h = g_art[i].h;
    return true;
}

void ProjectsOpenUrl(const char* url) {
    char test[8];
    if (GetEnvironmentVariableA("FD_TEST_DIR", test, sizeof test)) { Log("[projects] (test) would open %s", url); return; }
    HINSTANCE r = ShellExecuteA(nullptr, "open", url, nullptr, nullptr, SW_SHOWNORMAL);
    Log("[projects] opened %s%s", url, (INT_PTR)r > 32 ? "" : " (failed)");
}

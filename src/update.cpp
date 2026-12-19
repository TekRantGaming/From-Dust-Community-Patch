// Updates: at every start a worker thread asks GitHub for the patch's latest release
// (api.github.com/repos/TekRantGaming/From-Dust-Community-Patch/releases/latest). Nothing is sent
// but that request. When the release is newer than this one, and not one the player chose to skip,
// the update page (settings.cpp) opens once the main menu is up.
//
// Updating: the release's Manual-Installation zip is downloaded into memory, checked (CRC of every
// file), and its patch files are written next to the game as <name>.new. Then each file in place is
// renamed <name>.old (Windows lets a DLL in use be renamed) and the new one takes its name. The ini
// is never replaced: settings the new version adds take their defaults. Restarting starts the game
// again with the same command line and closes this one; the new copy waits for the old to be gone
// (UpdateWaitForOld) and removes the .old files.
//
// [General] UpdateCheck=0 turns the check off; SkipVersion holds a version the player skipped.
#include "common.h"
#include "update.h"
#include "version.h"
#include <winhttp.h>
#include <string>
#include <vector>
#include "releases.h"

#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#endif

namespace {


CRITICAL_SECTION g_lock;
UpdateStatus g_st;
std::string g_zipUrl;
volatile LONG g_busy;                                     // a worker is running
volatile DWORD g_menuAt;

void SetState(int s, const char* err = nullptr) {
    EnterCriticalSection(&g_lock);
    g_st.state = s;
    if (err) { strncpy(g_st.error, err, sizeof g_st.error - 1); g_st.error[sizeof g_st.error - 1] = 0; }
    LeaveCriticalSection(&g_lock);
}
void SetProgress(float p) {
    EnterCriticalSection(&g_lock);
    g_st.progress = p < 0 ? 0 : p > 1 ? 1 : p;
    LeaveCriticalSection(&g_lock);
}

bool TestMode() { return GetEnvironmentVariableA("FD_TEST_DIR", nullptr, 0) != 0; }

// ---- the release ----------------------------------------------------------------------------------
std::string Current() {
    char v[24];
    if (TestMode() && GetEnvironmentVariableA("FD_TEST_VERSION", v, sizeof v)) return v;   // tests: pretend to be older
    return VERSION;
}

// The release notes' first points, without Markdown.
void Notes(const std::string& body) {
    int n = 0;
    size_t at = 0;
    while (at < body.size() && n < 5) {
        size_t e = body.find('\n', at);
        std::string line = body.substr(at, e == std::string::npos ? std::string::npos : e - at);
        at = e == std::string::npos ? body.size() : e + 1;
        size_t s = line.find_first_not_of(" \t");
        if (s == std::string::npos || line.size() < s + 3 || (line[s] != '-' && line[s] != '*') || line[s + 1] != ' ') continue;
        std::string t, raw = line.substr(s + 2);
        for (size_t i = 0; i < raw.size(); i++) {
            char c = raw[i];
            if (c == '*' || c == '`' || (c == '_' && (i == 0 || raw[i - 1] == ' '))) continue;
            if (c == '[') {                                       // [text](link): the text
                size_t close = raw.find("](", i);
                size_t end = close == std::string::npos ? std::string::npos : raw.find(')', close);
                if (end != std::string::npos) { t += raw.substr(i + 1, close - i - 1); i = end; continue; }
            }
            t += c;
        }
        if (t.size() > 160) {                               // two lines at most, cut between words
            size_t cut = t.rfind(' ', 157);
            t.resize(cut != std::string::npos && cut > 100 ? cut : 157);
            t += "...";
        }
        EnterCriticalSection(&g_lock);
        _snprintf(g_st.notes[n], sizeof g_st.notes[n] - 1, "%s", t.c_str());
        g_st.nNotes = ++n;
        LeaveCriticalSection(&g_lock);
    }
}

DWORD WINAPI CheckThread(void*) {
    std::string j;
    releases::Release rel;
    bool asked = releases::Get(releases::kLatest, j, 1 << 20);
    if (!asked || !releases::Parse(j, releases::kZip, rel)) {
        Log(asked ? "[update] the latest release has no %s" : "[update] could not ask GitHub for the latest version", releases::kZip + 1);
        SetState(UPD_IDLE);
        InterlockedExchange(&g_busy, 0);
        return 0;
    }
    std::string cur = Current();
    char skip[24] = "";
    GetPrivateProfileStringA("General", "SkipVersion", "", skip, sizeof skip, IniPath());
    if (releases::Compare(rel.version.c_str(), cur.c_str()) <= 0) {
        Log("[update] %s is the latest version", cur.c_str());
        SetState(UPD_CURRENT);
    } else if (!_stricmp(skip, rel.version.c_str())) {
        Log("[update] %s is out (skipped by the player)", rel.version.c_str());
        SetState(UPD_CURRENT);
    } else {
        EnterCriticalSection(&g_lock);
        _snprintf(g_st.version, sizeof g_st.version - 1, "%s", rel.version.c_str());
        _snprintf(g_st.current, sizeof g_st.current - 1, "%s", cur.c_str());
        g_zipUrl = rel.url;
        LeaveCriticalSection(&g_lock);
        Notes(rel.body);
        Log("[update] %s is out (this is %s)", rel.version.c_str(), cur.c_str());
        SetState(UPD_AVAILABLE);
    }
    InterlockedExchange(&g_busy, 0);
    return 0;
}

// ---- zip -----------------------------------------------------------------------------------------------
uint32_t Crc32(const uint8_t* p, size_t n) {
    static uint32_t t[256];
    if (!t[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >> 1) : c >> 1; t[i] = c; }
    uint32_t c = ~0u;
    while (n--) c = t[(c ^ *p++) & 255] ^ (c >> 8);
    return ~c;
}

// Inflate (RFC 1951), after Mark Adler's puff.
struct Bits {
    const uint8_t* p;
    size_t n, pos;
    uint32_t buf;
    int cnt;
    bool err;
    int need(int k) {
        uint32_t v = buf;
        while (cnt < k) {
            if (pos >= n) { err = true; return 0; }
            v |= (uint32_t)p[pos++] << cnt;
            cnt += 8;
        }
        buf = v >> k;
        cnt -= k;
        return (int)(v & ((1u << k) - 1));
    }
};
struct Huff { short count[16], sym[320]; };
int Decode(Bits& s, const Huff& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= s.need(1);
        int count = h.count[len];
        if (code - count < first) return h.sym[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
        if (s.err) return -1;
    }
    return -1;
}
int Build(Huff& h, const short* length, int n) {
    for (int len = 0; len < 16; len++) h.count[len] = 0;
    for (int i = 0; i < n; i++) h.count[length[i]]++;
    if (h.count[0] == n) return 0;
    int left = 1;
    for (int len = 1; len < 16; len++) { left <<= 1; left -= h.count[len]; if (left < 0) return left; }
    short offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = offs[len] + h.count[len];
    for (int i = 0; i < n; i++) if (length[i]) h.sym[offs[length[i]]++] = (short)i;
    return left;
}
bool Codes(Bits& s, std::vector<uint8_t>& out, const Huff& lh, const Huff& dh) {
    static const short lb[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const short le[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const short db[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
    static const short de[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
    for (;;) {
        int sym = Decode(s, lh);
        if (sym < 0 || s.err) return false;
        if (sym < 256) { out.push_back((uint8_t)sym); continue; }
        if (sym == 256) return true;
        sym -= 257;
        if (sym >= 29) return false;
        int len = lb[sym] + s.need(le[sym]);
        int ds = Decode(s, dh);
        if (ds < 0 || ds >= 30) return false;
        size_t dist = (size_t)db[ds] + s.need(de[ds]);
        if (s.err || dist > out.size()) return false;
        size_t from = out.size() - dist;
        for (int i = 0; i < len; i++) out.push_back(out[from + i]);
    }
}
bool Inflate(const uint8_t* p, size_t n, std::vector<uint8_t>& out) {
    Bits s = { p, n, 0, 0, 0, false };
    int last;
    do {
        last = s.need(1);
        int type = s.need(2);
        if (s.err) return false;
        if (type == 0) {                                       // stored
            s.buf = 0; s.cnt = 0;
            if (s.pos + 4 > n) return false;
            unsigned len = p[s.pos] | p[s.pos + 1] << 8, nlen = p[s.pos + 2] | p[s.pos + 3] << 8;
            s.pos += 4;
            if (len != (~nlen & 0xffff) || s.pos + len > n) return false;
            out.insert(out.end(), p + s.pos, p + s.pos + len);
            s.pos += len;
        } else if (type == 1) {                                // fixed codes
            static Huff lh, dh;
            static bool made;
            if (!made) {
                short l[320];
                int i = 0;
                for (; i < 144; i++) l[i] = 8;
                for (; i < 256; i++) l[i] = 9;
                for (; i < 280; i++) l[i] = 7;
                for (; i < 288; i++) l[i] = 8;
                Build(lh, l, 288);
                for (i = 0; i < 30; i++) l[i] = 5;
                Build(dh, l, 30);
                made = true;
            }
            if (!Codes(s, out, lh, dh)) return false;
        } else if (type == 2) {                                // dynamic codes
            static const short order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
            int nlen = s.need(5) + 257, ndist = s.need(5) + 1, ncode = s.need(4) + 4;
            if (s.err || nlen > 286 || ndist > 30) return false;
            short l[320] = {};
            for (int i = 0; i < ncode; i++) l[order[i]] = (short)s.need(3);
            Huff lh, dh;
            if (Build(lh, l, 19) != 0) return false;
            int i = 0;
            while (i < nlen + ndist) {
                int sym = Decode(s, lh);
                if (sym < 0 || s.err) return false;
                if (sym < 16) { l[i++] = (short)sym; continue; }
                int len = 0, rep;
                if (sym == 16) { if (!i) return false; len = l[i - 1]; rep = 3 + s.need(2); }
                else if (sym == 17) rep = 3 + s.need(3);
                else rep = 11 + s.need(7);
                if (i + rep > nlen + ndist) return false;
                while (rep--) l[i++] = (short)len;
            }
            if (!l[256]) return false;
            int e = Build(lh, l, nlen);
            if (e < 0 || (e > 0 && nlen - lh.count[0] != 1)) return false;
            e = Build(dh, l + nlen, ndist);
            if (e < 0 || (e > 0 && ndist - dh.count[0] != 1)) return false;
            if (!Codes(s, out, lh, dh)) return false;
        } else return false;
    } while (!last);
    return true;
}

struct Entry { std::string name; std::vector<uint8_t> data; };
uint32_t U32(const std::string& z, size_t o) { return o + 4 <= z.size() ? (uint8_t)z[o] | (uint8_t)z[o + 1] << 8 | (uint8_t)z[o + 2] << 16 | (uint32_t)(uint8_t)z[o + 3] << 24 : 0; }
unsigned U16(const std::string& z, size_t o) { return o + 2 <= z.size() ? (uint8_t)z[o] | (uint8_t)z[o + 1] << 8 : 0; }

// The patch's files in the zip ("Game files/..."), checked. The ini is left out.
bool Unzip(const std::string& z, std::vector<Entry>& out, char* err, size_t errSize) {
    size_t eocd = std::string::npos;
    for (size_t i = z.size() >= 22 ? z.size() - 22 : 0; z.size() - i < 70000; i--) {
        if (U32(z, i) == 0x06054b50) { eocd = i; break; }
        if (!i) break;
    }
    if (eocd == std::string::npos) { _snprintf(err, errSize - 1, "the download is not a zip file"); return false; }
    size_t count = U16(z, eocd + 10), cd = U32(z, eocd + 16);
    for (size_t k = 0; k < count; k++) {
        if (U32(z, cd) != 0x02014b50 || cd + 46 + U16(z, cd + 28) > z.size()) { _snprintf(err, errSize - 1, "the zip file is damaged"); return false; }
        unsigned method = U16(z, cd + 10), nl = U16(z, cd + 28), xl = U16(z, cd + 30), cl = U16(z, cd + 32);
        uint32_t crc = U32(z, cd + 16), csize = U32(z, cd + 20), usize = U32(z, cd + 24), local = U32(z, cd + 42);
        std::string name = z.substr(cd + 46, nl);
        cd += 46 + nl + xl + cl;
        const char prefix[] = "Game files/";
        if (name.compare(0, sizeof prefix - 1, prefix)) continue;
        std::string base = name.substr(sizeof prefix - 1);
        if (base.empty() || base.find_first_of("/\\:") != std::string::npos || base.find("..") != std::string::npos) continue;
        bool ours = !_stricmp(base.c_str(), "dinput8.dll") || !_strnicmp(base.c_str(), "FromDust.CommunityPatch.", 24);
        if (!ours || !_stricmp(base.c_str(), "FromDust.CommunityPatch.ini")) continue;
        if (U32(z, local) != 0x04034b50 || usize > (64u << 20)) { _snprintf(err, errSize - 1, "the zip file is damaged"); return false; }
        size_t data = local + 30 + U16(z, local + 26) + U16(z, local + 28);
        if (data + csize > z.size()) { _snprintf(err, errSize - 1, "the download is incomplete"); return false; }
        Entry e;
        e.name = base;
        const uint8_t* p = (const uint8_t*)z.data() + data;
        if (method == 0) e.data.assign(p, p + csize);
        else if (method == 8) { e.data.reserve(usize); if (!Inflate(p, csize, e.data)) e.data.clear(); }
        if (e.data.size() != usize || Crc32(e.data.data(), e.data.size()) != crc) { _snprintf(err, errSize - 1, "%s in the download is damaged", base.c_str()); return false; }
        out.push_back(std::move(e));
    }
    bool dll = false;
    for (auto& e : out) {
        if (_stricmp(e.name.c_str(), "dinput8.dll")) continue;
        const uint8_t* b = e.data.data();
        size_t pe = e.data.size() > 0x40 ? b[0x3c] | b[0x3d] << 8 | b[0x3e] << 16 : 0;
        dll = b[0] == 'M' && b[1] == 'Z' && pe + 6 < e.data.size() && !memcmp(b + pe, "PE\0\0", 4) && (b[pe + 4] | b[pe + 5] << 8) == 0x14c;
    }
    if (!dll) { _snprintf(err, errSize - 1, "the download has no patch for 32-bit Windows"); return false; }
    return true;
}

// ---- installing -------------------------------------------------------------------------------------
void DownloadProgress(size_t done, size_t total, void*) { if (total) SetProgress(0.92f * done / total); }

bool WriteNew(const std::string& path, const std::vector<uint8_t>& d) {
    HANDLE h = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    bool ok = WriteFile(h, d.data(), (DWORD)d.size(), &put, nullptr) && put == d.size() && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) DeleteFileA(path.c_str());
    return ok;
}

DWORD WINAPI InstallThread(void*) {
    SetState(UPD_DOWNLOADING);
    SetProgress(0);
    std::string url;
    EnterCriticalSection(&g_lock);
    url = g_zipUrl;
    LeaveCriticalSection(&g_lock);
    std::string zip;
    char err[160] = "";
    std::vector<Entry> files;
    DWORD t = GetTickCount();
    if (!releases::Get(url, zip, 64 << 20, DownloadProgress)) _snprintf(err, sizeof err - 1, "the download did not complete. Check your internet connection");
    else {
        Log("[update] downloaded %u KB in %lu ms", (unsigned)(zip.size() >> 10), GetTickCount() - t);
        SetState(UPD_INSTALLING);
        if (Unzip(zip, files, err, sizeof err)) {
            SetProgress(0.95f);
            bool ok = true;
            for (auto& f : files)
                if (!WriteNew(std::string(g_dir) + f.name + ".new", f.data)) {
                    _snprintf(err, sizeof err - 1, "could not write to the game's folder (%lu). Run the setup instead", GetLastError());
                    ok = false;
                    break;
                }
            std::vector<std::string> done;
            for (size_t i = 0; ok && i < files.size(); i++) {
                std::string to = std::string(g_dir) + files[i].name, old = to + ".old", nw = to + ".new";
                bool had = GetFileAttributesA(to.c_str()) != INVALID_FILE_ATTRIBUTES;
                if (had && !MoveFileExA(to.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) ok = false;
                else if (!MoveFileExA(nw.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                    if (had) MoveFileExA(old.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING);
                    ok = false;
                } else done.push_back(files[i].name);
                if (!ok) _snprintf(err, sizeof err - 1, "could not replace %s (%lu)", files[i].name.c_str(), GetLastError());
            }
            if (!ok) {                                            // back to the files as they were
                for (auto& n : done) {
                    std::string to = std::string(g_dir) + n;
                    if (GetFileAttributesA((to + ".old").c_str()) != INVALID_FILE_ATTRIBUTES) MoveFileExA((to + ".old").c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING);
                }
                for (auto& f : files) DeleteFileA((std::string(g_dir) + f.name + ".new").c_str());
            } else Log("[update] %d files of %s installed", (int)files.size(), g_st.version);
        }
    }
    if (err[0]) {
        Log("[update] failed: %s", err);
        SetState(UPD_FAILED, err);
    } else {
        SetProgress(1);
        SetState(UPD_READY);
    }
    InterlockedExchange(&g_busy, 0);
    return 0;
}

void Cleanup() {
    std::string d = g_dir;
    DeleteFileA((d + "dinput8.dll.old").c_str());
    DeleteFileA((d + "dinput8.dll.new").c_str());
    const char* const masks[] = { "FromDust.CommunityPatch.*.old", "FromDust.CommunityPatch.*.new" };
    for (auto m : masks) {
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA((d + m).c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do DeleteFileA((d + fd.cFileName).c_str());
        while (FindNextFileA(h, &fd));
        FindClose(h);
    }
}

}  // namespace

void UpdateWaitForOld() {
    char v[16];
    if (!GetEnvironmentVariableA("FDCP_WAIT_PID", v, sizeof v)) return;
    SetEnvironmentVariableA("FDCP_WAIT_PID", nullptr);
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, strtoul(v, nullptr, 10));
    if (h) { WaitForSingleObject(h, 20000); CloseHandle(h); }
}

void UpdateInit() {
    InitializeCriticalSection(&g_lock);
    Guard([] { Cleanup(); });
    if (!IniInt("General", "UpdateCheck", 1)) { Log("[update] check off"); return; }
    if (InterlockedExchange(&g_busy, 1)) return;
    g_st.state = UPD_CHECKING;
    HANDLE t = CreateThread(nullptr, 0, CheckThread, nullptr, 0, nullptr);
    if (t) { SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL); CloseHandle(t); }
    else { g_st.state = UPD_IDLE; g_busy = 0; }
}

void UpdateStatusGet(UpdateStatus* out) {
    EnterCriticalSection(&g_lock);
    *out = g_st;
    LeaveCriticalSection(&g_lock);
}

void UpdateInstall() {
    if (g_st.state != UPD_AVAILABLE && g_st.state != UPD_FAILED) return;
    if (InterlockedExchange(&g_busy, 1)) return;
    SetState(UPD_DOWNLOADING, "");
    HANDLE t = CreateThread(nullptr, 0, InstallThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
    else { g_busy = 0; SetState(UPD_FAILED, "could not start"); }
}

void UpdateSkip() {
    WritePrivateProfileStringA("General", "SkipVersion", g_st.version, IniPath());
    Log("[update] %s skipped", g_st.version);
}

void UpdateRestart() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = GetCommandLineW();
    char pid[16];
    _snprintf(pid, sizeof pid - 1, "%lu", GetCurrentProcessId());
    pid[sizeof pid - 1] = 0;
    SetEnvironmentVariableA("FDCP_WAIT_PID", pid);
    STARTUPINFOW si = { sizeof si };
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(exe, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        SetEnvironmentVariableA("FDCP_WAIT_PID", nullptr);
        Log("[update] could not start the game again (%lu)", GetLastError());
        SetState(UPD_FAILED, "the game could not start again by itself. Close it and start it again");
        return;
    }
    Log("[update] the game starts again (process %lu); closing this one", pi.dwProcessId);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    TerminateProcess(GetCurrentProcess(), 0);
}

void UpdateMainMenu() { g_menuAt = GetTickCount() | 1; }
DWORD UpdateMainMenuAt() { return g_menuAt; }

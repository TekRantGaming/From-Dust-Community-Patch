#pragma once
// The patch's releases on GitHub: shared by the patch (update.cpp) and both installers.
// Header only. JSON reading and version numbers work anywhere; Get (HTTPS) is for Windows.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>

namespace releases {

const char kLatest[] = "https://api.github.com/repos/TekRantGaming/From-Dust-Community-Patch/releases/latest";
const char kDownloads[] = "https://github.com/TekRantGaming/From-Dust-Community-Patch/releases/download/";
const char kZip[] = "-Manual-Installation-Windows-Linux.zip";
const char kWindowsSetup[] = "-Automatic-Setup-Windows.exe";
const char kLinuxSetup[] = "-Automatic-Setup-Linux.AppImage";
// Hosts a download may come from (github.com sends release files on to the others).
const char* const kHosts[] = { "api.github.com", "github.com", "objects.githubusercontent.com", "release-assets.githubusercontent.com" };

inline bool AllowedHost(const std::string& url) {
    if (url.compare(0, 8, "https://")) return false;
    size_t b = url.find_first_of("/?#:", 8);
    std::string h = url.substr(8, b == std::string::npos ? std::string::npos : b - 8);
    for (auto& c : h) c = (char)tolower((unsigned char)c);
    for (auto a : kHosts) if (h == a) return true;
    return false;
}

// The string value of "key" at or after `from` (escapes decoded); returns where it ends, npos if none.
inline size_t JsonString(const std::string& j, const char* key, size_t from, std::string& out) {
    std::string k = std::string("\"") + key + "\"";
    for (size_t at = j.find(k, from); at != std::string::npos; at = j.find(k, at + 1)) {
        size_t p = at + k.size();
        while (p < j.size() && isspace((unsigned char)j[p])) p++;
        if (p >= j.size() || j[p] != ':') continue;
        p++;
        while (p < j.size() && isspace((unsigned char)j[p])) p++;
        if (p >= j.size() || j[p] != '"') continue;
        out.clear();
        for (p++; p < j.size() && j[p] != '"'; p++) {
            char c = j[p];
            if (c != '\\') { out += c; continue; }
            if (++p >= j.size()) break;
            switch (j[p]) {
            case 'n': out += '\n'; break;
            case 'r': break;
            case 't': out += ' '; break;
            case 'u': {
                unsigned v = 0;
                if (p + 4 < j.size() && sscanf(j.substr(p + 1, 4).c_str(), "%4x", &v) == 1) {
                    p += 4;
                    if (v < 0x80) out += (char)v;                        // UTF-8 by hand: no Windows here
                    else if (v < 0x800) { out += (char)(0xC0 | v >> 6); out += (char)(0x80 | (v & 63)); }
                    else { out += (char)(0xE0 | v >> 12); out += (char)(0x80 | (v >> 6 & 63)); out += (char)(0x80 | (v & 63)); }
                }
                break;
            }
            default: out += j[p];
            }
        }
        return p;
    }
    return std::string::npos;
}
// The number value of "key" at or after `from`, or -1.
inline long long JsonNumber(const std::string& j, const char* key, size_t from) {
    std::string k = std::string("\"") + key + "\"";
    size_t at = j.find(k, from);
    if (at == std::string::npos) return -1;
    size_t p = at + k.size();
    while (p < j.size() && (isspace((unsigned char)j[p]) || j[p] == ':')) p++;
    return p < j.size() && isdigit((unsigned char)j[p]) ? atoll(j.c_str() + p) : -1;
}

inline void ParseVersion(const char* s, int v[4]) {
    v[0] = v[1] = v[2] = v[3] = 0;
    while (*s && !isdigit((unsigned char)*s)) s++;
    for (int i = 0; i < 4 && *s; i++) {
        v[i] = atoi(s);
        while (isdigit((unsigned char)*s)) s++;
        if (*s != '.') break;
        s++;
    }
}
inline int Compare(const char* a, const char* b) {               // -1, 0, 1
    int x[4], y[4];
    ParseVersion(a, x);
    ParseVersion(b, y);
    for (int i = 0; i < 4; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

struct Release {
    std::string version;                                         // "1.0.3"
    std::string url;                                             // of the file asked for
    long long size = -1;                                         // its size, -1 when not given
    std::string body;                                            // the release notes (Markdown)
};
// The latest release from the API's answer, and the file of it whose name ends with `suffix`
// (only from the patch's own release downloads). False when there is no such file.
inline bool Parse(const std::string& j, const char* suffix, Release& r) {
    std::string tag;
    if (JsonString(j, "tag_name", 0, tag) == std::string::npos || tag.empty()) return false;
    r.version = tag[0] == 'v' || tag[0] == 'V' ? tag.substr(1) : tag;
    JsonString(j, "body", 0, r.body);
    size_t assets = j.find("\"assets\"");
    if (assets == std::string::npos) return false;
    std::string name, url;
    size_t sl = strlen(suffix);
    for (size_t at = assets; (at = JsonString(j, "name", at, name)) != std::string::npos;) {
        if (name.size() <= sl || name.compare(name.size() - sl, sl, suffix)) continue;
        // the asset's object: its size and download address follow its name
        size_t obj = j.rfind('{', at);
        long long size = JsonNumber(j, "size", obj == std::string::npos ? at : obj);
        if (JsonString(j, "browser_download_url", obj == std::string::npos ? at : obj, url) == std::string::npos) continue;
        if (url.compare(0, sizeof kDownloads - 1, kDownloads)) continue;
        r.url = url;
        r.size = size;
        return true;
    }
    return false;
}

#ifdef _WIN32
// GET over HTTPS (WinHTTP), following redirects only to kHosts. At most `cap` bytes.
// progress(done, total, ctx) as the data comes; total 0 when unknown.
inline bool Get(std::string url, std::string& out, size_t cap, void (*progress)(size_t, size_t, void*) = nullptr, void* ctx = nullptr) {
    out.clear();
    auto wide = [](const std::string& s) {
        std::wstring w(s.size(), 0);
        int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], (int)w.size());
        w.resize(n > 0 ? n : 0);
        return w;
    };
    HINTERNET s = WinHttpOpen(L"FromDust-CommunityPatch", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return false;
    bool ok = false;
    for (int hop = 0; hop < 6 && !ok; hop++) {
        if (!AllowedHost(url)) break;
        std::wstring w = wide(url);
        URL_COMPONENTSW uc = {};
        uc.dwStructSize = sizeof uc;
        wchar_t host[256], path[4096], extra[4096];
        uc.lpszHostName = host; uc.dwHostNameLength = 256;
        uc.lpszUrlPath = path; uc.dwUrlPathLength = 4096;
        uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 4096;
        if (!WinHttpCrackUrl(w.c_str(), 0, 0, &uc)) break;
        std::wstring full = std::wstring(path, uc.dwUrlPathLength) + std::wstring(extra, uc.dwExtraInfoLength);
        HINTERNET c = WinHttpConnect(s, std::wstring(host, uc.dwHostNameLength).c_str(), uc.nPort, 0);
        HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", full.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
        std::string next;
        if (r) {
            DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
            WinHttpSetOption(r, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never);
            WinHttpSetTimeouts(r, 10000, 10000, 15000, 30000);
            DWORD status = 0, len = sizeof status;
            if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr) &&
                WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX)) {
                if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
                    wchar_t loc[4096];
                    DWORD n = sizeof loc;
                    if (WinHttpQueryHeaders(r, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, loc, &n, WINHTTP_NO_HEADER_INDEX)) {
                        int m = WideCharToMultiByte(CP_UTF8, 0, loc, (int)(n / sizeof(wchar_t)), nullptr, 0, nullptr, nullptr);
                        next.resize(m > 0 ? m : 0);
                        if (m > 0) WideCharToMultiByte(CP_UTF8, 0, loc, (int)(n / sizeof(wchar_t)), &next[0], m, nullptr, nullptr);
                    }
                } else if (status == 200) {
                    DWORD total = 0;
                    len = sizeof total;
                    if (!WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &total, &len, WINHTTP_NO_HEADER_INDEX)) total = 0;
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
                        if (progress) progress(out.size(), total, ctx);
                    }
                    if (ok && total && out.size() != total) ok = false;
                }
            }
            WinHttpCloseHandle(r);
        }
        if (c) WinHttpCloseHandle(c);
        if (ok || next.empty()) break;
        url = next;
    }
    WinHttpCloseHandle(s);
    if (!ok) out.clear();
    return ok;
}
#endif

}  // namespace releases

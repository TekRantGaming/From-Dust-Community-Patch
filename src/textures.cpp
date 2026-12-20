// Upscaled textures: a builder that enlarges every texture of the game 2x on the graphics card, and
// a loader that shows the results in place of the game's.
//
// Builder (a thread of its own, started from the settings page):
//  - lists the 2D textures (.PC.tdt) of BinPC\*.lin.bf, the engine's "ABE" bigfiles (header 0x40,
//    the entry count at +0x24, 0xC8-byte entries from 0x1448: name at +4, size at +0x5C, key at
//    +0x68, offset at +0x70). A .tdt is a 0x2E-byte header (format at 0x24: 9 DXT1, 11 DXT5,
//    0 A8R8G8B8; mipmaps at 0x25; 0 at 0x26 for 2D, 1 cube, 2 volume; width and height at 0x2A)
//    and the mip chain. Identical textures (by a hash of level 0) are built once.
//  - colour textures and the interface's: Real-ESRGAN (realesr-general-x4v3, BSD 3-Clause, Xintao
//    Wang) on the GPU (Direct3D 11 compute, esrgan.hlsl) gives 4x, brought to 2x with a Lanczos
//    filter. Alpha that varies goes through the network too, as grey.
//  - data textures (normal maps, specular, masks, ambient occlusion, colour ramps and tables): a
//    Lanczos filter only. A network made for photographs would invent detail in them.
//  - new mipmaps from the 2x level, encoded in the game's format (DXT1, DXT5 or A8R8G8B8), written
//    as DDS files to FromDust.CommunityPatch.textures\ next to the game. A texture that is built stays built:
//    building again continues where it stopped.
//  - the button font and the HUD atlases that prompts.cpp redraws for Xbox Series and PlayStation
//    are built once per look.
//
// Loader: when the engine fills level 0 of a texture (LockRect and UnlockRect, through prompts.cpp's
// hooks) whose hash has a built file, a texture twice the size is made and attached to the game's as
// private data (released with it). SetTexture (render.cpp) then binds that one. The game keeps its
// own texture and never sees the difference: coordinates are 0 to 1 at any size. Nothing is made
// when less than kKeepFree of the 4 GB address space would be left.
#define NOMINMAX                                  // std::min and std::max, not windows.h's macros (MSVC)
#include "common.h"
#include <d3d9.h>
#include <d3d11.h>
#include <math.h>
#include <string>
#include <vector>
#include <algorithm>
#include "esrgan_shaders.h"

#define TEXDIR "FromDust.CommunityPatch.textures"
static const char kModel[] = "FromDust.CommunityPatch.esrgan.bin";
static const uint64_t kKeepFree = 640ull << 20;

// ---- hashing ---------------------------------------------------------------------------------
// Of level 0, rows packed: the same in the builder (from the archive) and the loader (from LockRect).
static uint64_t Hash(const uint8_t* bits, int pitch, int rows, int row) {
    uint64_t h = 0x9E3779B97F4A7C15ull ^ (uint64_t)row * rows;
    for (int y = 0; y < rows; y++) {
        const uint8_t* p = bits + (size_t)y * pitch;
        int i = 0;
        for (; i + 8 <= row; i += 8) {
            uint64_t v;
            memcpy(&v, p + i, 8);
            h = (h ^ v) * 0x100000001B3ull;
            h ^= h >> 29;
        }
        for (; i < row; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    }
    h ^= h >> 33; h *= 0xFF51AFD7ED558CCDull; h ^= h >> 33;
    return h;
}

enum { FMT_ARGB = 0, FMT_DXT1 = 9, FMT_DXT5 = 11 };
static int BlockBytes(int fmt) { return fmt == FMT_DXT1 ? 8 : 16; }
static int LevelRow(int fmt, int w) { return fmt == FMT_ARGB ? w * 4 : (w + 3) / 4 * BlockBytes(fmt); }
static int LevelRows(int fmt, int h) { return fmt == FMT_ARGB ? h : (h + 3) / 4; }
static size_t LevelSize(int fmt, int w, int h) { return (size_t)LevelRow(fmt, w) * LevelRows(fmt, h); }
static D3DFORMAT D3dFormat(int fmt) { return fmt == FMT_DXT1 ? D3DFMT_DXT1 : fmt == FMT_DXT5 ? D3DFMT_DXT5 : D3DFMT_A8R8G8B8; }
static int OurFormat(D3DFORMAT f) { return f == D3DFMT_DXT1 ? FMT_DXT1 : f == D3DFMT_DXT5 ? FMT_DXT5 : f == D3DFMT_A8R8G8B8 ? FMT_ARGB : -1; }

// Built files carry the encoder's version in the DDS header. Before version 2, a DXT1 block with no
// opaque pixel was written opaque black: cut-out textures (leaves) had dark squares round them.
// Such files are not shown, and the builder makes them again.
static const uint32_t kMark = 0x50434446, kEncoder = 2;  // "FDCP"
// A DXT1 level with transparent pixels (three-colour blocks that use index 3).
static bool HasCut(const uint8_t* bits, int pitch, int rows, int row) {
    for (int y = 0; y < rows; y++)
        for (int i = 0; i + 8 <= row; i += 8) {
            const uint8_t* b = bits + (size_t)y * pitch + i;
            if ((b[0] | b[1] << 8) > (b[2] | b[3] << 8)) continue;
            uint32_t idx = b[4] | b[5] << 8 | b[6] << 16 | (uint32_t)b[7] << 24;
            if (idx & (idx >> 1) & 0x55555555u) return true;   // a 2-bit index of 3
        }
    return false;
}

// ---- classes -----------------------------------------------------------------------------------
enum { CLS_COLOUR, CLS_DATA, CLS_UI, CLS_SKIP };
static bool Has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
static bool Ends(const std::string& s, const char* e) { size_t n = strlen(e); return s.size() >= n && !s.compare(s.size() - n, n, e); }
static bool Starts(const std::string& s, const char* b) { return !s.compare(0, strlen(b), b); }
static int Classify(std::string n) {                     // n: name without .PC.tdt
    for (auto& c : n) c = (char)tolower((unsigned char)c);
    if (Has(n, "debug")) return CLS_SKIP;                  // never shown
    bool nomip = Has(n, "_nomip");
    if ((nomip && !Starts(n, "ansmke") && !Has(n, "caillou")) || Starts(n, "i_") || Starts(n, "button") ||
        Starts(n, "xna_buttonpad") || Starts(n, "boutons_pad") || Has(n, "cursor") || Starts(n, "iconesph") ||
        Starts(n, "viseur") || Starts(n, "humancount") || Starts(n, "chrono") || n == "yes_d" || n == "cervolant_menu")
        return CLS_UI;
    if (Has(n, "diffuse")) return CLS_COLOUR;              // VegAtlas_Diffuse_NM_00: colour, despite _NM
    static const char* const kData[] = { "_nm", "nm_", "normal", "spo", "spao", "mask", "dudv", "ramp", "colorcorect",
                                         "_ao", "ao_", "occ", "spec", "noise", "visibility", "colmap", "nmseq", "nmaseq", "seqnm" };
    for (auto d : kData) if (Has(n, d)) return CLS_DATA;
    if (Ends(n, "nm") || Starts(n, "nm") || Starts(n, "ao") || Ends(n, "_s") || Ends(n, "_n") || n == "scarabs" || Has(n, "_s_"))
        return CLS_DATA;
    return CLS_COLOUR;
}

// ---- DXT ---------------------------------------------------------------------------------------
static void Unpack565(int v, float* c) {
    int r = v >> 11 & 31, g = v >> 5 & 63, b = v & 31;
    c[0] = (float)(r << 3 | r >> 2); c[1] = (float)(g << 2 | g >> 4); c[2] = (float)(b << 3 | b >> 2);
}
static void DecodeColour(const uint8_t* b, uint8_t px[16][4], bool dxt1) {
    int e0 = b[0] | b[1] << 8, e1 = b[2] | b[3] << 8;
    float c[4][4];
    Unpack565(e0, c[0]); Unpack565(e1, c[1]);
    c[0][3] = c[1][3] = c[2][3] = c[3][3] = 255;
    for (int k = 0; k < 3; k++) {
        if (e0 > e1 || !dxt1) { c[2][k] = (2 * c[0][k] + c[1][k]) / 3; c[3][k] = (c[0][k] + 2 * c[1][k]) / 3; }
        else { c[2][k] = (c[0][k] + c[1][k]) / 2; c[3][k] = 0; }
    }
    if (dxt1 && e0 <= e1) c[3][3] = 0;
    uint32_t idx = b[4] | b[5] << 8 | b[6] << 16 | (uint32_t)b[7] << 24;
    for (int p = 0; p < 16; p++) {
        int k = idx >> (2 * p) & 3;
        for (int j = 0; j < 4; j++) px[p][j] = (uint8_t)(c[k][j] + 0.5f);
    }
}
static void DecodeAlpha(const uint8_t* b, uint8_t px[16][4]) {
    int a[8] = { b[0], b[1] };
    if (a[0] > a[1]) for (int k = 1; k < 7; k++) a[k + 1] = ((7 - k) * a[0] + k * a[1]) / 7;
    else { for (int k = 1; k < 5; k++) a[k + 1] = ((5 - k) * a[0] + k * a[1]) / 5; a[6] = 0; a[7] = 255; }
    uint64_t ai = 0;
    for (int k = 0; k < 6; k++) ai |= (uint64_t)b[2 + k] << (8 * k);
    for (int p = 0; p < 16; p++) px[p][3] = (uint8_t)a[ai >> (3 * p) & 7];
}

struct Img8 {                                             // RGBA, 8 bits a channel
    int w = 0, h = 0;
    std::vector<uint8_t> px;
    void make(int W, int H) { w = W; h = H; px.assign((size_t)W * H * 4, 0); }
    uint8_t* at(int x, int y) { return &px[((size_t)y * w + x) * 4]; }
    const uint8_t* at(int x, int y) const { return &px[((size_t)y * w + x) * 4]; }
};
static void Decode(const uint8_t* data, int fmt, int w, int h, Img8& im) {
    im.make(w, h);
    if (fmt == FMT_ARGB) {
        for (int i = 0; i < w * h; i++) {             // B G R A in memory
            im.px[i * 4 + 0] = data[i * 4 + 2]; im.px[i * 4 + 1] = data[i * 4 + 1];
            im.px[i * 4 + 2] = data[i * 4 + 0]; im.px[i * 4 + 3] = data[i * 4 + 3];
        }
        return;
    }
    int bw = (w + 3) / 4, bb = BlockBytes(fmt);
    for (int by = 0; by < (h + 3) / 4; by++)
        for (int bx = 0; bx < bw; bx++) {
            const uint8_t* b = data + ((size_t)by * bw + bx) * bb;
            uint8_t px[16][4];
            if (fmt == FMT_DXT1) DecodeColour(b, px, true);
            else { DecodeColour(b + 8, px, false); DecodeAlpha(b, px); }
            for (int p = 0; p < 16; p++) {
                int x = bx * 4 + (p & 3), y = by * 4 + (p >> 2);
                if (x < w && y < h) memcpy(im.at(x, y), px[p], 4);
            }
        }
}

// Encoding: endpoints along the colours' principal axis, then two rounds of least squares.
static int Pack565(const float* c) {
    int r = (int)(c[0] * 31 / 255 + 0.5f), g = (int)(c[1] * 63 / 255 + 0.5f), b = (int)(c[2] * 31 / 255 + 0.5f);
    r = r < 0 ? 0 : r > 31 ? 31 : r; g = g < 0 ? 0 : g > 63 ? 63 : g; b = b < 0 ? 0 : b > 31 ? 31 : b;
    return r << 11 | g << 5 | b;
}
// Best indices for endpoints e0, e1 (4 colours, or 3 and transparent); returns the error.
static float Fit(const float px[16][4], const bool use[16], int e0, int e1, bool three, uint32_t& idx) {
    float c[4][3];
    Unpack565(e0, c[0]); Unpack565(e1, c[1]);
    for (int k = 0; k < 3; k++) {
        if (three) { c[2][k] = (c[0][k] + c[1][k]) / 2; c[3][k] = 0; }
        else { c[2][k] = (2 * c[0][k] + c[1][k]) / 3; c[3][k] = (c[0][k] + 2 * c[1][k]) / 3; }
    }
    float err = 0;
    idx = 0;
    for (int p = 0; p < 16; p++) {
        if (!use[p]) { idx |= 3u << (2 * p); continue; }         // transparent (three-colour mode only)
        int best = 0;
        float bd = 1e30f;
        for (int k = 0; k < (three ? 3 : 4); k++) {
            float d = 0;
            for (int j = 0; j < 3; j++) { float e = px[p][j] - c[k][j]; d += e * e * (j == 1 ? 1.5f : 1.0f); }
            if (d < bd) { bd = d; best = k; }
        }
        idx |= (uint32_t)best << (2 * p);
        err += bd;
    }
    return err;
}
static void EncodeColour(const float px[16][4], uint8_t* out, bool punch) {
    bool use[16];
    int n = 0;
    for (int p = 0; p < 16; p++) { use[p] = !punch || px[p][3] >= 127.5f; n += use[p]; }
    bool three = punch && n < 16;
    uint32_t idx = 0;
    int e0 = 0, e1 = 0;
    if (!n && punch) idx = 0xFFFFFFFFu;                          // all transparent: index 3 everywhere
    if (n) {
        float mean[3] = {}, cov[6] = {};
        for (int p = 0; p < 16; p++) if (use[p]) for (int j = 0; j < 3; j++) mean[j] += px[p][j] / n;
        for (int p = 0; p < 16; p++) {
            if (!use[p]) continue;
            float d[3] = { px[p][0] - mean[0], px[p][1] - mean[1], px[p][2] - mean[2] };
            cov[0] += d[0] * d[0]; cov[1] += d[0] * d[1]; cov[2] += d[0] * d[2];
            cov[3] += d[1] * d[1]; cov[4] += d[1] * d[2]; cov[5] += d[2] * d[2];
        }
        float ax[3] = { 1, 1, 1 };
        for (int it = 0; it < 8; it++) {
            float v[3] = { cov[0] * ax[0] + cov[1] * ax[1] + cov[2] * ax[2], cov[1] * ax[0] + cov[3] * ax[1] + cov[4] * ax[2],
                           cov[2] * ax[0] + cov[4] * ax[1] + cov[5] * ax[2] };
            float m = fmaxf(fabsf(v[0]), fmaxf(fabsf(v[1]), fabsf(v[2])));
            if (m < 1e-6f) break;
            for (int j = 0; j < 3; j++) ax[j] = v[j] / m;
        }
        float lo = 1e30f, hi = -1e30f;
        for (int p = 0; p < 16; p++) {
            if (!use[p]) continue;
            float t = (px[p][0] - mean[0]) * ax[0] + (px[p][1] - mean[1]) * ax[1] + (px[p][2] - mean[2]) * ax[2];
            lo = fminf(lo, t); hi = fmaxf(hi, t);
        }
        float l2 = ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2];
        if (l2 < 1e-12f) l2 = 1;
        float a[3], b[3], inset = (hi - lo) / 32;
        for (int j = 0; j < 3; j++) { a[j] = mean[j] + ax[j] * (hi - inset) / l2; b[j] = mean[j] + ax[j] * (lo + inset) / l2; }
        e0 = Pack565(a); e1 = Pack565(b);
        float best = Fit(px, use, e0, e1, three, idx);
        // least squares for the endpoints from the chosen indices
        for (int round = 0; round < 2; round++) {
            float aa = 0, bb2 = 0, ab = 0, ax2[3] = {}, bx[3] = {};
            for (int p = 0; p < 16; p++) {
                if (!use[p]) continue;
                int k = idx >> (2 * p) & 3;
                float t = three ? (k == 0 ? 0 : k == 1 ? 1 : 0.5f) : (k == 0 ? 0 : k == 1 ? 1 : k == 2 ? 1 / 3.0f : 2 / 3.0f);
                float wa = 1 - t, wb = t;
                aa += wa * wa; bb2 += wb * wb; ab += wa * wb;
                for (int j = 0; j < 3; j++) { ax2[j] += wa * px[p][j]; bx[j] += wb * px[p][j]; }
            }
            float det = aa * bb2 - ab * ab;
            if (fabsf(det) < 1e-6f) break;
            float na[3], nb[3];
            for (int j = 0; j < 3; j++) { na[j] = (ax2[j] * bb2 - bx[j] * ab) / det; nb[j] = (bx[j] * aa - ax2[j] * ab) / det; }
            int f0 = Pack565(na), f1 = Pack565(nb);
            uint32_t i2;
            float e = Fit(px, use, f0, f1, three, i2);
            if (e < best) { best = e; e0 = f0; e1 = f1; idx = i2; } else break;
        }
    }
    // the mode is set by the order of the endpoints: e0 > e1 four colours, e0 <= e1 three
    auto remap = [&](uint32_t i, bool three) {
        uint32_t o = 0;
        for (int p = 0; p < 16; p++) {
            int k = i >> (2 * p) & 3;
            if (three) k = k == 0 ? 1 : k == 1 ? 0 : k;             // swap ends; middle and transparent stay
            else k = k == 0 ? 1 : k == 1 ? 0 : k == 2 ? 3 : 2;
            o |= (uint32_t)k << (2 * p);
        }
        return o;
    };
    if (three) { if (e0 > e1) { std::swap(e0, e1); idx = remap(idx, true); } }
    else if (e0 < e1) { std::swap(e0, e1); idx = remap(idx, false); }
    else if (e0 == e1) idx = 0;
    out[0] = (uint8_t)e0; out[1] = (uint8_t)(e0 >> 8); out[2] = (uint8_t)e1; out[3] = (uint8_t)(e1 >> 8);
    for (int k = 0; k < 4; k++) out[4 + k] = (uint8_t)(idx >> (8 * k));
}
static float AlphaFit(const float px[16][4], int a0, int a1, uint64_t& ai) {
    float pal[8] = { (float)a0, (float)a1 };
    if (a0 > a1) for (int k = 1; k < 7; k++) pal[k + 1] = (float)(((7 - k) * a0 + k * a1) / 7);
    else { for (int k = 1; k < 5; k++) pal[k + 1] = (float)(((5 - k) * a0 + k * a1) / 5); pal[6] = 0; pal[7] = 255; }
    float err = 0;
    ai = 0;
    for (int p = 0; p < 16; p++) {
        int best = 0;
        for (int k = 1; k < 8; k++) if (fabsf(px[p][3] - pal[k]) < fabsf(px[p][3] - pal[best])) best = k;
        ai |= (uint64_t)best << (3 * p);
        err += (px[p][3] - pal[best]) * (px[p][3] - pal[best]);
    }
    return err;
}
static void EncodeAlpha(const float px[16][4], uint8_t* out) {
    float lo = 255, hi = 0, lo2 = 255, hi2 = 0;                 // lo2, hi2: without 0 and 255
    for (int p = 0; p < 16; p++) {
        float a = px[p][3];
        lo = fminf(lo, a); hi = fmaxf(hi, a);
        if (a > 0.5f) lo2 = fminf(lo2, a);
        if (a < 254.5f) hi2 = fmaxf(hi2, a);
    }
    int a0 = (int)(hi + 0.5f), a1 = (int)(lo + 0.5f);
    if (a0 == a1) { uint8_t v = (uint8_t)a0; out[0] = out[1] = v; memset(out + 2, 0, 6); return; }
    uint64_t ai, bi;
    float e = AlphaFit(px, a0, a1, ai);
    if (lo2 <= hi2) {                                             // six values, 0 and 255 exact
        int b0 = (int)(lo2 + 0.5f), b1 = (int)(hi2 + 0.5f);
        if (b0 == b1) { if (b1 < 255) b1++; else b0--; }
        if (AlphaFit(px, b0, b1, bi) < e) { a0 = b0; a1 = b1; ai = bi; }
    }
    out[0] = (uint8_t)a0; out[1] = (uint8_t)a1;
    for (int k = 0; k < 6; k++) out[2 + k] = (uint8_t)(ai >> (8 * k));
}
// Block rows by0 to by1 of a level in the game's format (all of it for A8R8G8B8).
static void Encode(const Img8& im, int fmt, uint8_t* out, int by0, int by1) {
    int w = im.w, h = im.h;
    if (fmt == FMT_ARGB) {
        for (int i = 0; i < w * h; i++) {
            const uint8_t* p = &im.px[(size_t)i * 4];
            out[i * 4 + 0] = p[2]; out[i * 4 + 1] = p[1]; out[i * 4 + 2] = p[0]; out[i * 4 + 3] = p[3];
        }
        return;
    }
    int bw = (w + 3) / 4, bb = BlockBytes(fmt);
    for (int by = by0; by < by1; by++)
        for (int bx = 0; bx < bw; bx++) {
            float px[16][4];
            for (int p = 0; p < 16; p++) {
                int x = std::min(bx * 4 + (p & 3), w - 1), y = std::min(by * 4 + (p >> 2), h - 1);
                for (int j = 0; j < 4; j++) px[p][j] = im.at(x, y)[j];
            }
            uint8_t* b = out + ((size_t)by * bw + bx) * bb;
            if (fmt == FMT_DXT1) EncodeColour(px, b, true);
            else { EncodeAlpha(px, b); EncodeColour(px, b + 8, false); }
        }
}

// ---- resampling (Lanczos 3, separable) --------------------------------------------------------------
static float Lanczos(float x) {
    x = fabsf(x);
    if (x < 1e-5f) return 1;
    if (x >= 3) return 0;
    float a = 3.14159265f * x;
    return 3 * sinf(a) * sinf(a / 3) / (a * a);
}
static int Wrap(int i, int n, bool wrap) { return wrap ? ((i % n) + n) % n : i < 0 ? 0 : i >= n ? n - 1 : i; }
static uint8_t To8(float v) { return (uint8_t)(v <= 0 ? 0 : v >= 255 ? 255 : v + 0.5f); }
struct Taps {                                             // per destination pixel: first source pixel, weights
    enum { MAX = 16 };
    std::vector<int> first, count;
    std::vector<float> w;
    void make(int sn, int dn) {
        first.resize(dn); count.resize(dn); w.assign((size_t)dn * MAX, 0);
        float scale = (float)dn / sn, fs = scale < 1 ? 1 / scale : 1;
        for (int d = 0; d < dn; d++) {
            float c = (d + 0.5f) / scale - 0.5f, sum = 0;
            int i0 = (int)floorf(c - 3 * fs) + 1, n = 0;
            for (int i = i0; i <= (int)floorf(c + 3 * fs) && n < MAX; i++, n++) sum += w[(size_t)d * MAX + n] = Lanczos((i - c) / fs);
            for (int k = 0; k < n; k++) w[(size_t)d * MAX + k] /= sum;
            first[d] = i0; count[d] = n;
        }
    }
};
template <class F> static void ParallelRows(int rows, F&& f);
// Channels c0 to c1 - 1 of src, to dst's size (dst made by the caller), in bands of rows.
static void Resample(const Img8& src, Img8& dst, bool wrap, int c0, int c1) {
    Taps tx, ty;
    tx.make(src.w, dst.w);
    ty.make(src.h, dst.h);
    enum { BAND = 32 };
    ParallelRows((dst.h + BAND - 1) / BAND, [&](int band) {
        int y0 = band * BAND, y1 = std::min(dst.h, y0 + BAND);
        int s0 = ty.first[y0], s1 = ty.first[y1 - 1] + ty.count[y1 - 1], dw = dst.w;
        std::vector<float> rows((size_t)(s1 - s0) * dw * 4);
        for (int r = 0; r < s1 - s0; r++) {
            int sy = Wrap(s0 + r, src.h, wrap);
            for (int x = 0; x < dw; x++) {
                float acc[4] = {};
                const float* wt = &tx.w[(size_t)x * Taps::MAX];
                for (int k = 0; k < tx.count[x]; k++) {
                    const uint8_t* p = src.at(Wrap(tx.first[x] + k, src.w, wrap), sy);
                    for (int c = c0; c < c1; c++) acc[c] += wt[k] * p[c];
                }
                memcpy(&rows[((size_t)r * dw + x) * 4], acc, 16);
            }
        }
        for (int y = y0; y < y1; y++) {
            const float* wt = &ty.w[(size_t)y * Taps::MAX];
            for (int x = 0; x < dw; x++) {
                float acc[4] = {};
                for (int k = 0; k < ty.count[y]; k++) {
                    const float* p = &rows[((size_t)(ty.first[y] + k - s0) * dw + x) * 4];
                    for (int c = c0; c < c1; c++) acc[c] += wt[k] * p[c];
                }
                uint8_t* o = dst.at(x, y);
                for (int c = c0; c < c1; c++) o[c] = To8(acc[c]);
            }
        }
    });
}
static void HalveBox(const Img8& s, Img8& d) {
    int w = std::max(1, s.w / 2), h = std::max(1, s.h / 2);
    d.make(w, h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int x0 = std::min(x * 2, s.w - 1), x1 = std::min(x * 2 + 1, s.w - 1), y0 = std::min(y * 2, s.h - 1), y1 = std::min(y * 2 + 1, s.h - 1);
            for (int j = 0; j < 4; j++)
                d.at(x, y)[j] = (uint8_t)((s.at(x0, y0)[j] + s.at(x1, y0)[j] + s.at(x0, y1)[j] + s.at(x1, y1)[j] + 2) / 4);
        }
}

// ---- the network on the GPU ----------------------------------------------------------------
struct Net {
    HMODULE dll = nullptr;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    ID3D11ComputeShader* cs[3] = {};
    ID3D11Buffer *w = nullptr, *cb = nullptr;
    ID3D11ShaderResourceView* wSrv = nullptr;
    ID3D11Texture2D *in = nullptr, *feat[2] = {}, *out = nullptr, *staging = nullptr;
    ID3D11ShaderResourceView *inSrv = nullptr, *featSrv[2] = {};
    ID3D11UnorderedAccessView *featUav[2] = {}, *outUav = nullptr;
    std::vector<uint32_t> base;                         // each layer's first float4
    int layers = 0;
    char gpu[128] = "";
};
// Tiles: CORE pixels kept, PAD more of context all round. The network's 4x result covers MARGIN
// pixels more than the core, so that bringing it to 2x has the neighbours its filter needs.
enum { CORE = 256, PAD = 20, TILE = CORE + 2 * PAD, MARGIN = 2, OUT4 = (CORE + 2 * MARGIN) * 4 };
template <class T> static void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }
static void NetFree(Net& n) {
    for (auto& c : n.cs) Rel(c);
    Rel(n.w); Rel(n.cb); Rel(n.wSrv); Rel(n.in); Rel(n.out); Rel(n.staging); Rel(n.inSrv); Rel(n.outUav);
    for (int i = 0; i < 2; i++) { Rel(n.feat[i]); Rel(n.featSrv[i]); Rel(n.featUav[i]); }
    Rel(n.ctx); Rel(n.dev);
    if (n.dll) FreeLibrary(n.dll);
    n = Net();
}
static bool NetInit(Net& n, char* err, int errSize) {
    auto fail = [&](const char* what, HRESULT hr) { _snprintf(err, errSize - 1, "%s (%08lx)", what, (unsigned long)hr); err[errSize - 1] = 0; NetFree(n); return false; };
    char path[MAX_PATH];
    _snprintf(path, MAX_PATH - 1, "%s%s", g_dir, kModel);
    path[MAX_PATH - 1] = 0;
    FILE* f = fopen(path, "rb");
    if (!f) return fail("the model file " "FromDust.CommunityPatch.esrgan.bin is missing", 0);
    std::vector<uint8_t> file;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size > 0 && size < (64 << 20)) { file.resize(size); if (fread(file.data(), 1, size, f) != (size_t)size) file.clear(); }
    fclose(f);
    if (file.size() < 12 || memcmp(file.data(), "ESRG", 4)) return fail("the model file is damaged", 0);
    uint32_t count;
    memcpy(&count, &file[8], 4);
    std::vector<float> wts;                              // float4s as the shader reads them
    size_t o = 12;
    for (uint32_t l = 0; l < count; l++) {
        if (o + 12 > file.size()) return fail("the model file is damaged", 1);
        uint32_t ci, co, pr;
        memcpy(&ci, &file[o], 4); memcpy(&co, &file[o + 4], 4); memcpy(&pr, &file[o + 8], 4);
        o += 12;
        bool first = l == 0, last = l + 1 == count;
        if (ci != (first ? 3u : 64u) || co != (last ? 48u : 64u) || !!pr == last) return fail("the model file is not realesr-general-x4v3", l);
        size_t need = ((size_t)co * ci * 9 + co + (pr ? co : 0)) * 4;
        if (o + need > file.size()) return fail("the model file is damaged", 2);
        const float* W = (const float*)&file[o];
        const float* B = W + (size_t)co * ci * 9;
        const float* A = B + co;
        n.base.push_back((uint32_t)(wts.size() / 4));
        int slices = first ? 1 : 16;
        for (int s = 0; s < slices; s++)
            for (int k = 0; k < 9; k++)
                for (uint32_t oc = 0; oc < co; oc++)
                    for (int c = 0; c < 4; c++) {
                        uint32_t ic = s * 4 + c;
                        wts.push_back(ic < ci ? W[((size_t)oc * ci + ic) * 9 + k] : 0.0f);
                    }
        for (uint32_t oc = 0; oc < co; oc++) wts.push_back(B[oc]);
        if (pr) for (uint32_t oc = 0; oc < co; oc++) wts.push_back(A[oc]);
        o += need;
    }
    n.layers = (int)count;
    if (count != 34) return fail("the model file is not realesr-general-x4v3", count);

    n.dll = LoadLibraryA("d3d11.dll");
    auto create = n.dll ? (PFN_D3D11_CREATE_DEVICE)GetProcAddress(n.dll, "D3D11CreateDevice") : nullptr;
    if (!create) return fail("Direct3D 11 is not available", 0);
    D3D_FEATURE_LEVEL want[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 }, got;
    HRESULT hr = create(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, want, 2, D3D11_SDK_VERSION, &n.dev, &got, &n.ctx);
    if (FAILED(hr)) hr = create(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, want + 1, 1, D3D11_SDK_VERSION, &n.dev, &got, &n.ctx);
    if (FAILED(hr)) return fail("no Direct3D 11 graphics card", hr);
    {
        IDXGIDevice* xd = nullptr;
        IDXGIAdapter* ad = nullptr;
        DXGI_ADAPTER_DESC desc;
        if (SUCCEEDED(n.dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&xd)) && SUCCEEDED(xd->GetAdapter(&ad)) && SUCCEEDED(ad->GetDesc(&desc)))
            WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, n.gpu, sizeof n.gpu, nullptr, nullptr);
        Rel(ad); Rel(xd);
    }
    const BYTE* code[3] = { g_esrFirstCS, g_esrMidCS, g_esrLastCS };
    size_t len[3] = { sizeof g_esrFirstCS, sizeof g_esrMidCS, sizeof g_esrLastCS };
    for (int i = 0; i < 3; i++)
        if (FAILED(hr = n.dev->CreateComputeShader(code[i], len[i], nullptr, &n.cs[i]))) return fail("compute shader", hr);

    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = (UINT)(wts.size() * 4);
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = 16;
    D3D11_SUBRESOURCE_DATA sd = { wts.data() };
    if (FAILED(hr = n.dev->CreateBuffer(&bd, &sd, &n.w)) || FAILED(hr = n.dev->CreateShaderResourceView(n.w, nullptr, &n.wSrv)))
        return fail("weights buffer", hr);
    D3D11_BUFFER_DESC cd = {};
    cd.ByteWidth = 32;
    cd.Usage = D3D11_USAGE_DEFAULT;
    cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(hr = n.dev->CreateBuffer(&cd, nullptr, &n.cb))) return fail("constant buffer", hr);

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = td.Height = TILE;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv = {};
    sv.Format = td.Format;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    sv.Texture2DArray.MipLevels = 1;
    sv.Texture2DArray.ArraySize = 1;
    if (FAILED(hr = n.dev->CreateTexture2D(&td, nullptr, &n.in)) || FAILED(hr = n.dev->CreateShaderResourceView(n.in, &sv, &n.inSrv)))
        return fail("tile texture", hr);
    td.ArraySize = 16;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    sv.Texture2DArray.ArraySize = 16;
    D3D11_UNORDERED_ACCESS_VIEW_DESC uv = {};
    uv.Format = td.Format;
    uv.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
    uv.Texture2DArray.ArraySize = 16;
    for (int i = 0; i < 2; i++)
        if (FAILED(hr = n.dev->CreateTexture2D(&td, nullptr, &n.feat[i])) || FAILED(hr = n.dev->CreateShaderResourceView(n.feat[i], &sv, &n.featSrv[i])) ||
            FAILED(hr = n.dev->CreateUnorderedAccessView(n.feat[i], &uv, &n.featUav[i])))
            return fail("feature textures", hr);
    td.Width = td.Height = OUT4;
    td.ArraySize = 1;
    td.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    uv.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
    if (FAILED(hr = n.dev->CreateTexture2D(&td, nullptr, &n.out)) || FAILED(hr = n.dev->CreateUnorderedAccessView(n.out, &uv, &n.outUav)))
        return fail("output texture", hr);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(hr = n.dev->CreateTexture2D(&td, nullptr, &n.staging))) return fail("read-back texture", hr);
    return true;
}

// Runs the network over src's colour (or its alpha, as grey), tile by tile. For each tile,
// tile(tx, ty, cw, ch, t4, pitch): t4 is the 4x result (RGB floats, pitch floats a row) of the
// tile's core and MARGIN pixels round it. `wait` is called between tiles; false from it stops.
template <class T, class W>
static bool NetRun(Net& n, const Img8& src, bool alpha, bool wrap, T&& tile, W&& wait) {
    int w = src.w, h = src.h;
    std::vector<float> in((size_t)TILE * TILE * 4), t4;
    for (int ty = 0; ty < h; ty += CORE)
        for (int tx = 0; tx < w; tx += CORE) {
            if (!wait()) return false;
            int cw = std::min((int)CORE, w - tx), ch = std::min((int)CORE, h - ty);
            int pad = (int)PAD, tw = cw + 2 * pad, th = ch + 2 * pad;
            for (int y = 0; y < th; y++)
                for (int x = 0; x < tw; x++) {
                    const uint8_t* s = src.at(Wrap(tx + x - pad, w, wrap), Wrap(ty + y - pad, h, wrap));
                    float* d = &in[((size_t)y * tw + x) * 4];
                    for (int j = 0; j < 3; j++) d[j] = s[alpha ? 3 : j] / 255.0f;
                    d[3] = 0;
                }
            D3D11_BOX box = { 0, 0, 0, (UINT)tw, (UINT)th, 1 };
            n.ctx->UpdateSubresource(n.in, 0, &box, in.data(), tw * 16, 0);
            ID3D11ShaderResourceView* nullSrv[3] = {};
            ID3D11UnorderedAccessView* nullUav = nullptr;
            int cur = 0, ow = cw + 2 * MARGIN, oh = ch + 2 * MARGIN;
            for (int l = 0; l < n.layers; l++) {
                bool first = l == 0, last = l + 1 == n.layers;
                uint32_t cbv[8] = { (uint32_t)tw, (uint32_t)th, n.base[l], 0, (uint32_t)(pad - MARGIN), (uint32_t)(pad - MARGIN), (uint32_t)ow, (uint32_t)oh };
                n.ctx->UpdateSubresource(n.cb, 0, nullptr, cbv, 0, 0);
                n.ctx->CSSetShaderResources(0, 3, nullSrv);
                n.ctx->CSSetUnorderedAccessViews(0, 1, &nullUav, nullptr);
                ID3D11ShaderResourceView* srv[3] = { first ? n.inSrv : n.featSrv[cur], n.wSrv, last ? n.inSrv : nullptr };
                n.ctx->CSSetShader(n.cs[first ? 0 : last ? 2 : 1], nullptr, 0);
                n.ctx->CSSetShaderResources(0, 3, srv);
                ID3D11UnorderedAccessView* uav = last ? n.outUav : n.featUav[first ? 0 : cur ^ 1];
                n.ctx->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
                n.ctx->CSSetConstantBuffers(0, 1, &n.cb);
                n.ctx->Dispatch((tw + 15) / 16, (th + 15) / 16, 1);
                if (!first) cur ^= 1;
            }
            n.ctx->CSSetShaderResources(0, 3, nullSrv);
            n.ctx->CSSetUnorderedAccessViews(0, 1, &nullUav, nullptr);
            D3D11_BOX ob = { 0, 0, 0, (UINT)ow * 4, (UINT)oh * 4, 1 };
            n.ctx->CopySubresourceRegion(n.staging, 0, 0, 0, 0, n.out, 0, &ob);
            D3D11_MAPPED_SUBRESOURCE m;
            HRESULT hr = n.ctx->Map(n.staging, 0, D3D11_MAP_READ, 0, &m);
            if (FAILED(hr)) { Log("[textures] reading the GPU's result failed (%08lx)", (unsigned long)hr); return false; }
            t4.resize((size_t)ow * 4 * oh * 4 * 3);
            for (int y = 0; y < oh * 4; y++) {
                const float* s = (const float*)((const uint8_t*)m.pData + (size_t)y * m.RowPitch);
                float* d = &t4[(size_t)y * ow * 4 * 3];
                for (int x = 0; x < ow * 4; x++) { d[x * 3] = s[x * 4]; d[x * 3 + 1] = s[x * 4 + 1]; d[x * 3 + 2] = s[x * 4 + 2]; }
            }
            n.ctx->Unmap(n.staging, 0);
            tile(tx, ty, cw, ch, (const float*)t4.data(), ow * 4 * 3);
        }
    return true;
}

// A tile's 4x result to 2x in dst (colour, or alpha from the grey's mean): Lanczos 3 at half scale,
// 12 taps, the same for every pixel (2x pixel X takes 4x pixels 2X - 5 to 2X + 6, centre 2X + 0.5).
static void DownTile(const float* t4, int pitch, int rows4, int tx, int ty, int cw, int ch, bool alpha, Img8& dst) {
    float wk[12], sum = 0;
    for (int k = 0; k < 12; k++) sum += wk[k] = Lanczos((k - 5.5f) / 2);
    for (auto& v : wk) v /= sum;
    int cols4 = pitch / 3, ow = cw * 2;
    std::vector<float> tmp((size_t)rows4 * ow * 3);
    for (int y = 0; y < rows4; y++)
        for (int X = 0; X < ow; X++) {
            float a[3] = {};
            for (int k = 0; k < 12; k++) {
                int x = std::min(std::max(2 * X + 4 * MARGIN - 5 + k, 0), cols4 - 1);
                const float* p = t4 + (size_t)y * pitch + x * 3;
                a[0] += wk[k] * p[0]; a[1] += wk[k] * p[1]; a[2] += wk[k] * p[2];
            }
            memcpy(&tmp[((size_t)y * ow + X) * 3], a, 12);
        }
    for (int Y = 0; Y < ch * 2; Y++)
        for (int X = 0; X < ow; X++) {
            float a[3] = {};
            for (int k = 0; k < 12; k++) {
                int y = std::min(std::max(2 * Y + 4 * MARGIN - 5 + k, 0), rows4 - 1);
                const float* p = &tmp[((size_t)y * ow + X) * 3];
                a[0] += wk[k] * p[0]; a[1] += wk[k] * p[1]; a[2] += wk[k] * p[2];
            }
            uint8_t* o = dst.at(tx * 2 + X, ty * 2 + Y);
            if (alpha) o[3] = To8((a[0] + a[1] + a[2]) / 3 * 255);
            else for (int j = 0; j < 3; j++) o[j] = To8(a[j] * 255);
        }
}

// ---- the list of the game's textures ---------------------------------------------------------
struct Source {
    uint64_t hash;
    std::string name, bf;
    uint32_t off, size;
    int fmt, w, h, mips, cls;
    bool cut;                                            // DXT1 with transparent pixels
    double cost;                                         // for the progress bar
};
static std::string BinPC() { return std::string(g_dir) + "BinPC\\"; }
static std::string CacheDir() { return std::string(g_dir) + TEXDIR "\\"; }
static bool ReadAt(FILE* f, uint32_t off, void* buf, size_t n) { return !fseek(f, (long)off, SEEK_SET) && fread(buf, 1, n, f) == n; }

static void ListSources(std::vector<Source>& out, int& volumes) {
    volumes = 0;
    WIN32_FIND_DATAA fd;
    HANDLE fh = FindFirstFileA((BinPC() + "*.bf").c_str(), &fd);
    if (fh == INVALID_HANDLE_VALUE) return;
    std::vector<uint64_t> seen;
    do {
        std::string bf = fd.cFileName;
        FILE* f = fopen((BinPC() + bf).c_str(), "rb");
        if (!f) continue;
        uint32_t hv[16];
        if (!ReadAt(f, 0, hv, 64) || memcmp(hv, "ABE", 4) || hv[9] > 200000) { fclose(f); continue; }
        std::vector<uint8_t> ent((size_t)hv[9] * 0xC8);
        if (!ReadAt(f, 0x1448, ent.data(), ent.size())) { fclose(f); continue; }
        for (uint32_t i = 0; i < hv[9]; i++) {
            const uint8_t* e = &ent[(size_t)i * 0xC8];
            char nm[65];
            memcpy(nm, e + 4, 64);
            nm[64] = 0;
            std::string name(nm);
            size_t z = name.find_first_not_of('\x7f');
            name = z == std::string::npos ? "" : name.substr(z);
            uint32_t size, key, off;
            memcpy(&size, e + 0x5C, 4); memcpy(&key, e + 0x68, 4); memcpy(&off, e + 0x70, 4);
            if (key == 0xfafafafa || name.size() < 8 || _stricmp(name.c_str() + name.size() - 7, ".PC.tdt") || size < 0x2e) continue;
            uint8_t hd[0x2e];
            if (!ReadAt(f, off, hd, sizeof hd)) continue;
            int fmt = hd[0x24], mips = hd[0x25], type = hd[0x26], w = hd[0x2a] | hd[0x2b] << 8, h = hd[0x2c] | hd[0x2d] << 8;
            if (fmt != FMT_ARGB && fmt != FMT_DXT1 && fmt != FMT_DXT5) continue;
            if (type != 0) { volumes++; continue; }      // cube and volume textures: not handled
            if (w < 4 || h < 4 || w > 4096 || h > 4096 || !mips) continue;
            size_t l0 = LevelSize(fmt, w, h);
            if (0x2e + l0 > size) continue;
            std::vector<uint8_t> data(l0);
            if (!ReadAt(f, off + 0x2e, data.data(), l0)) continue;
            uint64_t hash = Hash(data.data(), LevelRow(fmt, w), LevelRows(fmt, h), LevelRow(fmt, w));
            if (std::find(seen.begin(), seen.end(), hash) != seen.end()) continue;
            seen.push_back(hash);
            Source s;
            s.hash = hash; s.name = name.substr(0, name.size() - 7); s.bf = bf; s.off = off + 0x2e; s.size = (uint32_t)l0;
            s.fmt = fmt; s.w = w; s.h = h; s.mips = mips; s.cls = Classify(s.name);
            s.cut = fmt == FMT_DXT1 && HasCut(data.data(), LevelRow(fmt, w), LevelRows(fmt, h), LevelRow(fmt, w));
            double px = (double)w * h;
            s.cost = s.cls == CLS_DATA || s.cls == CLS_SKIP ? px * 0.02 : px * (fmt == FMT_DXT1 ? 1.0 : 2.0) + px * 0.02;
            out.push_back(s);
        }
        fclose(f);
    } while (FindNextFileA(fh, &fd));
    FindClose(fh);
}

// File of a texture: <hash>.dds, the interface's <hash>-ui.dds; looks of prompt textures .s1 / .s2.
static std::string FileName(uint64_t hash, bool ui, int look) {
    char b[64];
    _snprintf(b, sizeof b - 1, "%016llx%s%s.dds", (unsigned long long)hash, ui ? "-ui" : "", look == 1 ? ".s1" : look == 2 ? ".s2" : "");
    b[sizeof b - 1] = 0;
    return b;
}

// ---- DDS -----------------------------------------------------------------------------------
static bool WriteDds(const std::string& path, int fmt, int w, int h, const std::vector<std::vector<uint8_t>>& levels) {
    uint32_t hd[32] = {};
    hd[0] = 0x20534444;                                  // "DDS "
    hd[1] = 124;
    hd[2] = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | (fmt == FMT_ARGB ? 0x8 : 0x80000);
    hd[3] = h; hd[4] = w;
    hd[5] = fmt == FMT_ARGB ? w * 4 : (uint32_t)levels[0].size();
    hd[7] = (uint32_t)levels.size();
    hd[19] = 32;                                         // pixel format
    if (fmt == FMT_ARGB) { hd[20] = 0x41; hd[22] = 32; hd[23] = 0xff0000; hd[24] = 0xff00; hd[25] = 0xff; hd[26] = 0xff000000; }
    else { hd[20] = 0x4; memcpy(&hd[21], fmt == FMT_DXT1 ? "DXT1" : "DXT5", 4); }
    hd[27] = 0x1000 | (levels.size() > 1 ? 0x400008 : 0);
    hd[8] = kMark; hd[9] = kEncoder;                     // in the header's reserved words
    std::string tmp = path + ".part";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(hd, 4, 32, f) == 32;
    for (auto& l : levels) ok = ok && fwrite(l.data(), 1, l.size(), f) == l.size();
    ok = !fclose(f) && ok;
    if (ok) ok = MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileA(tmp.c_str());
    return ok;
}

// The encoder version a built file was written with (0: before versions were written).
static uint32_t FileEncoder(const std::string& path) {
    uint32_t hd[10] = {};
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return 0;
    bool ok = fread(hd, 4, 10, f) == 10;
    fclose(f);
    return ok && hd[0] == 0x20534444 && hd[8] == kMark ? hd[9] : 0;
}

// ---- builder ---------------------------------------------------------------------------------
enum { B_IDLE, B_SCANNING, B_RUNNING, B_PAUSED, B_STOPPING, B_DONE, B_FAILED };
static volatile LONG g_state = B_IDLE, g_pause, g_cancel;
static CRITICAL_SECTION g_statusLock;
static TexStatus g_status;
static HANDLE g_thread;
static bool g_uiToo = true;                              // build and show the interface's textures

static void SetStatus(const char* current, double done, double total, int texDone, int texTotal) {
    EnterCriticalSection(&g_statusLock);
    if (current) { strncpy(g_status.current, current, sizeof g_status.current - 1); g_status.current[sizeof g_status.current - 1] = 0; }
    g_status.fraction = total > 0 ? (float)(done / total) : 0;
    g_status.done = texDone;
    g_status.total = texTotal;
    LeaveCriticalSection(&g_statusLock);
}
static void Fail(const char* why) {
    EnterCriticalSection(&g_statusLock);
    strncpy(g_status.error, why, sizeof g_status.error - 1);
    g_status.error[sizeof g_status.error - 1] = 0;
    LeaveCriticalSection(&g_statusLock);
    Log("[textures] build stopped: %s", why);
    InterlockedExchange(&g_state, B_FAILED);
}

static void IndexAdd(uint64_t hash, bool ui, int look);

// Work spread over the processor's cores (rows of blocks).
template <class F> struct RowCtx { F* f; volatile LONG next; int rows; };
template <class F> static DWORD WINAPI RowWorker(void* p) {
    auto c = (RowCtx<F>*)p;
    for (LONG r; (r = InterlockedIncrement(&c->next) - 1) < c->rows;) (*c->f)((int)r);
    return 0;
}
template <class F> static void ParallelRows(int rows, F&& f) {
    static int cores;
    if (!cores) { SYSTEM_INFO si; GetSystemInfo(&si); cores = std::max(1, std::min(16, (int)si.dwNumberOfProcessors - 1)); }
    typedef typename std::remove_reference<F>::type L;
    RowCtx<L> c = { &f, 0, rows };
    int n = std::min(cores, rows);
    HANDLE th[16];
    int started = 0;
    for (int i = 1; i < n; i++) {
        th[started] = CreateThread(nullptr, 0, RowWorker<L>, &c, 0, nullptr);
        if (th[started]) { SetThreadPriority(th[started], THREAD_PRIORITY_BELOW_NORMAL); started++; }
    }
    RowWorker<L>(&c);
    if (started) WaitForMultipleObjects(started, th, TRUE, INFINITE);
    for (int i = 0; i < started; i++) CloseHandle(th[i]);
}

// Between tiles: waits while paused; false when cancelled.
static bool Wait() {
    DWORD t = GetTickCount();
    bool paused = false;
    while (g_pause && !g_cancel) {
        InterlockedExchange(&g_state, B_PAUSED);
        paused = true;
        Sleep(100);
    }
    if (paused) {
        EnterCriticalSection(&g_statusLock);
        g_status.pausedMs += GetTickCount() - t;
        LeaveCriticalSection(&g_statusLock);
    }
    if (g_cancel) return false;
    InterlockedExchange(&g_state, B_RUNNING);
    return true;
}

// The AI enlargement of the colour (or the alpha) into dst, twice src's size.
static bool Enlarge(Net& net, const Img8& src, bool alpha, bool wrap, Img8& dst) {
    return NetRun(net, src, alpha, wrap, [&](int tx, int ty, int cw, int ch, const float* t4, int pitch) {
        DownTile(t4, pitch, (ch + 2 * MARGIN) * 4, tx, ty, cw, ch, alpha, dst);
    }, Wait);
}

// DXT1's transparent pixels are black. Before enlarging, they take the colour of the opaque pixels
// nearby, so that no dark edge is drawn round what is cut out (leaves). Their alpha stays 0.
static void Bleed(Img8& im, bool wrap) {
    int w = im.w, h = im.h;
    std::vector<uint8_t> known((size_t)w * h);
    size_t left = 0;
    for (size_t i = 0; i < known.size(); i++) left += !(known[i] = im.px[i * 4 + 3] >= 128);
    if (!left || left == known.size()) return;
    std::vector<uint8_t> next;
    for (int pass = 0; pass < 16 && left; pass++) {
        next = known;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (known[(size_t)y * w + x]) continue;
                int sum[3] = {}, n = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int xx = x + dx, yy = y + dy;
                        if (wrap) { xx = Wrap(xx, w, true); yy = Wrap(yy, h, true); }
                        else if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                        if (!known[(size_t)yy * w + xx]) continue;
                        const uint8_t* p = im.at(xx, yy);
                        sum[0] += p[0]; sum[1] += p[1]; sum[2] += p[2]; n++;
                    }
                if (!n) continue;
                uint8_t* o = im.at(x, y);
                for (int j = 0; j < 3; j++) o[j] = (uint8_t)((sum[j] + n / 2) / n);
                next[(size_t)y * w + x] = 1;
                left--;
            }
        known.swap(next);
    }
    if (left) {                                           // far from any opaque pixel: their mean
        double m[3] = {};
        size_t n = 0;
        for (size_t i = 0; i < known.size(); i++) if (im.px[i * 4 + 3] >= 128) { for (int j = 0; j < 3; j++) m[j] += im.px[i * 4 + j]; n++; }
        for (size_t i = 0; i < known.size(); i++) if (!known[i]) for (int j = 0; j < 3; j++) im.px[i * 4 + j] = (uint8_t)(m[j] / n + 0.5);
    }
}

// One texture (one look): level 0 of the game's in `data`. False when cancelled or failed.
static bool BuildOne(Net& net, const Source& s, const uint8_t* data, const std::string& path) {
    Img8 src, big;
    Decode(data, s.fmt, s.w, s.h, src);
    big.make(s.w * 2, s.h * 2);
    bool wrap = s.cls != CLS_UI;                          // most of the 3D textures repeat
    if (s.fmt == FMT_DXT1) Bleed(src, wrap);
    bool ai = s.cls == CLS_COLOUR || s.cls == CLS_UI, aiAlpha = false;
    if (ai && s.fmt != FMT_DXT1) {
        uint8_t lo = 255, hi = 0;
        for (int i = 0; i < s.w * s.h; i++) { lo = std::min(lo, src.px[(size_t)i * 4 + 3]); hi = std::max(hi, src.px[(size_t)i * 4 + 3]); }
        aiAlpha = hi > lo;
    }
    if (!ai) Resample(src, big, wrap, 0, 4);              // data textures: smooth only
    else if (!aiAlpha) Resample(src, big, wrap, 3, 4);    // even alpha, or DXT1's cut-out alpha
    if (ai && !Enlarge(net, src, false, wrap, big)) return false;
    if (aiAlpha && !Enlarge(net, src, true, wrap, big)) return false;
    src = Img8();
    int levels = s.mips <= 1 ? 1 : s.mips + 1, full = 1;
    for (int m = std::max(s.w, s.h) * 2; m > 1; m >>= 1) full++;
    levels = std::min(levels, full);
    std::vector<std::vector<uint8_t>> out(levels);
    Img8 cur = std::move(big), next;
    for (int l = 0; l < levels; l++) {
        if (l) { HalveBox(cur, next); cur = std::move(next); }
        out[l].resize(LevelSize(s.fmt, cur.w, cur.h));
        if (s.fmt == FMT_ARGB) Encode(cur, s.fmt, out[l].data(), 0, 0);
        else {
            uint8_t* o = out[l].data();
            int fmt = s.fmt;
            Img8* im = &cur;
            ParallelRows((cur.h + 3) / 4, [&](int by) { Encode(*im, fmt, o, by, by + 1); });
        }
    }
    if (!WriteDds(path, s.fmt, s.w * 2, s.h * 2, out)) { Fail("could not write to the textures folder"); return false; }
    return true;
}

// encoder.txt in the textures folder: the encoder version every built file now has (written when a
// build or a repair finishes). Older: the game's start repairs the files of cut-out textures.
static std::string EncoderFile() { return CacheDir() + "encoder.txt"; }
static void EncoderMark() {
    FILE* f = fopen(EncoderFile().c_str(), "w");
    if (f) { fprintf(f, "%u\n", kEncoder); fclose(f); }
}

// repair (arg not null): builds again only the cut-out textures' files from an older encoder.
static DWORD WINAPI BuildThread(void* arg) {
    bool repair = arg != nullptr;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    DWORD t0 = GetTickCount();
    InterlockedExchange(&g_state, B_SCANNING);
    SetStatus("Looking for the game's textures", 0, 1, 0, 0);
    std::vector<Source> list;
    int volumes = 0;
    ListSources(list, volumes);
    if (repair) {                                         // only the old files of cut-out textures
        std::vector<Source> old;
        for (auto& s : list) {
            if (!s.cut || s.cls == CLS_SKIP) continue;
            std::string have = CacheDir() + FileName(s.hash, s.cls == CLS_UI, 0);
            if (GetFileAttributesA(have.c_str()) != INVALID_FILE_ATTRIBUTES && FileEncoder(have) < 2) old.push_back(s);
        }
        list.swap(old);
        if (list.empty()) { EncoderMark(); InterlockedExchange(&g_state, B_IDLE); return 0; }
        Log("[textures] %d cut-out textures were built by an older version: building them again", (int)list.size());
    }
    if (list.empty()) { Fail("no textures found in the game's BinPC folder"); return 0; }
    CreateDirectoryA(CacheDir().c_str(), nullptr);
    Net net;
    char err[160] = "";
    if (!NetInit(net, err, sizeof err)) {
        if (repair) { Log("[textures] repair not possible: %s", err); InterlockedExchange(&g_state, B_IDLE); return 0; }
        Fail(err);
        return 0;
    }
    Log("[textures] building on %s: %d textures (%d cube or volume textures left as they are)", net.gpu, (int)list.size(), volumes);

    // what is still to do, the smallest first: early progress, and the giants at the end
    double total = 0, done = 0;
    int todo = 0, built = 0;
    std::vector<int> order;
    for (int i = 0; i < (int)list.size(); i++) {
        auto& s = list[i];
        if (s.cls == CLS_SKIP || (s.cls == CLS_UI && !g_uiToo && !repair)) continue;
        total += s.cost;
        std::string have = CacheDir() + FileName(s.hash, s.cls == CLS_UI, 0);
        if (GetFileAttributesA(have.c_str()) != INVALID_FILE_ATTRIBUTES && (!s.cut || FileEncoder(have) >= 2)) { done += s.cost; built++; continue; }
        order.push_back(i);
    }
    int all = built + (int)order.size();
    std::sort(order.begin(), order.end(), [&](int a, int b) { return list[a].cost < list[b].cost; });
    SetStatus("", done, total, built, all);
    EnterCriticalSection(&g_statusLock);
    g_status.startFraction = total > 0 ? (float)(done / total) : 0;
    g_status.runStart = GetTickCount();
    g_status.pausedMs = 0;
    LeaveCriticalSection(&g_statusLock);
    for (int i : order) {
        if (!Wait()) break;
        auto& s = list[i];
        SetStatus(s.name.c_str(), done, total, built, all);
        std::vector<uint8_t> data(s.size);
        FILE* f = fopen((BinPC() + s.bf).c_str(), "rb");
        bool read = f && ReadAt(f, s.off, data.data(), s.size);
        if (f) fclose(f);
        if (!read) { Log("[textures] could not read %s", s.name.c_str()); continue; }
        DWORD t = GetTickCount();
        bool ui = s.cls == CLS_UI, ok = true;
        // the looks the button prompts give it, first (the plain file marks the texture as built)
        std::vector<uint8_t> styled(s.size), prev;
        for (int look = 1; look <= 2 && ok; look++) {
            if (s.fmt != FMT_DXT5 || !PromptsStyled(data.data(), s.w, s.h, (int)s.size, look, styled.data())) continue;
            std::string path = CacheDir() + FileName(s.hash, ui, look);
            if (look == 2 && styled == prev) {
                ok = CopyFileA((CacheDir() + FileName(s.hash, ui, 1)).c_str(), path.c_str(), FALSE) != 0;
            } else ok = BuildOne(net, s, styled.data(), path);
            if (ok) IndexAdd(s.hash, ui, look);
            prev = styled;
        }
        if (ok) ok = BuildOne(net, s, data.data(), CacheDir() + FileName(s.hash, ui, 0));
        if (!ok) break;
        IndexAdd(s.hash, ui, 0);
        done += s.cost;
        built++;
        Log("[textures] %s %dx%d %s in %lu ms", s.name.c_str(), s.w, s.h, s.cls == CLS_DATA ? "smoothed" : "by AI", GetTickCount() - t);
        SetStatus(nullptr, done, total, built, all);
    }
    NetFree(net);
    if (g_state == B_FAILED) return 0;
    if (g_cancel) {
        Log("[textures] build cancelled after %lu s, %d of %d built", (GetTickCount() - t0) / 1000, built, all);
        InterlockedExchange(&g_state, B_IDLE);
    } else {
        Log("[textures] %s finished in %lu s: %d textures", repair ? "repair" : "build", (GetTickCount() - t0) / 1000, built);
        if (repair || g_uiToo) EncoderMark();             // without the interface's, some may be old still
        SetStatus("", 1, 1, built, all);
        InterlockedExchange(&g_state, repair ? B_IDLE : B_DONE);
    }
    return 0;
}

void TexturesStart() {
    LONG s = g_state;
    if (s == B_RUNNING || s == B_PAUSED || s == B_SCANNING) { InterlockedExchange(&g_pause, 0); return; }
    if (s == B_STOPPING) return;
    if (g_thread) { WaitForSingleObject(g_thread, 2000); CloseHandle(g_thread); g_thread = nullptr; }
    EnterCriticalSection(&g_statusLock);
    g_status = TexStatus();
    LeaveCriticalSection(&g_statusLock);
    InterlockedExchange(&g_pause, 0);
    InterlockedExchange(&g_cancel, 0);
    InterlockedExchange(&g_state, B_SCANNING);
    g_status.started = GetTickCount();
    g_thread = CreateThread(nullptr, 0, BuildThread, nullptr, 0, nullptr);
    if (!g_thread) Fail("could not start");
}
// At the game's start: files built before encoder 2 are made again (see kEncoder).
static void TexturesRepair() {
    unsigned v = 0;
    FILE* f = fopen(EncoderFile().c_str(), "r");
    if (f) { if (fscanf(f, "%u", &v) != 1) v = 0; fclose(f); }
    if (v >= kEncoder) return;
    if (!TexturesBuiltCount()) { EncoderMark(); return; }  // nothing built: nothing old
    InterlockedExchange(&g_pause, 0);
    InterlockedExchange(&g_cancel, 0);
    InterlockedExchange(&g_state, B_SCANNING);
    g_thread = CreateThread(nullptr, 0, BuildThread, (void*)1, 0, nullptr);
    if (!g_thread) InterlockedExchange(&g_state, B_IDLE);
}
void TexturesPause() { if (g_state == B_RUNNING || g_state == B_SCANNING) InterlockedExchange(&g_pause, 1); }
void TexturesCancel() {
    LONG s = g_state;
    if (s == B_RUNNING || s == B_PAUSED || s == B_SCANNING) { InterlockedExchange(&g_cancel, 1); InterlockedExchange(&g_state, B_STOPPING); }
}
void TexturesStatusGet(TexStatus* out) {
    EnterCriticalSection(&g_statusLock);
    *out = g_status;
    LeaveCriticalSection(&g_statusLock);
    LONG s = g_state;
    out->state = s == B_SCANNING || s == B_RUNNING ? TEX_RUNNING : s == B_PAUSED ? (g_cancel ? TEX_STOPPING : TEX_PAUSED)
               : s == B_STOPPING ? TEX_STOPPING : s == B_DONE ? TEX_DONE : s == B_FAILED ? TEX_FAILED : TEX_IDLE;
    if (g_pause && s == B_RUNNING) out->state = TEX_PAUSED;
}

// ---- loader ------------------------------------------------------------------------------------
struct Built { uint64_t hash; uint8_t ui, looks; };       // looks: bit 0 plain, 1 .s1, 2 .s2
static std::vector<Built> g_index;                        // sorted by hash
static SRWLOCK g_indexLock = SRWLOCK_INIT;
static bool g_enabled;
static volatile LONG g_made, g_skippedMemory;
static volatile LONGLONG g_bytes;

static void IndexAdd(uint64_t hash, bool ui, int look) {
    AcquireSRWLockExclusive(&g_indexLock);
    auto it = std::lower_bound(g_index.begin(), g_index.end(), hash, [](const Built& b, uint64_t h) { return b.hash < h; });
    if (it == g_index.end() || it->hash != hash) it = g_index.insert(it, Built{ hash, (uint8_t)ui, 0 });
    it->looks |= (uint8_t)(1 << look);
    ReleaseSRWLockExclusive(&g_indexLock);
}
static bool IndexFind(uint64_t hash, Built& out) {
    AcquireSRWLockShared(&g_indexLock);
    auto it = std::lower_bound(g_index.begin(), g_index.end(), hash, [](const Built& b, uint64_t h) { return b.hash < h; });
    bool found = it != g_index.end() && it->hash == hash;
    if (found) out = *it;
    ReleaseSRWLockShared(&g_indexLock);
    return found;
}
static void IndexLoad() {
    AcquireSRWLockExclusive(&g_indexLock);
    g_index.clear();
    ReleaseSRWLockExclusive(&g_indexLock);
    WIN32_FIND_DATAA fd;
    HANDLE fh = FindFirstFileA((CacheDir() + "*.dds").c_str(), &fd);
    if (fh == INVALID_HANDLE_VALUE) return;
    do {
        unsigned long long h;
        char rest[32] = "";
        if (strlen(fd.cFileName) < 20 || sscanf(fd.cFileName, "%16llx%31s", &h, rest) < 1) continue;
        bool ui = !strncmp(rest, "-ui", 3);
        const char* r = rest + (ui ? 3 : 0);
        int look = !strcmp(r, ".s1.dds") ? 1 : !strcmp(r, ".s2.dds") ? 2 : !strcmp(r, ".dds") ? 0 : -1;
        if (look >= 0) IndexAdd(h, ui, look);
    } while (FindNextFileA(fh, &fd));
    FindClose(fh);
}
int TexturesBuiltCount() {
    AcquireSRWLockShared(&g_indexLock);
    int n = 0;
    for (auto& b : g_index) n += (b.looks & 1) != 0;
    ReleaseSRWLockShared(&g_indexLock);
    return n;
}

int PromptsStyle();                                       // prompts.cpp: the look shown now

// Attached to a game texture: its replacements, by look, made when first wanted.
static const GUID kRepl = { 0x6b1f3c1e, 0x2d4a, 0x4f0e, { 0x9a, 0x51, 0x3b, 0x7e, 0x5d, 0x10, 0xc4, 0x22 } };
struct Repl : IUnknown {
    volatile LONG refs = 1;
    uint64_t hash;
    Built built;
    IDirect3DDevice9* dev;                                // not held: lives as long as the texture
    IDirect3DTexture9* tex[3] = {};
    bool tried[3] = {};
    bool cut = false;                                     // DXT1 with transparency: needs encoder 2
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == __uuidof(IUnknown)) { AddRef(); *out = this; return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override {
        LONG r = InterlockedDecrement(&refs);
        if (!r) {
            for (auto& t : tex) if (t) { t->Release(); t = nullptr; }
            delete this;
        }
        return r;
    }
};

static volatile LONG g_inside;                            // our own LockRect calls
static IDirect3DTexture9* LoadDds(IDirect3DDevice9* dev, const std::string& path, int fmt, bool cut) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return nullptr;
    uint32_t hd[32];
    IDirect3DTexture9* t = nullptr;
    if (fread(hd, 4, 32, f) == 32 && hd[0] == 0x20534444 && hd[3] && hd[4] && hd[3] <= 8192 && hd[4] <= 8192 &&
        (!cut || (hd[8] == kMark && hd[9] >= 2))) {
        int w = hd[4], h = hd[3], levels = std::max(1u, std::min(hd[7], 14u));
        size_t bytes = 0;
        for (int l = 0; l < levels; l++) bytes += LevelSize(fmt, std::max(1, w >> l), std::max(1, h >> l));
        MEMORYSTATUSEX ms = { sizeof ms };
        GlobalMemoryStatusEx(&ms);
        if (ms.ullAvailVirtual < kKeepFree + bytes * 2) {
            if (!InterlockedExchange(&g_skippedMemory, 1)) Log("[textures] address space is short (%llu MB left): no more upscaled textures this time", (unsigned long long)(ms.ullAvailVirtual >> 20));
        } else if (SUCCEEDED(dev->CreateTexture(w, h, levels, 0, D3dFormat(fmt), D3DPOOL_MANAGED, &t, nullptr))) {
            InterlockedIncrement(&g_inside);
            bool ok = true;
            std::vector<uint8_t> row;
            for (int l = 0; l < levels && ok; l++) {
                int lw = std::max(1, w >> l), lh = std::max(1, h >> l), rb = LevelRow(fmt, lw), rows = LevelRows(fmt, lh);
                D3DLOCKED_RECT r;
                if (FAILED(t->LockRect(l, &r, nullptr, 0))) { ok = false; break; }
                for (int y = 0; y < rows && ok; y++) ok = fread((uint8_t*)r.pBits + (size_t)y * r.Pitch, 1, rb, f) == (size_t)rb;
                t->UnlockRect(l);
            }
            InterlockedDecrement(&g_inside);
            if (!ok) { t->Release(); t = nullptr; Log("[textures] %s is damaged", path.c_str()); }
            else InterlockedAdd64(&g_bytes, (LONGLONG)bytes);
        }
    }
    fclose(f);
    return t;
}
static IDirect3DTexture9* Want(Repl* r, int fmt) {
    int look = PromptsStyle();
    if (look < 0 || look > 2 || !(r->built.looks & (1 << look))) look = 0;
    if (!r->tried[look]) {
        r->tried[look] = true;
        r->tex[look] = LoadDds(r->dev, CacheDir() + FileName(r->hash, r->built.ui, look), fmt, r->cut);
        if (r->tex[look]) InterlockedIncrement(&g_made);
    }
    return r->tex[look];
}

// SetTexture's quick test: game textures that have a replacement attached (an address may come
// back for another texture: private data decides).
enum { MARKS = 8192 };
static void* volatile g_marks[MARKS];
static unsigned MarkSlot(void* p) { return (unsigned)(((uintptr_t)p >> 4) * 2654435761u) % MARKS; }

static struct { IDirect3DTexture9* t; uint8_t* bits; int pitch; } g_locks[8];
static CRITICAL_SECTION g_lockLock;

void TexturesLock(IDirect3DTexture9* t, UINT l, const D3DLOCKED_RECT* r, const RECT* rect, DWORD flags) {
    if (!g_enabled || g_inside || l || rect || (flags & D3DLOCK_READONLY) || !r || !r->pBits) return;
    EnterCriticalSection(&g_lockLock);
    for (auto& k : g_locks) if (!k.t) { k.t = t; k.bits = (uint8_t*)r->pBits; k.pitch = r->Pitch; break; }
    LeaveCriticalSection(&g_lockLock);
}
void TexturesUnlock(IDirect3DTexture9* t, UINT l) {
    if (!g_enabled || g_inside || l) return;
    uint8_t* bits = nullptr;
    int pitch = 0;
    EnterCriticalSection(&g_lockLock);
    for (auto& k : g_locks) if (k.t == t) { bits = k.bits; pitch = k.pitch; k.t = nullptr; break; }
    LeaveCriticalSection(&g_lockLock);
    if (!bits) return;
    D3DSURFACE_DESC d;
    if (FAILED(t->GetLevelDesc(0, &d)) || (d.Usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL | D3DUSAGE_DYNAMIC))) return;
    int fmt = OurFormat(d.Format);
    if (fmt < 0 || d.Width < 4 || d.Height < 4) return;
    uint64_t h = 0;
    if (Guard([&] { h = Hash(bits, pitch, LevelRows(fmt, d.Height), LevelRow(fmt, d.Width)); })) return;
    Built b;
    if (!IndexFind(h, b) || !(b.looks & 1) || (b.ui && !g_uiToo)) return;
    IDirect3DDevice9* dev = nullptr;
    if (FAILED(t->GetDevice(&dev))) return;
    auto r = new Repl();
    r->hash = h;
    r->built = b;
    if (fmt == FMT_DXT1) Guard([&] { r->cut = HasCut(bits, pitch, LevelRows(fmt, d.Height), LevelRow(fmt, d.Width)); });
    r->dev = dev;
    dev->Release();
    if (!Want(r, fmt)) { r->Release(); return; }      // no memory, or a damaged file: the game's stays
    t->SetPrivateData(kRepl, (IUnknown*)r, sizeof(IUnknown*), D3DSPD_IUNKNOWN);
    r->Release();
    g_marks[MarkSlot(t)] = t;
    static int said;
    if (said++ < 4) Log("[textures] %ux%u texture %016llx shown at twice the size", d.Width, d.Height, (unsigned long long)h);
}
void TexturesUpdate(IDirect3DBaseTexture9* src, IDirect3DBaseTexture9* dst) {
    if (!g_enabled || !src || !dst || g_marks[MarkSlot(src)] != src) return;
    IUnknown* u = nullptr;
    DWORD n = sizeof u;
    if (SUCCEEDED(src->GetPrivateData(kRepl, &u, &n)) && u) {
        dst->SetPrivateData(kRepl, u, sizeof u, D3DSPD_IUNKNOWN);
        g_marks[MarkSlot(dst)] = dst;
        u->Release();
    }
}
IDirect3DBaseTexture9* TexturesSwap(IDirect3DBaseTexture9* t) {
    if (!t || g_marks[MarkSlot(t)] != t || !g_enabled) return t;
    IUnknown* u = nullptr;
    DWORD n = sizeof u;
    if (FAILED(t->GetPrivateData(kRepl, &u, &n)) || !u) return t;
    auto r = static_cast<Repl*>(u);
    D3DSURFACE_DESC d;
    IDirect3DTexture9* rt = nullptr;
    if (r->built.ui && !g_uiToo) {}
    else if (SUCCEEDED(((IDirect3DTexture9*)t)->GetLevelDesc(0, &d))) rt = Want(r, OurFormat(d.Format));
    u->Release();                                         // the texture still holds it
    return rt ? (IDirect3DBaseTexture9*)rt : t;
}

void TexturesReload() {
    g_enabled = IniInt("Textures", "Upscaled", 1) != 0;
    g_uiToo = IniInt("Textures", "Interface", 1) != 0;
}
void TexturesInit() {
    InitializeCriticalSection(&g_statusLock);
    InitializeCriticalSection(&g_lockLock);
    TexturesReload();
    WIN32_FIND_DATAA fd;                                  // pieces of files a build left when the game closed
    HANDLE fh = FindFirstFileA((CacheDir() + "*.part").c_str(), &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do DeleteFileA((CacheDir() + fd.cFileName).c_str());
        while (FindNextFileA(fh, &fd));
        FindClose(fh);
    }
    IndexLoad();
    Log("[textures] upscaled textures %s, interface %s: %d built", g_enabled ? "on" : "off", g_uiToo ? "too" : "not", TexturesBuiltCount());
    TexturesRepair();
}
void TexturesStats(char* out, int size) {
    _snprintf(out, size - 1, "%ld shown, %lld MB", (long)g_made, (long long)(g_bytes >> 20));
    out[size - 1] = 0;
}
// Deletes the built files (the builder must not run).
int TexturesDelete() {
    LONG s = g_state;
    if (s == B_RUNNING || s == B_PAUSED || s == B_SCANNING || s == B_STOPPING) return -1;
    int n = 0;
    WIN32_FIND_DATAA fd;
    HANDLE fh = FindFirstFileA((CacheDir() + "*.dds").c_str(), &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do n += DeleteFileA((CacheDir() + fd.cFileName).c_str()) != 0;
        while (FindNextFileA(fh, &fd));
        FindClose(fh);
    }
    IndexLoad();
    Log("[textures] %d built files deleted", n);
    return n;
}

// ---- test: one texture through the network, with the input and the 4x result written raw ----
void TexturesTest(const char* name, const char* dir) {
    std::vector<Source> list;
    int v;
    ListSources(list, v);
    for (auto& s : list) {
        if (_stricmp(s.name.c_str(), name)) continue;
        std::vector<uint8_t> data(s.size);
        FILE* f = fopen((BinPC() + s.bf).c_str(), "rb");
        bool ok = f && ReadAt(f, s.off, data.data(), s.size);
        if (f) fclose(f);
        if (!ok) return;
        Img8 im;
        Decode(data.data(), s.fmt, s.w, s.h, im);
        std::vector<float> in((size_t)s.w * s.h * 3), out((size_t)s.w * s.h * 48);
        for (int i = 0; i < s.w * s.h; i++) for (int j = 0; j < 3; j++) in[(size_t)i * 3 + j] = im.px[(size_t)i * 4 + j] / 255.0f;
        Net net;
        char err[160];
        if (!NetInit(net, err, sizeof err)) { Log("[textures] test: %s", err); return; }
        DWORD t = GetTickCount();
        NetRun(net, im, false, true, [&](int tx, int ty, int cw, int ch, const float* t4, int pitch) {
            for (int y = 0; y < ch * 4; y++)
                memcpy(&out[(((size_t)(ty * 4 + y)) * s.w * 4 + tx * 4) * 3], t4 + (size_t)(y + 4 * MARGIN) * pitch + 4 * MARGIN * 3, (size_t)cw * 4 * 3 * 4);
        }, [] { return true; });
        Log("[textures] test %s %dx%d on %s: %lu ms", name, s.w, s.h, net.gpu, GetTickCount() - t);
        NetFree(net);
        std::string p = std::string(dir) + "\\textest_in.f32";
        if ((f = fopen(p.c_str(), "wb"))) { fwrite(in.data(), 4, in.size(), f); fclose(f); }
        p = std::string(dir) + "\\textest_out.f32";
        if ((f = fopen(p.c_str(), "wb"))) { fwrite(out.data(), 4, out.size(), f); fclose(f); }
        return;
    }
    Log("[textures] test: no texture %s", name);
}

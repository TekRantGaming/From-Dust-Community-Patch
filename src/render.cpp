// Upscaling: the 3D scene drawn at a lower resolution, then enlarged with FSR 1 or NIS before the UI.
//
// How the engine draws a frame (traced at 3840x2160, test command "rtrace"): the scene, water and
// post effects go to render target textures the size of the screen (and half and quarter size for
// bloom); one last draw copies the finished scene to the back buffer with a one-instruction
// shader; the UI is drawn on top. The engine has no anti-aliasing switched on (no multisampled
// target, no edge pass).
// So: those render target textures are created smaller (the engine's passes all work in texture
// coordinates, so they follow), and the last copy is replaced by FSR 1 (EASU, then RCAS) or NIS
// (NVScaler), from the smaller scene texture to the back buffer. The UI is drawn after, at full size.
// The size is chosen when the device is made, so a new mode needs a restart; the upscaler and its
// sharpness change at once.
#include "common.h"
#include <initguid.h>
#include <d3d9.h>
#include <math.h>
#include "upscale_shaders.h"

static volatile LONG g_trace;                        // frames left to trace
static UINT g_bbW, g_bbH;                            // back buffer
static UINT g_sw, g_sh;                              // scene size (the back buffer's when not scaling)
static float g_ratio = 1;                            // output / scene, fixed when the device is made
static int g_upscaler, g_mode;                       // [Upscale] Upscaler 0 off, 1 FSR 1, 2 NIS; Mode 0..4
static float g_sharp = 0.5f;
static const float kRatio[5] = { 1.0f, 1.5f, 1.7f, 2.0f, 3.0f };   // FSR 1's own: native, quality, balanced, performance, ultra
static int g_draws;
static bool g_rtBack, g_inPass, g_broken;
static IDirect3DBaseTexture9* g_tex0;                // stage 0, not referenced
static IDirect3DPixelShader9* g_lastPS;
static bool g_lastCopy;

typedef HRESULT(STDMETHODCALLTYPE* SetRTT)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
typedef HRESULT(STDMETHODCALLTYPE* SetDST)(IDirect3DDevice9*, IDirect3DSurface9*);
typedef HRESULT(STDMETHODCALLTYPE* ClearT)(IDirect3DDevice9*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD);
typedef HRESULT(STDMETHODCALLTYPE* StretchT)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*, IDirect3DSurface9*, const RECT*, D3DTEXTUREFILTERTYPE);
typedef HRESULT(STDMETHODCALLTYPE* ViewportT)(IDirect3DDevice9*, const D3DVIEWPORT9*);
typedef HRESULT(STDMETHODCALLTYPE* SetTexT)(IDirect3DDevice9*, DWORD, IDirect3DBaseTexture9*);
typedef HRESULT(STDMETHODCALLTYPE* DrawT)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT);
typedef HRESULT(STDMETHODCALLTYPE* DrawIT)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
typedef HRESULT(STDMETHODCALLTYPE* DrawUPT)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT);
typedef HRESULT(STDMETHODCALLTYPE* PresentT)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
typedef HRESULT(STDMETHODCALLTYPE* SamplerT)(IDirect3DDevice9*, DWORD, D3DSAMPLERSTATETYPE, DWORD);
typedef HRESULT(STDMETHODCALLTYPE* PSConstT)(IDirect3DDevice9*, UINT, const float*, UINT);
typedef HRESULT(STDMETHODCALLTYPE* CreateTexT)(IDirect3DDevice9*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9**, HANDLE*);
static SetRTT oSetRT; static SetDST oSetDS; static ClearT oClear; static StretchT oStretch; static ViewportT oViewport;
static SetTexT oSetTex; static DrawT oDraw; static DrawIT oDrawI; static DrawUPT oDrawUP;
static PresentT oPresent; static CreateTexT oCreateTex; static PSConstT oPSConst, oVSConst; static SamplerT oSampler;

// ---- settings -------------------------------------------------------------------------------
static void Read() {
    g_upscaler = IniInt("Upscale", "Upscaler", 0);
    if (g_upscaler < 0 || g_upscaler > 2) g_upscaler = 0;
    g_mode = IniInt("Upscale", "Mode", 1);
    if (g_mode < 0 || g_mode > 4) g_mode = 1;
    g_sharp = IniFloat("Upscale", "Sharpness", 0.5f);
    if (!(g_sharp >= 0)) g_sharp = 0;
    if (g_sharp > 1) g_sharp = 1;
}
static const char* Name(int u) { return u == 1 ? "FSR 1" : u == 2 ? "NIS" : "off"; }
// The game is a 32-bit program: 2 GB of memory unless its exe is marked large address aware, which
// gives it 4 GB on 64-bit Windows. Upscaled textures need it. (A Steam file check puts the original
// exe back, without the mark.)
bool LargeAddressAware() {
    BYTE* m = (BYTE*)GetModuleHandleA(nullptr);
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(m + ((IMAGE_DOS_HEADER*)m)->e_lfanew);
    return (nt->FileHeader.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE) != 0;
}
void RenderInit() {
    Read();
    MEMORYSTATUSEX ms = { sizeof ms };
    GlobalMemoryStatusEx(&ms);
    Log("[memory] %s: %u MB of address space", LargeAddressAware() ? "large address aware" : "NOT large address aware",
        (unsigned)(ms.ullTotalVirtual >> 20));
    Log("[upscale] %s, %.0f%% of the screen, sharpness %.2f", Name(g_upscaler), 100 / kRatio[g_mode], g_sharp);
}
void RenderReload() {
    Read();
    float want = g_upscaler ? kRatio[g_mode] : 1;
    if (want != g_ratio) Log("[upscale] %s at %.0f%% after a restart (now %.0f%%)", Name(g_upscaler), 100 / want, 100 / g_ratio);
    else Log("[upscale] %s, sharpness %.2f", Name(g_upscaler), g_sharp);
}
bool RenderNeedsRestart() { return (g_upscaler ? kRatio[g_mode] : 1) != g_ratio; }

// ---- resources ------------------------------------------------------------------------------
static IDirect3DVertexShader9* g_vs;
static IDirect3DPixelShader9 *g_easu, *g_rcas, *g_nisLuma, *g_nisEdge, *g_nisA, *g_nisB;
static IDirect3DTexture9* g_coef;                    // managed
static IDirect3DTexture9 *g_mid, *g_luma, *g_edge, *g_part;   // default pool, lost on Reset
static IDirect3DStateBlock9* g_sb;

template <class T> static void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }
static void ReleaseDefault() { Rel(g_mid); Rel(g_luma); Rel(g_edge); Rel(g_part); Rel(g_sb); }

static bool Shaders(IDirect3DDevice9* d) {
    if (g_vs) return true;
    if (FAILED(d->CreateVertexShader((const DWORD*)g_upVS, &g_vs)) ||
        FAILED(d->CreatePixelShader((const DWORD*)g_easuPS, &g_easu)) || FAILED(d->CreatePixelShader((const DWORD*)g_rcasPS, &g_rcas)) ||
        FAILED(d->CreatePixelShader((const DWORD*)g_nisLumaPS, &g_nisLuma)) || FAILED(d->CreatePixelShader((const DWORD*)g_nisEdgePS, &g_nisEdge)) ||
        FAILED(d->CreatePixelShader((const DWORD*)g_nisScaleAPS, &g_nisA)) || FAILED(d->CreatePixelShader((const DWORD*)g_nisScaleBPS, &g_nisB))) {
        Log("[upscale] shaders refused, upscaling off");
        return false;
    }
    if (FAILED(d->CreateTexture(4, 64, 1, 0, D3DFMT_A32B32G32R32F, D3DPOOL_MANAGED, &g_coef, nullptr))) {
        Log("[upscale] no float texture for the NIS filters, upscaling off");
        return false;
    }
    D3DLOCKED_RECT lr;
    if (SUCCEEDED(g_coef->LockRect(0, &lr, nullptr, 0))) {
        for (int y = 0; y < 64; y++) {
            float* row = (float*)((BYTE*)lr.pBits + y * lr.Pitch);
            memcpy(row, g_nisCoefScale[y], 8 * sizeof(float));
            memcpy(row + 8, g_nisCoefUsm[y], 8 * sizeof(float));
        }
        g_coef->UnlockRect(0);
    }
    return true;
}
static IDirect3DTexture9* Target(IDirect3DDevice9* d, IDirect3DTexture9*& t, UINT w, UINT h, D3DFORMAT f) {
    if (t) {
        D3DSURFACE_DESC s;
        t->GetLevelDesc(0, &s);
        if (s.Width == w && s.Height == h) return t;
        Rel(t);
    }
    if (FAILED(oCreateTex(d, w, h, 1, D3DUSAGE_RENDERTARGET, f, D3DPOOL_DEFAULT, &t, nullptr))) t = nullptr;
    return t;
}

// ---- the passes -----------------------------------------------------------------------------
static void Sampler(IDirect3DDevice9* d, DWORD s, IDirect3DBaseTexture9* t, bool linear) {
    oSetTex(d, s, t);
    DWORD f = linear ? D3DTEXF_LINEAR : D3DTEXF_POINT;
    d->SetSamplerState(s, D3DSAMP_MINFILTER, f);
    d->SetSamplerState(s, D3DSAMP_MAGFILTER, f);
    d->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    d->SetSamplerState(s, D3DSAMP_SRGBTEXTURE, 0);
    d->SetSamplerState(s, D3DSAMP_MAXMIPLEVEL, 0);
}
static void Size(IDirect3DDevice9* d, float w, float h) {
    float c[4] = { w, h, 1 / w, 1 / h };
    d->SetPixelShaderConstantF(4, c, 1);
}
static void Pass(IDirect3DDevice9* d, IDirect3DSurface9* target, IDirect3DPixelShader9* ps) {
    oSetRT(d, 0, target);                            // also a full viewport
    d->SetPixelShader(ps);
    static const float q[4][4] = { { -1, 1, 0, 1 }, { 1, 1, 0, 1 }, { -1, -1, 0, 1 }, { 1, -1, 0, 1 } };
    oDrawUP(d, D3DPT_TRIANGLESTRIP, 2, q, sizeof q[0]);
}
static IDirect3DSurface9* Surf(IDirect3DTexture9* t) {   // the caller releases
    IDirect3DSurface9* s = nullptr;
    t->GetSurfaceLevel(0, &s);
    return s;
}

// NIS's constants for a sharpness of 0..1 in SDR, as NVScalerUpdateConfig (third_party/nis/NIS_Config.h).
static void NisConstants(IDirect3DDevice9* d, float sharpness) {
    float slider = sharpness - 0.5f;
    float maxScale = slider >= 0 ? 1.25f : 1.75f, minScale = slider >= 0 ? 1.25f : 1.0f, limitScale = slider >= 0 ? 1.25f : 1.0f;
    float detectRatio = 2 * 1127.f / 1024.f, detectThres = 64.0f / 1024.0f, minContrast = 2.0f, maxContrast = 10.0f;
    float startY = 0.45f, endY = 0.9f;
    float strengthMin = fmaxf(0.0f, 0.4f + slider * minScale * 1.2f), strengthMax = 1.6f + slider * maxScale * 1.8f;
    float limitMin = fmaxf(0.1f, 0.14f + slider * limitScale * 0.32f), limitMax = 0.5f + slider * limitScale * 0.6f;
    float c[3][4] = {
        { detectRatio, detectThres, minContrast, 1.0f / (maxContrast - minContrast) },
        { 1.0f, 1.0f / 255.0f, startY, 1.0f / (endY - startY) },
        { strengthMin, strengthMax - strengthMin, limitMin, limitMax - limitMin } };
    d->SetPixelShaderConstantF(1, &c[0][0], 3);
}

static bool Upscale(IDirect3DDevice9* d, IDirect3DTexture9* scene) {
    if (!Shaders(d)) { g_broken = true; return false; }
    if (!g_sb && FAILED(d->CreateStateBlock(D3DSBT_ALL, &g_sb))) return false;
    IDirect3DSurface9 *rt = nullptr, *ds = nullptr;
    d->GetRenderTarget(0, &rt);
    if (!rt) return false;
    D3DSURFACE_DESC od, id;
    rt->GetDesc(&od);
    scene->GetLevelDesc(0, &id);
    float W = (float)od.Width, H = (float)od.Height, w = (float)id.Width, h = (float)id.Height;
    bool fsr = g_upscaler == 1;
    IDirect3DTexture9* mid = nullptr;
    if (fsr ? (w != W && g_sharp > 0 && !Target(d, g_mid, od.Width, od.Height, D3DFMT_A16B16G16R16F))
            : (!Target(d, g_luma, id.Width, id.Height, D3DFMT_R32F) || !Target(d, g_edge, id.Width, id.Height, D3DFMT_A16B16G16R16F) ||
               !Target(d, g_part, od.Width, od.Height, D3DFMT_R32F))) {
        rt->Release();
        Log("[upscale] no room for the upscaler's textures, upscaling off");
        g_broken = true;
        return false;
    }
    g_sb->Capture();
    d->GetDepthStencilSurface(&ds);
    d->SetDepthStencilSurface(nullptr);
    for (int i = 1; i < 4; i++) oSetRT(d, i, nullptr);
    static const DWORD rs[][2] = {
        { D3DRS_ZENABLE, 0 }, { D3DRS_ZWRITEENABLE, 0 }, { D3DRS_ALPHATESTENABLE, 0 }, { D3DRS_CULLMODE, D3DCULL_NONE },
        { D3DRS_ALPHABLENDENABLE, 0 }, { D3DRS_SEPARATEALPHABLENDENABLE, 0 }, { D3DRS_STENCILENABLE, 0 }, { D3DRS_SCISSORTESTENABLE, 0 },
        { D3DRS_FOGENABLE, 0 }, { D3DRS_SRGBWRITEENABLE, 0 }, { D3DRS_COLORWRITEENABLE, 0xF }, { D3DRS_FILLMODE, D3DFILL_SOLID },
        { D3DRS_CLIPPLANEENABLE, 0 }, { D3DRS_MULTISAMPLEMASK, 0xFFFFFFFF } };
    for (auto& r : rs) d->SetRenderState((D3DRENDERSTATETYPE)r[0], r[1]);
    d->SetVertexShader(g_vs);
    d->SetFVF(D3DFVF_XYZW);
    d->SetStreamSourceFreq(0, 1);
    d->SetStreamSourceFreq(1, 1);
    if (fsr) {
        IDirect3DBaseTexture9* in = scene;
        if (w != W) {                                // EASU
            float c[4] = { w / W, h / H, 0.5f * w / W - 0.5f, 0.5f * h / H - 0.5f };
            d->SetPixelShaderConstantF(0, c, 1);
            Size(d, w, h);
            Sampler(d, 0, scene, false);
            IDirect3DSurface9* s = g_sharp > 0 ? Surf(g_mid) : nullptr;
            Pass(d, s ? s : rt, g_easu);
            if (s) s->Release();
            in = g_mid;
        }
        if (w == W || g_sharp > 0) {                 // RCAS, also the only pass at native size
            float stops = 2.0f * (1.0f - g_sharp);   // 0..1 to AMD's stops: 1 = full, 0.9 their 0.2
            float c[4] = { g_sharp > 0 ? exp2f(-stops) : 0.0f, 0, 0, 0 };
            d->SetPixelShaderConstantF(0, c, 1);
            Size(d, W, H);
            Sampler(d, 0, in, false);
            Pass(d, rt, g_rcas);
        }
    } else {                                         // NIS
        NisConstants(d, g_sharp);
        Size(d, w, h);
        Sampler(d, 0, scene, false);
        IDirect3DSurface9* s = Surf(g_luma);
        Pass(d, s, g_nisLuma);
        s->Release();
        Sampler(d, 2, g_luma, false);
        s = Surf(g_edge);
        Pass(d, s, g_nisEdge);
        s->Release();
        float c[4] = { w / W, h / H, 1 / W, 1 / H };
        d->SetPixelShaderConstantF(0, c, 1);
        Sampler(d, 3, g_edge, false);
        Sampler(d, 4, g_coef, false);
        s = Surf(g_part);
        Pass(d, s, g_nisA);
        s->Release();
        Sampler(d, 1, scene, true);
        Sampler(d, 5, g_part, false);
        Pass(d, rt, g_nisB);
    }
    oSetRT(d, 0, rt);
    d->SetDepthStencilSurface(ds);
    if (ds) ds->Release();
    rt->Release();
    g_sb->Apply();                                   // everything else, viewport and textures included
    return true;
}

// The engine's last copy of the scene: a draw to the back buffer, stage 0 a render target texture
// the scene's size, and a pixel shader that only reads it.
static bool IsCopy(IDirect3DPixelShader9* ps) {
    if (ps == g_lastPS) return g_lastCopy;
    g_lastPS = ps;
    g_lastCopy = false;
    UINT n = 0;
    if (!ps || FAILED(ps->GetFunction(nullptr, &n)) || n < 8 || n > 4096) return false;
    DWORD buf[1024];
    ps->GetFunction(buf, &n);
    int tex = 0, other = 0;
    for (UINT i = 1; i < n / 4;) {
        DWORD t = buf[i];
        if (t == 0x0000FFFF) break;                  // end
        DWORD op = t & 0xFFFF;
        if (op == 0xFFFE) { i += 1 + ((t >> 16) & 0x7FFF); continue; }   // comment
        UINT len = (t >> 24) & 0xF;
        if (op == 31 || op == 81) {}                 // dcl, def
        else if (op == 66) tex++;                    // texld
        else other++;
        i += 1 + len;
    }
    g_lastCopy = tex == 1 && other == 0;
    return g_lastCopy;
}
static bool Intercept(IDirect3DDevice9* d) {
    if (g_inPass || g_broken || !g_upscaler || !g_rtBack || !g_tex0 || g_tex0->GetType() != D3DRTYPE_TEXTURE) return false;
    D3DSURFACE_DESC s;
    auto t = (IDirect3DTexture9*)g_tex0;
    if (FAILED(t->GetLevelDesc(0, &s)) || !(s.Usage & D3DUSAGE_RENDERTARGET) || s.Width != g_sw || s.Height != g_sh) return false;
    IDirect3DPixelShader9* ps = nullptr;
    d->GetPixelShader(&ps);
    bool copy = IsCopy(ps);
    if (ps) ps->Release();
    if (!copy) return false;
    g_inPass = true;
    bool done = false;
    if (DWORD c = Guard([&] { done = Upscale(d, t); })) { Log("[upscale] raised %08x, upscaling off", c); g_broken = true; }
    g_inPass = false;
    static bool said;
    if (done && !said) { said = true; Log("[upscale] %s: %ux%u to %ux%u", Name(g_upscaler), g_sw, g_sh, g_bbW, g_bbH); }
    return done;
}

// ---- tracer ---------------------------------------------------------------------------------
static void Desc(IDirect3DSurface9* s, char* out, int n) {
    D3DSURFACE_DESC d;
    if (!s) { _snprintf(out, n, "none"); return; }
    if (FAILED(s->GetDesc(&d))) { _snprintf(out, n, "%p ?", s); return; }
    IDirect3DBaseTexture9* t = nullptr;
    bool tex = SUCCEEDED(s->GetContainer(IID_IDirect3DTexture9, (void**)&t)) && t;
    if (t) t->Release();
    _snprintf(out, n, "%p %ux%u fmt %d ms %d%s", s, d.Width, d.Height, (int)d.Format, (int)d.MultiSampleType, tex ? " tex" : "");
}
// Trace: pixel shaders that read the pixel position (vPos), logged with their code once.
static IDirect3DPixelShader9* g_seen[64];
static int g_seenN;
static void TraceShader(IDirect3DDevice9* d) {
    IDirect3DPixelShader9* ps = nullptr;
    d->GetPixelShader(&ps);
    if (!ps) return;
    ps->Release();
    if (g_trace & 0x200) Log("[rtrace]   ps %p", ps);
    for (int i = 0; i < g_seenN; i++) if (g_seen[i] == ps) return;
    UINT n = 0;
    if (FAILED(ps->GetFunction(nullptr, &n)) || n > 16384) return;
    auto buf = (DWORD*)malloc(n);
    ps->GetFunction(buf, &n);
    bool vpos = false;
    for (UINT i = 1; i < n / 4;) {
        DWORD t = buf[i];
        if (t == 0x0000FFFF) break;
        DWORD op = t & 0xFFFF;
        if (op == 0xFFFE) { i += 1 + ((t >> 16) & 0x7FFF); continue; }
        UINT len = (t >> 24) & 0xF;
        if (op == 31 && len >= 2) {
            DWORD r = buf[i + 2];
            DWORD type = ((r >> 28) & 7) | ((r >> 8) & 0x18);
            if (type == 17 && (r & 0x7FF) == 0) vpos = true;      // D3DSPR_MISCTYPE 0: position
        }
        i += 1 + len;
    }
    if ((vpos || ((g_trace & 0x200) && n < 4000)) && g_seenN < 64) {
        g_seen[g_seenN++] = ps;
        Log("[rtrace]   vpos shader %p, %u bytes", ps, n);
        char line[200];
        auto b = (const uint8_t*)buf;
        for (UINT i = 0; i < n; i += 64) {
            int o = 0;
            for (UINT j = i; j < n && j < i + 64; j++) o += sprintf(line + o, "%02x", b[j]);
            Log("[rtrace] code %p %u %s", ps, i, line);
        }
        float c[16 * 4];
        d->GetPixelShaderConstantF(0, c, 16);
        for (int i = 0; i < 16; i++) Log("[rtrace] const %p c%d %g %g %g %g", ps, i, c[i * 4], c[i * 4 + 1], c[i * 4 + 2], c[i * 4 + 3]);
    }
    free(buf);
}
// Trace: shader constants that look like pixel sizes of the full screen (k / 3840, k / 2160).
static bool Pix(float v, float size) {
    float k = fabsf(v) * size;
    if (k < 0.4f || k > 16.5f) return false;
    float r = floorf(k * 2 + 0.5f) / 2;
    return fabsf(k - r) < 2e-3f;
}
static void TraceConsts(IDirect3DDevice9* d) {
    float c[256 * 4];
    for (int ps = 0; ps < 2; ps++) {
        int n = ps ? 224 : 256;
        if (ps) d->GetPixelShaderConstantF(0, c, n); else d->GetVertexShaderConstantF(0, c, n);
        for (int i = 0; i < n; i++) {
            float* v = c + i * 4;
            bool hit = false;
            for (int j = 0; j < 4; j++) if (v[j] != 0 && (Pix(v[j], (float)g_bbW) || Pix(v[j], (float)g_bbH))) hit = true;
            if (hit) Log("[rtrace]     %s c%d %g %g %g %g", ps ? "ps" : "vs", i, v[0], v[1], v[2], v[3]);
        }
    }
}
static void Flush() {
    if (g_draws) Log("[rtrace]   %d draws", g_draws);
    g_draws = 0;
}

// ---- texture detail -------------------------------------------------------------------------
// Drawn smaller, the scene would pick blurrier mip levels, and alpha-tested leaves would thin out.
// As AMD and NVIDIA ask of games that upscale, a negative mip bias of log2(scene / screen) is added
// while the scene is drawn (to the engine's own bias), and taken off for the UI.
static float g_bias;                                 // log2(scene / screen), 0 or less
static float g_engineBias[16];
static bool g_biased;
static void Bias(IDirect3DDevice9* d, bool on) {
    if (on == g_biased) return;
    g_biased = on;
    for (DWORD i = 0; i < 16; i++) {
        float b = g_engineBias[i] + (on ? g_bias : 0);
        oSampler(d, i, D3DSAMP_MIPMAPLODBIAS, *(DWORD*)&b);
    }
}
static HRESULT STDMETHODCALLTYPE hSampler(IDirect3DDevice9* d, DWORD s, D3DSAMPLERSTATETYPE t, DWORD v) {
    if (t == D3DSAMP_MIPMAPLODBIAS && s < 16 && !g_inPass) {
        g_engineBias[s] = *(float*)&v;
        if (g_biased) {
            float b = g_engineBias[s] + g_bias;
            v = *(DWORD*)&b;
        }
    }
    return oSampler(d, s, t, v);
}

// ---- hooks ----------------------------------------------------------------------------------
static HRESULT STDMETHODCALLTYPE hSetRT(IDirect3DDevice9* d, DWORD i, IDirect3DSurface9* s) {
    if (g_trace && !g_inPass) { Flush(); char b[96]; Desc(s, b, sizeof b); Log("[rtrace] SetRenderTarget %lu %s", i, b); }
    if (i == 0 && !g_inPass) {
        g_rtBack = false;
        D3DSURFACE_DESC dd;
        IDirect3DBaseTexture9* t = nullptr;
        if (s && SUCCEEDED(s->GetDesc(&dd)) && dd.Width == g_bbW && dd.Height == g_bbH) {
            bool tex = SUCCEEDED(s->GetContainer(IID_IDirect3DTexture9, (void**)&t)) && t;
            if (t) t->Release();
            g_rtBack = !tex;
        }
        if (g_bias < 0) {                            // scene targets are the scene's size
            bool scene = s && SUCCEEDED(s->GetDesc(&dd)) && dd.Width == g_sw && dd.Height == g_sh;
            Bias(d, scene);
        }
    }
    return oSetRT(d, i, s);
}
static HRESULT STDMETHODCALLTYPE hSetDS(IDirect3DDevice9* d, IDirect3DSurface9* s) {
    if (g_trace && !g_inPass) { Flush(); char b[96]; Desc(s, b, sizeof b); Log("[rtrace] SetDepthStencil %s", b); }
    return oSetDS(d, s);
}
static HRESULT STDMETHODCALLTYPE hClear(IDirect3DDevice9* d, DWORD n, const D3DRECT* r, DWORD f, D3DCOLOR c, float z, DWORD st) {
    if (g_trace) { Flush(); Log("[rtrace] Clear flags %lx colour %08lx", f, c); }
    return oClear(d, n, r, f, c, z, st);
}
static HRESULT STDMETHODCALLTYPE hStretch(IDirect3DDevice9* d, IDirect3DSurface9* s, const RECT* sr, IDirect3DSurface9* t, const RECT* tr, D3DTEXTUREFILTERTYPE f) {
    if (g_trace) { Flush(); char a[96], b[96]; Desc(s, a, sizeof a); Desc(t, b, sizeof b); Log("[rtrace] StretchRect %s -> %s", a, b); }
    return oStretch(d, s, sr, t, tr, f);
}
static HRESULT STDMETHODCALLTYPE hViewport(IDirect3DDevice9* d, const D3DVIEWPORT9* v) {
    if (g_trace && v && !g_inPass) { Flush(); Log("[rtrace] Viewport %lu %lu %lux%lu", v->X, v->Y, v->Width, v->Height); }
    return oViewport(d, v);
}
static HRESULT STDMETHODCALLTYPE hSetTex(IDirect3DDevice9* d, DWORD i, IDirect3DBaseTexture9* t) {
    if (i == 0) g_tex0 = t;
    if (!g_inPass) t = TexturesSwap(t);                  // upscaled textures (textures.cpp)
    if (g_trace && t) {
        D3DSURFACE_DESC s;
        if (t->GetType() == D3DRTYPE_TEXTURE && SUCCEEDED(((IDirect3DTexture9*)t)->GetLevelDesc(0, &s)) && (s.Usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL))) {
            Flush();
            Log("[rtrace]   texture %lu %p %ux%u fmt %d usage %lx", i, t, s.Width, s.Height, (int)s.Format, s.Usage);
        }
    }
    return oSetTex(d, i, t);
}
static HRESULT STDMETHODCALLTYPE hDraw(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT a, UINT n) {
    if (g_trace) { g_draws++; if (!g_inPass) { TraceShader(d); if (g_trace & 0x100) TraceConsts(d); } }
    if (g_rtBack && Intercept(d)) return D3D_OK;
    return oDraw(d, t, a, n);
}
static HRESULT STDMETHODCALLTYPE hDrawI(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT b, UINT m, UINT nv, UINT s, UINT n) {
    if (g_trace) { g_draws++; if (!g_inPass) { TraceShader(d); if (g_trace & 0x100) TraceConsts(d); } }
    if (g_rtBack && Intercept(d)) return D3D_OK;
    return oDrawI(d, t, b, m, nv, s, n);
}
static HRESULT STDMETHODCALLTYPE hDrawUP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT n, const void* v, UINT st) {
    if (g_trace) { g_draws++; if (!g_inPass) { TraceShader(d); if (g_trace & 0x100) TraceConsts(d); } }
    if (g_rtBack && Intercept(d)) return D3D_OK;
    return oDrawUP(d, t, n, v, st);
}
static HRESULT STDMETHODCALLTYPE hPresent(IDirect3DDevice9* d, const RECT* a, const RECT* b, HWND w, const RGNDATA* r) {
    if (g_trace) { Flush(); Log("[rtrace] Present"); if ((g_trace & 0xFF) <= 1) g_trace = 0; else InterlockedDecrement(&g_trace); }
    return oPresent(d, a, b, w, r);
}
// Shader constants the engine works out from the back buffer's size, which the scene no longer has:
// - half-pixel offsets in pairs (x y or z w), in vertex and pixel shaders: every full-screen pass
//   of the post effects (VS_Quad2DScaleAndOffset c237.zw), 0.5 / width for the screen-sized
//   targets, 1 / width and 2 / width for the half and quarter ones (k / width, k / height);
// - the vegetation's pixel position to screen place, PS c131: 1 / width, 1 / height, then the half
//   pixel. Blur offsets are not pairs of the same k, and are left: distances on screen, still right.
static bool PixelSize(float v, float size, float k) { return fabsf(fabsf(v) * size - k) < 1e-3f * k; }
static bool Fix(float* v) {
    float fx = (float)g_bbW / g_sw, fy = (float)g_bbH / g_sh;
    bool any = false;
    for (int j = 0; j < 4; j += 2)
        for (float k = 0.5f; k <= 2; k *= 2)
            if (PixelSize(v[j], (float)g_bbW, k) && PixelSize(v[j + 1], (float)g_bbH, k)) {
                v[j] *= fx;
                v[j + 1] *= fy;
                any = true;
                break;
            }
    return any;
}
static HRESULT Consts(IDirect3DDevice9* d, bool ps, UINT start, const float* c, UINT n) {
    float buf[256 * 4];
    bool changed = false;
    if (g_ratio > 1 && c && !g_inPass && n <= 256) {
        memcpy(buf, c, n * 16);
        for (UINT i = 0; i < n; i++)
            if (Fix(buf + i * 4)) {
                changed = true;
                static int said;
                if (said++ < 6) Log("[upscale] %s c%u (%g %g %g %g) made the scene's", ps ? "ps" : "vs", start + i, c[i * 4], c[i * 4 + 1], c[i * 4 + 2], c[i * 4 + 3]);
            }
    }
    return ps ? oPSConst(d, start, changed ? buf : c, n) : oVSConst(d, start, changed ? buf : c, n);
}
static HRESULT STDMETHODCALLTYPE hPSConst(IDirect3DDevice9* d, UINT start, const float* c, UINT n) { return Consts(d, true, start, c, n); }
static HRESULT STDMETHODCALLTYPE hVSConst(IDirect3DDevice9* d, UINT start, const float* c, UINT n) { return Consts(d, false, start, c, n); }

// The screen-sized render target textures, and the half and quarter ones, made the scene's size.
static HRESULT STDMETHODCALLTYPE hCreateTex(IDirect3DDevice9* d, UINT w, UINT h, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DTexture9** t, HANDLE* s) {
    if ((u & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) && g_ratio > 1 && g_bbW && !g_inPass)
        for (UINT k = 1; k <= 4; k *= 2)
            if (w == g_bbW / k && h == g_bbH / k) {
                w = g_sw / k;
                h = g_sh / k;
                break;
            }
    HRESULT r = oCreateTex(d, w, h, l, u, f, p, t, s);
    if (g_trace && (u & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL))) Log("[rtrace] CreateTexture %ux%u fmt %d usage %lx -> %p", w, h, (int)f, u, t ? *t : nullptr);
    return r;
}

static void Sizes(IDirect3DDevice9* dev) {
    IDirect3DSurface9* bb = nullptr;
    if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
        D3DSURFACE_DESC d;
        bb->GetDesc(&d);
        g_bbW = d.Width;
        g_bbH = d.Height;
        bb->Release();
    }
    g_sw = (UINT)(g_bbW / g_ratio + 0.5f) & ~3u;     // a multiple of 4, so the half and quarter sizes are exact
    g_sh = (UINT)(g_bbH / g_ratio + 0.5f) & ~3u;
    if (g_ratio == 1) { g_sw = g_bbW; g_sh = g_bbH; }
    g_bias = g_sw < g_bbW ? log2f((float)g_sw / g_bbW) : 0;
    g_biased = false;
    if (g_upscaler) Log("[upscale] %s, scene %ux%u for %ux%u, mip bias %.2f", Name(g_upscaler), g_sw, g_sh, g_bbW, g_bbH, g_bias);
}
void RenderLost() { ReleaseDefault(); }                              // before Reset
void RenderReset(IDirect3DDevice9* dev) { if (oSetRT) Sizes(dev); }   // after Reset, before the engine makes its targets

template <class T> static void Swap(uintptr_t* vt, int i, T& orig, void* to) {
    orig = (T)vt[i];
    uintptr_t v = (uintptr_t)to;
    WriteMem((uintptr_t)&vt[i], &v, 4);
}
void RenderHookDevice(IDirect3DDevice9* dev) {
    if (oSetRT || !dev) return;
    g_ratio = g_upscaler ? kRatio[g_mode] : 1;
    Sizes(dev);
    auto vt = *reinterpret_cast<uintptr_t**>(dev);
    Swap(vt, 17, oPresent, (void*)hPresent);
    Swap(vt, 23, oCreateTex, (void*)hCreateTex);
    Swap(vt, 34, oStretch, (void*)hStretch);
    Swap(vt, 39, oSetDS, (void*)hSetDS);
    Swap(vt, 43, oClear, (void*)hClear);
    Swap(vt, 47, oViewport, (void*)hViewport);
    Swap(vt, 65, oSetTex, (void*)hSetTex);
    Swap(vt, 81, oDraw, (void*)hDraw);
    Swap(vt, 82, oDrawI, (void*)hDrawI);
    Swap(vt, 83, oDrawUP, (void*)hDrawUP);
    Swap(vt, 109, oPSConst, (void*)hPSConst);
    Swap(vt, 94, oVSConst, (void*)hVSConst);
    Swap(vt, 69, oSampler, (void*)hSampler);
    Swap(vt, 37, oSetRT, (void*)hSetRT);
    Log("[render] device hooks ok");
}
void RenderTestUpscaler(int u) { g_upscaler = u; }
void RenderTrace(int frames) { InterlockedExchange(&g_trace, frames); }

// FSR 1 (AMD FidelityFX Super Resolution 1.0: EASU scaling, RCAS sharpening) and NIS (NVIDIA Image
// Scaling 1.0.3: NVScaler) for Direct3D 9, shader model 3.
//
// Ported from the official sources in third_party/fsr1/ffx_fsr1.h (Copyright (c) 2021 Advanced Micro
// Devices, Inc., MIT licence) and third_party/nis/NIS_Scaler.h (Copyright (c) 2022 NVIDIA CORPORATION &
// AFFILIATES, MIT licence). The algorithms are kept step for step; what changes:
// - Shader model 3 has no integer bit tricks, so FSR's approximate reciprocals (APrxLoRcpF1 and the
//   like) are exact divisions here, with a floor where the approximation stayed finite at zero.
// - No gather: the 12 EASU taps are 12 point fetches.
// - No compute shader or groupshared memory: NIS runs as three pixel passes. The luma tile and the
//   edge map it keeps in shared memory become two textures at the input size (NisLuma, NisEdge),
//   and the filter banks a 4 x 64 texture (made by the program from NIS_Config.h).

float4 c0 : register(c0);
float4 c1 : register(c1);
float4 c2 : register(c2);
float4 c3 : register(c3);
float4 c4 : register(c4);       // .xy input texture size in pixels, .zw 1/size
sampler2D sIn : register(s0);   // point, clamp (FSR, NIS luma and edges)
sampler2D sLinear : register(s1); // the same image, bilinear (NIS colour)
sampler2D sLuma : register(s2);
sampler2D sEdge : register(s3);
sampler2D sCoef : register(s4);
sampler2D sPart : register(s5);  // NIS: the first scaler pass's luma

float4 VS(float4 p : POSITION) : POSITION { return p; }

float3 Texel(sampler2D s, float2 p) { return tex2Dlod(s, float4((p + 0.5) * c4.zw, 0, 0)).rgb; }

// ---- FSR 1 EASU -----------------------------------------------------------------------------
// c0, c1, c2, c3: FsrEasuCon() as floats.
void EasuTap(inout float3 aC, inout float aW, float2 off, float2 dir, float2 len, float lob, float clp, float3 c) {
    float2 v;
    v.x = (off.x * (dir.x)) + (off.y * dir.y);
    v.y = (off.x * (-dir.y)) + (off.y * dir.x);
    v *= len;
    float d2 = v.x * v.x + v.y * v.y;
    d2 = min(d2, clp);
    float wB = (2.0 / 5.0) * d2 + -1.0;
    float wA = lob * d2 + -1.0;
    wB *= wB;
    wA *= wA;
    wB = (25.0 / 16.0) * wB + (-(25.0 / 16.0 - 1.0));
    float w = wB * wA;
    aC += c * w;
    aW += w;
}
void EasuSet(inout float2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE) {
    float dc = lD - lC;
    float cb = lC - lB;
    float lenX = max(abs(dc), abs(cb));
    lenX = 1.0 / max(lenX, 1e-30);            // APrxLoRcpF1: finite at 0, where the product is 0
    float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = saturate(abs(dirX) * lenX);
    lenX *= lenX;
    len += lenX * w;
    float ec = lE - lC;
    float ca = lC - lA;
    float lenY = max(abs(ec), abs(ca));
    lenY = 1.0 / max(lenY, 1e-30);
    float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = saturate(abs(dirY) * lenY);
    lenY *= lenY;
    len += lenY * w;
}
float Luma2(float3 c) { return c.b * 0.5 + (c.r * 0.5 + c.g); }
float4 EasuPS(float2 ip : VPOS) : COLOR {
    float2 pp = ip * c0.xy + c0.zw;
    float2 fp = floor(pp);
    pp -= fp;
    //    b c
    //  e f g h
    //  i j k l
    //    n o
    float3 b = Texel(sIn, fp + float2(0, -1)), c = Texel(sIn, fp + float2(1, -1));
    float3 e = Texel(sIn, fp + float2(-1, 0)), f = Texel(sIn, fp), g = Texel(sIn, fp + float2(1, 0)), h = Texel(sIn, fp + float2(2, 0));
    float3 i = Texel(sIn, fp + float2(-1, 1)), j = Texel(sIn, fp + float2(0, 1)), k = Texel(sIn, fp + float2(1, 1)), l = Texel(sIn, fp + float2(2, 1));
    float3 n = Texel(sIn, fp + float2(0, 2)), o = Texel(sIn, fp + float2(1, 2));
    float bL = Luma2(b), cL = Luma2(c), eL = Luma2(e), fL = Luma2(f), gL = Luma2(g), hL = Luma2(h);
    float iL = Luma2(i), jL = Luma2(j), kL = Luma2(k), lL = Luma2(l), nL = Luma2(n), oL = Luma2(o);
    float2 dir = 0;
    float len = 0;
    EasuSet(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);
    EasuSet(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);
    EasuSet(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);
    EasuSet(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);
    float2 dir2 = dir * dir;
    float dirR = dir2.x + dir2.y;
    bool zro = dirR < (1.0 / 32768.0);
    dirR = rsqrt(max(dirR, 1e-30));
    dirR = zro ? 1.0 : dirR;
    dir.x = zro ? 1.0 : dir.x;
    dir *= dirR;
    len = len * 0.5;
    len *= len;
    float stretch = (dir.x * dir.x + dir.y * dir.y) / max(max(abs(dir.x), abs(dir.y)), 1e-30);
    float2 len2 = float2(1.0 + (stretch - 1.0) * len, 1.0 + -0.5 * len);
    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    float clp = 1.0 / lob;
    float3 min4 = min(min(f, g), min(j, k));
    float3 max4 = max(max(f, g), max(j, k));
    float3 aC = 0;
    float aW = 0;
    EasuTap(aC, aW, float2(0.0, -1.0) - pp, dir, len2, lob, clp, b);
    EasuTap(aC, aW, float2(1.0, -1.0) - pp, dir, len2, lob, clp, c);
    EasuTap(aC, aW, float2(-1.0, 1.0) - pp, dir, len2, lob, clp, i);
    EasuTap(aC, aW, float2(0.0, 1.0) - pp, dir, len2, lob, clp, j);
    EasuTap(aC, aW, float2(0.0, 0.0) - pp, dir, len2, lob, clp, f);
    EasuTap(aC, aW, float2(-1.0, 0.0) - pp, dir, len2, lob, clp, e);
    EasuTap(aC, aW, float2(1.0, 1.0) - pp, dir, len2, lob, clp, k);
    EasuTap(aC, aW, float2(2.0, 1.0) - pp, dir, len2, lob, clp, l);
    EasuTap(aC, aW, float2(2.0, 0.0) - pp, dir, len2, lob, clp, h);
    EasuTap(aC, aW, float2(1.0, 0.0) - pp, dir, len2, lob, clp, g);
    EasuTap(aC, aW, float2(1.0, 2.0) - pp, dir, len2, lob, clp, o);
    EasuTap(aC, aW, float2(0.0, 2.0) - pp, dir, len2, lob, clp, n);
    return float4(min(max4, max(min4, aC / aW)), 1);
}

// ---- FSR 1 RCAS -----------------------------------------------------------------------------
// c0.x: sharpness as a linear amount, exp2(-stops).
#define FSR_RCAS_LIMIT (0.25 - (1.0 / 16.0))
float4 RcasPS(float2 ip : VPOS) : COLOR {
    //    b
    //  d e f
    //    h
    float3 b = Texel(sIn, ip + float2(0, -1));
    float3 d = Texel(sIn, ip + float2(-1, 0));
    float3 e = Texel(sIn, ip);
    float3 f = Texel(sIn, ip + float2(1, 0));
    float3 h = Texel(sIn, ip + float2(0, 1));
    float3 mn4 = min(min(min(b, d), f), h);
    float3 mx4 = max(max(max(b, d), f), h);
    float2 peakC = float2(1.0, -1.0 * 4.0);
    float3 hitMin = min(mn4, e) / max(4.0 * mx4, 1e-30);
    float3 hitMax = (peakC.x - max(mx4, e)) / min(4.0 * mn4 + peakC.y, -1e-30);
    float3 lobeRGB = max(-hitMin, hitMax);
    float lobe = max(-FSR_RCAS_LIMIT, min(max(max(lobeRGB.r, lobeRGB.g), lobeRGB.b), 0.0)) * c0.x;
    float rcpL = 1.0 / (4.0 * lobe + 1.0);
    return float4((lobe * b + lobe * d + lobe * h + lobe * f + e) * rcpL, 1);
}

// ---- NIS NVScaler ---------------------------------------------------------------------------
// c0: kScaleX, kScaleY (input / output size), 1 / output width, 1 / output height
// c1: kDetectRatio, kDetectThres, kMinContrastRatio, kRatioNorm
// c2: kContrastBoost, kEps, kSharpStartY, kSharpScaleY
// c3: kSharpStrengthMin, kSharpStrengthScale, kSharpLimitMin, kSharpLimitScale
#define kDetectRatio c1.x
#define kDetectThres c1.y
#define kMinContrastRatio c1.z
#define kRatioNorm c1.w
#define kContrastBoost c2.x
#define kEps c2.y
#define kSharpStartY c2.z
#define kSharpScaleY c2.w
#define kSharpStrengthMin c3.x
#define kSharpStrengthScale c3.y
#define kSharpLimitMin c3.z
#define kSharpLimitScale c3.w
#define kPhaseCount 64

float getY(float3 rgba) { return 0.2126 * rgba.x + 0.7152 * rgba.y + 0.0722 * rgba.z; }

// Pass 1, input size: luma.
float4 NisLumaPS(float2 ip : VPOS) : COLOR { return getY(Texel(sIn, ip)); }

// Pass 2, input size: the edge map of the 3 x 3 pixels around each pixel (GetEdgeMap).
float LumaAt(float2 p) { return tex2Dlod(sLuma, float4((p + 0.5) * c4.zw, 0, 0)).r; }
float4 NisEdgePS(float2 ip : VPOS) : COLOR {
    float p[3][3];
    [unroll] for (int r = 0; r < 3; r++)
        [unroll] for (int q = 0; q < 3; q++)
            p[r][q] = LumaAt(ip + float2(q - 1, r - 1));
    const float g_0 = abs(p[0][0] + p[0][1] + p[0][2] - p[2][0] - p[2][1] - p[2][2]);
    const float g_45 = abs(p[1][0] + p[0][0] + p[0][1] - p[2][1] - p[2][2] - p[1][2]);
    const float g_90 = abs(p[0][0] + p[1][0] + p[2][0] - p[0][2] - p[1][2] - p[2][2]);
    const float g_135 = abs(p[1][0] + p[2][0] + p[2][1] - p[0][1] - p[0][2] - p[1][2]);
    const float g_0_90_max = max(g_0, g_90);
    const float g_0_90_min = min(g_0, g_90);
    const float g_45_135_max = max(g_45, g_135);
    const float g_45_135_min = min(g_45, g_135);
    if (g_0_90_max + g_45_135_max == 0) return 0;
    float e_0_90 = min(g_0_90_max / (g_0_90_max + g_45_135_max), 1.0f);
    float e_45_135 = 1.0f - e_0_90;
    bool c_0_90 = (g_0_90_max > (g_0_90_min * kDetectRatio)) && (g_0_90_max > kDetectThres) && (g_0_90_max > g_45_135_min);
    bool c_45_135 = (g_45_135_max > (g_45_135_min * kDetectRatio)) && (g_45_135_max > kDetectThres) && (g_45_135_max > g_0_90_min);
    bool c_g_0_90 = g_0_90_max == g_0;
    bool c_g_45_135 = g_45_135_max == g_45;
    float f_e_0_90 = (c_0_90 && c_45_135) ? e_0_90 : 1.0f;
    float f_e_45_135 = (c_0_90 && c_45_135) ? e_45_135 : 1.0f;
    float weight_0 = (c_0_90 && c_g_0_90) ? f_e_0_90 : 0.0f;
    float weight_90 = (c_0_90 && !c_g_0_90) ? f_e_0_90 : 0.0f;
    float weight_45 = (c_45_135 && c_g_45_135) ? f_e_45_135 : 0.0f;
    float weight_135 = (c_45_135 && !c_g_45_135) ? f_e_45_135 : 0.0f;
    return float4(weight_0, weight_90, weight_45, weight_135);
}

// Filter banks: texel x 0..1 the scaler's 8 taps (6 used), 2..3 the sharpener's; y the phase.
// Shader model 3 gives every element of a float array its own register, so the 6-tap rows are
// kept as two float3 (lo: taps 0-2, hi: taps 3-5) and the 6 x 6 support as float3 pairs.
float4 Coef(float x, float phase) { return tex2Dlod(sCoef, float4((x + 0.5) / 4.0, (phase + 0.5) / kPhaseCount, 0, 0)); }
void Bank(float phase, float base, out float3 lo, out float3 hi) {
    float4 a = Coef(base, phase), b = Coef(base + 1, phase);
    lo = a.xyz; hi = float3(a.w, b.x, b.y);
}

float CalcLTI(float p0, float p1, float p2, float p3, float p4, float p5, float phase_index) {
    const bool selector = (phase_index <= kPhaseCount / 2);
    float sel = selector ? p0 : p3;
    const float a_min = min(min(p1, p2), sel);
    const float a_max = max(max(p1, p2), sel);
    sel = selector ? p2 : p5;
    const float b_min = min(min(p3, p4), sel);
    const float b_max = max(max(p3, p4), sel);
    const float a_cont = a_max - a_min;
    const float b_cont = b_max - b_min;
    const float cont_ratio = max(a_cont, b_cont) / (min(a_cont, b_cont) + kEps);
    return (1.0f - saturate((cont_ratio - kMinContrastRatio) * kRatioNorm)) * kContrastBoost;
}

float EvalPoly6(float3 lo, float3 hi, float phase_int) {
    float3 sl, sh, ul, uh;
    Bank(phase_int, 0, sl, sh);
    Bank(phase_int, 2, ul, uh);
    float y = dot(sl, lo) + dot(sh, hi);
    float y_usm = dot(ul, lo) + dot(uh, hi);
    const float y_scale = 1.0f - saturate((y - kSharpStartY) * kSharpScaleY);
    const float y_sharpness = y_scale * kSharpStrengthScale + kSharpStrengthMin;
    y_usm *= y_sharpness;
    const float y_sharpness_limit = (y_scale * kSharpLimitScale + kSharpLimitMin) * y;
    y_usm = min(y_sharpness_limit, max(-y_sharpness_limit, y_usm));
    y_usm *= CalcLTI(lo.x, lo.y, lo.z, hi.x, hi.y, hi.z, phase_int);
    return y + y_usm;
}

// p(i, j): row i (down), column j (across) of the 6 x 6 luma support, from 2 pixels up and left.
// Fetched where used: shader model 3 has too few registers to keep all 36.
#define P(i, j) LumaAt(fl + float2((j) - 2, (i) - 2))
float3 Row3(float2 fl, int i, int j0) { return float3(P(i, j0), P(i, j0 + 1), P(i, j0 + 2)); }

// Two passes at the output size, for the registers: A the normal filter and the 0 and 90 degree
// ones (luma out, R32F), B the 45 and 135 degree ones and the colour.
float4 NisScale(float2 ip, uniform bool second) {
    const float2 src = (ip + 0.5) * c0.xy - 0.5;
    const float2 fl = floor(src);
    const float2 fr = src - fl;
    const float2 phase = floor(fr * kPhaseCount);
    const float fx = fr.x, fy = fr.y;

    // Edge map: the 2 x 2 around the position (edge[i][j], i down, j across), interpolated.
    float4 e00 = tex2Dlod(sEdge, float4((fl + float2(0.5, 0.5)) * c4.zw, 0, 0));
    float4 e01 = tex2Dlod(sEdge, float4((fl + float2(1.5, 0.5)) * c4.zw, 0, 0));
    float4 e10 = tex2Dlod(sEdge, float4((fl + float2(0.5, 1.5)) * c4.zw, 0, 0));
    float4 e11 = tex2Dlod(sEdge, float4((fl + float2(1.5, 1.5)) * c4.zw, 0, 0));
    const float4 w = lerp(lerp(e00, e01, fx), lerp(e10, e11, fx), fy);

    const float baseWeight = 1.0f - w.x - w.y - w.z - w.w;
    float opY = 0;
    if (!second) {

    // FilterNormal: vertical taps per column, then horizontal.
    {
        float3 yl, yh, xl, xh;
        Bank(phase.y, 0, yl, yh);
        Bank(phase.x, 0, xl, xh);
        float3 vL = 0, vH = 0;
        [unroll] for (int i = 0; i < 6; ++i) {
            float c = i < 3 ? yl[min(i, 2)] : yh[max(i - 3, 0)];
            vL += Row3(fl, i, 0) * c;
            vH += Row3(fl, i, 3) * c;
        }
        opY += (dot(vL, xl) + dot(vH, xh)) * baseWeight;
    }

    // AddDirFilters
    [branch] if (w.x > 0.0f) {          // 0 degrees
        float3 lo = float3(lerp(P(0, 2), P(0, 3), fx), lerp(P(1, 2), P(1, 3), fx), lerp(P(2, 2), P(2, 3), fx));
        float3 hi = float3(lerp(P(3, 2), P(3, 3), fx), lerp(P(4, 2), P(4, 3), fx), lerp(P(5, 2), P(5, 3), fx));
        opY += EvalPoly6(lo, hi, phase.y) * w.x;
    }
    [branch] if (w.y > 0.0f) {          // 90 degrees
        float3 lo = lerp(Row3(fl, 2, 0), Row3(fl, 3, 0), fy), hi = lerp(Row3(fl, 2, 3), Row3(fl, 3, 3), fy);
        opY += EvalPoly6(lo, hi, phase.x) * w.y;
    }
    return opY;
    }
    opY = tex2Dlod(sPart, float4((ip + 0.5) * c0.zw, 0, 0)).r;
    [branch] if (w.z > 0.0f) {          // 45 degrees
        float pphase_b45 = 0.5f + 0.5f * (fx - fy);
        float t1 = lerp(P(2, 1), P(1, 2), pphase_b45);
        float t3 = lerp(P(3, 2), P(2, 3), pphase_b45);
        float t5 = lerp(P(4, 3), P(3, 4), pphase_b45);
        pphase_b45 = pphase_b45 - 0.5f;
        const bool pos = pphase_b45 >= 0.f;
        const float a = abs(pphase_b45);
        float t0 = lerp(P(1, 1), pos ? P(0, 2) : P(2, 0), a);
        float t2 = lerp(P(2, 2), pos ? P(1, 3) : P(3, 1), a);
        float t4 = lerp(P(3, 3), pos ? P(2, 4) : P(4, 2), a);
        float t6 = lerp(P(4, 4), pos ? P(3, 5) : P(5, 3), a);
        float pphase_p45 = fx + fy;
        const bool up = pphase_p45 >= 1;
        float3 lo = up ? float3(t1, t2, t3) : float3(t0, t1, t2);
        float3 hi = up ? float3(t4, t5, t6) : float3(t3, t4, t5);
        if (up) pphase_p45 = pphase_p45 - 1;
        opY += EvalPoly6(lo, hi, floor(pphase_p45 * 64)) * w.z;
    }
    [branch] if (w.w > 0.0f) {          // 135 degrees
        float pphase_b135 = 0.5f * (fx + fy);
        float t1 = lerp(P(3, 1), P(4, 2), pphase_b135);
        float t3 = lerp(P(2, 2), P(3, 3), pphase_b135);
        float t5 = lerp(P(1, 3), P(2, 4), pphase_b135);
        pphase_b135 = pphase_b135 - 0.5f;
        const bool pos = pphase_b135 >= 0.f;
        const float a = abs(pphase_b135);
        float t0 = lerp(P(4, 1), pos ? P(5, 2) : P(3, 0), a);
        float t2 = lerp(P(3, 2), pos ? P(4, 3) : P(2, 1), a);
        float t4 = lerp(P(2, 3), pos ? P(3, 4) : P(1, 2), a);
        float t6 = lerp(P(1, 4), pos ? P(2, 5) : P(0, 3), a);
        float pphase_p135 = 1 + (fx - fy);
        const bool up = pphase_p135 >= 1;
        float3 lo = up ? float3(t1, t2, t3) : float3(t0, t1, t2);
        float3 hi = up ? float3(t4, t5, t6) : float3(t3, t4, t5);
        if (up) pphase_p135 = pphase_p135 - 1;
        opY += EvalPoly6(lo, hi, floor(pphase_p135 * 64)) * w.w;
    }

    // Bilinear colour at the position, its luma moved to the filtered one.
    float4 op = tex2Dlod(sLinear, float4((src + 0.5) * c4.zw, 0, 0));
    const float corr = opY - getY(op.rgb);
    return float4(saturate(op.rgb + corr), 1);
}
float4 NisScaleAPS(float2 ip : VPOS) : COLOR { return NisScale(ip, false); }
float4 NisScaleBPS(float2 ip : VPOS) : COLOR { return NisScale(ip, true); }

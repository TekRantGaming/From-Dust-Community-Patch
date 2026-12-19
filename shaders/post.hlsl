// The game's last post-processing pass (ps_3_0), written out again so that its glow (bloom) and its
// depth of field blur can be turned down. The game builds it in 18 versions, each with some of these
// parts; the defines below pick the same parts, and with BLOOM=1 and DOF=1 each compiles to the game's
// own shader, instruction for instruction (build_post.py checks this):
//   REFR   uv moved by the water's refraction, the scene read with bilinear filtering
//   scene  the sharp scene mixed with the blurred one by the blur amount in samp_DOF's alpha
//          (0.5 = sharp, 0 or 1 = fully blurred)
//   BOX    a box blurred scene mixed in by f4_BoxBlurParams.w
//   REM    the remanence (after-image) mixed in by its own alpha
//   ZOOM   the zoom blur mixed in by its own alpha
//   GLOW   samp_Bloom added on top (BLOOM scales it; the game's is 1)
//   SAT    saturation by f4_SaturationParams.w
//   colour graded with two lookup tables: red in samp_ColoremapR, green and blue in samp_ColoremapGB
#ifndef REFR
#define REFR 1
#endif
#ifndef GLOW
#define GLOW 1
#endif
#ifndef BLOOM
#define BLOOM 1
#endif
#ifndef DOF
#define DOF 1
#endif
#ifndef BOX
#define BOX 0
#endif
#ifndef REM
#define REM 0
#endif
#ifndef ZOOM
#define ZOOM 0
#endif
#ifndef SAT
#define SAT 0
#endif

sampler2D samp_SourceScene : register(s0);
sampler2D samp_SourceSceneBilinear : register(s1);
sampler2D samp_Bloom : register(s2);
sampler2D samp_DOF : register(s3);
sampler2D samp_Refraction : register(s4);
sampler2D samp_Remanence : register(s7);
sampler2D samp_ZoomBlur : register(s9);
sampler2D samp_BoxBlurredScene : register(s10);
sampler1D samp_ColoremapR : register(s12);
sampler2D samp_ColoremapGB : register(s13);
float4 f4_SaturationParams : register(c12);
float4 f4_BoxBlurParams : register(c19);

float4 Composite(float2 uv : TEXCOORD0) : COLOR0 {
#if REFR
    float4 rf = tex2D(samp_Refraction, uv);
    float2 t = (rf.xy * 2 - 1) * rf.z * rf.w * 1.9921875 + uv;
    half3 sharp = tex2D(samp_SourceSceneBilinear, t).rgb;
#else
    float2 t = uv;
    half3 sharp = tex2D(samp_SourceScene, t).rgb;
#endif
    half3 c = sharp;
#if DOF
    half4 dof = tex2D(samp_DOF, t);
    half k = abs(dof.w - 0.5) * 2;
    c = lerp(sharp, (half3)dof.rgb, k);
#endif
#if BOX
    float4 box = tex2D(samp_BoxBlurredScene, t);
    c = lerp(c, box.rgb, f4_BoxBlurParams.w);
#endif
#if REM
    float4 rem = tex2D(samp_Remanence, t);
    c = lerp(c, rem.rgb, rem.w);
#endif
#if ZOOM
    half4 zoom = tex2D(samp_ZoomBlur, t);
    c = lerp(c, zoom.rgb, zoom.w);
#endif
#if GLOW
    half4 b = tex2D(samp_Bloom, t);
    c += (b.rgb + b.w * 0.5) * BLOOM;
#endif
    float3 g = c;
#if SAT
    g = lerp(dot(g, float3(0.299, 0.587, 0.114)), g, f4_SaturationParams.w);
#endif
    half r = tex1D(samp_ColoremapR, g.r).r;
    half4 gb = tex2D(samp_ColoremapGB, g.gb);
    return float4(r, gb.x, gb.w, gb.w);
}

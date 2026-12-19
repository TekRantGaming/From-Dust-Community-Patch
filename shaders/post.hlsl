// The game's last post-processing pass (824 bytes, ps_3_0), written out again so that its glow
// (bloom) and its depth of field blur can be turned down. With BLOOM=1 and DOF=1 it is the game's
// own shader, instruction for instruction:
//   uv     moved by the water's refraction
//   scene  the sharp scene mixed with the blurred one by the blur amount in samp_DOF's alpha
//          (0.5 = sharp, 0 or 1 = fully blurred)
//   glow   samp_Bloom added on top
//   colour graded with two lookup tables: red in samp_ColoremapR, green and blue in samp_ColoremapGB
#ifndef GLOW
#define GLOW 1
#endif
#ifndef BLOOM
#define BLOOM 1
#endif
#ifndef DOF
#define DOF 1
#endif

sampler2D samp_SourceSceneBilinear : register(s1);
sampler2D samp_Bloom : register(s2);
sampler2D samp_DOF : register(s3);
sampler2D samp_Refraction : register(s4);
sampler1D samp_ColoremapR : register(s12);
sampler2D samp_ColoremapGB : register(s13);

float4 Composite(float2 uv : TEXCOORD0) : COLOR0 {
    float4 rf = tex2D(samp_Refraction, uv);
    float2 t = (rf.xy * 2 - 1) * rf.z * rf.w * 1.9921875 + uv;
    half4 dof = tex2D(samp_DOF, t);
    half3 sharp = tex2D(samp_SourceSceneBilinear, t).rgb;
    half3 c = sharp;
#if DOF
    half k = abs(dof.w - 0.5) * 2;
    c = lerp(sharp, (half3)dof.rgb, k);
#endif
#if GLOW
    half4 b = tex2D(samp_Bloom, t);
    c += (b.rgb + b.w * 0.5) * BLOOM;
#endif
    half r = tex1D(samp_ColoremapR, c.r).r;
    half4 gb = tex2D(samp_ColoremapGB, c.gb);
    return float4(r, gb.x, gb.w, gb.w);
}

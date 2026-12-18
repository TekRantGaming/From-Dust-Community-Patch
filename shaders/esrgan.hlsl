// Real-ESRGAN SRVGGNetCompact (realesr-general-x4v3) for the texture builder, Direct3D 11 compute.
// Real-ESRGAN: Copyright (c) 2021, Xintao Wang. BSD 3-Clause License (see the notice shipped with
// the mod). This is an independent implementation of the network's inference.
//
// One dispatch is one 3x3 convolution (zero padding 1, as in the original) of a tile, with its
// bias and PReLU. Features are kept 4 channels a texel in a Texture2DArray: 64 channels are 16
// slices. A group of 16x16 threads computes 16x16 pixels, every output channel; per input slice the
// 18x18 input texels and that slice's weights go through groupshared memory.
//   FIRST: 1 input slice (RGB and 0), 64 outputs.
//   (none): 16 input slices, 64 outputs.
//   LAST:  16 input slices, 48 outputs = 3 colours x 4 x 4, put in place by pixel shuffle, plus the
//          input colour (the network learns the difference from a nearest-neighbour enlargement).
// Weights, per layer from WBase: [slice][tap 0..8][out] float4 of 4 input channels, then bias and
// PReLU slope as float4s of 4 output channels.

#if FIRST
#define IN_SLICES 1
#else
#define IN_SLICES 16
#endif
#if LAST
#define OUT 48
#else
#define OUT 64
#endif
#define OUT4 (OUT / 4)

Texture2DArray<float4> In : register(t0);
StructuredBuffer<float4> W : register(t1);
#if LAST
Texture2DArray<float4> Img : register(t2);
RWTexture2D<float4> Out4 : register(u0);
#else
RWTexture2DArray<float4> Out : register(u0);
#endif

cbuffer C : register(b0) {
    uint2 Size;          // tile size
    uint WBase;
    uint pad0;
    uint2 Core0;         // LAST: first pixel of the tile's core, the part kept
    uint2 CoreSize;
};

// The accumulators are separate variables, not an array: fxc puts even a statically indexed array
// in indexable temporaries.
#if LAST
#define EACH(M) M(0) M(1) M(2) M(3) M(4) M(5) M(6) M(7) M(8) M(9) M(10) M(11)
#else
#define EACH(M) M(0) M(1) M(2) M(3) M(4) M(5) M(6) M(7) M(8) M(9) M(10) M(11) M(12) M(13) M(14) M(15)
#endif
#define DECL(q) float4 a##q = 0;
#define MAC(q) { uint w = k * OUT + q * 4; a##q += float4(dot(sW[w], v), dot(sW[w + 1], v), dot(sW[w + 2], v), dot(sW[w + 3], v)); }
#define STORE(q) { float4 v = a##q + W[tail + q]; float4 sl = W[tail + OUT4 + q]; Out[uint3(p, q)] = v >= 0 ? v : v * sl; }
#define BIAS(q) a##q += W[tail + q];

groupshared float4 sIn[18 * 18];
groupshared float4 sW[9 * OUT];

[numthreads(16, 16, 1)]
void main(uint3 g : SV_GroupID, uint3 t : SV_GroupThreadID, uint ti : SV_GroupIndex) {
    int2 base = int2(g.xy) * 16 - 1;
    int2 p = int2(g.xy) * 16 + int2(t.xy);
    EACH(DECL)

    for (uint s = 0; s < IN_SLICES; s++) {
        GroupMemoryBarrierWithGroupSync();
        for (uint i = ti; i < 18 * 18; i += 256) {
            int2 q = base + int2(i % 18, i / 18);
            sIn[i] = all(q >= 0) && all(q < int2(Size)) ? In.Load(int4(q, s, 0)) : 0;
        }
        for (uint j = ti; j < 9 * OUT; j += 256) sW[j] = W[WBase + s * 9 * OUT + j];
        GroupMemoryBarrierWithGroupSync();
        [unroll] for (int k = 0; k < 9; k++) {
            float4 v = sIn[(t.y + k / 3) * 18 + t.x + k % 3];
            EACH(MAC)
        }
    }
    if (any(p >= int2(Size))) return;

    uint tail = WBase + IN_SLICES * 9 * OUT;
#if LAST
    if (any(p < int2(Core0)) || any(p >= int2(Core0 + CoreSize))) return;
    float4 img = Img.Load(int4(p, 0, 0));
    EACH(BIAS)
    float4 acc[12] = { a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11 };
    int2 o4 = (p - int2(Core0)) * 4;
    [unroll] for (int i = 0; i < 4; i++)
        [unroll] for (int j = 0; j < 4; j++) {
            float3 c;
            [unroll] for (int ch = 0; ch < 3; ch++) {
                int o = ch * 16 + i * 4 + j;
                c[ch] = acc[o / 4][o % 4] + img[ch];
            }
            Out4[o4 + int2(j, i)] = float4(c, 1);
        }
#else
    EACH(STORE)
#endif
}

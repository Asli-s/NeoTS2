// One way of a seven sample blur for the filming cheats (see renderer_film.cpp). Run once across and
// once down.

#include "sdl_gpu.hlsli"

COMBINED Texture2D<float4> source : register(t0, space2);
COMBINED SamplerState sourceSampler : register(s0, space2);

cbuffer Blur : register(b0, space3) {
    float4 weights;  // the samples' weights, from three steps away to the middle one
    float2 stepBy;   // from one sample to the next, in texture coordinates
    float2 texel;    // one pixel of the target, in texture coordinates
};

float4 main(float4 position : SV_Position) : SV_Target {
    const float2 at = position.xy * texel;
    float4 sum = source.Sample(sourceSampler, at) * weights.w;
    [unroll] for (int k = 1; k <= 3; ++k) {
        const float4 pair = source.Sample(sourceSampler, at - k * stepBy) + source.Sample(sourceSampler, at + k * stepBy);
        sum += pair * weights[3 - k];
    }
    return saturate(sum);
}

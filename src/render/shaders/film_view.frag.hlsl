#include "sdl_gpu.hlsli"

COMBINED Texture2D<float4> view : register(t0, space2);
COMBINED SamplerState viewSampler : register(s0, space2);
COMBINED Texture2D<float4> blurred : register(t1, space2);
COMBINED SamplerState blurredSampler : register(s1, space2);
COMBINED Texture2D<float4> noise : register(t2, space2);
COMBINED SamplerState noiseSampler : register(s2, space2);

cbuffer Film : register(b0, space3) {
    float2 center;
    float vignette;
    float bars;  // each bar's share of the height
    float2 texel;
    float grain;
    float second;
};

float noiseAt(float2 at) {
    return 2 * noise.SampleLevel(noiseSampler, at, 0).r - 1;
}

float grainAt(float2 at) {
    const float swing = abs(2 * second - 1);
    float s, c;
    sincos(swing * 3.14159, s, c);
    const float2 fine = at * 8 + swing * 8.953;
    const float2 finer = float2(at.y, at.x) * (4 * second + 12) + swing * float2(0.113, -0.513);
    const float2 coarse = at * (second + 1) - swing * float2(3, 7);
    const float2 first = float2(fine.x * c + fine.y * s, fine.y * c - fine.x * s);
    const float2 other = float2(finer.x * c + finer.y * s, finer.y * c - finer.x * s);
    const float2 last = float2(coarse.x * c + coarse.y * s, coarse.y * c - coarse.x * s);
    const float3 texel = float3(floor(frac(last) * 512), 0);
    return 0.5 * noiseAt(first) + noiseAt(other) + 0.1 * (2 * noise.Load(int3(texel)).r - 1);
}

float4 main(float4 position : SV_Position) : SV_Target {
    const float2 at = position.xy * texel;
    const float added = grain > 0 ? grain * grainAt(at) : 0;
    if (at.y < bars || 1 - at.y < bars) {
        return float4(added.xxx, 1);
    }
    const float3 sharp = view.Load(int3(position.xy, 0)).rgb;
    // The blurred copy is read a little inside its edges, where it has no samples from outside.
    const float3 soft = blurred.Sample(blurredSampler, at * float2(0.98, 0.9921) + float2(0.0196, 0.0041)).rgb;
    const float2 away = 2 * (at - center);
    return float4(lerp(sharp, soft, saturate(saturate(dot(away, away)) * vignette)) + added, 1);
}

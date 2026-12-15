// The vignette and letterBox cheats: the view, going over to its blurred copy away from the vignette's
// center, with black bars at the top and bottom.

#include "sdl_gpu.hlsli"

COMBINED Texture2D<float4> view : register(t0, space2);
COMBINED SamplerState viewSampler : register(s0, space2);
COMBINED Texture2D<float4> blurred : register(t1, space2);
COMBINED SamplerState blurredSampler : register(s1, space2);

cbuffer Film : register(b0, space3) {
    float2 center;
    float vignette;
    float bars;  // each bar's share of the height
    float2 texel;
    float2 unused;
};

float4 main(float4 position : SV_Position) : SV_Target {
    const float2 at = position.xy * texel;
    if (at.y < bars || 1 - at.y < bars) {
        return float4(0, 0, 0, 1);
    }
    const float3 sharp = view.Load(int3(position.xy, 0)).rgb;
    // The blurred copy is read a little inside its edges, where it has no samples from outside.
    const float3 soft = blurred.Sample(blurredSampler, at * float2(0.98, 0.9921) + float2(0.0196, 0.0041)).rgb;
    const float2 away = 2 * (at - center);
    return float4(lerp(sharp, soft, saturate(saturate(dot(away, away)) * vignette)), 1);
}

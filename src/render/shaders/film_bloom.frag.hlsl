// The bloom cheat: the blurred view, tinted, blended over the view. The alpha is what the blend keeps
// of the view itself.

#include "sdl_gpu.hlsli"

COMBINED Texture2D<float4> blurred : register(t0, space2);
COMBINED SamplerState blurredSampler : register(s0, space2);

cbuffer Bloom : register(b0, space3) {
    float4 bloom;
    float2 texel;
    float2 unused;
};

// The game reads the blurred view this far off, so its glow sits a little to the left.
static const float2 kGlowOffset = float2(0.009125, -0.001953125);

float4 main(float4 position : SV_Position) : SV_Target {
    return float4(blurred.Sample(blurredSampler, position.xy * texel + kGlowOffset).rgb * bloom.rgb, bloom.a);
}

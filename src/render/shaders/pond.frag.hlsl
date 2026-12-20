// The water in a lot's ponds: the game draws two passes over what is below. The first is the sky
// cube's reflection times the texture light, at the vertex's alpha. The second is the two ripple
// images multiplied, at 0.3. Both are given here as one colour, premultiplied, for a
// one / one-minus-source-alpha blend. A lot's pictures draw the passes apart instead, each straight
// for a source-alpha blend, so their kept alpha comes out as the game's. A frozen pond is one pass,
// its ice picture added to itself at another size, as opaque at the banks as in the middle.

#include "sdl_gpu.hlsli"

COMBINED TextureCube<float4> sky : register(t0, space2);
COMBINED SamplerState skySampler : register(s0, space2);
COMBINED Texture2D<float4> ripple0 : register(t1, space2);
COMBINED SamplerState ripple0Sampler : register(s1, space2);
COMBINED Texture2D<float4> ripple1 : register(t2, space2);
COMBINED SamplerState ripple1Sampler : register(s2, space2);

cbuffer Pond : register(b0, space3) {
    float4 light;  // rgb: the outdoors' texture light, a: 1 both passes as one, 2 the first alone, 3 the second alone, 4 ice, 5 ice in a picture
    float4 moonlight;  // rgb: the colour the ripples take in realistic nights, w: how far the water takes the moonlight's colour
};

float brightness(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

struct Input {
    float4 position : SV_Position;
    float4 ripples : TEXCOORD0;
    float3 reflection : TEXCOORD1;
    float alpha : TEXCOORD2;
};

float4 main(Input input) : SV_Target {
    if (light.a > 3.5) {
        const float3 tint = float3(0.45, 0.45, 0.5) * light.rgb;
        const float3 fine = ripple0.Sample(ripple0Sampler, input.ripples.xy).rgb, coarse = ripple1.Sample(ripple1Sampler, input.ripples.zw).rgb;
        const float3 ice = saturate((fine + coarse) * tint);
        const float kIce = 0.95;
        return light.a > 4.5 ? float4(ice, kIce) : float4(ice * kIce, kIce);
    }
    // Both pictures are blue. In realistic nights (not in the original game) only their brightness is kept.
    const float3 skyColor = sky.Sample(skySampler, input.reflection).rgb;
    const float3 reflected = lerp(skyColor, brightness(skyColor).xxx, moonlight.w) * light.rgb;
    const float3 ripples = ripple0.Sample(ripple0Sampler, input.ripples.xy).rgb * ripple1.Sample(ripple1Sampler, input.ripples.zw).rgb;
    const float3 rippled = lerp(ripples, brightness(ripples) * moonlight.rgb, moonlight.w);
    const float a = saturate(input.alpha);
    const float kRipple = 0.3;
    if (light.a > 2.5) {
        return float4(rippled, kRipple);
    }
    if (light.a > 1.5) {
        return float4(reflected, a);
    }
    return float4(kRipple * rippled + (1 - kRipple) * a * reflected, 1 - (1 - kRipple) * (1 - a));
}

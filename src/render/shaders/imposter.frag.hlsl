// A lot imposter part, as the game's "Shaders for imposters" script draws it. Its pipeline does the
// blending. This picks the texture's color and alpha and drops what the alpha test rejects.

#include "sdl_gpu.hlsli"

COMBINED Texture2D<float4> image : register(t0, space2);
COMBINED SamplerState imageSampler : register(s0, space2);
COMBINED Texture2D<float4> second : register(t1, space2);
COMBINED SamplerState secondSampler : register(s1, space2);

cbuffer Part : register(b0, space3) {
    float3 tint;   // the terrain light map's tint
    float cutoff;  // drawn only where alpha is above this
    float mode;    // 0 terrain light map (second coordinates, tinted), 1 texture, 2 roof, 3 snow on a roof, 4 snow on slices
    // The texture light colour walls, roofs and slices are multiplied by. Vulkan 1.0 lets no float3 start here.
    float lightRed;
    float lightGreen;
    float lightBlue;
    float alpha;   // a fading imposter's shape colour alpha (walls, roofs and slices), 1 for none
};

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float2 uv1 : TEXCOORD1;
    float2 world : TEXCOORD2;
};

float4 main(Input input) : SV_Target {
    const float3 light = float3(lightRed, lightGreen, lightBlue);
    float4 color;
    if (mode < 0.5) {
        color = image.Sample(imageSampler, input.uv1);
        color.rgb *= tint;
    } else if (mode > 2.5) {
        // Roofs' own coordinates span 64 tiles, the snow on them 8. The thin layer on the rest is two
        // pictures laid at different sizes and added.
        color = mode < 3.5 ? image.Sample(imageSampler, input.uv * 8)
                           : image.Sample(imageSampler, input.world / 23) + second.Sample(secondSampler, input.world / 17);
        color = saturate(color);
        color.rgb *= light;
        color.a *= alpha;
    } else {
        color = image.Sample(imageSampler, input.uv);
        color.rgb *= light;
        // A roof's alpha is the shape colour's, a wall's its texture's times it.
        color.a = mode > 1.5 ? alpha : color.a * alpha;
    }
    if (color.a <= cutoff) {
        discard;
    }
    return color;
}

// Not in the original game: what the sun sees of a lot, kept as depth alone. Cut-out surfaces such as
// leaves, and walls behind a door or window, let it through their holes.

#include "sdl_gpu.hlsli"

COMBINED Texture2D<float4> baseTexture : register(t0, space2);
COMBINED SamplerState baseSampler : register(s0, space2);
COMBINED Texture2D<float4> maskTexture : register(t1, space2);
COMBINED SamplerState maskSampler : register(s1, space2);

cbuffer Caster : register(b0, space3) {
    float4 uvTile;  // the texture coordinates times xy plus zw
    float4 cut;     // x: the least alpha drawn (0 for all), y: 1 with a texture, z: the material's alpha, w: 1 to let light through see-through hair
    float4 mask;    // x: 1 when a wall mask cuts it, y: 1 when the mask runs the other way along u, zw: how much of v is added to u and of u to v
};

struct Input {
    float4 position : SV_Position;
    float3 normal : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float3 world : TEXCOORD2;
    float alpha : TEXCOORD3;
};

void main(Input input) {
    const float2 uv = input.uv * uvTile.xy + input.uv.yx * mask.zw + uvTile.zw;
    if (mask.x > 0.5 && maskTexture.Sample(maskSampler, float2(mask.y > 0.5 ? 1 - uv.x : uv.x, uv.y)).a < 0.5) {
        discard;
    }
    // See-through hair leaves out as many of its texels as light gets through, spread evenly.
    const float least = cut.w > 0.5 ? frac(52.9829189 * frac(dot(floor(input.position.xy), float2(0.06711056, 0.00583715)))) * 0.95 + 0.04 : cut.x;
    if (cut.x > 0 && cut.z * input.alpha * (cut.y > 0.5 ? baseTexture.Sample(baseSampler, uv).a : 1) < least) {
        discard;
    }
}

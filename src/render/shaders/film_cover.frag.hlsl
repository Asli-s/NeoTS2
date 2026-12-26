#include "sdl_gpu.hlsli"

COMBINED Texture2D<float4> picture : register(t0, space2);
COMBINED SamplerState pictureSampler : register(s0, space2);

cbuffer Cover : register(b0, space3) {
    float4 color;
    float2 texel;
    float pictured;
    float unused;
};

float4 main(float4 position : SV_Position) : SV_Target {
    const float4 cover = color * (pictured > 0 ? picture.Sample(pictureSampler, position.xy * texel) : 1);
    if (cover.a <= 0) {
        discard;
    }
    return cover;
}

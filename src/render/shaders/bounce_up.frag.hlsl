// The objects' bounce light brought up to the view's size (not in the original game), packed with how
// open each pixel is: x the openness from ambient occlusion, yzw the light. Each traced pixel stands
// for a block of the view's, so a view pixel blends the four traced pixels around it that lie at
// about its own depth and face about its own way, by how near they are, so a door frame doesn't take
// the wall's light. When none does, it takes the one nearest its depth and facing.

#include "sdl_gpu.hlsli"

COMBINED Texture2D<float4> bounceTexture : register(t0, space2);
COMBINED SamplerState bounceSampler : register(s0, space2);
COMBINED Texture2D<float> depthTexture : register(t1, space2);
COMBINED SamplerState depthSampler : register(s1, space2);
COMBINED Texture2D<float> occlusionTexture : register(t2, space2);
COMBINED SamplerState occlusionSampler : register(s2, space2);
COMBINED Texture2D<float4> normalTexture : register(t3, space2);
COMBINED SamplerState normalSampler : register(s3, space2);

float4 main(float4 position : SV_Position) : SV_Target {
    const int2 pixel = int2(position.xy);
    uint width = 0, height = 0, fullWidth = 0, fullHeight = 0;
    bounceTexture.GetDimensions(width, height);
    depthTexture.GetDimensions(fullWidth, fullHeight);
    const float2 scale = float2(fullWidth, fullHeight) / float2(max(width, 1u), max(height, 1u));
    const int2 last = int2(width, height) - 1;
    const float here = depthTexture.Load(int3(pixel, 0));
    const float3 facing = normalTexture.Load(int3(pixel, 0)).xyz * 2 - 1;
    const int2 block = int2(scale + 0.5);
    // Where the pixel's middle falls among the traced pixels' middles.
    const float2 at = (pixel + 0.5) / scale - 0.5;
    const int2 first = int2(floor(at));
    const float2 between = at - first;
    float3 sum = float3(0, 0, 0), nearest = float3(0, 0, 0);
    float weight = 0, nearestGap = 1e30;
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            const int2 at = clamp(first + int2(x, y), int2(0, 0), last);
            const float4 traced = bounceTexture.Load(int3(at, 0));
            // The view pixel it was traced for (see bounce.frag), and how alike their facing is.
            const int2 from = min(at * block + block / 2, int2(fullWidth, fullHeight) - 1);
            const float alike = dot(facing, normalTexture.Load(int3(from, 0)).xyz * 2 - 1);
            // Depth goes as one over the distance, so this compares distances by their ratio.
            const float gap = abs(traced.a - here) / max(here, 1e-6) + (1 - saturate(alike));
            if (gap <= 0.03 + 0.1) {
                const float near = ((x ? between.x : 1 - between.x) * (y ? between.y : 1 - between.y) + 1e-4) * pow(saturate(alike), 8);
                sum += traced.rgb * near;
                weight += near;
            }
            if (gap < nearestGap) {
                nearestGap = gap;
                nearest = traced.rgb;
            }
        }
    }
    return float4(occlusionTexture.Load(int3(pixel, 0)), weight > 0 ? sum / weight : nearest);
}

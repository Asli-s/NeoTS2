// UI pixels: the texture times the quad's color (text is white glyphs tinted to its color).

#include "sdl_gpu.hlsli"

COMBINED Texture2D<float4> image : register(t0, space2);
COMBINED SamplerState imageSampler : register(s0, space2);

cbuffer Picture : register(b0, space3) {
    float2 texels;  // the texture's width and height
    float scale;    // the UI's size, 1 as the game draws it
    float moving;   // 1 for a video's frames, enlarged by following their edges, -1 to leave out the picture's alpha
};

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1;
};

// Where to sample so a picture enlarged with the UI stays sharp: each of its pixels shows as a
// block of one colour, blended with the next only along a window pixel at its edge. A picture also
// stretched by the game itself (the menu's blurred backdrop) stays smooth.
float2 sharpUv(float2 uv) {
    float2 texel = uv * texels;
    // Window pixels per texel, and how much of that is the game's own stretch.
    float2 shown = 1 / max(max(abs(ddx(texel)), abs(ddy(texel))), 1e-6);
    float2 sharp = max(1, min(shown, scale * scale / shown));
    float2 fromCentre = frac(texel) - 0.5;
    float2 flat = 0.5 - 0.5 / sharp;
    float2 blend = (fromCentre - clamp(fromCentre, -flat, flat)) * sharp + 0.5;
    return (floor(texel) + blend) / texels;
}

// The same enlarging the UI's pictures get on the CPU (src/ui/edge_upscale.cpp), done here for
// video frames, which change too often for that.
float4 texelAt(float2 t) {
    return image.Sample(imageSampler, (clamp(t, 0, texels - 1) + 0.5) / texels);
}

// What a texel looks like for comparing: brightness, two colour axes weighed by alpha, and alpha.
float4 lookOf(float4 p) {
    float3 c = p.rgb * p.a;
    return float4(dot(c, float3(0.299, 0.587, 0.114)), dot(c, float3(-0.169, -0.331, 0.5)), dot(c, float3(0.5, -0.419, -0.081)), p.a);
}

float difference(float4 p, float4 q) {
    float4 d = abs(p - q);
    return 48 * d.x + 7 * d.y + 6 * d.z + 16 * d.w;
}

float4 halfway(float4 p, float4 q) {
    float weight = p.a + q.a;
    float3 c = weight > 0 ? (p.rgb * p.a + q.rgb * q.a) / weight : (p.rgb + q.rgb) * 0.5;
    return float4(c, weight * 0.5);
}

// One texel of the picture enlarged twice over: a texel's corner takes the colour halfway to the
// neighbour across a diagonal edge.
float4 doubledTexel(float2 at) {
    at = clamp(at, 0, texels * 2 - 1);
    float2 t = floor(at * 0.5);
    float2 s = step(1, fmod(at, 2)) * 2 - 1;  // the corner, towards +1 or -1 on each side
    float4 ep = texelAt(t), fp = texelAt(t + float2(s.x, 0)), gp = texelAt(t + float2(0, s.y));
    float4 e = lookOf(ep), f = lookOf(fp), g = lookOf(gp), i = lookOf(texelAt(t + s));
    float across = difference(e, lookOf(texelAt(t + s * float2(1, -1)))) + difference(e, lookOf(texelAt(t + s * float2(-1, 1)))) +
                   difference(i, lookOf(texelAt(t + s * float2(2, 0)))) + difference(i, lookOf(texelAt(t + s * float2(0, 2)))) +
                   4 * difference(g, f);
    float along = difference(g, lookOf(texelAt(t + s * float2(-1, 0)))) + difference(g, lookOf(texelAt(t + s * float2(1, 2)))) +
                  difference(f, lookOf(texelAt(t + s * float2(2, 1)))) + difference(f, lookOf(texelAt(t + s * float2(0, -1)))) +
                  4 * difference(e, i);
    if (across < along) {
        return halfway(ep, difference(e, f) <= difference(e, g) ? fp : gp);
    }
    return ep;
}

// The doubled picture, blended between its four nearest texels.
float4 edgeSample(float2 uv) {
    float2 p = uv * texels * 2 - 0.5;
    float2 base = floor(p), w = p - base;
    float4 top = lerp(doubledTexel(base), doubledTexel(base + float2(1, 0)), w.x);
    float4 bottom = lerp(doubledTexel(base + float2(0, 1)), doubledTexel(base + float2(1, 1)), w.x);
    return lerp(top, bottom, w.y);
}

float4 main(Input input) : SV_Target {
    if (moving > 0 && scale > 1) {
        return edgeSample(input.uv) * input.color;
    }
    if (moving < 0) {
        return float4(image.Sample(imageSampler, input.uv).rgb, 1) * input.color;
    }
    float2 uv = scale > 1 ? sharpUv(input.uv) : input.uv;
    return image.Sample(imageSampler, uv) * input.color;
}

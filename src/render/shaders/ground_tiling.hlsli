// Not in the original game: hides how a ground picture repeats, shared by terrain.frag (the
// neighborhood's ground) and scene.frag (the ground on and around a lot). The picture is read at two
// offsets, chosen by a smooth noise, and blended where the noise passes from one offset to the next.
// It is only ever slid, never turned, so grass keeps its direction.

// A random number from 0 to 1 for each whole-number point.
float groundHash(int2 at) {
    uint h = asuint(at.x) * 0x8DA6B343u ^ asuint(at.y) * 0xD8163841u;
    h = (h ^ (h >> 13)) * 0x5BD1E995u;
    return float((h ^ (h >> 15)) & 0xFFFFu) / 65535.0;
}

float groundNoise(float2 at) {
    const float2 cell = floor(at);
    const float2 f = at - cell;
    const float2 w = f * f * (3 - 2 * f);
    const int2 c = int2(cell);
    return lerp(lerp(groundHash(c), groundHash(c + int2(1, 0)), w.x), lerp(groundHash(c + int2(0, 1)), groundHash(c + int2(1, 1)), w.x), w.y);
}

// Where to read the picture around one point.
struct GroundTiling {
    float2 first;
    float2 second;
    float blend;  // how far it is from the first to the second, 0 to 1
    float2 dx;    // the screen's step over the picture, the same for both, so no seam shows between offsets
    float2 dy;
};

// `uv` runs 1 over each repeat of the picture.
GroundTiling groundTilingAt(float2 uv) {
    const float level = groundNoise(uv * 0.7) * 8;
    const float index = floor(level);
    GroundTiling t;
    t.first = uv + sin(float2(3, 7) * index);
    t.second = uv + sin(float2(3, 7) * (index + 1));
    t.blend = level - index;
    t.dx = ddx(uv);
    t.dy = ddy(uv);
    return t;
}

// Mixes the two reads. Where they differ in brightness the brighter one goes first, so the edge
// between them follows the picture instead of a soft line.
float4 mixGroundTiling(float4 a, float4 b, float blend) {
    return lerp(a, b, smoothstep(0.2, 0.8, blend - 0.1 * dot(a.rgb - b.rgb, float3(1, 1, 1))));
}

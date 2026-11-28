// Bounce light from lot objects and Sims (not in the original game), worked out at a quarter of the
// view's size. Each pixel takes the depth pass's surface at its middle and gathers the light the
// objects' grid (see scene::LitGround::Grid) sends it along five cones, and the light of the Sims'
// balls near it. alpha keeps the surface's depth, so bounce_up.frag can bring the light up to the
// view's size without crossing edges.

#include "sdl_gpu.hlsli"

COMBINED Texture2D<float> depthTexture : register(t0, space2);
COMBINED SamplerState depthSampler : register(s0, space2);
COMBINED Texture2D<float4> normalTexture : register(t1, space2);
COMBINED SamplerState normalSampler : register(s1, space2);
// The objects' grid, four of its packed values to each.
StructuredBuffer<float4> gridMap : register(t2, space2);
// The Sims' balls, three rows each (see scene::litground::simBalls).
StructuredBuffer<float4> simMap : register(t3, space2);
// The lit ground, as the scene shader reads it: its floors' heights and its walls.
StructuredBuffer<float4> litGroundMap : register(t4, space2);

cbuffer Bounce : register(b0, space3) {
    row_major float4x4 clipToWorld;
    float4 eye;
    float4 size;                // the target's width and height, then the depth pass's
    float4 litGroundToLot[3];   // as the scene shader's
    float4 litGround[4];        // as the scene shader's
    float4 sims;                // x: the Sims' balls in simMap
};

// The objects' grid: the cell at (x, y, z) of `level` seen looking along `dir`, rgb the light its
// solid part sends back that way and a how solid it is. Its faces' light is mixed by how much `dir`
// runs along each axis. Nothing outside the grid.
float4 gridCell(int3 c, int level, float3 dir) {
    int3 size = int3(litGround[3].xyz);
    int at = 0;
    for (int l = 0; l < level; ++l) {
        at += size.x * size.y * size.z;
        size = (size + 1) / 2;
    }
    if (any(c < 0) || any(c >= size)) {
        return float4(0, 0, 0, 0);
    }
    const int i = (at + (c.z * size.y + c.y) * size.x + c.x) * 6;
    // Looking along +x shows the faces toward -x (the second of each pair).
    const int3 face = int3(dir.x > 0 ? 1 : 0, dir.y > 0 ? 3 : 2, dir.z > 0 ? 5 : 4);
    const float3 share = dir * dir;
    float4 sum = float4(0, 0, 0, 0);
    [unroll] for (int a = 0; a < 3; ++a) {
        const int j = i + face[a];
        const uint packed = asuint(gridMap[j >> 2][j & 3]);
        sum += float4(float3(packed & 255, (packed >> 8) & 255, (packed >> 16) & 255) * (4.0 / 255) - 2, (packed >> 24) / 255.0) * share[a];
    }
    return sum;
}

// The grid's light at a point in the lot's frame, between the eight cells around it: rgb times how
// solid, and how solid.
float4 gridAt(float3 lot, int level, float3 dir) {
    const float size = litGround[2].w * exp2((float)level);
    const float3 at = (lot - litGround[2].xyz) / size - 0.5;
    const int3 first = int3(floor(at));
    const float3 f = at - first;
    float4 sum = float4(0, 0, 0, 0);
    [unroll] for (int k = 0; k < 8; ++k) {
        const int3 o = int3(k & 1, (k >> 1) & 1, k >> 2);
        const float w = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) * (o.z ? f.z : 1 - f.z);
        const float4 c = gridCell(first + o, level, dir);
        sum += float4(c.rgb * c.a, c.a) * w;
    }
    return sum;
}

// How much of the objects' light is sent: as much as the floors' bounce it stands in for.
static const float kObjectSent = 1.0;
static const float kObjectReach = 2.0;  // tiles a cone is followed
static const float kConeSpread = 0.55;  // the tangent of a cone's half angle

static const float kLitPerTile = 2;  // scene::LitGround::kPerTile
static const int kWallTexels = 3;    // scene::LitGround::kWallTexels

// The floor height on `level` of the lit ground at a point, below -1000 where there is none.
float floorHeightAt(float2 lot, int level) {
    const int width = (int)litGround[0].x, height = (int)litGround[0].y;
    const int2 t = int2(floor(lot * kLitPerTile));
    if (level < 0 || level >= (int)litGround[0].z || any(t < 0) || t.x >= width || t.y >= height) {
        return -1e4;
    }
    return litGroundMap[(level * height + t.y) * width + t.x].w;
}

// The storey a point in the lot's frame is on: the highest with floor at or below it, -1 for none.
int storeyAt(float3 lot) {
    for (int l = (int)litGround[0].z - 1; l >= 0; --l) {
        const float h = floorHeightAt(lot.xy, l);
        if (h > -1000 && h <= lot.z + 0.05) {
            return l;
        }
    }
    return -1;
}

// Whether the way from `a` to `b` (in the lot's frame, a tile or two long at most) crosses a wall of
// `level` below its top, or the floor of the storey above. The grid's cells alone can be stepped
// over, so a cone checks each step against the walls and floors themselves.
bool crossesWallOrFloor(float3 a, float3 b, int level) {
    if (level < 0) {
        return false;
    }
    const int width = (int)litGround[0].x, height = (int)litGround[0].y;
    // The floor above: crossed upward where it has floor.
    const float above = floorHeightAt(b.xy, level + 1);
    if (above > -1000 && a.z < above && b.z >= above - 0.05) {
        return true;
    }
    if (litGround[1].y < 0.5) {
        return false;
    }
    const int across = width / (int)kLitPerTile + 1, along = height / (int)kLitPerTile + 1;
    const int perLevel = across * along * 2;
    const int wallsAt = 3 * (int)litGround[0].z * width * height;
    [unroll] for (int axis = 0; axis < 2; ++axis) {
        const float from = axis == 0 ? a.x : a.y, to = axis == 0 ? b.x : b.y;
        const int first = (int)floor(min(from, to)) + 1, last = (int)floor(max(from, to));
        [unroll] for (int k = 0; k < 2; ++k) {
            const int edge = first + k;
            if (edge > last) {
                break;
            }
            const float t = (edge - from) / (to - from);
            const float3 p = lerp(a, b, t);
            // A wall across x stands along y, at x = edge from (edge, row) to (edge, row + 1).
            const int row = (int)floor(axis == 0 ? p.y : p.x);
            const int x = axis == 0 ? edge : row, y = axis == 0 ? row : edge;
            if (x < 0 || y < 0 || x >= across || y >= along) {
                continue;
            }
            const float4 wall = litGroundMap[wallsAt + ((level * perLevel + (axis == 0 ? perLevel / 2 : 0)) + y * across + x) * kWallTexels];
            if (wall.z > 0.5 && p.z > wall.x - 0.05 && p.z < wall.y) {
                return true;
            }
        }
    }
    return false;
}

// The light the lot's objects send to a point in the lot's frame facing `n`, gathered along five
// cones over the way it faces, each stopped by the solid cells it passes (objects, floors, walls).
// Wider cells are read as a cone widens.
float3 objectBounce(float3 lot, float3 n) {
    const int levels = (int)litGround[3].w;
    if (levels <= 0) {
        return float3(0, 0, 0);
    }
    const float cell = litGround[2].w;
    const float3 side = normalize(abs(n.z) < 0.9 ? cross(n, float3(0, 0, 1)) : cross(n, float3(1, 0, 0)));
    const float3 up = cross(n, side);
    // Starting a cell out, so a surface doesn't take its own light.
    const float3 start = lot + n * cell;
    const int storey = storeyAt(lot);
    if (crossesWallOrFloor(lot, start, storey)) {
        return float3(0, 0, 0);
    }
    float3 sum = float3(0, 0, 0);
    [unroll] for (int k = 0; k < 5; ++k) {
        const float3 dir = k == 0 ? n : normalize(n + 0.9 * (k == 1 ? side : k == 2 ? -side : k == 3 ? up : -up));
        const float weight = k == 0 ? 0.28 : 0.18;
        float3 light = float3(0, 0, 0);
        float solid = 0;
        float along = cell * 0.5;
        float3 last = start;
        [loop] for (int s = 0; s < 8 && solid < 0.95 && along < kObjectReach; ++s) {
            const float width = max(cell, 2 * kConeSpread * along);
            const int level = min((int)round(log2(width / cell)), levels - 1);
            const float3 at = start + dir * along;
            if (crossesWallOrFloor(last, at, storey)) {
                break;
            }
            last = at;
            const float4 c = gridAt(at, level, dir);
            light += (1 - solid) * c.rgb;
            solid += (1 - solid) * c.a;
            along += width * 0.75;
        }
        sum += light * weight;
    }
    return sum * kObjectSent;
}

// Light packed as scene::litground::simBalls packs it.
float3 unpackLight(float bits) {
    const uint packed = asuint(bits);
    return float3(packed & 255, (packed >> 8) & 255, (packed >> 16) & 255) * (4.0 / 255) - 2;
}

// Whether the grid's cell at a point is a floor's or wall's: solid and sending nothing.
bool wallAt(float3 lot) {
    const int3 c = int3(floor((lot - litGround[2].xyz) / litGround[2].w));
    const int3 size = int3(litGround[3].xyz);
    if (any(c < 0) || any(c >= size)) {
        return false;
    }
    const uint packed = asuint(gridMap[((c.z * size.y + c.y) * size.x + c.x) * 6 >> 2][(((c.z * size.y + c.y) * size.x + c.x) * 6) & 3]);
    return (packed >> 24) > 127 && (packed & 0xFFFFFF) == 0x808080;
}

static const float kSimReach = 2.0;  // tiles a Sim's ball reaches

// The light the Sims' balls send to a point in the lot's frame facing `n`: each by how much of what
// the point faces it fills and by its side toward the point, unless a floor or wall stands between.
float3 simBounce(float3 lot, float3 n) {
    const int count = (int)sims.x;
    float3 sum = float3(0, 0, 0);
    [loop] for (int i = 0; i < count; ++i) {
        const float4 ball = simMap[i * 3];
        const float3 d = ball.xyz - lot;
        const float distance2 = dot(d, d);
        if (distance2 > kSimReach * kSimReach || distance2 <= ball.w * ball.w * 0.25) {
            continue;
        }
        const float3 dir = d * rsqrt(distance2);
        const float facing = dot(n, dir);
        if (facing <= 0 || wallAt(lot + d * 0.33) || wallAt(lot + d * 0.67)) {
            continue;
        }
        // Looking along +x shows the side toward -x.
        const float4 faces0 = simMap[i * 3 + 1], faces1 = simMap[i * 3 + 2];
        const float3 share = dir * dir;
        const float3 light = unpackLight(dir.x > 0 ? faces0.y : faces0.x) * share.x + unpackLight(dir.y > 0 ? faces0.w : faces0.z) * share.y +
                             unpackLight(dir.z > 0 ? faces1.y : faces1.x) * share.z;
        sum += light * saturate(ball.w * ball.w / distance2) * facing;
    }
    return sum;
}

float4 main(float4 position : SV_Position) : SV_Target {
    const int2 target = int2(position.xy);
    const int2 scale = int2(size.zw) / max(int2(size.xy), int2(1, 1));
    const int2 pixel = min(target * scale + scale / 2, int2(size.zw) - 1);
    const float depth = depthTexture.Load(int3(pixel, 0));
    const float4 drawn = normalTexture.Load(int3(pixel, 0));
    // Depth 0 is the far plane: nothing is there to light.
    if (depth <= 0 || drawn.a < 0.5) {
        return float4(0, 0, 0, depth);
    }
    const float2 ndc = float2((pixel.x + 0.5) / size.z * 2 - 1, 1 - (pixel.y + 0.5) / size.w * 2);
    const float4 p = mul(clipToWorld, float4(ndc, depth, 1));
    const float3 world = p.xyz / p.w;
    float3 normal = normalize(drawn.xyz * 2 - 1);
    // Two-sided surfaces light the side the camera sees.
    if (dot(normal, eye.xyz - world) < 0) {
        normal = -normal;
    }
    const float4 w = float4(world, 1);
    const float3 lot = float3(dot(litGroundToLot[0], w), dot(litGroundToLot[1], w), dot(litGroundToLot[2], w));
    const float3 n = normalize(float3(dot(litGroundToLot[0].xyz, normal), dot(litGroundToLot[1].xyz, normal), dot(litGroundToLot[2].xyz, normal)));
    // Sims (marked by the depth pass's alpha) take no light from Sims, as they would light themselves.
    return float4(objectBounce(lot, n) + (drawn.a > 0.9 ? simBounce(lot, n) : float3(0, 0, 0)), depth);
}

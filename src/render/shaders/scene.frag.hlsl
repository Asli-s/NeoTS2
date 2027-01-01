// Scene surfaces: the material's color times its texture, lit by their light map (a lot's floors and
// walls), as the game lights objects when the vertices bring that light, otherwise by a sky and a
// sun, unless unlit.

#include "sdl_gpu.hlsli"
#include "pool_sea.hlsli"
#ifndef GL2
#include "ground_tiling.hlsli"
#endif

COMBINED Texture2D<float4> baseTexture : register(t0, space2);
COMBINED SamplerState baseSampler : register(s0, space2);
COMBINED Texture2D<float4> lightMapTexture : register(t1, space2);
COMBINED SamplerState lightMapSampler : register(s1, space2);
COMBINED Texture2D<float4> normalTexture : register(t2, space2);
COMBINED SamplerState normalSampler : register(s2, space2);
COMBINED Texture2D<float4> incidenceTexture : register(t3, space2);
COMBINED SamplerState incidenceSampler : register(s3, space2);
COMBINED Texture2D<float4> lightMapFromTexture : register(t4, space2);  // the light map being faded from
COMBINED SamplerState lightMapFromSampler : register(s4, space2);
COMBINED TextureCube<float4> envCubeTexture : register(t5, space2);
COMBINED SamplerState envCubeSampler : register(s5, space2);
COMBINED Texture2D<float4> maskTexture : register(t6, space2);  // a wall's door or window mask
COMBINED SamplerState maskSampler : register(s6, space2);
COMBINED Texture2D<float4> detailTexture : register(t7, space2);  // a terrain texture's detail texture
COMBINED SamplerState detailSampler : register(s7, space2);
#ifndef GL2
COMBINED Texture2D<float4> shadowTexture : register(t8, space2);  // the Sims' blurred shadow pictures
COMBINED SamplerState shadowSampler : register(s8, space2);
COMBINED Texture2D<float4> objectPictures : register(t9, space2);  // the lot objects' pictures from the sun, or with sunMapSize what the sun sees
COMBINED SamplerState objectPicturesSampler : register(s9, space2);
COMBINED Texture2D<float4> objectPlaces : register(t10, space2);    // where each object lays its picture
COMBINED SamplerState objectPlacesSampler : register(s10, space2);
COMBINED Texture2D<float4> objectGridTexture : register(t11, space2);  // which places reach each tile
COMBINED SamplerState objectGridSampler : register(s11, space2);
COMBINED Texture2D<float4> causticsTexture : register(t12, space2);   // the pools' caustics tile
COMBINED SamplerState causticsSampler : register(s12, space2);
COMBINED Texture2D<float4> poolShadowTexture : register(t13, space2); // the pools' shadow map, depth along the sun
COMBINED SamplerState poolShadowSampler : register(s13, space2);
COMBINED Texture2D<float4> occlusionTexture : register(t14, space2);  // x: how open each pixel of the view is, yzw: the objects' bounce light there
COMBINED SamplerState occlusionSampler : register(s14, space2);
COMBINED Texture2D<float4> objectFloorsTexture : register(t15, space2); // the lot's outdoor floor quarters, a channel each
COMBINED SamplerState objectFloorsSampler : register(s15, space2);
#endif

cbuffer Material : register(b0, space3) {
    float4 color;
    float4 sunDirection;  // toward the sun, xyz, w: the scene::Material::TextureUse
    float hasTexture;
    float alphaCutoff;    // discard below this (0 for none)
    float unlit;          // 1: color and texture as they are, without light
    float alphaReplicate; // above 0: the texture's alpha times this stands in for its colour
    float4 lightMap;      // x: the gain on the light map (0: none), y: 1 to leave the color out, z: 1 for terrain, w: 1 with a normal map
    float4 pixelLightColors[3];  // the colours of the lights lit per pixel through the normal map
    float pixelLightCount;       // how many there are (0: none)
    float normalMapped;          // 1: the normal from the normal map, 0: straight out
    float simLighting;           // 1: lit as the game's Sim materials
    float lightMapFade;          // how much of the light map is the current one (below 1 while it fades in)
    float4 envCube;              // rgb: the environment cube's colour scale, w: 1 when the material reflects it
    // The camera's right, up and forward, to look the cube up in the camera's space (cameraRight.w 1)
    // instead of the world's.
    float4 cameraRight;
    // Their w: how much of v is added to u and of u to v, for a turning texture.
    float4 cameraUp;
    float4 cameraForward;
    float4 emissive;  // rgb added to the light before the texture multiplies it, w: 1 when on
    float4 uvTile;    // the texture coordinates times xy plus zw
    float4 shadowReceiver;  // x: 1 when Sims' projected shadows fall on it, y: its level, z: 1 to fade them by the light map, w: 1 for a floor
    float4 caustics;        // x: 1 for a pool floor, 2 for a pool wall, 3 for the caustics alone over a pond's ground, 4 the same over a beach sea's, 0 for none, yzw: the texture light
    float4 neighborLight;   // w: 2 for the ground around the lot, which leaves out the neighbors' real houses' lots
    float4 wallMask;        // x: 1 when a wall mask cuts it, y: 1 when the mask runs the other way along u
    float4 terrainTexture;  // x: 1 for terrain (the texture's alpha plays no part), y: 1 with a detail texture, z: how many times it repeats over the texture, w: 1 to hide how the texture itself repeats (not under OpenGL 2)
    float4 underwaterShade; // x: 1 when darkened below the water by the underwater gradient, y: 1 when hazed under a pool-style sea, z: 1 for the ground lot view hazes
    float4 skirtLamps[3];   // a lot skirt's lamp light from the light map: the rows giving its coordinates, then x the gain (0: none)
    float4 skinLight;       // x: 1 to light it as skin lit softly, y: 1 when the texture's alpha is how much of it is skin, z: 1 for an alien's, w: the bits of the shadow lamps lighting it (0: none, and none under OpenGL 2)
    float4 highlight;       // x: 1 for a highlighted floor tile, 2 for a wall tile (0: none), y: its grey
    float4 highlightToTile[2];  // the scene to the tile's u and v, 0 to 1 across it
    float4 streetShadow[2];     // rows giving a lot skirt's coordinates in the neighbors' house shadow (skirtLamps[2].y 1 when there is one)
    float4 cel;                 // a cel-shaded material, x: 1 for its colour, 2 for its outline, y: 1 with a rim, 2 inverted, z: 1 with a highlight, w: 1 for the ramp's row from the vertices' alpha
    float4 snow;                // x: the kind of snow, 1 over the surface, 2 deep, 3 over a road, 4 alone, 5 over a roof, 6 deep on a roof, 7 on an object (0: none), y: 1 at night, z: how much of the second picture shows, w: 1 for a lot's lit as on the land around it
    float4 snowRepeat;          // xy: how often each of its pictures repeats in a tile, z: 1 to hide how they repeat (not under OpenGL 2). Deep snow, xyz: the ground under the cursor, w: 1 for its solid part, 2 for the see-through part (0: whole)
    float4 snowAmbient;         // rgb: the ambient light on deep snow, roofs and objects, w: the red of an object's first light
    float4 snowTint;            // rgb: the colour of the sun on deep snow and objects, or the light added to a roof's thin snow, w: the least sun a roof's deep snow shows on its dark side
    float4 shimmer;             // xyz: the direction to the light the snow's glints catch, w: how strong they are (0: none, and none under OpenGL 2)
    float4 shimmerEye;          // xyz: the camera's position
    float4 sunSplit;            // rgb: the sun's light in the light map, w: 1 when what the sun sees shades it, 2 for a neighbor's ground, whose light map has its own shadows, 3 for a thing in a room, whose light holds no sun (0 under OpenGL 2)
};

#ifndef GL2
// The Sims' projected shadows, given once a frame. Each Sim's picture is a tile of the atlas.
cbuffer Shadows : register(b1, space3) {
    row_major float4x4 shadowCameras[16];  // world to each picture's clip space
    float4 shadowCasters[16];              // xy: the tile's corner in the atlas, z: the Sim's level
    float4 shadowShade;                    // rgb: what a shadow multiplies the ground by, w: how many Sims
    float4 objectGrid;                     // the objects' grid: its first tile (xy) and its size in tiles (zw)
    row_major float4x4 poolShadow;         // world to the pool shadow map's texture coordinates and depth
    row_major float4x4 toLot;              // world to the lot
    float4 poolSun;                        // xyz: toward the sun, w: the time in seconds
    float4 ambientOcclusion;               // x: 1 when these surfaces are multiplied by it, y: 1 when only their bounce light is, z: 1 when it holds the objects' bounce light (not in the original game)
    float4 neighborGround[32];             // the lots of neighbors drawn as real houses: x0, x1, y0, y1 (kMaxNeighborGrounds of them)
    float4 neighborGrounds;                // x: how many
    float4 underwater;                     // x: the water's height, y: the depth the gradient spans, z: its rows (0: none), w: how a pool-style sea hazes (see seaHazeMode)
    float4 underwaterGradient[64];         // the neighborhood's underwater gradient, from the surface down
    float4 objectFloorsToLot[3];           // the scene's frame to the lot's, for the outdoor floor mask
    float4 objectFloors;                   // the mask's tiles along x and y, its first level and its levels (0: none)
    float4 seaLevel;                       // x: the pool-style sea's surface, which its haze is deepened from, yz: the tiles along x and y its cover is known for (0 for none), w: how bright its haze is
    float4 seaTile;                        // x: the size of those tiles
    float4 litGroundToLot[3];              // the scene's frame to the lot's, for the lit ground
    float4 litGround[4];                   // the lit ground's texels along x and y, its levels (0: none) and its strength, then x: the ground's level, y: 1 with walls, then the objects' grid's origin and cell, and its cells along x, y, z and its levels
    row_major float4x4 sunMap;             // the world to what the sun sees: its texture coordinates and depth
    float4 sunMapToSun;                    // xyz: toward the sun
    float4 sunMapSize;                     // x: its texels a side (0: none), y: how far a surface moves out along its normal, z: and toward the sun
};

cbuffer Lamps : register(b2, space3) {
    float4 lampPlaces[48];                  // the lamps casting shadows: xyz: where each is, w: the height of the floor of its storey
    float4 lampColors[48];                  // rgb: its light, w: its falloff
    float4 lampAxes[48];                    // a spot light's way back up its beam, w: its cone's outer edge (see LampUniforms for other lamps)
    float4 lampCones[48];                   // x: one over the cone's soft width, y: 1 for a spot light plus 2 with a window near, z: how much of its shadows show, w: how far it lights things
    float4 lampMap;                        // x: the texels a side of each of the lamps' views, which are in the pools' shadow map's place, y: how far their shadows reach, z: how many lamps stand in a block of the map, w: its blocks
    uint4 lampWindows[60];                 // the part of each of five views of a lamp with windows in it (see LampUniforms)
};

// Whether the sea lies over each of the neighborhood's tiles in lot view, 1 or 0 (see
// scene::PaintedTerrain::seaCover).
ByteAddressBuffer seaCover : STORAGE(t16, t4);

// Not in the original game: the light the lot's ground and floors send back up (see scene::LitGround),
// by level, then y, then x. rgb: the sun's light, a: the floor's height (below -1000 where there is
// none). Then the same again for the rest of the light (a: the texel's room), their average (see
// scene::LitGround::average), then the walls (see scene::LitGround::walls).
ByteAddressBuffer litGroundMap : STORAGE(t17, t5);

// Whether the sea lies over the ground at `world`. Ground lower than the sea can be dry.
bool underSea(float3 world) {
    const int2 tiles = (int2)seaLevel.yz;
    if (tiles.x <= 0) {
        return true;
    }
    const int2 at = clamp((int2)floor(world.xy / seaTile.x), int2(0, 0), tiles - 1);
    return asfloat(seaCover.Load(4 * (at.y * tiles.x + at.x))) > 0.5;
}

// The depth the pool-style sea's haze takes at `world` (x), and the depth it comes in over (y): the
// water's own depth there, in both views, so lot view's skirt and the neighborhood's ground around it
// (terrain.frag) haze alike and meet without a seam.
float2 seaHazeDepth(float3 world) {
    const float own = seaLevel.x - world.z;
    return float2(own, own);
}

// Not in the original game: the pool-style sea's haze over what lies `depth` under it (see
// pool_sea.hlsli), coming in over the first unit of `fade` in the neighborhood view (underwater.w 1)
// and over LOT_FADE in lot view, and as bright as the sea's light now (seaLevel.w). terrain.frag
// hazes the neighborhood's ground the same way.
PoolSeaHaze poolSeaCover(float depth, float fade) {
    const bool hood = underwater.w < 1.5;
    return poolSeaHazeAt(depth, saturate(hood ? fade : fade / LOT_FADE), seaLevel.w, hood ? 1.0 : LOT_STRETCH);
}

float3 poolSeaHaze(float3 color, float depth, float fade) {
    const PoolSeaHaze h = poolSeaCover(depth, fade);
    return color * h.scale + h.added;
}

// How much of a light added under that sea still shows through its haze.
float poolSeaClear(float depth, float fade) {
    return poolSeaCover(depth, fade).clear;
}

// The underwater gradient at height `z`, read as the game reads its texture: clamped, and blended
// between the two nearest rows.
float3 underwaterAt(float z) {
    const float rows = underwater.z;
    const float at = clamp(saturate((underwater.x - z) / underwater.y) * rows - 0.5, 0, rows - 1);
    const int row = (int)floor(at);
    return lerp(underwaterGradient[row].rgb, underwaterGradient[min(row + 1, (int)rows - 1)].rgb, at - row);
}
#endif

#ifndef GL2
// Whether a floor's point on `storey` (as Sims' shadows count levels) is on an outdoor quarter of its
// tile, the only floor the objects' pictures fall on. True off the mask (no rooms known, or a level or
// tile it doesn't hold).
bool outdoorFloorAt(float3 world, float storey) {
    const int level = (int)round(storey - objectFloors.z);
    if (objectFloors.w < 0.5 || level < 0 || level >= (int)objectFloors.w) {
        return true;
    }
    const float4 w = float4(world, 1);
    const float2 lot = float2(dot(objectFloorsToLot[0], w), dot(objectFloorsToLot[1], w));
    const int2 tile = int2(floor(lot));
    if (tile.x < 0 || tile.y < 0 || tile.x >= (int)objectFloors.x || tile.y >= (int)objectFloors.y) {
        return true;
    }
    // The quarter as objectshadow::quarterOf numbers them.
    const float2 d = lot - tile - 0.5;
    const int quarter = abs(d.x) >= abs(d.y) ? (d.x < 0 ? 0 : 2) : (d.y < 0 ? 1 : 3);
    return objectFloorsTexture.Load(int3(tile.x, tile.y + level * (int)objectFloors.y, 0))[quarter] > 0.5;
}

// Whether a lot object on `storey` lays its picture from the sun over this point: its picture holds
// more than 100/255 there, and with `onFloor` the point is on an outdoor quarter. The grid over the
// lot's tiles names the objects to look at.
bool objectShadowAt(float3 world, float storey, bool onFloor) {
    const int2 tile = int2(floor(world.xy - objectGrid.xy));
    if (tile.x < 0 || tile.y < 0 || tile.x >= (int)objectGrid.z || tile.y >= (int)objectGrid.w) {
        return false;
    }
    if (onFloor && !outdoorFloorAt(world, storey)) {
        return false;
    }
    // 32 places a tile, eight texels of four (kObjectGridSlots).
    for (int part = 0; part < 8; ++part) {
        const float4 slots = objectGridTexture.Load(int3(tile.x * 8 + part, tile.y, 0));
        [unroll] for (int k = 0; k < 4; ++k) {
            const int place = (int)slots[k];
            if (place < 0) {
                return false;
            }
            const float4 picture = objectPlaces.Load(int3(3, place, 0));  // xy: tile corner, z: share, w: level
            const float4 rect = objectPlaces.Load(int3(4, place, 0));
            if (abs(picture.w - storey) > 0.5 || world.x < rect.x || world.x > rect.y || world.y < rect.z || world.y > rect.w) {
                continue;
            }
            const float4 w = float4(world, 1);
            const float2 p = float2(dot(objectPlaces.Load(int3(0, place, 0)), w), dot(objectPlaces.Load(int3(1, place, 0)), w));
            if (abs(p.x) > 1 || abs(p.y) > 1) {
                continue;
            }
            // Kept half a texel inside the picture, so the filter never reaches past it.
            const float texels = picture.z * 2048;  // the atlas is 2048 texels square
            const float2 inPicture = clamp(float2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5), 0.5 / texels, 1 - 0.5 / texels);
            if (objectPictures.SampleLevel(objectPicturesSampler, picture.xy + inPicture * picture.z, 0).a > 100.0 / 255) {
                return true;
            }
        }
    }
    return false;
}
#endif

// What Sims' and lot objects' projected shadows multiply this floor or terrain point by. Outdoors it is
// the colour where a caster on the same storey has a blurred picture over 100/255, without adding up,
// and on the ground storey fades out where the buildings' shadow already takes the sun (`sun`, the light
// map's alpha). Indoors each Sim's quad multiplies by its picture's colour, white where it doesn't
// cover, as the game means it (the original draws a black square on today's graphics cards).
float3 simShadow(float3 world, float sun) {
#ifndef GL2
    if (shadowReceiver.x < 0.5) {
        return float3(1, 1, 1);
    }
    const float3 casterColor = float3(0.63, 0.63, 0.85);
    const float shown = (128.0 - 6) / 128;  // the indoor quad stops short of the blur's reach
    const int count = (int)shadowShade.w;
    float3 indoors = float3(1, 1, 1);
    bool outdoors = false;
    [loop] for (int i = 0; i < count; ++i) {
        if (abs(shadowCasters[i].z - shadowReceiver.y) > 0.5) {
            continue;
        }
        const float4 p = mul(shadowCameras[i], float4(world, 1));
        const bool indoor = shadowCasters[i].w > 0.5;
        if (abs(p.x) > (indoor ? shown : 1) || abs(p.y) > (indoor ? shown : 1)) {
            continue;
        }
        // Kept half a texel inside the tile, so the filter never reaches the next one.
        const float2 inTile = clamp(float2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5), 0.5 / 128, 1 - 0.5 / 128);
        const float a = shadowTexture.SampleLevel(shadowSampler, shadowCasters[i].xy + inTile * 0.25, 0).a;
        if (indoor) {
            indoors *= lerp(float3(1, 1, 1), casterColor, a);
        } else if (a > 100.0 / 255) {
            outdoors = true;
        }
    }
    if (outdoors || objectShadowAt(world, shadowReceiver.y, shadowReceiver.w > 0.5)) {
        return indoors * lerp(float3(1, 1, 1), shadowShade.rgb, shadowReceiver.z > 0.5 ? sun : 1);
    }
    return indoors;
#else
    return float3(1, 1, 1);
#endif
}

#ifndef GL2
// Not in the original game: how much of the sun reaches a surface at `world` facing `normal`, by what
// the sun sees, `unknown` where it doesn't look. The nearest texels are weighed by their distance
// after each is compared, so edges are soft.
float sunReaching(float3 world, float3 normal, float unknown) {
    const float3 n = normalize(normal);
    const float facing = dot(n, sunMapToSun.xyz);
    const float3 from = world + n * (sunMapSize.y * sqrt(saturate(1 - facing * facing))) + sunMapToSun.xyz * sunMapSize.z;
    const float3 at = mul(sunMap, float4(from, 1)).xyz;
    const float2 texel = at.xy * sunMapSize.x - 0.5;
    if (any(texel < 4) || any(texel > sunMapSize.x - 5) || at.z >= 1) {
        return unknown;
    }
    const float2 corner = floor(texel), part = texel - corner;
    float sum = 0, all = 0;
    [unroll] for (int y = -3; y <= 3; y += 2) {
        [unroll] for (int x = -3; x <= 3; x += 2) {
            const float4 depths = objectPictures.GatherRed(objectPicturesSampler, (corner + float2(x, y) + 1) / sunMapSize.x);
            const float2 across = max(4 - abs(float2(x, x + 1) - part.x), 0), along = max(4 - abs(float2(y, y + 1) - part.y), 0);
            const float4 weights = float4(across.x * along.y, across.y * along.y, across.y * along.x, across.x * along.x);
            sum += dot(weights, step(at.z, depths));
            all += dot(weights, float4(1, 1, 1, 1));
        }
    }
    // It fades towards the edges of what the sun sees, so that no shadow is cut off there.
    const float kFade = 0.03;
    const float2 edge = min(at.xy, 1 - at.xy);
    return lerp(unknown, sum / all, saturate(min(min(edge.x, edge.y), 1 - at.z) / kFade));
}

cbuffer SimLamps : register(b3, space3) {
    float4 simViews[192];  // three rows for each view of a single Sim (see SimLampUniforms)
    float4 simMap;         // x: the texels a side of each, y: where they start down the lamps' map, zw: that map's size
};

// Each pixel of a two by two block looks up other taps, and acrossBlock shares what they find.
static float lampBlockPart = 0;             // which of the four it is
static float4 lampBlockTurn = float4(1, 0, 0, 1);  // its taps' turn

void startLampBlock(float2 pixel) {
    lampBlockPart = fmod(floor(pixel.x), 2) + 2 * fmod(floor(pixel.y), 2);
    float s, c;
    sincos(lampBlockPart * 2.39996323, s, c);
    lampBlockTurn = float4(c, -s, s, c);
}

float3 acrossBlock(float3 value, float2 pixel) {
    const float2 way = 1 - 2 * fmod(floor(pixel), 2);
    value += ddx_fine(value) * way.x * 0.5;
    return value + ddy_fine(value) * way.y * 0.5;
}

// Tap k of a pixel's `count`, a block's together spread evenly over a disc.
float2 lampTap(int k, int count) {
    float s, c;
    sincos(k * 4 * 2.39996323, s, c);
    return float2(dot(lampBlockTurn.xy, float2(c, s)), dot(lampBlockTurn.zw, float2(c, s))) * sqrt((k * 4 + lampBlockPart + 0.5) / (count * 4));
}

// Whether this is a door, arch or window, which stands in a wall's hole, so only the opened wall can be in its light's way.
bool inHole() {
    return wallMask.w > 1.1 && wallMask.w < 1.4;
}

// Not in the original game: how much of lamp i's light things hold back from a surface at `world`, none
// where the building is between them (see renderer_lamp_shadows.cpp). y: how much of it comes in through a
// window there. z: how much of the lamp the building leaves in sight. `most` is the widest soft edge in
// texels, and `own` the Sim's own view from the lamp, -1 for none.
float3 lampBlocked(int i, float3 world, float3 normal, float3 toLamp, float away, float facing, float most, bool windows, bool shadows, int own) {
    const float kNear = 0.12, kScale = 0.88, kLampSize = 0.16;
    const float size = lampMap.x;
    float texel = 2 * away / (kScale * size);
    float3 from = world + normal * (texel * 4 * sqrt(saturate(1 - facing * facing)) + 0.01) + toLamp * (texel + 0.01);
    // The top of a wall is looked up a little lower, clear of the rough depth of the floor over it.
    const float over = lampPlaces[i].w + 3;
    from.z = abs(normal.z) < 0.5 && world.z < over ? min(from.z, over - 0.2) : from.z;
    const float3 d = from - lampPlaces[i].xyz, a = abs(d);
    const int axis = a.x >= a.y && a.x >= a.z ? 0 : a.y >= a.z ? 1 : 2;
    float w = axis == 0 ? a.x : axis == 1 ? a.y : a.z;
    if (w <= kNear) {
        return float3(0, 0, 1);
    }
    const float along = axis == 0 ? d.x : axis == 1 ? d.y : d.z;
    const float2 across = axis == 0 ? d.yz : axis == 1 ? d.zx : d.xy;
    const float2 inView = float2(0.5, 0.5) + float2(0.5, -0.5) * kScale * across / w;
    const float face = axis * 2 + (along > 0 ? 1 : 0);
    const float block = floor(i / lampMap.z);
    const float2 atlas = simMap.zw;
    const float2 tile = float2(face + 13.5 * block, i - block * lampMap.z);
    const float far = max(lampMap.y, kNear * 2), slope = far / (far - kNear);
    float2 inTile = clamp(inView * size, 1.5, size - 1.5) - 0.5;
    const float2 corner = floor(inTile), part = inTile - corner;

    float4 seen = float4(1, 1, 0, 0);
    if (windows && face < 4.5) {
        const int entry = i * 5 + (int)face;
        const uint packed = lampWindows[entry / 4][entry % 4];
        seen = float4(packed & 255, packed >> 8 & 255, packed >> 16 & 255, packed >> 24) / 255;
    }
    const bool atWindow = all(inView > seen.xy) && all(inView < seen.zw);
    if (!shadows && !atWindow) {
        return float3(0, 0, 0);
    }
    // The building.
    const float4 walls = poolShadowTexture.GatherRed(poolShadowSampler, (tile * size + corner + 1) / atlas);
    const float4 clear = step(slope * (1 - kNear / max(w - 0.05, kNear)), walls);
    const float open = lerp(lerp(clear.w, clear.z, part.x), lerp(clear.x, clear.y, part.x), part.y);
    int k;
    float window = 0;
    [branch] if (atWindow && (open < 1 || inHole())) {
        // Not on the wall itself, whose own rough depth would show as light on it.
        const float wall = kNear / max(1 - lerp(lerp(walls.w, walls.z, part.x), lerp(walls.x, walls.y, part.x), part.y) / slope, 1e-3);
        const bool onFloor = normal.z > 0.5;
        const float hidden = inHole() ? 1 : saturate((w - wall - (onFloor ? 0.02 : 0.06 + min(texel / max(facing, 0.05), 0.5))) * (onFloor ? 30 : 8));
        [branch] if (hidden > 0) {
            const float half = size * 0.5, soft = clamp(0.4 * (w - wall) / wall / (texel * 2), 2, half * 0.035);
            const float2 place = tile * size + float2(12 - face + fmod(face, 3) * 0.5, floor(face / 3) * 0.5) * size;
            // Looked up farther off a wall the light grazes, or the coarse depth of its own face shows as teeth.
            const float3 e = d + normal * (onFloor ? 0 : (inHole() ? 2 : 8) * texel * sqrt(saturate(1 - facing * facing)));
            const float deep = max(abs(axis == 0 ? e.x : axis == 1 ? e.y : e.z), kNear);
            const float2 openView = float2(0.5, 0.5) + float2(0.5, -0.5) * kScale * (axis == 0 ? e.yz : axis == 1 ? e.zx : e.xy) / deep;
            const float behind = slope * (1 - kNear / max(deep - (onFloor ? 0.02 : 0.1), kNear));
            [unroll] for (k = 0; k < 8; ++k) {
                const float2 tap = clamp(openView * half + lampTap(k, 8) * soft, 1, half - 1) - 0.5;
                // Only what the closed window would hold back, not what gets around a wall's end.
                const float4 closed = poolShadowTexture.GatherRed(poolShadowSampler, (tile * size + floor(tap * 2 + 1) + 1) / atlas);
                const float4 opened = poolShadowTexture.GatherRed(poolShadowSampler, (place + floor(tap) + 1) / atlas);
                const float4 free = step(behind, opened);
                const float2 rest = frac(tap);
                const float2 edge = frac(tap * 2 + 1);
                const float4 shut = 1 - step(behind, closed);
                window += 0.125 * (inHole() ? 1 : lerp(lerp(shut.w, shut.z, edge.x), lerp(shut.x, shut.y, edge.x), edge.y)) *
                          lerp(lerp(free.w, free.z, rest.x), lerp(free.x, free.y, rest.x), rest.y);
            }
            window *= hidden;
        }
    }
    if ((open <= 0 || !shadows) && window <= 0) {
        return float3(0, 0, open);
    }

    // The ordinary views are too coarse for a face, so a lamp past those with a view of the Sim only knows the building.
    const bool onSim = wallMask.w > 1.5;
    if (onSim && own < 0) {
        return float3(0, window, open);
    }
    float2 corner0 = (tile + float2(6, 0)) * size;
    float side = size, least = 1;
    float2 tilt = float2(0, 0);  // how the surface's own depth changes a texel on
    [branch] if (own >= 0) {
        const float3 right = simViews[own * 3].xyz, up = simViews[own * 3 + 1].xyz, ahead = simViews[own * 3 + 2].xyz;
        const float fine = 2 * away / (length(right) * simMap.x);
        const float3 e = world + normal * (fine * 3 * sqrt(saturate(1 - facing * facing)) + 0.004) + toLamp * (fine + 0.006) - lampPlaces[i].xyz;
        const float depth = dot(ahead, e);
        const float2 place = float2(0.5, 0.5) + float2(0.5, -0.5) * float2(dot(right, e), dot(up, e)) / max(depth, kNear);
        if (depth > kNear && all(abs(place - 0.5) < 0.5)) {
            side = simMap.x;
            inTile = clamp(place * side, 1.5, side - 1.5) - 0.5;
            corner0 = float2(fmod(own, 24), floor(own / 24.0)) * side + float2(0, simMap.y);
            w = depth;
            texel = fine;
            most = 12;
            least = 2.5;
            const float square = max(dot(right, right), 1e-6), steep = max(facing, 0) / (facing * facing + 0.02);
            tilt = slope * kNear * 2 / (side * square * away) * steep * float2(dot(normal, right), -dot(normal, up));
        }
    }
    const float at = slope * (1 - kNear / w);
    float blockers = 0, sum = 0;
    // On a Sim the few looks of a floor's soft edge would show as teeth.
    const int searches = onSim ? 8 : 4, taps = onSim ? 16 : 5;
    // Skin spreads the light, so shadows on it are softer.
    const float lampSize = onSim ? 0.3 : kLampSize;
    const float wide = min(most, 1.5 * lampSize / texel);
    [loop] for (k = 0; k < searches; ++k) {
        const float2 tap = clamp(inTile + lampTap(k, searches) * wide + 0.5, 1, side - 1);
        const float4 held = poolShadowTexture.GatherRed(poolShadowSampler, (corner0 + tap) / atlas);
        const float4 blocks = step(held, at - 2e-5 + dot(tilt, tap - inTile - 0.5));
        blockers += dot(blocks, float4(1, 1, 1, 1));
        sum += dot(blocks, kNear / max(1 - held / slope, 1e-4));
    }
    if (blockers < 0.5) {
        return float3(0, window, open);
    }
    if (blockers > 15.5 && !onSim) {
        return float3(open, 0, open);
    }
    const float blocker = sum / blockers;
    const float soft = clamp(lampSize * max(w - blocker, 0) / max(blocker, kNear) / texel, least, most);
    float shaded = 0;
    [loop] for (k = 0; k < taps; ++k) {
        const float2 tap = clamp(inTile + lampTap(k, taps) * soft, 0.5, side - 1.5);
        const float2 first = floor(tap), rest = tap - first;
        const float4 blocks = step(poolShadowTexture.GatherRed(poolShadowSampler, (corner0 + first + 1) / atlas), at - 2e-5 + dot(tilt, tap - inTile));
        shaded += lerp(lerp(blocks.w, blocks.z, rest.x), lerp(blocks.x, blocks.y, rest.x), rest.y);
    }
    shaded /= taps;
    return float3(open * shaded, window * (1 - shaded), open);
}

// The picked lamps' light that things hold back from a surface, and `all` they would give it. `given` is all
// the light it has, `mapped` the lamps' part of its light map. `added` is what comes through windows, for a
// light map the brightest of them in its units, and `beams` what spot lights fill of the rest. A light map's
// lamps light floors and walls farther than things, and more evenly.
float3 lampsHeldBack(float3 world, float3 normal, float3 given, float3 mapped, bool inLightMap, bool outdoors, out float3 all, out float3 added, out float3 beams, out float deepened) {
    all = float3(0, 0, 0);
    added = float3(0, 0, 0);
    beams = float3(0, 0, 0);
    deepened = 0;
    float3 lost = float3(0, 0, 0);
    const float3 n = normalize(normal);
    [loop] for (int i = 0; i < 48; ++i) {
        const float3 v = lampPlaces[i].xyz - world;
        const float away = length(v);
        if (away >= lampMap.y || lampCones[i].z <= 0 || away < 1e-3) {
            continue;
        }
        const bool lights = inLightMap || (away < lampCones[i].w && fmod(floor((i < 24 ? skinLight.w : wallMask.z) / exp2(i % 24)), 2) > 0.5);
        bool windows = lampCones[i].y > 1.5 && (inLightMap || !lights);
        // A door's or window's part takes only what comes through from another room.
        if (windows && inHole()) {
            windows = fmod(floor((i < 24 ? -skinLight.y : -skinLight.z) / exp2(i % 24)), 2) > 0.5;
        }
        if (!lights && !windows) {
            continue;
        }
        const float3 toLamp = v / away;
        const float facing = dot(n, toLamp);
        // A wall outdoors passes a lamp's light on down as strong as it is a metre over the lamp's floor.
        const bool passedDown = outdoors && abs(n.z) < 0.5 && world.z < lampPlaces[i].w + 1;
        const float3 lit = passedDown ? float3(v.xy, lampPlaces[i].z - lampPlaces[i].w - 1) : v;
        const float square = max(dot(lit, lit), 1e-6);
        float reach = saturate(dot(n, lit) / sqrt(square) * (inLightMap ? 2.5 : 1)) / (1 + lampColors[i].w * (inLightMap ? 0.35 : 1) * square);
        float around = wallMask.w > 1.5 ? smoothstep(-0.6, 0.1, facing) * 0.5 / (1 + lampColors[i].w * square) : 0;
        if (fmod(lampCones[i].y, 2) > 0.5) {
            const float cone = saturate((dot(toLamp, lampAxes[i].xyz) - lampAxes[i].w) * lampCones[i].x);
            reach *= cone;
            around *= cone;
        }
        // Through a window or arch a floor is lit as the light map lights the one the lamp stands on, so the two meet,
        // and the frame around it like the wall it stands in.
        float3 thrown = float3(0, 0, 0);
        const bool asMapped = inLightMap || inHole();
        if (asMapped && windows) {
            if (fmod(lampCones[i].y, 2) > 0.5) {
                const float above = clamp(lampPlaces[i].z - lampPlaces[i].w, 0, 4.5);
                const float cone = saturate((dot(toLamp, lampAxes[i].xyz) - lampAxes[i].w) * lampCones[i].x);
                thrown = lampColors[i].rgb * (length(lampAxes[i].xyz) * min((1 + lampColors[i].w * above * above) * facing * cone / (1 + lampColors[i].w * away * away), 1));
            } else {
                const float along = length(float3(v.xy, max(lampPlaces[i].w - world.z, 0)));
                thrown = lampAxes[i].xyz * exp(-lampAxes[i].w * along) + lampCones[i].x;
            }
            // A wall's light map holds half as much.
            thrown = max(thrown, 0) * (!inLightMap ? saturate(facing * 2.5) : abs(n.z) < 0.5 ? 0.5 * saturate(facing * 2.5) : 1);
            windows = facing > 0 && any(thrown > (fmod(lampCones[i].y, 2) > 0.5 ? 0.01 : max(mapped * 0.2, 0.01)));
        }
        if (max(reach, around) <= 0.002 && !(asMapped && windows)) {
            continue;
        }
        int own = -1;
        if (wallMask.w > 1.5) {
            const int first = (int)(wallMask.w - 1.5) * 4;
            [unroll] for (int k = 0; k < 4; ++k) {
                own = abs(simViews[(first + k) * 3].w - (i + 1)) < 0.5 ? first + k : own;
            }
        }
        // Shadows fade before they end, and where the lamp gives little of the light.
        const float share = dot(lampColors[i].rgb, float3(1, 1, 1)) * max(reach, around) / max(dot(given, float3(1, 1, 1)), 0.01);
        // They reach down a foundation but not to the storey below, except on walls outdoors.
        const float down = passedDown ? 1 : saturate(world.z - lampPlaces[i].w + 2.5);
        const float fade = lampCones[i].z * saturate((1 - away / lampMap.y) * 4);
        windows = windows && (asMapped || share * fade > 0.03);
        const float shown = lights ? fade * down * saturate(share * (own >= 0 ? 24 : 9) - 1) : 0;
        if (shown <= 0 && !windows) {
            continue;
        }
        float3 blocked = lampBlocked(i, world, n, toLamp, away, facing, (inLightMap ? 28 : 3) * lampMap.x / 512, windows, shown > 0, own);
        // What the building hides down there is in shadow too. No other light is near, so the shadows get deeper.
        if (passedDown) {
            blocked.xz = world.z < lampPlaces[i].w ? float2(blocked.x + 1 - blocked.z, 1) : blocked.xz;
            blocked.x *= 1 + min(lampPlaces[i].w + 1 - world.z, 1);
        }
        all += lampColors[i].rgb * (reach * shown * blocked.z);
        lost += lampColors[i].rgb * (reach * shown * blocked.x);
        deepened = max(deepened, saturate(dot(lampColors[i].rgb, float3(1, 1, 1)) * around * 2 / max(dot(given, float3(1, 1, 1)), 0.01)) * shown * blocked.x);
        thrown *= fade * blocked.y;
        if (!asMapped) {
            added += lampColors[i].rgb * (reach * fade * blocked.y);
        } else if (inLightMap && fmod(lampCones[i].y, 2) > 0.5) {
            beams += thrown * saturate(1 - beams);
        } else {
            added = max(added, thrown);
        }
    }
    return lost;
}

// The scene's point at a point in the lit ground's lot frame.
float3 fromLot(float3 lot) {
    const float3 d = lot - float3(litGroundToLot[0].w, litGroundToLot[1].w, litGroundToLot[2].w);
    return litGroundToLot[0].xyz * d.x + litGroundToLot[1].xyz * d.y + litGroundToLot[2].xyz * d.z;
}

// Whether a Sim's or lot object's shadow from the sun falls on an outdoor floor point on `storey` (as
// their shadows count levels): a caster's blurred picture holds more than 100/255 there.
bool sunShadowAt(float3 world, float storey) {
    const int count = (int)shadowShade.w;
    [loop] for (int i = 0; i < count; ++i) {
        if (shadowCasters[i].w > 0.5 || abs(shadowCasters[i].z - storey) > 0.5) {
            continue;
        }
        const float4 p = mul(shadowCameras[i], float4(world, 1));
        if (abs(p.x) > 1 || abs(p.y) > 1) {
            continue;
        }
        const float2 inTile = clamp(float2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5), 0.5 / 128, 1 - 0.5 / 128);
        if (shadowTexture.SampleLevel(shadowSampler, shadowCasters[i].xy + inTile * 0.25, 0).a > 100.0 / 255) {
            return true;
        }
    }
    return objectShadowAt(world, storey, true);
}

// Not in the original game: bounce light, the light the lot's ground and floors send back up onto a
// surface at `world` facing `normal`. It reaches what faces down toward the floor under it, from the
// spot of floor it faces, and fades out by kBounceReach tiles above the floor.
static const float kLitPerTile = 2;  // scene::LitGround::kPerTile
static const float kBounceReach = 1.5;
// How much of the light that isn't the sun's is sent back, so sunlit ground stands out from shade
// (scene::LitGround::kRestSent).
static const float kRestSent = 0.5;
static const int kMostLitLevels = 8;  // storeys looked through, more than any lot has
// How much of a wall's light it sends, as for the light on floors that isn't the sun's.
static const float kWallSent = 0.2;
static const int kWallTexels = 3;  // scene::LitGround::kWallTexels

// The light the nearest walls on `level` send to a point (in the lot's frame) facing `n`, looking
// kBounceReach tiles along x and y each way. Each is taken by how much of what the point faces the
// wall's plane is, and fades out with distance. `blocked` gets how far the nearest wall is each way
// (+x, -x, +y, -y), far where there is none.
float3 wallBounce(float3 lot, float3 n, int level, int width, int height, out float4 blocked) {
    blocked = float4(100, 100, 100, 100);
    if (litGround[1].y < 0.5) {
        return float3(0, 0, 0);
    }
    const int across = width / (int)kLitPerTile + 1, along = height / (int)kLitPerTile + 1;
    const int perLevel = across * along * 2;
    const int wallsAt = 3 * (int)litGround[0].z * width * height;
    float3 sum = float3(0, 0, 0);
    [unroll] for (int d = 0; d < 4; ++d) {
        const bool onX = d < 2;
        const float dir = (d & 1) ? -1 : 1;
        const float toward = 0.5 + 0.5 * (onX ? n.x : n.y) * dir;
        const float at = onX ? lot.x : lot.y;
        const int first = dir > 0 ? (int)floor(at) + 1 : (int)floor(at);
        // The two rows of tiles nearest the point across the way it looks, blended by how near it
        // is to each, so the light doesn't step at the tiles' edges.
        const float across0 = (onX ? lot.y : lot.x) - 0.5;
        const int row0 = (int)floor(across0);
        const float blend = across0 - row0;
        [unroll] for (int r = 0; r < 2; ++r) {
            const int row = row0 + r;
            const float share = r == 0 ? 1 - blend : blend;
            [unroll] for (int k = 0; k < 2; ++k) {
                // A wall across x stands along y, at x = edge from (edge, row) to (edge, row + 1).
                const int edge = first + (int)dir * k;
                const float far = (edge - at) * dir;
                const int x = onX ? edge : row, y = onX ? row : edge;
                if (far > kBounceReach || x < 0 || y < 0 || x >= across || y >= along) {
                    break;
                }
                const int i = ((level * perLevel + (onX ? perLevel / 2 : 0)) + y * across + x) * kWallTexels;
                const float4 wall = ROW(litGroundMap, wallsAt + i);
                // Not above its top, so wall tops don't take their own sides' light.
                if (wall.z > 0.5 && lot.z > wall.x - 0.05 && lot.z < wall.y - 0.05) {
                    // The face looking back toward the point.
                    sum += ROW(litGroundMap, wallsAt + i + (dir > 0 ? 2 : 1)).rgb * toward * (1 - smoothstep(0, kBounceReach, far)) * share;
                    // Only the point's own row of tiles stops the floor's light being read past the wall.
                    if (row == (int)floor(onX ? lot.y : lot.x)) {
                        blocked[d] = far;
                    }
                    break;
                }
            }
        }
    }
    return sum * kWallSent;
}

float3 floorAndWallBounce(float3 world, float3 normal, float2 pixel) {
    const int levels = min((int)litGround[0].z, kMostLitLevels);
    if (levels <= 0) {
        return float3(0, 0, 0);
    }
    const float4 w = float4(world, 1);
    const float3 lot = float3(dot(litGroundToLot[0], w), dot(litGroundToLot[1], w), dot(litGroundToLot[2], w));
    const float3 n = normalize(float3(dot(litGroundToLot[0].xyz, normal), dot(litGroundToLot[1].xyz, normal), dot(litGroundToLot[2].xyz, normal)));
    // How much of what it faces is the floor below, as for an endless floor.
    const float facing = saturate(0.5 - 0.5 * n.z);
    const int width = (int)litGround[0].x, height = (int)litGround[0].y;
    const int2 under = int2(floor(lot.xy * kLitPerTile));
    if (under.x < 0 || under.y < 0 || under.x >= width || under.y >= height) {
        return float3(0, 0, 0);
    }
    // The highest floor at or below the point.
    int level = -1;
    float above = 0;
    for (int l = levels - 1; l >= 0; --l) {
        const float floorAt = ROW(litGroundMap, (l * height + under.y) * width + under.x).w;
        if (floorAt > -1000 && floorAt <= lot.z + 0.05) {
            level = l;
            above = max(lot.z - floorAt, 0);
            break;
        }
    }
    if (level < 0) {
        return float3(0, 0, 0);
    }
    float4 blocked;
    const float3 walls = wallBounce(lot, n, level, width, height, blocked);
    // Corners and contacts get less of it, as they see less of the floor and walls. Not on Sims, as
    // ambient occlusion isn't (see main).
    const float open = ambientOcclusion.y > 0.5 && simLighting < 0.5 ? occlusionTexture.Load(int3(pixel, 0)).x : 1;
    const float close = 1 - smoothstep(0, kBounceReach, above);
    if (facing * close <= 0) {
        return walls * open * litGround[0].w;
    }
    // The spot of floor it faces, out along its facing as far as it stands above it but short of a
    // wall, read between the four texels around it. Texels without floor count for nothing.
    // At least a little way out, so a surface standing on a wall's line reads its own side's floor.
    float2 reach = n.xy * clamp(above, 0.15, 1.0);
    reach.x = clamp(reach.x, -blocked.y + 0.1, blocked.x - 0.1);
    reach.y = clamp(reach.y, -blocked.w + 0.1, blocked.z - 0.1);
    const float2 spot = lot.xy + reach;
    const float2 at = spot * kLitPerTile - 0.5;
    const int restAt = levels * width * height;
    const int2 corner = int2(floor(at));
    const float2 f = at - corner;
    // The sun's part is taken away where Sims' and objects' shadows lie, tested at four points around
    // the spot so it fades across a shadow's edge.
    const float floorHeight = ROW(litGroundMap, (level * height + under.y) * width + under.x).w;
    float sunLeft = 0;
    [unroll] for (int s = 0; s < 4; ++s) {
        const float2 p = spot + float2(s == 0 ? -0.35 : s == 1 ? 0.35 : 0, s == 2 ? -0.35 : s == 3 ? 0.35 : 0);
        sunLeft += sunShadowAt(fromLot(float3(p, floorHeight)), litGround[1].x + level) ? 0 : 0.25;
    }
    // Only the floor of the spot's own room, so floor across a wall plays no part.
    const int2 near = clamp(int2(floor(spot * kLitPerTile)), int2(0, 0), int2(width - 1, height - 1));
    const float room = ROW(litGroundMap, restAt + (level * height + near.y) * width + near.x).a;
    float3 sum = float3(0, 0, 0);
    float weight = 0;
    [unroll] for (int k = 0; k < 4; ++k) {
        const int2 c = clamp(corner + int2(k & 1, k >> 1), int2(0, 0), int2(width - 1, height - 1));
        const float4 texel = ROW(litGroundMap, (level * height + c.y) * width + c.x);
        const float share = ((k & 1) ? f.x : 1 - f.x) * ((k >> 1) ? f.y : 1 - f.y);
        if (texel.w > -1000 && abs(ROW(litGroundMap, restAt + (level * height + c.y) * width + c.x).a - room) < 0.5) {
            // In a room, only how much it differs from the floors around it (see scene::LitGround::average).
            const float4 average = ROW(litGroundMap, 2 * restAt + (level * height + c.y) * width + c.x);
            sum += (texel.rgb * sunLeft + ROW(litGroundMap, restAt + (level * height + c.y) * width + c.x).rgb * kRestSent - average.rgb * average.a) * share;
            weight += share;
        }
    }
    const float3 ground = weight > 1e-4 ? sum / weight * facing * close : float3(0, 0, 0);
    return (ground + walls) * open * litGround[0].w;
}

// Bounce light at a point facing `normal`: the floors', walls' and objects' together.
float3 groundBounce(float3 world, float3 normal, float2 pixel) {
    float3 bounce = floorAndWallBounce(world, normal, pixel);
    // The objects' part, traced for the view's pixels at a quarter of its size (bounce.frag).
    if (ambientOcclusion.z > 0.5) {
        const float4 view = occlusionTexture.Load(int3(pixel, 0));
        const float open = ambientOcclusion.y > 0.5 && simLighting < 0.5 ? view.x : 1;
        bounce += view.yzw * open * litGround[0].w;
    }
    return bounce;
}

#endif

struct Input {
    float4 position : SV_Position;
    float3 normal : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float3 world : TEXCOORD2;
    float alpha : TEXCOORD3;
    float4 light : TEXCOORD4;
    float2 lightUv : TEXCOORD5;
    float3 color : TEXCOORD6;  // the vertices' color (white unless they have one)
    float3 lightVector0 : TEXCOORD7;
    float3 lightVector1 : TEXCOORD8;
    float3 lightVector2 : TEXCOORD9;
    float3 reflection : TEXCOORD10;
    float3 specular : TEXCOORD11;
    float3 skirtSun : TEXCOORD12;
#ifndef GL2
    float4 skinWrap : TEXCOORD13;
    float4 sunShare : TEXCOORD14;
#endif
    bool front : SV_IsFrontFace;
};

static float sunSeen = 1;  // how much of the sun reaches this point

// How much of light k the sun leaves here (pixelLightColors w is 1 for the sun).
float reaching(int k) {
    return pixelLightColors[k].w > 0.5 ? sunSeen : 1;
}

// The light of the lights lit per pixel, as the game's pixel shader adds it to the vertices': the
// normal from the normal map (normalized, straight out without one) against each light's
// interpolated tangent-space vector, clamped, times the light's colour.
float3 normalMappedLight(Input input) {
    const float3 n = normalMapped > 0.5 ? normalize(normalTexture.Sample(normalSampler, input.uv).xyz * 2 - 1) : float3(0, 0, 1);
    float3 sum = saturate(dot(n, input.lightVector0)) * pixelLightColors[0].rgb * reaching(0);
    if (pixelLightCount > 1.5) {
        sum += saturate(dot(n, input.lightVector1)) * pixelLightColors[1].rgb * reaching(1);
    }
    if (pixelLightCount > 2.5) {
        sum += saturate(dot(n, input.lightVector2)) * pixelLightColors[2].rgb * reaching(2);
    }
    return sum;
}

#ifndef GL2
// Not in the original game: how far past where the surface turns from a light its light reaches on
// skin lit softly (the same as in object_light.hlsli), and the colour that extra light takes, warmed
// as light that went through skin.
static const float kSkinWrap = 0.5;
static const float3 kSkinTint = float3(1.0, 0.45, 0.3);
// An alien's, blue for the blue blood of the game's lore.
static const float3 kAlienSkinTint = float3(0.25, 0.5, 1.0);
// The most soft skin light adds, as a share of the light already there, so skin in shade keeps its
// colour instead of turning red.
static const float kSkinMostAdded = 0.35;

// As skinBand in object_light.hlsli.
float skinBand(float facing) {
    const float t = 1 - saturate(facing * 2);
    return t * t;
}

// The light the lights lit per pixel add to normalMappedLight's on skin lit softly, each wrapped
// kSkinWrap further round. A light's vector is as long as how much of it gets there.
float3 skinWrapPixelLight(Input input) {
    const float3 n = normalMapped > 0.5 ? normalize(normalTexture.Sample(normalSampler, input.uv).xyz * 2 - 1) : float3(0, 0, 1);
    const float3 vectors[3] = {input.lightVector0, input.lightVector1, input.lightVector2};
    float3 sum = float3(0, 0, 0);
    [unroll] for (int i = 0; i < 3; ++i) {
        if (i < pixelLightCount - 0.5) {
            const float d = dot(n, vectors[i]);
            const float reach = length(vectors[i]);
            const float band = skinBand(reach > 1e-4 ? d / reach : 0);
            sum += (saturate((d + kSkinWrap * reach) / (1 + kSkinWrap)) - saturate(d)) * band * pixelLightColors[i].rgb;
        }
    }
    return sum;
}

// How much of the sun reaches a point of a pool's floor or wall past what the pool shadow map holds,
// 0 to 1: sixteen texels around it, each counted with the game's weight when its depth lies beyond
// the point's (less `bias`). The map covers only the lot's pools, so a point outside it is in the sun.
float poolSunAt(float3 world, float bias) {
    const float3 at = mul(poolShadow, float4(world, 1)).xyz;
    if (any(at.xy < 0) || any(at.xy > 1)) {
        return 1;
    }
    const float depth = at.z - bias;
    static const float kNear = 0.000244141, kFar = 0.000732422;
    static const float4 kWeights[4] = {float4(0.0479224, 0.0615335, 0.0615335, 0.0479224), float4(0.0615335, 0.0790106, 0.0790106, 0.0615335),
                                       float4(0.0615335, 0.0790106, 0.0790106, 0.0615335), float4(0.0479224, 0.0615335, 0.0615335, 0.0479224)};
    static const float kSteps[4] = {-kFar, -kNear, kNear, kFar};
    float sun = 0;
    [unroll] for (int j = 0; j < 4; ++j) {
        [unroll] for (int k = 0; k < 4; ++k) {
            const float stored = poolShadowTexture.SampleLevel(poolShadowSampler, at.xy + float2(kSteps[j], kSteps[k]), 0).r;
            sun += stored > depth ? kWeights[j][k] : 0;
        }
    }
    return sun;
}

float smoothNoise(float2 at) {
    const float2 cell = floor(at), f = at - cell;
    float4 v;
    [unroll] for (int i = 0; i < 4; ++i) {
        const uint2 corner = (uint2)((int2)cell + int2(i & 1, i >> 1));
        uint h = corner.x * 0x8da6b343u ^ corner.y * 0xd8163841u;
        h = (h ^ (h >> 15)) * 0x2c1b3c6du;
        h = (h ^ (h >> 12)) * 0x297a2d39u;
        v[i] = ((h ^ (h >> 15)) & 0xffff) / 65535.0;
    }
    const float2 t = f * f * (3 - 2 * f);
    return lerp(lerp(v.x, v.y, t.x), lerp(v.z, v.w, t.x), t.y);
}

// Not in the original game: caustics over a pool-style sea's bottom. The darker of two copies of the
// pools' tile hides how often it repeats along a coast.
float3 seaCaustics(float2 at, float2 lot) {
    const float time = poolSun.w;
    const float2 first = 0.3 * at;
    const float2 second = 0.19 * float2(0.8 * at.x - 0.6 * at.y, 0.6 * at.x + 0.8 * at.y) + time * float2(0.013, 0.008);
    const float3 caustic = min(causticsTexture.Sample(causticsSampler, first).rgb, causticsTexture.Sample(causticsSampler, second).rgb);
    // The darker of two is dimmer than one. From far off both blur to the tile's average, which is not.
    const float texels = 64 * max(length(ddx(first)), length(ddy(first)));
    const float gain = lerp(1.6, 1, saturate(log2(max(texels, 1)) / 4));
    const float patches = 0.65 * smoothNoise(lot / 42 + time * 0.01) + 0.35 * smoothNoise(lot / 15 - time * 0.02);
    return caustic * gain * lerp(0.2, 0.85, smoothstep(0.25, 0.75, patches));
}

// A pool's floor or wall as the game's caustics shaders draw it: the texture lit by the light map
// at night (by day by half, so as it is), most of it whatever the sun, the rest and the caustics
// tile where the sun reaches. On walls only faces toward the sun get it, and the caustics fade
// toward the wall's top.
float4 poolCaustics(Input input, float4 texel, float3 map) {
    const float3 base = hasTexture > 0.5 ? texel.rgb : color.rgb;
    const float3 lightMapped = caustics.y < 0.5 ? map : float3(0.5, 0.5, 0.5);
    const float3 result = base * saturate(lightMapped * 2);
    const float3 lot = mul(toLot, float4(input.world, 1)).xyz;
    const float3 textureLight = caustics.yzw;
    if (caustics.x > 2.5) {
        // The ground under a pond drawn like a pool (not in the original game): the floors' caustics
        // alone, added over it. The pattern is cast along the sun, so it lies unbroken over the bottom
        // and the banks, and fades softly to a third on banks turned from the sun.
        const float3 toSun = normalize(mul((float3x3)toLot, poolSun.xyz));
        const float3 across = normalize(cross(toSun, abs(toSun.z) < 0.99 ? float3(0, 0, 1) : float3(1, 0, 0)));
        const float3 along = cross(toSun, across);
        const float2 at = float2(dot(lot, across), dot(lot, along));
        const float3 caustic = caustics.x > 3.5 ? seaCaustics(at, lot.xy) : causticsTexture.Sample(causticsSampler, 0.3 * at).rgb;
        const float facing = saturate(dot(normalize(mul((float3x3)toLot, input.normal)), toSun));
        // The vertex alpha is the depth under the water over 0.75: 0 at the waterline, 1 at 0.75 down.
        // The murky water dims them deeper down.
        const float murk = exp(-0.45 * max(input.alpha, 0));
        // A beach sea's (4) light steep faces as fully as the bottom.
        const float turned = caustics.x > 3.5 ? 1 : lerp(0.35, 1, sqrt(facing));
        // The sea's come in slowly from the waterline, where its water is still too clear to see.
        const float shore = caustics.x > 3.5 ? smoothstep(0.05, 1, input.alpha) : saturate(input.alpha);
        // The sea is too wide for the shadow map to show a shadow's shape.
        const float sun = (caustics.x > 3.5 ? 1 : poolSunAt(input.world, 0.003)) * turned * shore * murk;
        return float4(caustic * sun * textureLight, 1);
    }
    if (caustics.x < 1.5) {
        const float2 uv = 0.3 * float2(lot.x - lot.y, lot.x + lot.y);
        const float sun = poolSunAt(input.world, 0.003);
        const float3 caustic = causticsTexture.Sample(causticsSampler, uv).rgb;
        return float4(result * 0.9 + caustic * sun * textureLight + 0.1 * result * sun, texel.a);
    }
    const float2 uv = 0.3 * float2(lot.x - 2.5 * lot.y, lot.x + lot.y + lot.z);
    const float sun = poolSunAt(input.world, 0.011) * input.skirtSun.x;
    const float3 caustic = causticsTexture.Sample(causticsSampler, uv).rgb;
    return float4(result * 0.8 + caustic * textureLight * sun * input.uv.y + 0.2 * result * sun, texel.a);
}
#endif

#ifndef GL2
// A ground picture and its detail texture without their repeats. The detail repeats many times over
// the picture, so it is slid on its own.
float3 groundWithoutRepeats(float2 uv) {
    const GroundTiling at = groundTilingAt(uv);
    const float3 ground = mixGroundTiling(baseTexture.SampleGrad(baseSampler, at.first, at.dx, at.dy),
                                          baseTexture.SampleGrad(baseSampler, at.second, at.dx, at.dy), at.blend).rgb;
    if (terrainTexture.y < 0.5) {
        return ground;
    }
    const GroundTiling near = groundTilingAt(uv * terrainTexture.z);
    const float4 detail = mixGroundTiling(detailTexture.SampleGrad(detailSampler, near.first, near.dx, near.dy),
                                          detailTexture.SampleGrad(detailSampler, near.second, near.dx, near.dy), near.blend);
    return lerp(ground, detail.rgb, detail.a);
}
#endif

// The light on the surface `shade` drew, for the snow over it: the light itself, and the part of it that
// the projected shadows leave.
static float3 surfaceLight = float3(1, 1, 1);
static float3 surfaceShadow = float3(1, 1, 1);
// How much of the sun the buildings let through to it.
static float surfaceSun = 1;
// Where deep snow faces, its bumps included. Zero for other snow.
static float3 snowFacing = float3(0, 0, 0);

#ifndef GL2
uint mixed(uint n) {
    n = (n ^ 61) ^ (n >> 16);
    n *= 9;
    n ^= n >> 4;
    n *= 0x27d4eb2d;
    return n ^ (n >> 15);
}

// The glint in one of the squares of `size` tiles the snow is split in, each with one ice crystal that
// faces its own way: its colour, and how much of it shows. `toPixels` turns a distance on the ground into pixels, so a glint stays a small dot.
float4 glintIn(float2 at, float size, float2x2 toPixels, float3 halfway) {
    const int2 square = int2(floor(at / size));
    uint n = mixed(uint(square.x) ^ mixed(uint(square.y)));
    float4 random;
    for (int i = 0; i < 4; ++i) {
        random[i] = (n & 0xffff) / 65535.0;
        n = mixed(n + 0x9e3779b9);
    }
    const float2 crystal = (square + 0.25 + 0.5 * random.xy) * size;
    const float big = frac(random.x * 61);
    // White on white is hard to see, so by day the glints are bigger, more and hardly coloured.
    const bool day = snow.y < 0.5;
    const float dotSize = (day ? 1.4 : 0.9) + 1.2 * big * big * big;
    const float shown = saturate(dotSize + 0.5 - length(mul(toPixels, at - crystal)));
    const float up = lerp(0.5, 1, random.z), turn = random.w * 6.2831853, side = sqrt(1 - up * up);
    const float facing = dot(float3(side * cos(turn), side * sin(turn), up), halfway);
    // Ice splits the light a little, so some glints are faintly coloured.
    const float3 hue = 0.5 + 0.5 * cos(6.2831853 * (frac(random.y * 37) + float3(0, 0.33, 0.67)));
    return float4(lerp(float3(1, 1, 1), hue, day ? 0.12 : 0.35), shown * (day ? smoothstep(0.988, 0.994, facing) : smoothstep(0.995, 0.999, facing)));
}

// The shine of icy snow: broad towards the light's reflection, and faint all over where it is seen from low.
float3 icySheen(float3 toEye, float sunThrough) {
    // Weaker by day on the ground, which is so bright that its bumps would be lost in white.
    const bool day = snow.y < 0.5, roof = snow.x > 5.5;
    // The f keeps dxc from choosing between these as doubles, which many graphics cards don't have.
    const float kSharpness = 24, sunShine = !day ? (roof ? 0.07f : 0.15f) : roof ? 0.04f : 0.03f, skyShine = !day ? (roof ? 0.03f : 0.06f) : roof ? 0.025f : 0.02f;
    const float facing = saturate(dot(snowFacing, normalize(shimmer.xyz + toEye)));
    const float low = 1 - saturate(dot(snowFacing, toEye));
    const float shine = pow(facing, kSharpness) * sunShine * saturate(dot(snowFacing, shimmer.xyz) * 4) * sunThrough + low * low * low * skyShine;
    return shine * saturate(snowTint.rgb);
}

// Snow with its sheen and glints, as strong as `amount`. Squares grow with the distance, so far glints don't flicker,
// and beyond that the glints fade.
float3 withGlints(Input input, float3 under, float amount) {
    // Deep snow by day is nearly white, so all of it is taken down a little for its glints to stand out.
    const bool deep = (snow.x > 1.5 && snow.x < 2.5) || (snow.x > 5.5 && snow.x < 6.5);
    if (deep && snow.y < 0.5) {
        under *= 0.93;
    }
    const float2 at = input.world.xy;
    const float2 across = ddx(at), down = ddy(at);
    const float area = across.x * down.y - across.y * down.x;
    const float3 toEye = shimmerEye.xyz - input.world;
    const float away = length(toEye);
    if (deep) {
        under = saturate(under + icySheen(toEye / away, surfaceSun * surfaceShadow.g));
    }
    const float kNear = 45, kFar = 130;
    const float sun = smoothstep(0.1, 0.65, dot(normalize(input.normal), shimmer.xyz)) * surfaceSun * surfaceShadow.g;
    const float strength = amount * sun * (1 - smoothstep(kNear, kFar, away));
    if (strength <= 0 || abs(area) < 1e-12) {
        return under;
    }
    const float2x2 toPixels = float2x2(down.y, -down.x, -across.y, across.x) / area;
    const float3 halfway = normalize(shimmer.xyz + toEye / away);
    const float kPixels = 7, kSmallest = 1.0 / 32;
    const float step = log2(max(max(length(across), length(down)) * kPixels, kSmallest));
    const float size = exp2(floor(step));
    const float4 glint = lerp(glintIn(at, size, toPixels, halfway), glintIn(at, size * 2, toPixels, halfway), frac(step));
    if (snow.y > 0.5) {
        const float3 moon = snowAmbient.rgb / max(max(snowAmbient.r, snowAmbient.g), max(snowAmbient.b, 0.01)) * 0.35 + 0.35;
        return lerp(under, max(under, moon * glint.rgb), saturate(glint.a * strength));
    }
    return lerp(under, glint.rgb, saturate(glint.a * strength));
}
#endif

// One of the thin layer's pictures on the ground.
float4 snowPicture(Texture2D<float4> picture, SamplerState pictureSampler, float2 uv) {
#ifndef GL2
    if (snowRepeat.z > 0.5) {
        const GroundTiling at = groundTilingAt(uv);
        return mixGroundTiling(picture.SampleGrad(pictureSampler, at.first, at.dx, at.dy), picture.SampleGrad(pictureSampler, at.second, at.dx, at.dy),
                               at.blend);
    }
#endif
    return picture.Sample(pictureSampler, uv);
}

// Snow as the original's snow shaders draw it, over the surface's own colour `under`. The thin layer is
// two pictures added, by day as bright as they are and at night under the surface's light. Deep snow is
// its normal map at two sizes under the sun, bluish at night.
float4 withSnow(Input input, float4 under) {
    if (snow.x > 6.5) {
        // By how far the object's own side faces up, with uneven edges.
        const float2 at = input.skirtSun.xy;
        const float noise = (detailTexture.Sample(detailSampler, at * 7).r + detailTexture.Sample(detailSampler, at * 5).r) * 0.5;
        const float sun = dot(normalize(input.normal), sunDirection.xyz) * snowAmbient.w;
        return float4(lerp(under.rgb, saturate(sun * snowTint.rgb + snowAmbient.rgb), saturate(input.skirtSun.z * 2 - noise)), under.a);
    }
    if (snow.x > 5.5) {
        const float3 bump = normalTexture.Sample(normalSampler, input.uv).xyz + normalTexture.Sample(normalSampler, input.uv * 0.4).xyz - 1;
        const float3 n = normalize(input.normal);
        // The bumps run along the slope and down it.
        const float3 along = dot(n.xy, n.xy) > 1e-6 ? normalize(float3(-n.y, n.x, 0)) : float3(-1, 0, 0);
        const float3 down = normalize(cross(n, along));
        const float3 toSun = normalize(float3(dot(sunDirection.xyz, along), dot(sunDirection.xyz, down), dot(sunDirection.xyz, n)));
        snowFacing = normalize(bump.x * along + bump.y * down + bump.z * n);
        return float4(saturate((lerp(snowTint.w, 1, saturate(dot(toSun, bump))) * 0.6 * float3(0.9, 0.9, 1) + snowAmbient.rgb * 0.8) * snowTint.rgb), under.a);
    }
    if (snow.x > 4.5) {
        // The roof's light holds the roof's colour and four times the ambient light. Snow is white under each once.
        const float4 thin = normalTexture.Sample(normalSampler, input.world.xy * snowRepeat.x);
        const float3 light = saturate(input.light.rgb / max(color.rgb, 0.01) - 3 * snowAmbient.rgb);
        return float4(lerp(under.rgb, saturate(thin.rgb * light + snowTint.rgb), thin.a), under.a);
    }
    if (snow.x > 1.5 && snow.x < 2.5) {
        if (snowRepeat.w > 0.5) {
            // As see-through as the square of the distance to the ground under the cursor, in tiles.
            const float3 away = input.world - snowRepeat.xyz;
            const float seen = dot(away, away);
            if (snowRepeat.w > 1.5 ? seen >= 1 || seen <= 5.0 / 255 : seen < 1) {
                discard;
            }
            under.a *= saturate(seen);
        }
        const float3 bump = normalTexture.Sample(normalSampler, input.world.xy).xyz + normalTexture.Sample(normalSampler, input.world.xy * 0.4).xyz - 1;
        const float3 n = normalize(input.normal);
        const float3 across = normalize(cross(n, float3(1, 0, 0)));
        const float3 toSun = normalize(float3(sunDirection.x, dot(sunDirection.xyz, across), dot(sunDirection.xyz, n)));
        snowFacing = normalize(float3(bump.x, 0, 0) + bump.y * across + bump.z * n);
        return float4(saturate(saturate(dot(toSun, bump)) * snowTint.rgb + snowAmbient.rgb * 0.3) * surfaceShadow, under.a);
    }
    float4 thin = saturate(snowPicture(normalTexture, normalSampler, input.world.xy * snowRepeat.x) +
                           snowPicture(maskTexture, maskSampler, input.world.xy * snowRepeat.y) * snow.z);
    // The original gives a lot's snow the light map alone, about half the light of the snow around it.
    const float3 nightLight = snow.w > 0.5 ? saturate(surfaceLight * lightMap.x) : surfaceLight;
    thin.rgb *= snow.y > 0.5 ? nightLight : surfaceShadow;
    if (snow.x > 3.5) {
        return thin;
    }
    if (snow.x < 1.5) {
        return float4(lerp(under.rgb, thin.rgb, thin.a), under.a);
    }
    const float alpha = 1 - (1 - thin.a * input.alpha) * (1 - under.a);
    return float4(lerp(under.rgb * under.a, thin.rgb, thin.a * input.alpha) / max(alpha, 0.001), alpha);
}

float4 shade(Input input) {
    // As the game's walls: a hole where the mask's alpha is below half.
    if (wallMask.x > 0.5) {
        const float2 maskUv = float2(wallMask.y > 0.5 ? 1 - input.uv.x : input.uv.x, input.uv.y);
        if (maskTexture.Sample(maskSampler, maskUv).a < 0.5) {
            discard;
        }
    }
    float4 texel = hasTexture > 0.5 ? baseTexture.Sample(baseSampler, input.uv) : float4(1, 1, 1, 1);
    // Clothes composited over a Sim's skin keep in their alpha how much skin shows, and nothing else.
    const float skin = skinLight.y > 0.5 ? texel.a : 1;
    if (skinLight.y > 0.5) {
        texel.a = 1;
    }
#ifndef GL2
    if (terrainTexture.w > 0.5 && hasTexture > 0.5) {
        texel.rgb = groundWithoutRepeats(input.uv);
        if (terrainTexture.x > 0.5) {
            texel.a = 1;
        }
    } else
#endif
    // As the game's lot terrain: the detail over the texture by the detail's alpha.
    if (terrainTexture.x > 0.5) {
        if (terrainTexture.y > 0.5) {
            const float4 detail = detailTexture.Sample(detailSampler, input.uv * terrainTexture.z);
            texel.rgb = detail.a * detail.rgb + (1 - detail.a) * texel.rgb;
        }
        texel.a = 1;
    }
    if (alphaReplicate > 0.5) {
        texel.rgb = saturate(texel.aaa * alphaReplicate);
    }
    if (sunDirection.w > 2.5) {
        texel.rgb *= saturate(1 - input.uv.x);
    } else if (sunDirection.w > 0.5) {
        texel.rgb = float3(1, 1, 1);
        if (sunDirection.w > 1.5) {
            const float facing = abs(dot(normalize(input.normal), cameraForward.xyz));
            texel.a *= floor(clamp(285 * pow(facing, 5) - 30, 0, 255)) / 255;
        }
    }
    float4 albedo = color * texel;
    albedo.rgb *= input.color;
    albedo.a *= input.alpha;
    if (albedo.a < alphaCutoff) {
        discard;
    }
#ifndef GL2
    // The pools' caustics alone over ground with no light map of its own (a beach sea drawn with
    // them, not in the original game).
    if (caustics.x > 2.5 && lightMap.x <= 0) {
        float4 added = poolCaustics(input, texel, float3(0, 0, 0));
        // Under a pool-style sea the ground is hazed as it is drawn, so the sea's caustics are dimmed
        // by the haze over them. In lot view they darken with depth first, as the ground does.
        if (underwater.w > 0.5 && caustics.x > 3.5) {
            if (underwater.w > 1.5 && underwater.z > 0.5) {
                added.rgb *= underwaterAt(input.world.z);
            }
            const float2 depth = seaHazeDepth(input.world);
            added.rgb *= poolSeaClear(depth.x, depth.y);
        }
        return added;
    }
#endif
    // A lot's floor or wall, as the game draws it: its texture (floors: times the material's diffuse,
    // walls: alone) times the light map times 2, and no other light. The game draws walls and floors
    // with its own light-mapped material, so a pattern whose material is unlit is light-mapped too.
    if (lightMap.x > 0) {
        const float3 base = lightMap.y > 0.5 && hasTexture > 0.5 ? texel.rgb : albedo.rgb;
        float4 map = lightMapTexture.Sample(lightMapSampler, input.lightUv);
        if (lightMapFade < 1) {
            map = lerp(lightMapFromTexture.Sample(lightMapFromSampler, input.lightUv), map, lightMapFade);
        }
        float3 lit = map.rgb;
        float3 kept = float3(1, 1, 1);
#ifndef GL2
        // The light map holds the sun as if nothing blocked it, and its alpha how much of it. A
        // neighbor's alpha is the square root of how much gets past the buildings.
        if (sunSplit.w > 0.5) {
            const float3 facingNormal = input.front ? input.normal : -input.normal;
            const float facing = saturate(dot(normalize(facingNormal), sunMapToSun.xyz));
            const float held = sunSplit.w > 1.5 ? map.a * map.a * facing : map.a;
            // Indoors the map holds no sun, and what comes in at the windows is added.
            const float missing = sunSplit.w < 1.5 && sunMapSize.x > 0 ? max(facing - held, 0) : 0;
            sunSeen = held + missing > 0 && sunMapSize.x > 0 ? sunReaching(input.world, facingNormal, held > 0 ? 1 : 0) : 1;
            lit = max(lit - sunSplit.rgb * (held * (1 - sunSeen) - missing * sunSeen), 0);
            kept = lit / max(map.rgb, 1.0 / 255);
        }
        if (caustics.x > 0.5) {
            return poolCaustics(input, texel, lit);
        }
        if (wallMask.w > 0.5) {
            // The light map holds each lamp's light among the rest, and the brightest of what overlaps. The
            // incidence map's alpha is how much of it lamps gave, so a shadow takes no more than that.
            const float kMostHeld = 0.45;
            const float mapped = incidenceTexture.Sample(incidenceSampler, input.lightUv).a;
            float3 lamps, thrown, beams;
            float deepened;
            startLampBlock(input.position.xy);
            float3 lost = lampsHeldBack(input.world, input.front ? input.normal : -input.normal, lit * lightMap.x, map.rgb * mapped, true, sunSplit.w > 0.5 && map.a > 0.002, lamps, thrown, beams, deepened);
            beams = acrossBlock(beams, input.position.xy);
            lost = acrossBlock(lost, input.position.xy);
            thrown = acrossBlock(thrown, input.position.xy);
            // The same share of every colour, so that night light doesn't turn a shadow blue.
            const float all = max(dot(lit, float3(1, 1, 1)), 1.0 / 255);
            const float lamplit = min(mapped * dot(map.rgb, float3(1, 1, 1)), all);
            const float held = clamp(dot(lost, float3(1, 1, 1)) / max(max(lamplit * lightMap.x, dot(lamps, float3(1, 1, 1))), 3.0 / 255), 0, 2);
            const float through = 1 - kMostHeld * held * lamplit / all;
            thrown = max(thrown, map.rgb * mapped * through);
            lit = lit * through + thrown - map.rgb * mapped * through + beams * saturate(1 - thrown);
            kept *= through;
        }
#endif
        const float3 shadow = simShadow(input.world, map.a);
        surfaceSun = sunSplit.w > 1.5 ? min(sunSeen, map.a) : sunSplit.w > 0.5 ? sunSeen : map.a;
        surfaceLight = lit * shadow;
        surfaceShadow = shadow * kept;
        // A bump-mapped floor or wall: times how much the normal map faces the incidence map's
        // direction (where the light map grows brighter, straight out where it is even).
        float bump = 1;
        if (lightMap.w > 0.5) {
            const float3 n = normalTexture.Sample(normalSampler, input.uv).xyz * 2 - 1;
            const float3 toward = incidenceTexture.Sample(incidenceSampler, input.lightUv).xyz * 2 - 1;
            bump = saturate(dot(n, toward));
        }
        // The lot's terrain: darkened by its light map (a multiply pass in the game, so at most 1).
        if (lightMap.z > 0.5) {
            return float4(base * saturate(lit * lightMap.x) * shadow, albedo.a);
        }
        float3 wallLit = saturate(base * lit * lightMap.x * bump) * shadow;
#ifndef GL2
        // Bounce light is added past the light map's limit, so walls in full light show it too. It
        // takes light away beside darker things, never past none.
        wallLit = max(wallLit + base * groundBounce(input.world, input.front ? input.normal : -input.normal, input.position.xy), 0);
#endif
        return float4(wallLit, albedo.a);
    }
    if (unlit > 0.5) {
        return albedo;
    }
#ifndef GL2
    if (sunSplit.w > 2.5) {
        const float3 facingNormal = input.front ? input.normal : -input.normal;
        const float facing = saturate(dot(normalize(facingNormal), sunMapToSun.xyz));
        if (sunMapSize.x > 0 && facing > 0 && input.light.w > 0.5) {
            input.light.rgb += sunSplit.rgb * (facing * sunReaching(input.world, facingNormal, 0));
        }
    } else if (sunSplit.w > 0.5 && sunMapSize.x > 0 && (any(input.sunShare.rgb > 0) || pixelLightCount > 0.5)) {
        sunSeen = sunReaching(input.world, input.front ? input.normal : -input.normal, 1);
        input.light.rgb = max(input.light.rgb - input.sunShare.rgb * (1 - sunSeen), 0);
    }
#endif
    // A family thumbnail: the texture times the light, which already holds the material's diffuse.
    if (input.light.w > 1.5) {
        return float4((hasTexture > 0.5 ? texel.rgb : color.rgb) * input.light.rgb, albedo.a);
    }
    if (input.light.w > 0.5) {
        float3 pixel = pixelLightCount > 0.5 ? normalMappedLight(input) : float3(0, 0, 0);
#ifndef GL2
        float lampShade = 1;
        if (wallMask.w > 0.5) {
            float3 lamps, thrown, beams;
            float deepened;
            startLampBlock(input.position.xy);
            float3 lost = lampsHeldBack(input.world, input.front ? input.normal : -input.normal, input.light.rgb + pixel, float3(0, 0, 0), false, false, lamps, thrown, beams, deepened);
            lost = acrossBlock(lost, input.position.xy);
            thrown = acrossBlock(thrown, input.position.xy);
            // Most of a Sim's light comes from no lamp in particular, so the shadows are deepened to show on faces, as
            // much on skin turned away from the lamp, or a line shows where the two meet.
            deepened = acrossBlock(deepened, input.position.xy).x;
            const float3 through = (1 - saturate(lost / max(max(input.light.rgb + pixel, lamps), 1.0 / 255))) * (1 - 0.2 * saturate(deepened));
            input.light.rgb = input.light.rgb * through + thrown;
            input.skinWrap.rgb *= through;
            pixel *= through;
            lampShade = max(dot(through, float3(1, 1, 1)) / 3, 0.3);
        }
#endif
        // A Sim: the vertex light times the diffuse scaled by 0.8, the per-pixel light times 0.8
        // alone, then the texture (the diffuse stands in for a missing one).
        if (simLighting > 0.5) {
            const float3 base = (hasTexture > 0.5 ? texel.rgb : color.rgb) * input.color;
            float3 lit = input.light.rgb * color.rgb * 0.8 + pixel * 0.8;
#ifndef GL2
            if (skinLight.x > 0.5) {
                const float3 wrapped = input.skinWrap.rgb * color.rgb + (pixelLightCount > 0.5 ? skinWrapPixelLight(input) : float3(0, 0, 0));
                const float3 tint = skinLight.z > 0.5 ? kAlienSkinTint : kSkinTint;
                const float3 wanted = skin * input.skinWrap.w * tint * wrapped * 0.8;
                const float3 most = lit * kSkinMostAdded;
                // Eased toward its limits instead of cut off at them, since a cut draws a line across
                // the face where it starts. It fades out as skin nears full light, so bright skin keeps
                // its colour instead of turning orange.
                const float3 added = wanted * most / max(wanted + most, 1e-4);
                lit += added * (1 - smoothstep(0.6, 1.0, lit));
            }
            lit = max(lit + groundBounce(input.world, input.front ? input.normal : -input.normal, input.position.xy), 0);
            // Lamp shadows on a Sim take a richer colour of what they fall on, as light goes round inside skin.
            const float3 hue = base / max(max(base.r, max(base.g, base.b)), 1e-3);
            lit *= pow(lampShade, 0.75 * (dot(hue, float3(1, 1, 1)) / 3 - hue));
#endif
            return float4(base * lit, albedo.a);
        }
        float3 light = input.light.rgb + pixel;
#ifndef GL2
        // A lot skirt: the lot's lamps and windows light it past the lot's edge, at most to full light
        // as on the lot's terrain, and the buildings' shadow takes the sun's share of its light away
        // by how little of the sun gets through (the alpha).
        if (skirtLamps[2].x > 0) {
            const float4 w = float4(input.world, 1);
            const float2 at = float2(dot(skirtLamps[0], w), dot(skirtLamps[1], w));
            float4 map = lightMapTexture.Sample(lightMapSampler, at);
            if (lightMapFade < 1) {
                map = lerp(lightMapFromTexture.Sample(lightMapFromSampler, at), map, lightMapFade);
            }
            // The neighbors' houses shade it too (not in the original game), from their own picture
            // in the incidence map's place.
            float sunThrough = map.a;
            if (sunSplit.w > 0.5 && sunMapSize.x > 0) {
                sunThrough = sunReaching(input.world, input.normal, sunThrough);
            }
            if (skirtLamps[2].y > 0) {
                const float2 street = float2(dot(streetShadow[0], w), dot(streetShadow[1], w));
                sunThrough = min(sunThrough, incidenceTexture.Sample(incidenceSampler, street).a);
            }
            const float3 whole = saturate(light + map.rgb * skirtLamps[2].x);
            light = saturate(light - (1 - sunThrough) * input.skirtSun + map.rgb * skirtLamps[2].x);
            const float3 kept = sunSplit.w > 0.5 ? light / max(whole, 1.0 / 255) : float3(1, 1, 1);
            // The Sims' and lot objects' shadows from the sun go on past the lot's edge too, fading
            // where the buildings already shade the sun (the game's stop at the edge).
            surfaceShadow = simShadow(input.world, sunThrough);
            light *= surfaceShadow;
            // Snow takes it from here, as on the lot.
            surfaceShadow *= kept;
            surfaceSun = sunThrough;
        }
        light = max(light + groundBounce(input.world, input.front ? input.normal : -input.normal, input.position.xy), 0);
#endif
        surfaceLight = light;
        return float4(albedo.rgb * light, albedo.a);
    }
    float3 n = normalize(input.normal);
    if (!input.front) {
        n = -n;  // two-sided surfaces light their back as a front
    }
    // Sky from above, a little light from the ground, and the sun.
    const float sky = lerp(0.45, 0.85, saturate(n.z * 0.5 + 0.5));
    const float sun = saturate(dot(n, sunDirection.xyz)) * 0.75;
    return float4(albedo.rgb * (sky + sun), albedo.a);
}

// A highlighted floor or wall tile as the game's highlight shaders draw it, its selection texture's
// alpha `a` at `tile`: a floor twice its pattern by `a` plus the grey by 1 - a, a wall its pattern by
// `a` plus the grey. No light map, light or shadow reaches it.
float4 highlightedTile(Input input, float2 tile) {
    if (wallMask.x > 0.5) {
        const float2 maskUv = float2(wallMask.y > 0.5 ? 1 - input.uv.x : input.uv.x, input.uv.y);
        if (maskTexture.Sample(maskSampler, maskUv).a < 0.5) {
            discard;
        }
    }
    const float3 base = hasTexture > 0.5 ? baseTexture.Sample(baseSampler, input.uv).rgb : float3(1, 1, 1);
    const float a = detailTexture.Sample(detailSampler, tile).a;
    const float3 shown = highlight.x < 1.5 ? 2 * base * a + highlight.y * (1 - a) : base * a + highlight.y;
    return float4(saturate(shown), 1);
}

// A cel-shaded material, as the game's CelShadedMaterial: the colour ramp at the vertices' light
// (in `specular`, see celShadeLight) times the diffuse, then the base texture, the rim and the highlight,
// each laid over by its ramp's alpha. Its outline is its colour alone. The ramps are bound where the
// normal map, the incidence map and the wall mask go, which this material has none of.
float4 celShaded(Input input) {
    if (cel.x > 1.5) {
        return color;
    }
    const float row = cel.w > 0.5 ? input.alpha : input.uv.y;
    const float4 ramp = normalTexture.Sample(normalSampler, float2(input.specular.x, row));
    float3 rgb;
    float alpha = ramp.a;
    if (hasTexture > 0.5) {
        // The material script scales the diffuse by a quarter and the texture by four, each step
        // kept within 0..1.
        const float4 base = baseTexture.Sample(baseSampler, input.uv);
        rgb = saturate(4 * base.rgb * saturate(ramp.rgb * color.rgb * 0.25));
        alpha *= base.a;
    } else {
        rgb = saturate(ramp.rgb * color.rgb);
    }
    if (cel.y > 0.5) {
        const float4 edge = incidenceTexture.Sample(incidenceSampler, float2(input.specular.y, 0));
        rgb = cel.y > 1.5 ? lerp(edge.rgb, rgb, edge.a) : lerp(rgb, edge.rgb, edge.a);
    }
    if (cel.z > 0.5) {
        const float4 shine = maskTexture.Sample(maskSampler, float2(input.specular.z, 0));
        rgb = lerp(rgb, shine.rgb, shine.a);
    }
    return float4(rgb, alpha);
}

float2 shownUv(float2 uv) { return uv * uvTile.xy + uv.yx * float2(cameraUp.w, cameraForward.w) + uvTile.zw; }

// The specular, then the environment cube, are added over the lit colour, leaving its alpha. The
// cube's colour scale already holds the texture light.
float4 main(Input input) : SV_Target {
    if (cel.x > 0.5) {
        return celShaded(input);
    }
    if (highlight.x > 0.5) {
        const float4 at = float4(input.world, 1);
        const float2 tile = float2(dot(highlightToTile[0], at), dot(highlightToTile[1], at));
        if (tile.x >= 0 && tile.x <= 1 && tile.y >= 0 && tile.y <= 1) {
            input.uv = shownUv(input.uv);
            return highlightedTile(input, tile);
        }
    }
#ifndef GL2
    // A neighbor drawn as a real house brings its own ground. The ground around it reaches a pixel under
    // that, or with smooth edges the background would show where each covers part of a pixel.
    if (neighborLight.w > 1.5 && neighborLight.w < 2.5) {
        const float2 reach = min(fwidth(input.world.xy), 0.25);
        const int count = (int)neighborGrounds.x;
        for (int i = 0; i < count; ++i) {
            const float4 lot = neighborGround[i];
            if (input.world.x > lot.x + reach.x && input.world.x < lot.y - reach.x && input.world.y > lot.z + reach.y && input.world.y < lot.w - reach.y) {
                discard;
            }
        }
    }
#endif
    input.uv = shownUv(input.uv);
    float4 lit = shade(input);
    if (snow.x > 0.5) {
        lit = withSnow(input, lit);
#ifndef GL2
        if (shimmer.w > 0) {
            lit.rgb = withGlints(input, lit.rgb, shimmer.w * (lit.a < 1 ? lit.a : 1));
        }
#endif
    }
#ifndef GL2
    // Not on Sims, who still darken what is around them. Their low-poly arms sit so close to their bodies
    // that those sides would read as fully enclosed, and turn black and speckled.
    if (ambientOcclusion.x > 0.5 && simLighting < 0.5) {
        lit.rgb *= occlusionTexture.Load(int3(input.position.xy, 0)).x;
    }
#endif
    if (emissive.w > 0.5) {
        lit.rgb += emissive.rgb * (hasTexture > 0.5 ? baseTexture.Sample(baseSampler, input.uv).rgb : float3(1, 1, 1)) * input.color;
    }
#ifndef GL2
    // The game's fallback shader leaves this darkening out, as OpenGL 2 does here.
    if (underwaterShade.x > 0.5 && underwater.z > 0.5) {
        lit.rgb *= underwaterAt(input.world.z);
    }
    // Under a neighborhood's pool-style sea everything is hazed as the ground is, whatever its
    // material. Under lot view's only the ground is, where the sea lies over it (the lot's pools and
    // ponds may lie below). It is darkened with depth by the underwater gradient first, as the
    // neighborhood's ground around it is.
    if (underwater.w > 0.5 && underwaterShade.y > 0.5 && (underwater.w < 1.5 || (underwaterShade.z > 0.5 && underSea(input.world)))) {
        if (underwater.w > 1.5 && underwater.z > 0.5) {
            lit.rgb *= underwaterAt(input.world.z);
        }
        const float2 depth = seaHazeDepth(input.world);
        lit.rgb = poolSeaHaze(lit.rgb, depth.x, depth.y);
    }
#endif
#ifdef GL2
    lit.rgb += input.specular;
#else
    lit.rgb += input.specular * lerp(sunSeen, 1, input.sunShare.w);
#endif
    if (envCube.w > 0.5) {
        float3 r = input.reflection;
        if (cameraRight.w > 0.5) {
            r = float3(dot(r, cameraRight.xyz), dot(r, cameraUp.xyz), dot(r, cameraForward.xyz));
        }
        lit.rgb += envCubeTexture.Sample(envCubeSampler, r).rgb * envCube.rgb;
    }
    return lit;
}

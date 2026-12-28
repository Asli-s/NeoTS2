// The game's object lighting, shared by the scene and skinned vertex shaders. The including shader
// declares the Frame constants first (ambient, lights, thumbnail, pixelLights, eye, specular, cel,
// celLight, celHalf).

struct Output {
    float4 position : SV_Position;
    float3 normal : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float3 world : TEXCOORD2;
    float alpha : TEXCOORD3;
    float4 light : TEXCOORD4;
    float2 lightUv : TEXCOORD5;
    float3 color : TEXCOORD6;
    // Toward each light lit per pixel through the normal map, in the vertex's tangent space, times
    // the light's falloff.
    float3 lightVector0 : TEXCOORD7;
    float3 lightVector1 : TEXCOORD8;
    float3 lightVector2 : TEXCOORD9;
    float3 reflection : TEXCOORD10;  // the view reflected about the normal, in the world
    float3 specular : TEXCOORD11;
    // A lot skirt's light from the sun (see skirtSunLight). On anything else the x and y in its own
    // model and how far it faces up there, for the snow on it.
    float3 skirtSun : TEXCOORD12;
#ifndef GL2
    float4 skinWrap : TEXCOORD13;  // the vertex lights' extra light on skin (see skinWrapLight), w: how much (see skinShare)
    float4 sunShare : TEXCOORD14;  // the sun's part of `light` (see sunShareLight), w: the lamps' share of `specular`
#endif
};

// The direction toward the camera from `world` reflected about the normal, per vertex as the
// game's standard material looks up its environment cube.
float3 reflectedView(float3 normal, float3 world) {
    const float3 n = normalize(normal);
    const float3 v = normalize(eye.xyz - world);
    return 2 * n * dot(n, v) - v;
}

// Toward light i from `world` (normalized), and how much of the light gets there: a point light's
// 1 / (1 + falloff x distance squared), none beyond its range, and a spot light's only within its
// cone. All of a directional light's gets there.
float3 towardLight(int i, float3 world, out float reach) {
    if (lightDirections[i].w > 0) {
        const float3 v = lightPositions[i].xyz - world;
        const float d2 = dot(v, v);
        const float3 l = v * rsqrt(max(d2, 1e-12));
        reach = d2 <= lightDirections[i].w ? 1 / (1 + lightPositions[i].w * d2) : 0;
        // A soft reach: the light fades to nothing over the last share w of its range squared.
        if (lightCones[i].w > 0) {
            reach *= saturate((1 - d2 / max(lightDirections[i].w, 1e-12)) / lightCones[i].w);
        }
        if (lightCones[i].z > 0.5) {
            reach *= saturate((dot(l, lightDirections[i].xyz) - lightCones[i].x) * lightCones[i].y);
        }
        return l;
    }
    reach = 1;
    return lightDirections[i].xyz;
}

// Whether light i is lit per pixel through the normal map instead of at the vertices.
bool perPixel(int i) {
    return (pixelLights.x > 0 && i == pixelLights.y) || (pixelLights.x > 1 && i == pixelLights.z) ||
           (pixelLights.x > 2 && i == pixelLights.w);
}

// The light at a vertex: the ambient plus each light's colour times how much the normal faces it
// and how much of it gets there, leaving out lights lit per pixel. w is 0 when the instance isn't
// lit this way.
float4 gameLight(float3 normal, float3 world) {
    if (ambient.w < 0.5) {
        return float4(0, 0, 0, 0);
    }
    const float3 n = normalize(normal);
    float3 sum = ambient.rgb;
    [unroll] for (int i = 0; i < 8; ++i) {
        if (!perPixel(i)) {
            float reach;
            const float3 l = towardLight(i, world, reach);
            sum += max(0, dot(n, l) * reach) * lightColors[i].rgb;
        }
    }
    // A lot skirt: the fixed-function vertex colour, clamped, times its material's colour scale.
    if (ambient.w > 2.5) {
        return float4(saturate(sum) * thumbnail.rgb, 1);
    }
    // A family thumbnail: the game's vertex colour there, clamped, then doubled by its texture stage.
    if (thumbnail.w > 0) {
        return float4(2 * saturate(sum * thumbnail.rgb * thumbnail.w), 2);
    }
    return float4(sum, 1);
}

#ifndef GL2
// Not in the original game: how far past where the surface turns from a light its light reaches on
// skin lit softly, as a share of the way round.
static const float kSkinWrap = 0.5;

// How much of soft skin light a vertex takes by how sharply the surface bends there (`curvature`,
// in turns of the normal per metre): thin, curved parts such as ears, noses and fingers all of it,
// broad thick ones such as cheeks a little.
float skinShare(float curvature) {
    return lerp(0.2, 1, smoothstep(12, 80, curvature));
}

// How much of the wrapped light shows where the surface faces a light by `facing` (the cosine): all
// of it where the surface turns from the light, none from halfway lit on, as light through skin
// shows only near the shadow's edge. The same as in scene.frag.
float skinBand(float facing) {
    const float t = 1 - saturate(facing * 2);
    return t * t;
}

// The light the vertex lights add to gameLight's on skin lit softly: each light wrapped kSkinWrap
// further round the surface, less what gameLight already has of it, near the shadow's edge.
float3 skinWrapLight(float3 normal, float3 world) {
    if (ambient.w < 0.5 || ambient.w > 1.5 || thumbnail.w > 0) {
        return float3(0, 0, 0);
    }
    const float3 n = normalize(normal);
    float3 sum = float3(0, 0, 0);
    [unroll] for (int i = 0; i < 8; ++i) {
        if (!perPixel(i)) {
            float reach;
            const float3 l = towardLight(i, world, reach);
            const float d = dot(n, l);
            sum += (saturate((d + kSkinWrap) / (1 + kSkinWrap)) - saturate(d)) * skinBand(d) * max(0, reach) * lightColors[i].rgb;
        }
    }
    return sum;
}
#endif

#ifndef GL2
// Not in the original game: the sun's share of gameLight, for the scene shader to take away where the
// sun is blocked. A directional light's lightPositions w is 1 for the sun.
float3 sunShareLight(float3 normal, float3 world) {
    if (ambient.w < 0.5 || ambient.w > 2.5) {
        return float3(0, 0, 0);
    }
    const float3 n = normalize(normal);
    float3 sum = ambient.rgb;
    float3 sun = float3(0, 0, 0);
    [unroll] for (int i = 0; i < 8; ++i) {
        if (!perPixel(i)) {
            float reach;
            const float3 l = towardLight(i, world, reach);
            const float3 c = max(0, dot(n, l) * reach) * lightColors[i].rgb;
            sum += c;
            sun += lightDirections[i].w <= 0 && lightPositions[i].w > 0.5 ? c : float3(0, 0, 0);
        }
    }
    if (thumbnail.w > 0) {
        const float3 scale = thumbnail.rgb * thumbnail.w;
        return 2 * (saturate(sum * scale) - saturate((sum - sun) * scale));
    }
    return sun;
}
#endif

// The share of a lot skirt's light (gameLight) the sun gives it, which the buildings' shadow takes
// away where it falls past the lot. thumbnail.w holds a bit for each light that is a sun. None for
// anything but a skirt.
float3 skirtSunLight(float3 normal, float3 world) {
    if (ambient.w < 2.5 || thumbnail.w < 0.5) {
        return float3(0, 0, 0);
    }
    const float3 n = normalize(normal);
    float3 sum = ambient.rgb;
    float3 sun = float3(0, 0, 0);
    [unroll] for (int i = 0; i < 8; ++i) {
        if (!perPixel(i)) {
            float reach;
            const float3 l = towardLight(i, world, reach);
            const float3 c = max(0, dot(n, l) * reach) * lightColors[i].rgb;
            sum += c;
            // Bit i of the sun mask, without bit operators: GLSL 1.20 has none.
            sun += fmod(floor(thumbnail.w / exp2(i)), 2) >= 1 ? c : float3(0, 0, 0);
        }
    }
    return (saturate(sum) - saturate(sum - sun)) * thumbnail.rgb;
}

// A cel-shaded material's light at a vertex: x the light (where its colour ramp is read), y the rim
// (how much the surface faces the camera plus the rim's offset and the damped light), z the highlight.
// The normal and the light's direction aren't normalized. The game's half vector is wrong, and that is
// kept. The highlight is capped, as a high power could reach infinity.
float3 celShadeLight(float3 normal, float3 world) {
    const float diffuse = max(dot(normal, celLight.xyz), 0);
    const float3 toEye = normalize(eye.xyz - world);
    const float3 halfway = (celLight.xyz + toEye) * 0.5;
    const float towardHalf = dot(normal, celHalf.xyz) / max(dot(halfway, halfway), 1e-6);
    const float shine = dot(normal, celLight.xyz) > 0 && towardHalf > 0 ? min(pow(towardHalf, cel.w), 10000) : 0;
    const float rim = cel.y + dot(normal, toEye) + diffuse * cel.z;
    return float3(diffuse, rim, shine);
}

// The standard material's specular at a vertex lit as the game lights objects (`lit` 1): each
// light's colour times the reflected view against it to the material's power, times the material's
// specular scale. A lamp's reach is multiplied in before the power, so its highlight fades faster than
// its light. w is the share that comes from point and spot lights.
float4 gameSpecular(float3 normal, float3 reflection, float3 world, float lit) {
    if (specular.w <= 0 || lit < 0.5 || lit > 1.5) {
        return float4(0, 0, 0, 0);
    }
    const float3 n = normalize(normal);
    float3 sum = 0;
    float3 lamps = 0;
    [unroll] for (int i = 0; i < 8; ++i) {
        float reach;
        const float3 l = towardLight(i, world, reach);
        if (dot(n, l) * reach > 0.0001) {
            const float3 c = pow(max(0, dot(reflection, l) * reach), specular.w) * lightColors[i].w * lightColors[i].rgb;
            sum += c;
            lamps += lightDirections[i].w > 0 ? c : float3(0, 0, 0);
        }
    }
    const float3 ones = float3(1, 1, 1);
    return float4(sum * specular.rgb, dot(lamps, ones) / max(dot(sum, ones), 1e-6));
}

// As the game's vertex shader sets up per-pixel lights: each light's direction in the tangent
// space of the (unnormalized) tangent, the binormal tangent x normal and the normal, times how
// much of the light gets there.
float3 tangentLight(int k, float3 n, float3 t, float3 b, float3 world) {
    if (k >= pixelLights.x) {
        return float3(0, 0, 0);
    }
    const int i = (int)(k == 0 ? pixelLights.y : k == 1 ? pixelLights.z : pixelLights.w);
    float reach;
    const float3 l = towardLight(i, world, reach);
    return reach * float3(dot(l, t), dot(l, b), dot(l, n));
}

void pixelLightVectors(float3 normal, float3 tangent, float3 world, inout Output output) {
    const float3 n = normalize(normal);
    const float3 b = cross(tangent, n);
    output.lightVector0 = tangentLight(0, n, tangent, b, world);
    output.lightVector1 = tangentLight(1, n, tangent, b, world);
    output.lightVector2 = tangentLight(2, n, tangent, b, world);
}

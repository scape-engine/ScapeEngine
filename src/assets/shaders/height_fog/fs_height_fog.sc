$input v_ndc
#include "../common/common.sh"

// A planet's fog over the scene (HeightFogPass), as the reference game's fog
// pass draws it: a distance fog along the view ray inside the fog's sphere
// and a height fog where the scene is near the ground, each
// 1 - exp(-(d x density)^2). Seen from higher up it turns into its replacing
// layer (the planet's haze from space); the other layers draw over it on the
// scene. The scene on another planet takes that planet's haze, its hand-overs
// blended between the viewer's heights over both planets. Premultiplied,
// blended ONE, INV_SRC_ALPHA over the tone mapped scene

SAMPLER2D(s_fogDepth, 0);  // linear view depth, 0 = background
SAMPLERCUBE(s_skyPrefilter, 6);  // the sky light's capture, mip 0 the sky (exposed, not tone mapped)

uniform vec4 u_skyLight;  // w = 1 with a sky light

uniform vec4 u_fogCamera;        // xyz = camera from the centre, w = ground radius (0: in space)
uniform vec4 u_fogBasis[3];      // right / P00, up / P11, forward
uniform vec4 u_fogScreen;        // xy = depth texels per pixel, z = 1: the sky takes fog too
uniform vec4 u_fogColour;        // rgb, w = density
uniform vec4 u_fogFar;           // rgb = far colour, w = far density
uniform vec4 u_fogParams;        // x = max opacity, y = far max, z = sphere radius, w = sea level
uniform vec4 u_fogHeightColour;  // rgb (times the light), w = density
uniform vec4 u_fogHeight;        // x = offset, y = band, z = max, w = fade out
uniform vec4 u_fogCap;           // xy = height cap start, length, z = power, w = ground reach (radii)
uniform vec4 u_fogSun;           // xyz = toward the sun, w = the sky capture's mip
// Per layer (HeightFogPass): (density, max, ground max, min height),
// (gradient base, power), (toward, flags), (away, colour start), (low base,
// low power), (low toward, colour length), (low away, near distance), (near
// colour, nearest distance), (nearest colour, far density), (fade start,
// length, far start, length), (sun thickness, extinction, multiplier,
// strength). Flags: 1 follows the replacing layer, 2 replaces, 4 per radius,
// 8 sunlit
#define LAYERS 5
#define LAYER_VECTORS 11
uniform vec4 u_fogLayers[55];
uniform vec4 u_fogLayerCount;    // x = layers, y = the replacing one (-1: none), z = other planets
// Per other planet: (centre from the fog's, ground radius), (haze colour,
// its fog's sphere radius; 0: no haze)
#define PLANETS 5
uniform vec4 u_fogPlanets[10];

// Distances along a ray to where it enters and leaves a sphere at the centre
// (both negative: missed)
vec2 sphereHits(vec3 origin, vec3 dir, float radius) {
    float b = dot(origin, dir);
    float c = dot(origin, origin) - radius * radius;
    float h = b * b - c;
    if (h < 0.0)
        return vec2_splat(-1.0);
    h = sqrt(h);
    return vec2(-b - h, -b + h);
}

// fs_skybox's
vec3 ACESTonemap(vec3 x) {
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

float thickness(float d, float density, float offset) {
    return 1.0 - exp(-(d * density) * (d * density) - offset);
}

// The share of a hand-over at `altitude` over `band` (start, length), eased
// as the game's x (1 - (1 - x) x)
float handOver(float altitude, vec2 band) {
    float x = saturate((altitude - band.x) / max(band.y, 1e-4));
    return x * (1.0 - (1.0 - x) * x);
}

// The same over two planets, by the viewer's heights over the fog's and over
// the scene's: x (1 - (1 - x) y)
float handOver2(float altitude, float other, vec2 band) {
    float x = saturate((altitude - band.x) / max(band.y, 1e-4));
    return x * (1.0 - (1.0 - x) * saturate((other - band.x) / max(band.y, 1e-4)));
}

bool flag(float flags, float bit) {
    return mod(floor(flags / bit), 2.0) > 0.5;
}

// A layer's share of its far band at `altitude` (0 length: none)
float farShare(int b, float altitude) {
    vec4 bands = u_fogLayers[b + 9];
    return bands.w > 0.0 ? saturate((altitude - bands.z) / bands.w) : 0.0;
}

// A layer's density by its far share, per metre
float layerDensity(int b, float far, float radius) {
    float density = mix(u_fogLayers[b].x, u_fogLayers[b + 8].w, far);
    return flag(u_fogLayers[b + 2].w, 4.0) && radius > 0.0 ? density / radius : density;
}

// A layer's colour: its low gradient toward its high one by `rise`, about
// the sun by `facing`, giving way to its near colours at `dist`
vec3 layerColour(int b, float rise, float facing, float dist) {
    vec3 base = mix(u_fogLayers[b + 4].rgb, u_fogLayers[b + 1].rgb, rise);
    float power = mix(u_fogLayers[b + 4].w, u_fogLayers[b + 1].w, rise);
    vec3 tint = facing > 0.0
                    ? base + (mix(u_fogLayers[b + 5].rgb, u_fogLayers[b + 2].rgb, rise) - base) *
                                 pow(facing, power)
                    : base + (mix(u_fogLayers[b + 6].rgb, u_fogLayers[b + 3].rgb, rise) - base) *
                                 pow(-facing, power);
    if (u_fogLayers[b + 6].w > 0.0)
        tint = mix(u_fogLayers[b + 7].rgb, tint, thickness(dist, 1.0 / u_fogLayers[b + 6].w, 0.0));
    if (u_fogLayers[b + 7].w > 0.0)
        tint = mix(u_fogLayers[b + 8].rgb, tint, thickness(dist, 1.0 / u_fogLayers[b + 7].w, 0.0));
    return tint;
}

// The sun's light scattered toward the viewer along p0 -> p1 (in planet
// radii) in 8 steps through a shell `shell` thick, out by `extinction`, the
// way to the sun by an erfc fit (the game's fog pass)
float hazeLight(vec3 p0, vec3 p1, vec3 sun, float shell, float extinction) {
    vec3 stride = (p1 - p0) * 0.125;
    float step = length(stride) * 0.5;
    float k = 18.0336780548 / shell;
    float sum = 0.0;
    float depth = 0.0;
    vec3 p = p0;
    for (int i = 0; i < 8; i++) {
        float r = length(p);
        float h = (1.0 - r) * k;
        if (h > -11.7026996613) {
            float density = exp2(h);
            depth += density;
            float behind = i > 0 ? depth * step : depth;
            if (h > behind * 1.44269502163 - 9.96578025818) {
                float t = dot(p, sun);
                float z = sqrt(max(r * r - t * t, 0.0));
                float toSun = 0.0;
                if (z >= 1e-16) {
                    float s = k * inversesqrt(k * z);
                    float a = t * s;
                    float b = (t + 1.0) * s;
                    float sa = a > 0.0 ? 1.0 : -1.0;
                    float sb = b > 0.0 ? 1.0 : -1.0;
                    float fa = 1.0 / (1.0 + 0.276968061924 * abs(a));
                    float fb = 1.0 / (1.0 + 0.276968061924 * abs(b));
                    float ea = fa * (fa * (-0.0958798006177 + 0.747855603695 * fa) + 0.348024189472) *
                               exp2(-a * a * 0.5);
                    float eb = fb * (fb * (-0.0958798006177 + 0.747855603695 * fb) + 0.348024189472) *
                               exp2(-b * b * 0.5);
                    toSun = max(exp2(k * (1.0 - z) - 0.5) * 2.12893414497 / (a - b) *
                                    (sb * eb - sa * ea + sa - sb),
                                0.0);
                }
                sum += density * exp2(extinction * -18.1294403076 * (toSun + behind));
            }
        }
        p += stride;
    }
    return sum * step;
}

// A sunlit layer's light where it meets the ground, by its far share
float layerLight(int b, float far, bool ground, vec3 reached, vec3 dir) {
    if (!flag(u_fogLayers[b + 2].w, 8.0) || !ground || far <= 0.0)
        return 1.0;
    vec4 sun = u_fogLayers[b + 10];
    vec3 surface = normalize(reached);
    float light = hazeLight(surface - dir * u_fogCap.w, surface, u_fogSun.xyz, sun.x, sun.y);
    float mu = dot(u_fogSun.xyz, dir);
    float sunlit = smoothstep(0.1, 0.8, sun.w * sun.y * 0.75 * (1.0 + mu * mu) * light * sun.z);
    return mix(1.0, sunlit, far);
}

void main() {
    vec3 dir = normalize(u_fogBasis[2].xyz + v_ndc.x * u_fogBasis[0].xyz +
                         v_ndc.y * u_fogBasis[1].xyz);
    vec3 camera = u_fogCamera.xyz;
    float radius = u_fogCamera.w;

    // The ray's length in the fog's sphere, up to the scene
    vec2 hits = sphereHits(camera, dir, u_fogParams.z);
    float start = max(hits.x, 0.0);
    float end = hits.y;
    float depth = texture2DLod(s_fogDepth, gl_FragCoord.xy * u_fogScreen.xy, 0.0).r;
    // The sky (the far plane) only when set to take fog (the reference game's
    // takes none)
    if (depth <= 0.0 && u_fogScreen.z < 0.5)
        discard;
    float scene = depth / max(dot(dir, u_fogBasis[2].xyz), 1e-4);
    if (depth > 0.0)
        end = min(end, scene);
    float d = max(end - start, 0.0);
    bool space = radius <= 0.0;

    // The planet the scene is on: the one whose ground is nearest it, the
    // fog's (-1) or another
    int other = -1;
    if (depth > 0.0) {
        vec3 sceneAt = camera + dir * scene;
        float nearest = space ? 3.4e38 : length(sceneAt) - radius;
        for (int i = 0; i < PLANETS; i++) {
            vec4 planet = u_fogPlanets[i * 2];
            float g = length(sceneAt - planet.xyz) - planet.w;
            if (float(i) < u_fogLayerCount.z && g <= nearest) {
                nearest = g;
                other = i;
            }
        }
    }
    // Past the fog's sphere only layers and other planets' haze draw, and
    // only on the scene
    if (d <= 0.0 && (depth <= 0.0 || (u_fogLayerCount.x < 0.5 && other < 0)))
        discard;

    // The ground the ray meets: the scene within the ground reach of it. In
    // space there is none, and the viewer is far above it. On another planet
    // its ground, and the viewer's height over it
    float altitude = space ? 1e30 : length(camera) - radius;
    vec3 centre = vec3_splat(0.0);
    float groundRadius = radius;
    float otherAltitude = altitude;
    vec4 otherHaze = vec4_splat(0.0);
    if (other >= 0) {
        centre = u_fogPlanets[other * 2].xyz;
        groundRadius = u_fogPlanets[other * 2].w;
        otherAltitude = length(camera - centre) - groundRadius;
        otherHaze = u_fogPlanets[other * 2 + 1];
    }
    vec3 reached = (other >= 0 ? camera + dir * scene : camera + dir * end) - centre;
    float below = length(reached) - groundRadius;  // the scene's (or the ray's end's) height
    bool ground = (other >= 0 || !space) && depth > 0.0 && below <= groundRadius * u_fogCap.w;
    float cap = pow(max(1.0 - handOver2(altitude, otherAltitude, u_fogCap.xy), 0.0), u_fogCap.z);
    float facing = dot(dir, u_fogSun.xyz);

    // The replacing layer's hand-overs by the viewer's height: the fog into
    // it, its colour and max, its far density
    int replacing = int(u_fogLayerCount.y);
    float toHaze = 0.0;
    float toColour = 0.0;
    float lit = 0.0;
    float hazeDensity = 0.0;
    vec2 hazeMax = vec2_splat(1.0);
    vec3 haze = vec3_splat(0.0);
    float hazeLength = d;
    if (replacing >= 0 && altitude > u_fogLayers[replacing * LAYER_VECTORS].w) {
        int b = replacing * LAYER_VECTORS;
        toHaze = handOver2(altitude, otherAltitude, u_fogLayers[b + 9].xy);
        toColour = handOver2(altitude, otherAltitude,
                             vec2(u_fogLayers[b + 3].w, u_fogLayers[b + 5].w));
        lit = farShare(b, otherAltitude);
        hazeDensity = layerDensity(b, lit, groundRadius);
        hazeMax = u_fogLayers[b].yz;
        float light = layerLight(b, lit, ground, reached, dir);
        if (other < 0) {
            haze = saturate(layerColour(b, toColour, facing, d) * light);
        } else {
            // Another planet's haze: in its colour, along the ray in its
            // fog's sphere, by the share toward the haze, but toward
            // `night` where the viewer's own sky is dark along the ray (the
            // game's fog pass; here that sky's light is the replacing layer's
            // sunlight through the fog's sphere)
            haze = saturate(otherHaze.rgb * light);
            vec2 otherHits = sphereHits(camera - centre, dir, otherHaze.w);
            hazeLength = otherHaze.w > 0.0
                             ? max(min(otherHits.y, scene) - max(otherHits.x, 0.0), 0.0)
                             : 0.0;
            float night = 0.2 * light + 0.01;
            if (!space && hits.y > 0.0) {
                vec4 sun = u_fogLayers[b + 10];
                float sky = hazeLight(camera / radius, (camera + dir * hits.y) / radius,
                                      u_fogSun.xyz, sun.x, sun.y);
                night = min(night, 1.0 - smoothstep(0.1, 0.8, 2.2 * sun.w * sun.y * 0.75 *
                                                                  (1.0 + facing * facing) * sky));
            }
            toColour = mix(night, toColour, toHaze);
            toHaze = mix(night, toHaze, toHaze);
        }
    }

    float fog = clamp(thickness(d, mix(u_fogColour.w, hazeDensity, toHaze), 0.0), 0.0,
                      mix(u_fogParams.x, hazeMax.x, toColour));
    float hazed = ground ? min(thickness(hazeLength, hazeDensity, 0.0), hazeMax.y) : 0.0;
    float far = clamp(thickness(d, u_fogFar.w, 0.0), 0.0, u_fogParams.y);

    // The height fog, by the scene's height over the ground or the sea, in
    // full as the haze comes in, capped higher up
    float near = 1.0 - saturate(abs(below - max(u_fogParams.w, 0.0)) /
                                (u_fogHeight.y - 1e-4));
    near = mix(near, 1.0, saturate(toHaze * 4.0));
    // None on another planet
    float height = other >= 0 ? 0.0
                              : clamp(near * u_fogHeight.z *
                                          saturate(thickness(d, u_fogHeightColour.w, u_fogHeight.x)),
                                      0.0, cap);
    float heightLit = saturate(height - thickness(d, u_fogHeight.w, u_fogHeight.x));
    float alpha = d > 0.0 || other >= 0 ? max(mix(fog, hazed, toHaze), height) : 0.0;

    // The fog's colour turns toward the sky behind it by `far` (the game's
    // scattered sky) and toward the haze colour by toColour, the haze's
    // straight to that blend, the two mixed by toHaze, then toward the height
    // fog's by heightLit; mixed as displayed. Over the sky the sky is the
    // colour already drawn, kept by the blend; over the scene the sky light's
    // capture of the sky, mapped as the skybox maps it; without a sky light,
    // the far colour. The capture is read blurred (one-texel stars and the
    // horizon's edge would show as specks on far ground), turned toward the
    // far colour (the horizon's) for rays below the horizon, as the game's
    float turned = (1.0 - toHaze) * far + toHaze;
    vec3 rest = (1.0 - heightLit) * ((1.0 - toHaze) * (1.0 - far) * toGamma(u_fogColour.rgb) +
                                     turned * toColour * toGamma(haze)) +
                heightLit * toGamma(u_fogHeightColour.rgb);
    float behind = (1.0 - heightLit) * turned * (1.0 - toColour);
    if (depth > 0.0)
    {
        vec3 sky = u_skyLight.w > 0.5
                       ? mix(toGamma(ACESTonemap(textureCubeLod(s_skyPrefilter, dir, u_fogSun.w).rgb)),
                             toGamma(u_fogFar.rgb),
                             smoothstep(0.0, 0.2, -dot(dir, normalize(camera))))
                       : toGamma(u_fogFar.rgb);
        vec3 colour = rest + behind * sky;

        // The other layers, in order, by the distance to the scene (the
        // game's space fog over its fog)
        for (int i = 0; i < LAYERS; i++) {
            int b = i * LAYER_VECTORS;
            if (float(i) >= u_fogLayerCount.x || i == replacing || altitude <= u_fogLayers[b].w)
                continue;
            float layerFar = farShare(b, altitude);
            float density = layerDensity(b, layerFar, radius);
            float opacity;
            if (replacing >= 0 && flag(u_fogLayers[b + 2].w, 1.0)) {
                // Following the replacing layer: from the fog's density, on
                // the ground by how dark the fog there is, elsewhere as the
                // height fog is capped
                float k = ground ? saturate(1.0 - length(toLinear(colour))) : 1.0 - cap;
                opacity = thickness(scene, mix(u_fogColour.w, density, k), 0.0) * toHaze * lit;
            } else {
                opacity = thickness(scene, density, 0.0) * handOver(altitude, u_fogLayers[b + 9].xy);
            }
            opacity = clamp(opacity, 0.0, ground ? u_fogLayers[b].z : u_fogLayers[b].y);
            if (opacity <= 0.0)
                continue;

            float rise = handOver(altitude, vec2(u_fogLayers[b + 3].w, u_fogLayers[b + 5].w));
            vec3 tint = saturate(layerColour(b, rise, facing, scene) *
                                 layerLight(b, layerFar, ground, reached, dir));
            // Over no fog (past its sphere) the layer's own colour
            colour = mix(colour, toGamma(tint), alpha > 0.0 ? opacity : 1.0);
            alpha = max(alpha, opacity);
        }
        gl_FragColor = vec4(alpha * colour, alpha);
    }
    else
    {
        gl_FragColor = vec4(alpha * rest, alpha * (1.0 - behind));
    }
}

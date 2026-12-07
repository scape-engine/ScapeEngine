$input v_ndc
#include "../common/common.sh"

// A planet's fog over the scene (HeightFogPass), as the reference game's fog
// pass draws it: a distance fog along the view ray inside the fog's sphere
// and a height fog where the scene is near the ground, each
// 1 - exp(-(d x density)^2). Seen from higher up it turns into the planet's
// haze from space. Fog layers draw over it on the scene. Premultiplied,
// blended ONE, INV_SRC_ALPHA over the tone mapped scene

SAMPLER2D(s_fogDepth, 0);  // linear view depth, 0 = background
SAMPLERCUBE(s_skyPrefilter, 6);  // the sky light's capture, mip 0 the sky (exposed, not tone mapped)

uniform vec4 u_skyLight;  // w = 1 with a sky light

uniform vec4 u_fogCamera;        // xyz = camera from the centre, w = ground radius
uniform vec4 u_fogBasis[3];      // right / P00, up / P11, forward
uniform vec4 u_fogScreen;        // xy = depth texels per pixel, z = haze extinction, w = haze multiplier
uniform vec4 u_fogColour;        // rgb, w = density
uniform vec4 u_fogFar;           // rgb = far colour, w = far density
uniform vec4 u_fogParams;        // x = max opacity, y = far max, z = sphere radius, w = sea level
uniform vec4 u_fogHeightColour;  // rgb (times the light), w = density
uniform vec4 u_fogHeight;        // x = offset, y = band, z = max, w = fade out
uniform vec4 u_fogFade;          // xy = haze start, length; zw = height cap start, length
uniform vec4 u_fogHaze;          // xy = haze colour start, length; zw = haze far start, length
uniform vec4 u_fogHazeColour;    // rgb, w = the sun's strength
uniform vec4 u_fogHazeLight;     // x, y = haze density, far (per radius), z = thickness, w = height cap power
uniform vec4 u_fogSun;           // xyz = toward the sun, w = the sky capture's mip
// Per layer (HeightFogPass): (density, max, ground max, min height),
// (gradient base, power), (toward, follows the haze), (away, colour start),
// (low base, low power), (low toward, colour length), (low away, near
// distance), (near colour, nearest distance), (nearest colour, -)
uniform vec4 u_fogLayers[36];
uniform vec4 u_fogLayerCount;    // x = layers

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
    if (depth > 0.0)
        end = min(end, depth / max(dot(dir, u_fogBasis[2].xyz), 1e-4));
    float d = max(end - start, 0.0);
    // Past the fog's sphere only layers draw, and only on the scene
    if (d <= 0.0 && (depth <= 0.0 || u_fogLayerCount.x < 0.5))
        discard;

    // The hand-overs by the viewer's height; the haze on the ground the ray
    // meets (the scene within 0.08 radii of it)
    float altitude = length(camera) - radius;
    vec3 reached = camera + dir * end;
    float below = length(reached) - radius;  // the scene's (or the ray's end's) height
    bool ground = depth > 0.0 && below <= radius * 0.08;
    float toHaze = handOver(altitude, u_fogFade.xy);
    float toColour = handOver(altitude, u_fogHaze.xy);
    float cap = pow(max(1.0 - handOver(altitude, u_fogFade.zw), 0.0), u_fogHazeLight.w);
    float lit = saturate((altitude - u_fogHaze.z) / max(u_fogHaze.w, 1e-4));
    float hazeDensity = mix(u_fogHazeLight.x, u_fogHazeLight.y, lit) / radius;

    // The haze colour, lit by the sun on the ground's side of the planet
    float sunlit = 0.0;
    if (ground && lit > 0.0) {
        vec3 surface = normalize(reached);
        float light = hazeLight(surface - dir * 0.08, surface, u_fogSun.xyz, u_fogHazeLight.z,
                                u_fogScreen.z);
        float mu = dot(u_fogSun.xyz, dir);
        sunlit = smoothstep(0.1, 0.8,
                            u_fogHazeColour.w * u_fogScreen.z * 0.75 * (1.0 + mu * mu) *
                                light * u_fogScreen.w);
    }
    vec3 haze = saturate(u_fogHazeColour.rgb * mix(1.0, sunlit, lit));

    float fog = clamp(thickness(d, mix(u_fogColour.w, hazeDensity, toHaze), 0.0), 0.0,
                      mix(u_fogParams.x, 1.0, toColour));
    float space = ground ? thickness(d, hazeDensity, 0.0) : 0.0;
    float far = clamp(thickness(d, u_fogFar.w, 0.0), 0.0, u_fogParams.y);

    // The height fog, by the scene's height over the ground or the sea, in
    // full as the haze comes in, capped higher up
    float near = 1.0 - saturate(abs(below - max(u_fogParams.w, 0.0)) /
                                (u_fogHeight.y - 1e-4));
    near = mix(near, 1.0, saturate(toHaze * 4.0));
    float height = clamp(near * u_fogHeight.z *
                             saturate(thickness(d, u_fogHeightColour.w, u_fogHeight.x)),
                         0.0, cap);
    float heightLit = saturate(height - thickness(d, u_fogHeight.w, u_fogHeight.x));
    float alpha = d > 0.0 ? max(mix(fog, space, toHaze), height) : 0.0;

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

        // The fog layers, in order, by the distance to the scene (the game's
        // space fog over its fog)
        float scene = depth / max(dot(dir, u_fogBasis[2].xyz), 1e-4);
        float facing = dot(dir, u_fogSun.xyz);
        for (int i = 0; i < 4; i++) {
            int b = i * 9;
            vec4 layer = u_fogLayers[b];
            if (float(i) >= u_fogLayerCount.x || altitude <= layer.w)
                continue;
            bool follow = u_fogLayers[b + 2].w > 0.5;
            // Following the haze: from the fog's density, on the ground by how
            // dark the fog there is, elsewhere as the height fog is capped
            float k = ground ? saturate(1.0 - length(toLinear(colour))) : 1.0 - cap;
            float opacity = thickness(scene, follow ? mix(u_fogColour.w, layer.x, k) : layer.x, 0.0);
            if (follow)
                opacity *= toHaze * lit;
            opacity = clamp(opacity, 0.0, ground ? layer.z : layer.y);
            if (opacity <= 0.0)
                continue;

            float rise = saturate((altitude - u_fogLayers[b + 3].w) / max(u_fogLayers[b + 5].w, 1e-4));
            vec3 base = mix(u_fogLayers[b + 4].rgb, u_fogLayers[b + 1].rgb, rise);
            float power = mix(u_fogLayers[b + 4].w, u_fogLayers[b + 1].w, rise);
            vec3 tint = facing > 0.0
                            ? base + (mix(u_fogLayers[b + 5].rgb, u_fogLayers[b + 2].rgb, rise) - base) *
                                         pow(facing, power)
                            : base + (mix(u_fogLayers[b + 6].rgb, u_fogLayers[b + 3].rgb, rise) - base) *
                                         pow(-facing, power);
            if (u_fogLayers[b + 6].w > 0.0)
                tint = mix(u_fogLayers[b + 7].rgb, tint, thickness(scene, 1.0 / u_fogLayers[b + 6].w, 0.0));
            if (u_fogLayers[b + 7].w > 0.0)
                tint = mix(u_fogLayers[b + 8].rgb, tint, thickness(scene, 1.0 / u_fogLayers[b + 7].w, 0.0));
            colour = mix(colour, toGamma(tint), opacity);
            alpha = max(alpha, opacity);
        }
        gl_FragColor = vec4(alpha * colour, alpha);
    }
    else
    {
        gl_FragColor = vec4(alpha * rest, alpha * (1.0 - behind));
    }
}

$input v_worldPos, v_normal, v_localPos, v_shell

#include "../common/common.sh"

//
// Clouds seen from far (CloudShellMaterial), as the reference game draws a
// planet's from space: a cloud map read three times across the shell, each
// layer scrolled and shaped, lit through a normal map and tinted, faded in
// with the viewer's altitude
//

uniform vec4 u_cloudShell;    // x = radius, y = fade altitude, z = fade length
uniform vec4 u_cloudLayers;   // xyz = each layer's scroll, w = cover term
uniform vec4 u_cloudShape;    // xyz = each layer's exponent, w = event cover
uniform vec4 u_cloudColour;   // rgb = colour, w = tint
uniform vec4 u_cloudAmbient;  // rgb = ambient
uniform vec4 u_cloudTintMix;  // xyz = the tint's mixes
uniform vec4 u_cloudShade;    // x = shade, y = its full cover, z = 1: the shade, w = map scale
uniform vec4 u_cloudDetail;   // x = detail, y = 1 / its tile size, z = full within, w = gone past
// The volumetric cloud layer's (its settings, as fs_volumetric_cloud reads them)
uniform vec4 u_cloudFollow;   // x = how much the cover follows it, y = samples, z = coverage, w = 1 / shape scale
uniform vec4 u_cloudSpan;     // x = its bottom radius, y = its height, z = extinction per sample, w = shape volume size
uniform vec4 u_cloudProfile;  // density over its height: rises x..y, falls z..w
uniform vec4 u_cloudWind;     // xyz = the wind's shape offset

uniform vec4 u_dirLight_direction[4];
uniform vec4 u_dirLight_diffuse[4];  // color * intensity

SAMPLER2D(s_cloudMap, 0);
SAMPLER2D(s_cloudNormalMap, 1);
SAMPLER3D(s_cloudShape, 2);

#define LAYER_SAMPLES 16

// fs_volumetric_cloud's weather lookup, skewed off the planet's axes
vec3 WeatherAt(vec3 p)
{
    return vec3(p.x + 0.31 * p.z, p.y, p.z - 0.27 * p.x) * u_cloudFollow.w * 0.13;
}

// How much the volumetric layer's clouds cover along `dir` (from the
// centre) seen from above: fs_volumetric_cloud's density without the detail,
// summed up through the layer's height. Each lookup's mip by its footprint
// at the layer's middle
float LayerCover(vec3 dir)
{
    vec3 middle = dir * (u_cloudSpan.x + 0.5 * u_cloudSpan.y);
    vec3 weather = WeatherAt(middle);
    vec3 low = middle * u_cloudFollow.w;
    float weatherLod = log2(max(max(length(dFdx(weather)), length(dFdy(weather))) * u_cloudSpan.w, 1e-8));
    float lowLod = log2(max(max(length(dFdx(low)), length(dFdy(low))) * u_cloudSpan.w, 1e-8));

    float depth = 0.0;
    for (int i = 0; i < LAYER_SAMPLES; i++)
    {
        if (float(i) >= u_cloudFollow.y) break;
        float h = (float(i) + 0.5) / u_cloudFollow.y;
        vec3 p = dir * (u_cloudSpan.x + h * u_cloudSpan.y);
        vec4 profile = u_cloudProfile;
        float gradient = saturate((h - profile.x) / max(profile.y - profile.x, 1e-4)) *
                         saturate((profile.w - h) / max(profile.w - profile.z, 1e-4));
        vec4 weatherSample = texture3DLod(s_cloudShape, WeatherAt(p) + u_cloudWind.xyz * 0.13, weatherLod);
        vec3 warp = (weatherSample.rba - 0.5) * 1.5;
        vec4 shape = texture3DLod(s_cloudShape, p * u_cloudFollow.w + u_cloudWind.xyz + warp, lowLod);
        float fbm = shape.g * 0.625 + shape.b * 0.25 + shape.a * 0.125;
        float base = saturate((shape.r - (fbm - 1.0)) / (2.0 - fbm)) * gradient;
        float coverage = saturate(u_cloudFollow.z * (weatherSample.g * 2.4 - 0.2));
        depth += saturate((base - (1.0 - coverage)) / max(coverage, 1e-4));
    }
    return 1.0 - exp(-depth * u_cloudSpan.z);
}

// The game's atan2(y, x)
float ShellAtan2(float y, float x)
{
    float sx = x >= 0.0 ? 1.0 : -1.0;
    float sy = y >= 0.0 ? 1.0 : -1.0;
    if (x == 0.0) return 1.5707964 * sy;
    float ay = abs(y);
    float ax = abs(x);
    bool small = ay < ax;
    float r = small ? ay / ax : ax / ay;
    float p = (-0.269408 * r + 1.05863) * r;
    float t = small ? p : 1.5707964 + (0.0076476731 * r - p);
    return t * (sx * sy) + (sx > 0.0 ? 0.0 : 3.1415927 * sy);
}

// The game's acos(x)
float ShellAcos(float x)
{
    float a = abs(x);
    float p = sqrt(1.0 - a) * (a * -0.1565827 + 1.5707964);
    return x >= 0.0 ? p : 3.1415927 - p;
}

// Each over its largest channel
vec3 Hue(vec3 c)
{
    return c / max(max(c.x, max(c.y, c.z)), 0.0001);
}

void main()
{
    float cover_term = u_cloudLayers.w * 0.75 + u_cloudLayers.w * 0.3125 * u_cloudShape.w;
    vec3 n = normalize(v_normal);

    // Equirect, the seam on the side the coordinate wraps by derivatives;
    // scaled, a part round the map's middle read out over half the turn and
    // mirrored back over the other (no seam)
    vec3 d = normalize(v_localPos);
    float u = ShellAtan2(-d.z, d.x) * 0.15915494;
    float u_wrap = fract(u);
    float v = (1.5707964 - ShellAcos(-d.y)) * 0.31830987 + 0.5;
    vec2 uv = vec2(fwidth(u) - 0.0001 < fwidth(u_wrap) ? u : u_wrap, v);
    float mirror = 1.0;
    if (u_cloudShade.w != 1.0)
    {
        mirror = u_wrap < 0.5 ? 1.0 : -1.0;
        uv = vec2((0.5 - abs(u_wrap - 0.5)) * u_cloudShade.w, (v - 0.5) * u_cloudShade.w + 0.5);
    }

    vec2 uv3 = uv + vec2(u_cloudLayers.z, 0.0);
    float clouds =
        sin(pow(max(texture2D(s_cloudMap, uv + vec2(u_cloudLayers.x, 0.0)).x, 0.0), u_cloudShape.x) * 0.785398) +
        sin(pow(max(texture2D(s_cloudMap, uv + vec2(u_cloudLayers.y, 0.0)).x, 0.0), u_cloudShape.y) * 0.785398) +
        sin(pow(max(texture2D(s_cloudMap, uv3).x, 0.0), u_cloudShape.z) * 0.785398);
    float cover = smoothstep(0.05, 0.8, clamp(clouds + cover_term, 0.0, 1.0) *
                                            (clamp(u_cloudLayers.w, -0.9, 0.0) + 1.0));
    // Following the layer: its clouds' cover, and their brightness in the
    // map's range (three reads, each at most sin(pi / 4)); the map's bumps
    // don't fit their shapes, so they flatten out
    float follow = u_cloudFollow.x;
    float bumps = 1.0;
    if (follow > 0.0)
    {
        float layer = LayerCover(n);
        cover = mix(cover, layer, follow);
        clouds = mix(clouds, layer * 3.0 * 0.70710678, follow);
        bumps = 1.0 - follow;
    }

    // Detail where the map is seen close (not the game's): the shape
    // volume's noise, at its tile, a quarter and a sixteenth of it, wears
    // the clouds' edges, sharpens them and shades within them
    vec3 eye = mul(u_invView, vec4(0.0, 0.0, 0.0, 1.0)).xyz;
    vec3 detail_at = d * (u_cloudShell.w * u_cloudDetail.y);
    vec4 coarse = texture3D(s_cloudShape, detail_at);
    vec4 fine = texture3D(s_cloudShape, detail_at * 4.0 + 0.37);
    vec4 finest = texture3D(s_cloudShape, detail_at * 16.0 + 0.71);
    float noise = (coarse.g * 0.625 + coarse.b * 0.25 + coarse.a * 0.125) * 0.5 +
                  (fine.r * 0.5 + fine.g * 0.5) * 0.3 +
                  (finest.r * 0.5 + finest.g * 0.5) * 0.2;
    float near_weight = saturate(u_cloudDetail.x) *
                        (1.0 - smoothstep(u_cloudDetail.z, u_cloudDetail.w, length(v_worldPos - eye)));
    float erode = near_weight * (1.0 - noise);
    cover = saturate((cover - erode) / max(1.0 - erode, 0.001));
    cover = mix(cover, smoothstep(0.3, 0.6, cover), near_weight);
    clouds *= mix(1.0, 0.4 + 1.2 * noise, near_weight);

    // Thinner towards the rim, by the cover term; shown with altitude
    vec3 to_view = normalize(v_worldPos - eye);
    float shown = clamp((dot(-to_view, n) - 1.0) * (1.0 - cover_term) + 1.0, 0.0, 1.0) *
                  clamp((v_shell.x - u_cloudShell.y) / u_cloudShell.z, 0.0, 1.0) * v_shell.z;

    // The shade: black under the clouds, drawn before them
    if (u_cloudShade.z > 0.5)
    {
        gl_FragColor = vec4(0.0, 0.0, 0.0, smoothstep(0.0, u_cloudShade.y, cover) * u_cloudShade.x * shown);
        return;
    }

    // TODO: the game's tangent frame is its shell mesh's; this one runs east
    // and north, unchecked against it
    vec3 east = cross(vec3(0.0, 1.0, 0.0), n);
    east = dot(east, east) > 1e-8 ? normalize(east) : vec3(1.0, 0.0, 0.0);
    vec3 north = cross(n, east);
    vec2 bump = texture2D(s_cloudNormalMap, uv3).xy * 1.9921875 - 1.0;
    bump.x *= mirror;
    bump *= bumps;
    vec3 bent = east * bump.x + north * bump.y + n * sqrt(max(1.0 - bump.x * bump.x - bump.y * bump.y, 0.0));
    vec3 L = normalize(-u_dirLight_direction[0].xyz);
    float lit = clamp(dot(normalize(bent), L), 0.0, 1.0);

    vec3 base = (vec3_splat(clouds) * (1.0 - u_cloudShape.w) + 0.5) - 0.44 * u_cloudShape.w;
    vec3 colour = base * u_dirLight_diffuse[0].rgb * smoothstep(0.3, 0.6, dot(n, L) * 0.5 + 0.5);
    vec3 tint = mix(vec3_splat(1.0),
                    mix(mix(vec3_splat(1.0), Hue(u_cloudColour.rgb), u_cloudTintMix.x),
                        mix(vec3_splat(1.0), Hue(u_cloudAmbient.rgb), u_cloudTintMix.x),
                        u_cloudTintMix.y),
                    u_cloudTintMix.z) * u_cloudColour.w;
    colour *= tint * (1.0 - lit) + lit;

    // TODO: the game writes this pass's colour only, keeping the shade's
    // alpha in the target; Scape's blend writes both
    gl_FragColor = vec4(toGamma(colour), cover * shown);
}

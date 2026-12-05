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

uniform vec4 u_dirLight_direction[4];
uniform vec4 u_dirLight_diffuse[4];  // color * intensity

SAMPLER2D(s_cloudMap, 0);
SAMPLER2D(s_cloudNormalMap, 1);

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

    // Thinner towards the rim, by the cover term; shown with altitude
    vec3 to_view = normalize(v_worldPos - mul(u_invView, vec4(0.0, 0.0, 0.0, 1.0)).xyz);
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

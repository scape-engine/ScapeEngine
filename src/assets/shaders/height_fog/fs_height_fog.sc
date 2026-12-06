$input v_ndc
#include "../common/common.sh"

// A planet's fog over the scene (HeightFogPass), as the reference game draws
// it from the ground: a distance fog along the view ray inside the fog's
// sphere and a height fog near the ground, each 1 - exp(-(d x density)^2).
// Premultiplied, blended ONE, INV_SRC_ALPHA over the tone mapped scene

SAMPLER2D(s_fogDepth, 0);  // linear view depth, 0 = background
SAMPLERCUBE(s_skyPrefilter, 6);  // the sky light's capture, mip 0 the sky (exposed, not tone mapped)

uniform vec4 u_skyLight;  // w = 1 with a sky light

uniform vec4 u_fogCamera;        // xyz = camera from the centre, w = ground radius
uniform vec4 u_fogBasis[3];      // right / P00, up / P11, forward
uniform vec4 u_fogScreen;        // xy = depth texels per pixel, z = fade altitude, w = fade length (0: never)
uniform vec4 u_fogColour;        // rgb, w = density
uniform vec4 u_fogFar;           // rgb = far colour, w = far density
uniform vec4 u_fogParams;        // x = max opacity, y = far max, z = sphere radius, w = sea level
uniform vec4 u_fogHeightColour;  // rgb (times the light), w = density
uniform vec4 u_fogHeight;        // x = offset, y = band, z = max, w = fade out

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

void main() {
    vec3 dir = normalize(u_fogBasis[2].xyz + v_ndc.x * u_fogBasis[0].xyz +
                         v_ndc.y * u_fogBasis[1].xyz);
    vec3 camera = u_fogCamera.xyz;

    // The ray's length in the fog's sphere, up to the scene
    vec2 hits = sphereHits(camera, dir, u_fogParams.z);
    float start = max(hits.x, 0.0);
    float end = hits.y;
    float depth = texture2DLod(s_fogDepth, gl_FragCoord.xy * u_fogScreen.xy, 0.0).r;
    if (depth > 0.0)
        end = min(end, depth / max(dot(dir, u_fogBasis[2].xyz), 1e-4));
    float d = max(end - start, 0.0);
    if (d <= 0.0)
        discard;

    float fog = clamp(thickness(d, u_fogColour.w, 0.0), 0.0, u_fogParams.x);
    float far = clamp(thickness(d, u_fogFar.w, 0.0), 0.0, u_fogParams.y);

    // The height fog, by the viewer's height over the ground or the sea
    float altitude = length(camera) - u_fogCamera.w;
    float near = 1.0 - saturate(abs(altitude - max(u_fogParams.w, 0.0)) /
                                (u_fogHeight.y - 1e-4));
    float height = saturate(near * u_fogHeight.z *
                            saturate(thickness(d, u_fogHeightColour.w, u_fogHeight.x)));
    float lit = saturate(height - thickness(d, u_fogHeight.w, u_fogHeight.x));
    float alpha = max(fog, height);
    if (u_fogScreen.w > 0.0)
        alpha *= 1.0 - saturate((altitude - u_fogScreen.z) / u_fogScreen.w);

    // The fog's colour turns toward the sky behind it by `far` (the game's
    // scattered sky), then toward the height fog's by `lit`; mixed as
    // displayed. Over the sky that is the colour already drawn, kept by the
    // blend; over the scene the sky light's capture of the sky, mapped as
    // the skybox maps it; without a sky light, the far colour
    vec3 rest = (1.0 - lit) * (1.0 - far) * toGamma(u_fogColour.rgb) +
                lit * toGamma(u_fogHeightColour.rgb);
    float behind = (1.0 - lit) * far;
    if (depth > 0.0)
    {
        vec3 sky = u_skyLight.w > 0.5
                       ? toGamma(ACESTonemap(textureCubeLod(s_skyPrefilter, dir, 0.0).rgb))
                       : toGamma(u_fogFar.rgb);
        gl_FragColor = vec4(alpha * (rest + behind * sky), alpha);
    }
    else
    {
        gl_FragColor = vec4(alpha * rest, alpha * (1.0 - behind));
    }
}

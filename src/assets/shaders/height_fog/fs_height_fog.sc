$input v_ndc
#include "../common/common.sh"

// A planet's fog over the scene (HeightFogPass), as the reference game draws
// it from the ground: a distance fog along the view ray inside the fog's
// sphere and a height fog near the ground, each 1 - exp(-(d x density)^2).
// Blended SRC_ALPHA, INV_SRC_ALPHA over the tone mapped scene

SAMPLER2D(s_fogDepth, 0);  // linear view depth, 0 = background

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
    vec3 colour = mix(u_fogColour.rgb, u_fogFar.rgb,
                      clamp(thickness(d, u_fogFar.w, 0.0), 0.0, u_fogParams.y));

    // The height fog, by the viewer's height over the ground or the sea
    float altitude = length(camera) - u_fogCamera.w;
    float near = 1.0 - saturate(abs(altitude - max(u_fogParams.w, 0.0)) /
                                (u_fogHeight.y - 1e-4));
    float height = saturate(near * u_fogHeight.z *
                            saturate(thickness(d, u_fogHeightColour.w, u_fogHeight.x)));
    colour = mix(colour, u_fogHeightColour.rgb,
                 saturate(height - thickness(d, u_fogHeight.w, u_fogHeight.x)));
    float alpha = max(fog, height);
    if (u_fogScreen.w > 0.0)
        alpha *= 1.0 - saturate((altitude - u_fogScreen.z) / u_fogScreen.w);
    gl_FragColor = vec4(toGamma(colour), alpha);
}

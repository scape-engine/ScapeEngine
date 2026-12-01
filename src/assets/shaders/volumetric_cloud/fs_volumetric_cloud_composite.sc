$input v_ndc
#include "../common/common.sh"

// Blends the clouds (fs_volumetric_cloud) over the scene: blend ONE,
// SRC_ALPHA keeps the scene times the transmittance, plus the cloud's light,
// tone mapped as the sky is

SAMPLER2D(s_cloud, 0);       // rgb = light (exposed), a = transmittance
SAMPLER2D(s_cloudDepth, 1);  // linear view depth, 0 = background

uniform vec4 u_cloudScreen;  // zw = cloud texels per pixel

vec3 ACESTonemap(vec3 x) {
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

// Whether two depths are of one surface (or both the background)
float sameSurface(float a, float b) {
    return abs(a - b) <= 0.05 * max(a, b) ? 1.0 : 0.001;
}

void main() {
    // The 4x4 cloud texels round the pixel, tent weighted, which smooths out
    // the march's per pixel jitter; each counts only where the depth it was
    // marched against is this pixel's surface, so clouds don't bleed over
    // the edges of the ground (joint bilateral upsampling)
    // TODO: temporal accumulation (jitter per frame, reprojected history)
    // for sharper clouds
    vec2 size = vec2_splat(0.5) / u_cloudScreen.zw;  // the cloud target's
    vec2 at = gl_FragCoord.xy * u_cloudScreen.zw * size - 0.5;
    vec2 base = floor(at);
    float depth = texture2DLod(s_cloudDepth, gl_FragCoord.xy * u_cloudScreen.zw, 0.0).r;
    vec4 cloud = vec4_splat(0.0);
    float total = 0.0;
    for (int y = -1; y <= 2; ++y) {
        for (int x = -1; x <= 2; ++x) {
            vec2 texel = base + vec2(float(x), float(y));
            vec2 offset = abs(texel - at);
            vec2 uv = (texel + 0.5) / size;
            float w = max(2.0 - offset.x, 0.0) * max(2.0 - offset.y, 0.0) *
                      sameSurface(depth, texture2DLod(s_cloudDepth, uv, 0.0).r);
            cloud += w * texture2DLod(s_cloud, uv, 0.0);
            total += w;
        }
    }
    cloud /= max(total, 1e-6);

    float cover = 1.0 - cloud.a;
    vec3 colour = vec3_splat(0.0);
    // Tone mapped as one opaque cloud, then weighted by its cover
    if (cover > 1e-4)
        colour = toGamma(ACESTonemap(cloud.rgb / cover)) * cover;
    gl_FragColor = vec4(colour, cloud.a);
}

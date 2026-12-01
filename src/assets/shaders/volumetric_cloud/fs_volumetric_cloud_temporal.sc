$input v_ndc
#include "../common/common.sh"

// Accumulates the clouds over frames (VolumetricCloudPass): this frame's
// march blended with the last frames' result, read where this frame's
// cloud was on screen then, and clamped to the range of this frame's
// neighbours, so clouds that moved or appeared leave no trails

SAMPLER2D(s_cloud, 0);          // this frame's march: light, transmittance
SAMPLER2D(s_cloudDistance, 1);  // how far along its ray the cloud is
SAMPLER2D(s_cloudHistory, 2);   // the result so far, as of last frame

uniform vec4 u_cloudBasis[4];   // right / P00, up / P11, forward
uniform vec4 u_cloudScreen;     // xy = texel size
uniform vec4 u_cloudTemporal;   // x = history weight (0: none), zw = texture
                                // coordinates per NDC unit
uniform mat4 u_cloudReproject;  // camera-relative position -> last frame's clip

void main() {
    vec2 uv = gl_FragCoord.xy * u_cloudScreen.xy;
    vec4 current = texture2DLod(s_cloud, uv, 0.0);

    vec4 low = current;
    vec4 high = current;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 offset = vec2(float(x), float(y)) * u_cloudScreen.xy;
            vec4 neighbour = texture2DLod(s_cloud, uv + offset, 0.0);
            low = min(low, neighbour);
            high = max(high, neighbour);
        }
    }

    // Where this frame's cloud was last frame
    vec3 dir = normalize(u_cloudBasis[2].xyz + v_ndc.x * u_cloudBasis[0].xyz +
                         v_ndc.y * u_cloudBasis[1].xyz);
    float along = texture2DLod(s_cloudDistance, uv, 0.0).r;
    vec4 clip = mul(u_cloudReproject, vec4(dir * along, 1.0));
    float weight = u_cloudTemporal.x;
    vec2 last = uv;
    if (clip.w > 0.0)
        last = uv + (clip.xy / clip.w - v_ndc) * u_cloudTemporal.zw;
    else
        weight = 0.0;
    // Off the view last frame: nothing to blend with
    vec2 bound = abs(u_cloudTemporal.zw) * 2.0;
    if (last.x < 0.0 || last.y < 0.0 || last.x > bound.x || last.y > bound.y)
        weight = 0.0;

    vec4 history = clamp(texture2DLod(s_cloudHistory, last, 0.0), low, high);
    gl_FragColor = mix(current, history, weight);
}

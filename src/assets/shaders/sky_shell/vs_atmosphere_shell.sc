$input a_position
$output v_worldPos, v_normal, v_localPos, v_shell

#include "../common/common.sh"
#include "../includes/fade.sh"

uniform vec4 u_atmosphereShell;  // x = radius, y = fade altitude, z = fade length, w = edge scale
uniform vec4 u_atmosphereShow;   // x = 1: faded in over the fade altitude, y = 1: into the HDR layer

// A sphere around the centre (the model's origin), whatever the model's
// scale: 1.08 times the radius out near the ground, 1.03 once faded in and
// 1.01 from 50 km up; with u_atmosphereShow.x, faded in over the same
// heights. Where that is thin on screen it widens to about
// 2160 x edge scale / frame height pixels, its light thinned to match
// (v_shell.y)
void main()
{
    vec3 centre = mul(u_model[0], vec4(0.0, 0.0, 0.0, 1.0)).xyz;
    vec3 dir = normalize(mul(u_model[0], vec4(a_position, 0.0)).xyz);
    vec3 view = mul(u_invView, vec4(0.0, 0.0, 0.0, 1.0)).xyz;
    vec3 up = mul(u_invView, vec4(0.0, 1.0, 0.0, 0.0)).xyz;
    float radius = u_atmosphereShell.x;
    float altitude = length(view - centre) - radius;
    float shown = clamp((altitude - u_atmosphereShell.y) / u_atmosphereShell.z, 0.0, 1.0);
    float scale = mix(mix(1.03, 1.08, 1.0 - shown), 1.01, clamp((altitude - 50000.0) * 0.00001, 0.0, 1.0));
    float depth = radius * (scale - 1.0);

    vec4 centre_clip = mul(u_viewProj, vec4(centre, 1.0));
    vec4 top_clip = mul(u_viewProj, vec4(centre + up * depth, 1.0));
    float thin = 1.0;
    if (altitude > depth && top_clip.w > 0.0 && centre_clip.w > 0.0)
    {
        float pixels = abs(top_clip.y / top_clip.w - centre_clip.y / centre_clip.w) * 0.5 * u_viewRect.w;
        float widen = max(1.0, (2160.0 * u_atmosphereShell.w / u_viewRect.w) / max(pixels, 0.001));
        thin = 1.0 / widen;
        scale = (scale - 1.0) * widen + 1.0;
    }

    vec3 worldPos = centre + dir * (radius * scale);
    v_worldPos = worldPos;
    v_normal = dir;
    v_localPos = dir * scale;
    v_shell = vec4(altitude, thin, abs(FadeAmount(centre)) * (u_atmosphereShow.x > 0.5 ? shown : 1.0), 0.0);

    gl_Position = mul(u_viewProj, vec4(worldPos, 1.0));
}

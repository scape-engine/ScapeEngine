$input a_position
$output v_worldPos, v_normal, v_localPos, v_shell

#include "../common/common.sh"
#include "../includes/fade.sh"

uniform vec4 u_atmosphereShell;  // x = radius, y = fade altitude, z = fade length, w = edge scale
uniform vec4 u_atmosphereShow;   // x = 1: faded in over the fade altitude, y = 1: into the HDR layer,
                                 // z, w = its depth faded in and from 50 km up, shares of the air's
uniform vec4 u_atmosphereAir;    // x = the air's depth, a share of the radius

// A sphere around the centre (the model's origin), whatever the model's
// scale: the air's top near the ground, narrowed by u_atmosphereShow.z once
// faded in and .w from 50 km up; with u_atmosphereShow.x, faded in over the same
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
    float air = u_atmosphereAir.x;
    float scale = 1.0 + air * mix(mix(u_atmosphereShow.z, 1.0, 1.0 - shown), u_atmosphereShow.w,
                                  clamp((altitude - 50000.0) * 0.00001, 0.0, 1.0));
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

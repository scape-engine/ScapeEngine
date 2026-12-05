$input a_position
$output v_worldPos, v_normal, v_localPos, v_shell

#include "../common/common.sh"
#include "../includes/fade.sh"

uniform vec4 u_cloudShell;  // x = radius, y = fade altitude, z = fade length, w = shell radius

// A sphere around the centre (the model's origin), put at the shell radius
// whatever the model's scale
void main()
{
    vec3 centre = mul(u_model[0], vec4(0.0, 0.0, 0.0, 1.0)).xyz;
    vec3 dir = normalize(mul(u_model[0], vec4(a_position, 0.0)).xyz);
    vec3 view = mul(u_invView, vec4(0.0, 0.0, 0.0, 1.0)).xyz;
    vec3 worldPos = centre + dir * u_cloudShell.w;
    v_worldPos = worldPos;
    v_normal = dir;
    v_localPos = normalize(a_position);
    v_shell = vec4(length(view - centre) - u_cloudShell.x, 1.0, abs(FadeAmount(centre)), 0.0);

    gl_Position = mul(u_viewProj, vec4(worldPos, 1.0));
}

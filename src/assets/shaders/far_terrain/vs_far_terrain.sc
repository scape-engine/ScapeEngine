$input a_position, a_normal
$output v_worldPos, v_normal, v_localPos, v_fade

#include "../common/common.sh"
#include "../includes/fade.sh"

// A sphere around the terrain's centre (the model's origin)
void main()
{
    vec4 worldPos = mul(u_model[0], vec4(a_position, 1.0));
    v_worldPos = worldPos.xyz;
    v_normal = normalize(mul(u_model[0], vec4(a_normal, 0.0)).xyz);
    v_localPos = a_position;
    v_fade = FadeAmount(mul(u_model[0], vec4(0.0, 0.0, 0.0, 1.0)).xyz);

    gl_Position = mul(u_viewProj, worldPos);
}

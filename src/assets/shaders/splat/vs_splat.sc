$input a_position, a_normal, a_texcoord0, a_texcoord2
$output v_worldPos, v_normal, v_weightsLow, v_weightsHigh, v_localPos, v_localNormal, v_fade

#include "../common/common.sh"
#include "../includes/fade.sh"

// a_texcoord0, a_texcoord2: the weights of layers 0-3 and 4-7
void main()
{
    vec4 worldPos = mul(u_model[0], vec4(a_position, 1.0));
    v_worldPos = worldPos.xyz;
    v_normal = normalize(mul(u_model[0], vec4(a_normal, 0.0)).xyz);
    v_weightsLow = a_texcoord0;
    v_weightsHigh = a_texcoord2;
    // Textures follow the mesh, not the world: moving it moves them along
    v_localPos = a_position;
    v_localNormal = a_normal;
    v_fade = FadeAmount(mul(u_model[0], vec4(0.0, 0.0, 0.0, 1.0)).xyz);

    gl_Position = mul(u_viewProj, worldPos);
}

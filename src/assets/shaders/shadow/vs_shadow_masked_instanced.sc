$input a_position, a_texcoord0, i_data0, i_data1, i_data2, i_data3, i_data4
$output v_depth, v_fade, v_texcoord0

#include <bgfx_shader.sh>
#include "../includes/fade.sh"

// vs_shadow_instanced.sc with the texture coordinates, for a masked
// material's cut-out (fs_shadow_masked.sc, or a shader graph's)
void main()
{
    vec4 worldPos = (i_data0 * a_position.x + i_data1 * a_position.y + i_data2 * a_position.z + i_data3);
    gl_Position = mul(u_viewProj, worldPos);

    v_depth = gl_Position.z;
    v_fade = FadeAmount(i_data4.xyz);
    v_texcoord0 = a_texcoord0;
}

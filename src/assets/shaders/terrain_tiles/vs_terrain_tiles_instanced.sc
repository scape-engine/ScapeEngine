$input a_position, a_normal, a_texcoord0, a_texcoord2, i_data0, i_data1, i_data2, i_data3, i_data4
$output v_worldPos, v_normal, v_tiles, v_centrePos, v_up, v_centreNormal, v_fade, v_axisX, v_axisY

#include "../common/common.sh"
#include "../includes/fade.sh"

// vs_terrain_tiles.sc with the model matrix per instance: its columns (glm's
// layout) applied by hand, so every backend reads them alike. Each instance
// fades by its anchor
void main()
{
    vec4 worldPos = i_data0 * a_position.x + i_data1 * a_position.y + i_data2 * a_position.z + i_data3;
    v_worldPos = worldPos.xyz;
    v_normal = normalize((i_data0 * a_normal.x + i_data1 * a_normal.y + i_data2 * a_normal.z).xyz);
    v_tiles = a_texcoord0;
    v_centrePos = a_texcoord2;
    v_centreNormal = a_normal;
    // Away from the centre, in world space
    v_up = normalize((i_data0 * a_texcoord2.x + i_data1 * a_texcoord2.y + i_data2 * a_texcoord2.z).xyz);
    // The centre space's x and y in world space (tile normals turn by them)
    v_axisX = normalize(i_data0.xyz);
    v_axisY = normalize(i_data1.xyz);
    v_fade = FadeAmount(i_data4.xyz);

    gl_Position = mul(u_viewProj, worldPos);
}

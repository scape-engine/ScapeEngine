$input v_depth, v_fade, v_texcoord0

#include <bgfx_shader.sh>
#include "../includes/dither.sh"

// fs_shadow.sc cut out as a masked standard material is (fs_lit.sc)
uniform vec4 u_meshColor;       // a = alpha factor
uniform vec4 u_materialParams;  // z = alpha cutoff
SAMPLER2D(s_albedo, 0);

void main() {
    DitherDiscard(v_fade, gl_FragCoord.xy);
    if (texture2D(s_albedo, v_texcoord0).a * u_meshColor.a < u_materialParams.z) discard;
}

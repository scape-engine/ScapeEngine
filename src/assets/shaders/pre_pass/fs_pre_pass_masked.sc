$input v_viewNormal, v_viewDepth, v_fade, v_texcoord0

#include <bgfx_shader.sh>
#include "../includes/dither.sh"

// fs_pre_pass.sc cut out as a masked standard material is (fs_lit.sc):
// where its alpha is under the cutoff
uniform vec4 u_meshColor;       // a = alpha factor
uniform vec4 u_materialParams;  // z = alpha cutoff
SAMPLER2D(s_albedo, 0);

void main()
{
    DitherDiscard(v_fade, gl_FragCoord.xy);
    if (texture2D(s_albedo, v_texcoord0).a * u_meshColor.a < u_materialParams.z) discard;
    gl_FragData[0] = vec4(normalize(v_viewNormal), 1.0);  // view-space normal
    gl_FragData[1] = vec4(v_viewDepth, 0.0, 0.0, 1.0);    // linear view depth
}

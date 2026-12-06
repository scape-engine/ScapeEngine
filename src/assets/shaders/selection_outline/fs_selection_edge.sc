$input v_ndc

#include <bgfx_shader.sh>

SAMPLER2D(s_selectionMask, 0);  // r = 1 on a selected mesh

uniform vec4 u_selectionEdge;    // x = width (pixels), zw = mask texel size
uniform vec4 u_selectionColour;

// The outline: pixels off the selection within its width of it
void main()
{
    vec2 uv = gl_FragCoord.xy * u_selectionEdge.zw;
    if (texture2DLod(s_selectionMask, uv, 0.0).r > 0.5)
        discard;
    float width = u_selectionEdge.x;
    int reach = int(ceil(width));
    float near = 0.0;
    for (int y = -reach; y <= reach; ++y) {
        for (int x = -reach; x <= reach; ++x) {
            vec2 offset = vec2(float(x), float(y));
            if (dot(offset, offset) <= width * width)
                near = max(near, texture2DLod(s_selectionMask, uv + offset * u_selectionEdge.zw, 0.0).r);
        }
    }
    if (near < 0.5)
        discard;
    gl_FragColor = u_selectionColour;
}

$input v_ndc

#include <bgfx_shader.sh>

// The selection mask, where the selected meshes marked the stencil
void main()
{
    gl_FragColor = vec4_splat(1.0);
}

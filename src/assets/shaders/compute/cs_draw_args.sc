#include "bgfx_compute.sh"

// A draw list's indirect draws (DrawList::Build): bgfx's indirect buffers are
// written only by compute shaders, so the CPU's arguments are copied in here.
// Per draw: x its index count, y its first index, z its base vertex, w its
// first instance; one instance each
BUFFER_RO(b_args, uvec4, 0);
BUFFER_WO(b_draws, uvec4, 1);

// x: how many draws
uniform vec4 u_drawArgs;

NUM_THREADS(64, 1, 1)
void main()
{
    uint i = gl_GlobalInvocationID.x;
    if (i >= uint(u_drawArgs.x))
        return;
    uvec4 args = b_args[i];
    drawIndexedIndirect(b_draws, i, args.x, 1u, args.y, args.z, args.w);
}

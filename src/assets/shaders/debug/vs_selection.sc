$input a_position

#include "common.sh"

// A mesh as it is, for the selection outline's mask
void main() {
      gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));
}

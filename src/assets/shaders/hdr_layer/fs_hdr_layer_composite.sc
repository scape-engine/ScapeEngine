$input v_ndc
#include "../common/common.sh"

// The HDR layer (HdrLayerPass) over the scene: its linear light tone mapped
// as the sky is, blended by the layer's alpha (blend SRC_ALPHA,
// INV_SRC_ALPHA), so it covers what is behind it as far as it is opaque

SAMPLER2D(s_hdrLayer, 0);  // rgb = linear light, a = cover

uniform vec4 u_hdrLayerScreen;  // zw = layer texels per pixel

vec3 ACESTonemap(vec3 x) {
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

void main() {
    vec4 layer = texture2DLod(s_hdrLayer, gl_FragCoord.xy * u_hdrLayerScreen.zw, 0.0);
    gl_FragColor = vec4(toGamma(ACESTonemap(max(layer.rgb, 0.0))), saturate(layer.a));
}

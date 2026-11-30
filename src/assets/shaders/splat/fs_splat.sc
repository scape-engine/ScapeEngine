$input v_worldPos, v_normal, v_weightsLow, v_weightsHigh, v_localPos, v_localNormal, v_fade

#include "../common/common.sh"
#include "../includes/lit.sh"
#include "../includes/dither.sh"

//
// Splat material (SplatMaterial): up to eight layers, each a base colour,
// metallic and roughness and an albedo map projected from three sides,
// mixed by the vertex's layer weights and lit as the standard material is
//

// Per layer (columns), point sampled: row 0 the base colour, row 1
// metallic, roughness, 1 / tiling and 1 where it has an albedo map
SAMPLER2D(s_layerConstants, 0);
// The layers' albedo maps, one array layer each (sRGB values, as stored)
SAMPLER2DARRAY(s_layerAlbedo, 1);

vec4 LayerConstant(float layer, float row)
{
    return texture2DLod(s_layerConstants, vec2((layer + 0.5) / 8.0, (row + 0.5) / 2.0), 0.0);
}

// The layer's albedo map from the three axes, each by how much the surface
// faces it
vec3 Triplanar(float layer, vec3 p, vec3 blend)
{
    vec3 x = texture2DArray(s_layerAlbedo, vec3(p.zy, layer)).rgb;
    vec3 y = texture2DArray(s_layerAlbedo, vec3(p.xz, layer)).rgb;
    vec3 z = texture2DArray(s_layerAlbedo, vec3(p.xy, layer)).rgb;
    return toLinear(x * blend.x + y * blend.y + z * blend.z);
}

void main()
{
    DitherDiscard(v_fade, gl_FragCoord.xy);
    vec3 N = normalize(v_normal);
    vec3 V = normalize(u_viewPos.xyz - v_worldPos);

    vec3 blend = pow(abs(normalize(v_localNormal)), vec3_splat(4.0));
    blend /= max(blend.x + blend.y + blend.z, 0.0001);

    float weights[8];
    weights[0] = v_weightsLow.x;  weights[1] = v_weightsLow.y;
    weights[2] = v_weightsLow.z;  weights[3] = v_weightsLow.w;
    weights[4] = v_weightsHigh.x; weights[5] = v_weightsHigh.y;
    weights[6] = v_weightsHigh.z; weights[7] = v_weightsHigh.w;

    // Each layer by its share of the weights; none: layer 0
    float total = 0.0;
    for (int i = 0; i < 8; ++i)
        total += max(weights[i], 0.0);
    vec3 colour = vec3_splat(0.0);
    float metallic = 0.0;
    float roughness = 0.0;
    for (int i = 0; i < 8; ++i) {
        float w = total > 0.0001 ? max(weights[i], 0.0) / total
                                 : (i == 0 ? 1.0 : 0.0);
        if (w <= 0.001)
            continue;
        float layer = float(i);
        vec4 base = LayerConstant(layer, 0.0);
        vec4 surface = LayerConstant(layer, 1.0);
        vec3 albedo = base.rgb;
        if (surface.w > 0.5)
            albedo *= Triplanar(layer, v_localPos * surface.z, blend);
        colour += albedo * w;
        metallic += surface.x * w;
        roughness += surface.y * w;
    }

    vec3 result = LitSurface(N, V, v_worldPos, gl_FragCoord.xy, colour,
                             metallic, clamp(roughness, 0.04, 1.0), 1.0);
    gl_FragColor = vec4(toGamma(result), 1.0);
}

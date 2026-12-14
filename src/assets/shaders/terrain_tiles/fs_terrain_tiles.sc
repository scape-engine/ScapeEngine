$input v_worldPos, v_normal, v_tiles, v_centrePos, v_up, v_centreNormal, v_fade, v_axisX, v_axisY

#include "../common/common.sh"
#include "../includes/lit.sh"
#include "../includes/dither.sh"

//
// Tiled terrain material (TerrainMaterial): each point mixes up to eight
// tiles (terrain_tiles.sh), each its image recoloured by the tile colour (or
// the flat colour) and its normal image tilting the normal, near and far
// images mixed by distance, lit as the standard material is
//

uniform vec4 u_terrainParams;  // x = roughness
uniform vec4 u_tileNoise;      // x, y = sample frequencies, z = second sample weight, w = offset
uniform vec4 u_tileRepeat;     // x, y = metres the near and far images repeat over, z, w = the distances the far ones fade in between
uniform vec4 u_tileNormals;    // x = normal strength (0: none), y = green's sign

// Per tile (columns), point sampled: row 0 the tile colour as HSV and its
// height offset, row 1 the image's mean HSV and its height scale, row 2 x = 1
// where the tile has an image, row 3 the far image's mean HSV and the height
// scale
SAMPLER2D(s_tileConstants, 0);
// The tile images, one layer per tile: colour (sRGB values, read as stored)
// and height in alpha; their normal images; the far versions of both
SAMPLER2DARRAY(s_tileImages, 1);
SAMPLER2DARRAY(s_tileNormals, 2);
SAMPLER2DARRAY(s_tileFarImages, 3);
SAMPLER2DARRAY(s_tileFarNormals, 4);

vec4 TileConstant(float tile, float row)
{
    return texture2DLod(s_tileConstants, vec2((tile + 0.5) / 23.0, (row + 0.5) / 4.0), 0.0);
}

// Read with given gradients, so reads may sit in branches
#if BGFX_SHADER_LANGUAGE_HLSL || BGFX_SHADER_LANGUAGE_PSSL || BGFX_SHADER_LANGUAGE_SPIRV || BGFX_SHADER_LANGUAGE_METAL
#define TileRead(s, coord, dx, dy) s.m_texture.SampleGrad(s.m_sampler, coord, dx, dy)
#else
#define TileRead(s, coord, dx, dy) textureGrad(s, coord, dx, dy)
#endif

#define TERRAIN_SAMPLE(tile, u, v, dx, dy, far) \
    (far > 0.5 ? TileRead(s_tileFarImages, vec3(u, v, tile), dx, dy) \
               : TileRead(s_tileImages, vec3(u, v, tile), dx, dy))
#define TERRAIN_NORMAL_SAMPLE(tile, u, v, dx, dy, far) \
    (far > 0.5 ? TileRead(s_tileFarNormals, vec3(u, v, tile), dx, dy) \
               : TileRead(s_tileNormals, vec3(u, v, tile), dx, dy))
#define TERRAIN_TARGET(tile) TileConstant(tile, 0.0)
#define TERRAIN_AVERAGE(tile) TileConstant(tile, 1.0)
#define TERRAIN_FAR_AVERAGE(tile) TileConstant(tile, 3.0)
#define TERRAIN_HAS_IMAGE(tile) TileConstant(tile, 2.0).x
#include "../includes/terrain_tiles.sh"

// Value noise, 0..1
// TODO: a noise texture, as tiling noise costs less than hashing per pixel
float TerrainHash(vec3 p)
{
    p = fract(p * 0.3183099 + vec3(0.71, 0.113, 0.419));
    p *= 17.0;
    return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float TerrainValueNoise(vec3 p)
{
    vec3 i = floor(p);
    vec3 f = fract(p);
    vec3 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(TerrainHash(i + vec3(0.0, 0.0, 0.0)), TerrainHash(i + vec3(1.0, 0.0, 0.0)), u.x),
                   mix(TerrainHash(i + vec3(0.0, 1.0, 0.0)), TerrainHash(i + vec3(1.0, 1.0, 0.0)), u.x), u.y),
               mix(mix(TerrainHash(i + vec3(0.0, 0.0, 1.0)), TerrainHash(i + vec3(1.0, 0.0, 1.0)), u.x),
                   mix(TerrainHash(i + vec3(0.0, 1.0, 1.0)), TerrainHash(i + vec3(1.0, 1.0, 1.0)), u.x), u.y),
               u.z);
}

void main()
{
    DitherDiscard(v_fade, gl_FragCoord.xy);
    vec3 N = normalize(v_normal);
    vec3 V = normalize(u_viewPos.xyz - v_worldPos);

    float noise = TerrainNoiseWeight(TerrainValueNoise(v_centrePos * u_tileNoise.x),
                                     TerrainValueNoise(v_centrePos * u_tileNoise.y),
                                     u_tileNoise);
    // The far images fade in with distance
    float far = u_tileRepeat.w > u_tileRepeat.z
              ? smoothstep(u_tileRepeat.z, u_tileRepeat.w, length(u_viewPos.xyz - v_worldPos))
              : 0.0;
    vec3 offset;
    vec3 colour = toLinear(TerrainShadeAt(v_tiles.x, v_tiles.y, v_tiles.z,
                                          normalize(v_centreNormal),
                                          dot(normalize(v_up), N), noise, v_centrePos,
                                          far, dFdx(v_centrePos), dFdy(v_centrePos),
                                          u_tileRepeat.xy, u_tileNormals.xy, offset));
    // The tile normals' tilt, from centre space to world space
    vec3 axisX = normalize(v_axisX);
    vec3 axisY = normalize(v_axisY);
    N = normalize(N + axisX * offset.x + axisY * offset.y + cross(axisX, axisY) * offset.z);

    // TODO: water below sea level (v_tiles.w)
    vec3 result = LitSurface(N, V, v_worldPos, gl_FragCoord.xy, colour, 0.0,
                             clamp(u_terrainParams.x, 0.04, 1.0), 1.0);
    gl_FragColor = vec4(toGamma(result), 1.0);
}

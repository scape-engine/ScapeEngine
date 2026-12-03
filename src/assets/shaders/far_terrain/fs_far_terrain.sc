$input v_worldPos, v_normal, v_localPos, v_fade

#include "../common/common.sh"
#include "../includes/lit.sh"
#include "../includes/dither.sh"
#include "../includes/terrain_tiles.sh"

//
// Terrain seen from far (FarTerrainMaterial), as the reference game draws a
// planet from space: one tile's image projected along each axis at two
// scales and recoloured, and liquid wherever its level is above the height
// cube map's height, read along the direction from the centre
//

uniform vec4 u_farTerrain;    // x = liquid level, y = height of a cube texel of 1, z = radius, w = roughness
uniform vec4 u_liquidColour;  // rgb = colour (linear), w = roughness

// As TerrainMaterial's: per tile the colour (HSV), the image's mean (HSV),
// and x = 1 where it has an image; the tile images, one layer per tile
SAMPLER2D(s_tileConstants, 0);
SAMPLER2DARRAY(s_tileImages, 1);
SAMPLERCUBE(s_heightCube, 2);

// The tile the game shows from far
#define FAR_TILE 1.0

vec4 FarTileConstant(float row)
{
    return texture2DLod(s_tileConstants, vec2((FAR_TILE + 0.5) / 23.0, (row + 0.5) / 3.0), 0.0);
}

// The tile's colour (sRGB values) read along `axis` at `uv`
vec3 FarTexel(int axis, vec3 uv)
{
    vec2 axis_uv = TerrainAxisUv(axis, uv);
    vec4 texel = texture2DArray(s_tileImages, vec3(axis_uv.x, axis_uv.y, FAR_TILE));
    return TerrainTexelColour(vec4(TerrainRgbToHsv(texel.xyz), texel.w),
                              FarTileConstant(0.0), FarTileConstant(1.0),
                              FarTileConstant(2.0).x);
}

void main()
{
    DitherDiscard(v_fade, gl_FragCoord.xy);
    vec3 dir = normalize(v_localPos);
    vec3 local_pos = dir * u_farTerrain.z;
    float liquid = u_farTerrain.x > textureCube(s_heightCube, dir).x * u_farTerrain.y ? 1.0 : 0.0;

    // Axes under 0.003 of the mix are skipped, the two scales averaged
    vec3 projection = TerrainProjection(dir);
    vec3 near_uv = local_pos / 16384.0;
    vec3 far_uv = local_pos / 32768.0;
    vec3 near_colour = vec3(0.0, 0.0, 0.0);
    vec3 far_colour = vec3(0.0, 0.0, 0.0);
    for (int a = 0; a < 3; a++)
    {
        if (projection[a] <= 0.003) continue;
        far_colour += FarTexel(a, far_uv) * projection[a];
        near_colour += FarTexel(a, near_uv) * projection[a];
    }
    vec3 c = mix(far_colour, near_colour, 0.5);
    // The game's sRGB to linear
    vec3 land = c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878);

    // TODO: the tile's normal map and value noise bump the land (the game
    // bends the normal 0.85 of the way); tile images carry no normals yet
    vec3 N = normalize(v_normal);
    vec3 V = normalize(u_viewPos.xyz - v_worldPos);
    vec3 colour = mix(land, u_liquidColour.xyz, liquid);
    float roughness = mix(u_farTerrain.w, u_liquidColour.w, liquid);
    vec3 result = LitSurface(N, V, v_worldPos, gl_FragCoord.xy, colour, 0.0,
                             clamp(roughness, 0.04, 1.0), 1.0);
    gl_FragColor = vec4(toGamma(result), 1.0);
}

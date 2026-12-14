$input v_worldPos, v_normal, v_localPos, v_fade

#include "../common/common.sh"
#include "../includes/lit.sh"
#include "../includes/dither.sh"
#include "../includes/terrain_tiles.sh"

//
// Terrain seen from far (FarTerrainMaterial), as the reference game draws a
// planet from space: one tile's image projected along each axis at two
// sizes and recoloured (the far tile images when the look has them), its
// normal bumped by a normal map (or the tile's normal image) and a noise map,
// and liquid wherever its level is above the height cube map's height, read
// along the direction from the centre
//

uniform vec4 u_farTerrain;    // x = liquid level, y = height of a cube texel of 1, z = radius, w = roughness
uniform vec4 u_liquidColour;  // rgb = colour (linear), w = roughness
uniform vec4 u_farTile;       // x = tile, y = near size, z = far size, w = noise repeats per image
uniform vec4 u_farBump;       // x = bump, y = noise strength, z = noise roughness, w = liquid flatten
uniform vec4 u_farMaps;       // x = 1: a normal map, y = 1: a noise map, z = 1: the tile's normal image as it, w = its green's sign
uniform vec4 u_farTileMaps;   // x = 1: the far tile images (their mean in row 3)

// As TerrainMaterial's: per tile the colour (HSV), the image's mean (HSV),
// and x = 1 where it has an image; the tile images, one layer per tile
SAMPLER2D(s_tileConstants, 0);
SAMPLER2DARRAY(s_tileImages, 1);
SAMPLERCUBE(s_heightCube, 2);
// RG the slope, A the roughness; the noise's RG slope, A off the roughness
SAMPLER2D(s_farNormal, 3);
SAMPLER2D(s_farNoise, 4);
// The look's tile normal images, one layer per tile (u_farMaps.z)
SAMPLER2DARRAY(s_tileNormals, 10);

vec4 FarTileConstant(float row)
{
    return texture2DLod(s_tileConstants, vec2((u_farTile.x + 0.5) / 23.0, (row + 0.5) / 4.0), 0.0);
}

// The tile's colour (sRGB values) read along `axis` at `uv`
vec3 FarTexel(int axis, vec3 uv)
{
    vec2 axis_uv = TerrainAxisUv(axis, uv);
    vec4 texel = texture2DArray(s_tileImages, vec3(axis_uv.x, axis_uv.y, u_farTile.x));
    return TerrainTexelColour(vec4(TerrainRgbToHsv(texel.xyz), texel.w),
                              FarTileConstant(0.0),
                              FarTileConstant(u_farTileMaps.x > 0.5 ? 3.0 : 1.0),
                              FarTileConstant(2.0).x);
}

// The normal along `axis` at `uv` (and the noise at noise_uv), reoriented
// onto the sphere's normal n as the game does; `roughness` the map's
vec3 FarBumpNormal(int axis, vec3 n, vec3 uv, vec3 noise_uv, out float roughness)
{
    vec2 axis_uv = TerrainAxisUv(axis, uv);
    vec4 map = mix(vec4(0.5, 0.5, 1.0, 1.0), texture2D(s_farNormal, axis_uv), u_farMaps.x);
    if (u_farMaps.z > 0.5)
    {
        // As the normal map reads it: green down, no roughness of its own
        vec4 tile = texture2DArray(s_tileNormals, vec3(axis_uv.x, axis_uv.y, u_farTile.x));
        map = vec4(tile.x, u_farMaps.w < 0.0 ? tile.y : 1.0 - tile.y, 1.0, 1.0);
    }
    vec4 noise = mix(vec4(0.5, 0.5, 1.0, 0.0), texture2D(s_farNoise, TerrainAxisUv(axis, noise_uv)), u_farMaps.y);
    vec3 t = vec3(map.x * 2.0 - 1.0, 1.0 - map.y * 2.0, 0.0);
    t.z = sqrt(clamp(1.0 - t.x * t.x - t.y * t.y, 0.0, 1.0));
    t.xy = -t.xy;

    float side = axis == 0 ? n.x : (axis == 1 ? n.y : n.z);
    vec3 g = axis == 0 ? vec3(n.y, n.z, abs(n.x) + 1.0)
           : (axis == 1 ? vec3(n.z, n.x, abs(n.y) + 1.0)
                        : vec3(n.x, n.y, abs(n.z) + 1.0));
    vec3 r = g * dot(g, t) / g.z - t;
    r.xy += (noise.xy * 2.0 - 1.0) * u_farBump.y;
    r.z *= sign(side);
    roughness = clamp(map.w - noise.w * u_farBump.z, 0.0, 1.0);
    return axis == 0 ? r.zxy : (axis == 1 ? r.yzx : r);
}

void main()
{
    DitherDiscard(v_fade, gl_FragCoord.xy);
    vec3 dir = normalize(v_localPos);
    vec3 local_pos = dir * u_farTerrain.z;
    float liquid = u_farTerrain.x > textureCube(s_heightCube, dir).x * u_farTerrain.y ? 1.0 : 0.0;

    // Axes under 0.003 of the mix are skipped, the two sizes averaged
    vec3 projection = TerrainProjection(dir);
    vec3 near_uv = local_pos / u_farTile.y;
    vec3 far_uv = local_pos / u_farTile.z;
    vec3 near_colour = vec3(0.0, 0.0, 0.0);
    vec3 far_colour = vec3(0.0, 0.0, 0.0);
    vec3 near_normal = vec3(0.0, 0.0, 0.0);
    vec3 far_normal = vec3(0.0, 0.0, 0.0);
    float near_roughness = 0.0;
    float far_roughness = 0.0;
    for (int a = 0; a < 3; a++)
    {
        if (projection[a] <= 0.003) continue;
        float rough;
        far_colour += FarTexel(a, far_uv) * projection[a];
        far_normal += FarBumpNormal(a, dir, far_uv, far_uv * u_farTile.w, rough) * projection[a];
        far_roughness += rough * projection[a];
        near_colour += FarTexel(a, near_uv) * projection[a];
        near_normal += FarBumpNormal(a, dir, near_uv, near_uv * u_farTile.w, rough) * projection[a];
        near_roughness += rough * projection[a];
    }
    vec3 c = mix(far_colour, near_colour, 0.5);
    // The game's sRGB to linear
    vec3 land = c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878);

    // Bent towards the bump on land, back to the sphere's on liquid
    vec3 bumped = normalize(mix(dir, (near_normal + far_normal) * 0.5, u_farBump.x * (1.0 - liquid)));
    vec3 bumped_world = normalize(mul(u_model[0], vec4(bumped, 0.0)).xyz);
    vec3 N = normalize(mix(bumped_world, normalize(v_normal), liquid * u_farBump.w));
    vec3 V = normalize(u_viewPos.xyz - v_worldPos);
    vec3 colour = mix(land, u_liquidColour.xyz, liquid);
    // With a normal map its roughness, scaled by the land's
    float land_roughness = u_farMaps.x > 0.5
                         ? mix(far_roughness, near_roughness, 0.5) * u_farTerrain.w
                         : u_farTerrain.w;
    float roughness = mix(land_roughness, u_liquidColour.w, liquid);
    vec3 result = LitSurface(N, V, v_worldPos, gl_FragCoord.xy, colour, 0.0,
                             clamp(roughness, 0.04, 1.0), 1.0);
    gl_FragColor = vec4(toGamma(result), 1.0);
}

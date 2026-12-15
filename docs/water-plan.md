# Water plan: oceans, lakes, rivers

Scape's own extension: the reference game has one sea level per planet and no
lakes or rivers, so nothing here is checked against it. Everything is generic
water (any game, any world), with the planet generator only linking to it.

## Where the sea stands now

- `Water::Subsystem::Make` gives the Sea entity a `WaveFieldComponent`, a
  `WaterSurfaceTag` and one grid mesh: 256 × 256 vertices over 4096 m,
  closer in the middle, moved under the viewer each frame and bent onto the
  sphere of radius + sea level (`vs_water_surface.sc`).
- So it is already not a whole water sphere: it is a viewer-centred patch.
  Its costs and gaps are:
  - all 65 536 vertices run the wave vertex shader every frame, over land as
    much as over sea; the depth test hides the land part, but only after the
    vertex work and rasterising;
  - past 2 km from the viewer there is no near water (the patch ends), and
    above Draw Altitude (10 km) it hides and the far terrain's liquid takes
    over;
  - the water depth under it is one constant (`WaveFieldComponent::depth` =
    180 m, a TODO), so no shallows, shore colour or wave damping;
  - coarse terrain LODs move the coastline (TODO in procworld.cpp);
  - one surface per entity, centred on the nearest viewer only.
- Nothing is measured yet: the first step of any change below is to time the
  water node (GPU) and `Water::Subsystem::Update` (CPU) on a sea planet, over
  open sea and over land.

## Oceans: the options

| Option | What it is | Saves | Costs |
| --- | --- | --- | --- |
| A. Tiled patch with a coverage mask | Split the patch into tiles (say 16 × 16); draw only tiles the planet's coarse height says hold water (ground under level + wave height margin somewhere in the tile) | Nearly all the vertex work over land; the whole draw and the wave compute job on a planet or place with no water near | One tile min/max table per planet (from the height cube job), a per-tile cull each frame |
| B. Water meshes from the voxels | The region mesher also writes the water surface where voxels are water (material 7), streamed and culled with the regions | Exact coastlines at every LOD; water only where regions are | Water tied to the voxel mesher; more meshes against the 4096 vertex/index buffer cap regions already reach; lakes need their level in the voxels anyway |
| C. Quadtree / clipmap on the cube sphere | Tiles of falling detail from the viewer out to the horizon, culled by the mask, like the terrain's LODs | Even density on screen, water out to the horizon from any height (no 10 km hand-off) | The most code; a second LOD scheme beside the terrain's |
| D. Screen-space projected grid | A grid in screen space projected onto the sea | Vertices only where seen | No land cull, swimming and aliasing as the camera moves, awkward on a sphere |

**Chosen: A (done, see TODO.md "Sea tiles"); C is a TODO, only if the 2 km
range or the 10 km hand-off shows.** A keeps the grid, the shaders and the far terrain hand-off, and it
is the same coverage mask lakes need, so one change serves both. The mask
can also read the reference game's own sea flag: `CubemapHeights` already
marks each texel sea or land and gives the sea depth there, which also fills
the constant `depth` TODO (shallows, shore colour). B is rejected: it ties
water to the mesher and the buffer cap. D fits neither the sphere nor lakes.

## Water bodies (oceans and lakes alike)

A water body is an entity with:

- `WaveFieldComponent`: as now; its `radius` is the level (radius + sea level,
  or radius + a lake's level), its waves the body's own settings;
- `WaterSurfaceTag`: as now;
- a new **`CoverageMaskComponent`** (generic, nothing about water in it): a
  low-resolution mask over the parent's sphere or plane saying where the
  surface exists, plus a depth per texel. The water subsystem culls tiles
  with it and the shader fades the edge and reads depth from it.

A sea is one body covering the planet; a lake is a body with a small patch
(its extent, not 4096 m) and a mask of its basin. Each body's patch size,
grid resolution, tile count and draw altitude are its own settings.

## Lakes

1. **Drainage grid.** A float height grid over the planet's cube sphere
   (6 faces × N², N = 256 by default, a setting) from
   `VoxelGenerator::TerrainHeight` (layers 0–3, 6, 7). Not the R8 height
   cube: it holds only layers 0, 6 and 7, and quantised to 256 steps it
   flattens basins. Made on the job workers with the height cube; to be
   timed (about 400 k height reads).
2. **Depression fill.** Priority-flood (Barnes et al. 2014) over the grid,
   neighbours crossing face edges, seeded from sea cells (or the lowest cell
   on a planet without sea). It gives every closed basin, its spill height
   and its cells.
3. **Which basins become lakes.** Settings, not constants: Min Area, Min
   Depth, Fill (0–1: the level between the basin floor and its spill
   height), Max Lakes, an optional mask graph or the biome to allow them.
   Seeded from the planet seed so a planet always has the same lakes.
4. **Lake entities.** One water body per lake (as above), its mask from the
   basin cells under its level, its waves from a Lakes stage's wave settings
   (calmer than the sea's by default, editable).
5. **Agreeing with the voxels.** The voxel terrain has more than the grid:
   grid layers, features, caves and stamps, and finer detail. Where the true
   ground at the mask's edge is lower than the lake level, water would show
   a cut edge. First version: soft mask edges and a margin; then a check per
   region at load (ground under the level outside the mask) that either
   trims the mask or raises the rim with a stamp (the Stamps stage's add).
6. **Everything that stands on the ground.** Object and herd placement and
   the navmesh treat points under a lake's level inside its mask as water,
   as material 7 is now.
7. **From far.** The far terrain draws its liquid at one level; lakes need a
   lake mask cube (level per texel) read by `fs_far_terrain.sc`. Later step.
8. **Editor.** A Lakes stage in the PCG panel (the settings above, a
   coverage preview on the far terrain), and each lake in the hierarchy as
   generator-made entities (EntityLink), their wave settings editable.

## Rivers (after lakes)

- Flow directions and accumulation on the same drainage grid (D8 or D∞ after
  the fill), a river where accumulation passes a threshold, from a source
  to the sea or a lake.
- Each river a path (polyline over the sphere) refined below the grid's
  resolution with noise meanders; its bed carved by stamps along it (width
  and depth from accumulation); its surface a strip mesh following the path
  with its level falling along it, waves flowing downstream.
- Waterfalls where the level drops faster than a setting allows.

## Steps

1. Measure the sea as it is (GPU water node, CPU update; over sea and land).
2. Coverage mask + tiled patch for the sea (option A): tile min/max from
   the height cube job, per-tile cull, wave job off when no tile is drawn;
   depth from `CubemapHeights`' sea depth. Measure again. Test: mask and
   cull on a small synthetic height cube.
3. Drainage grid + priority-flood in worldgen (logic only, no game
   content). Tests: a synthetic bowl fills to its rim; two bowls joined by a
   saddle spill at the saddle; cells across a face edge are neighbours.
4. Lake selection settings and lake entities; Lakes stage in the editor.
5. Voxel agreement (soft edge, then the per-region check), placement and
   navmesh under lakes.
6. Lakes from far; then rivers.

## Open questions

- N for the drainage grid against planet radius (texel size grows with it).
- Lakes on gas giants and moons: allowed by settings, or not at all?
- Underwater fog and colour for lakes (the height fog only knows the sea
  level).

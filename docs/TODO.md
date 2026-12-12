# TODO

- **Component reference docs:** one docs file per component (description, fields, tooltips), built into the editor's help and inspector tooltips, and turned into a generated reference site.
- **Hierarchy object types:** every hierarchy row shows what the object is (static mesh, light, camera, planet, ...) by an icon or label taken from its components.
- **Graph nodes:** no 3D noise nodes (`FN2_Simplex3D`, `FN2_Perlin3D`) and no fractal domain warp (`DomainWarpFractal`); both are TODOs in `noise.h`. They matter once graphs make volumes: caves, overhangs, asteroid fields.
- **Planets:** water colour, moon terrain rules, per-planet texture inputs. The far-planet outline fix and the HDR shell were never captured again.
- **Weather particles:** wait on a particle system, worth building as an engine feature in its own right.
- **Ground settling:** the footprint fallback is all there is (collision is runtime in the source system); a physics-backed ray query would make it general.
- **Generic generators:** done, each a dependency-free core in `engine/math`, an asset with its own tab in the right container, and a spawner source:
  - **Tile solver (WFC):** `Math::SolveTiles`, `.tileset`, Tile Solver source. Left: fixed cells and per-tile counts in the editor (the solver has fixed cells), turns round other axes, mirrored tiles, sockets that only meet their mirror, a graph node reading solved cells.
  - **Part growth (the reference game's L-system buildings):** `Math::GrowParts`, `.partgrammar` (locators from model nodes by a prefix, or listed), Part Grammar source. Left: overlap checks between parts, a 3D preview, snapping a part by a locator of its own rather than its origin.
  - **Plant L-system:** `Math::GrowLSystem` (stochastic rules, 3D turtle, marks), `.lsystem` loads wherever models do (tube mesh through the mesh loader's maker), L-System source placing the branches and a model per mark. Left: parametric rules, tapering within a segment, tropism, per-instance seeds (every placement of one asset is the same plant), a material for the branches, a 3D preview.
- **Voxel world tools:** region object placement and navmesh-from-voxels usable for any voxel world, not only planets.
- **Lakes and rivers:** the waves list works beyond the sea, but lakes and rivers were never tried (and have no source system to port): bodies of water at their own heights, rivers along a path.
- **Superformula:** done: `Math::SuperFormula`, the Super Shape and Super Shape 3D nodes (CPU and GPU) and the `primitive:supershape:...` mesh (hierarchy Create, Mesh Renderer sliders, spawners). Left: Super Shape 3D reads only a slice at z until graphs have 3D inputs; model generator parts come only from a model's own meshes, so a supershape part needs primitive parts; an emitter shape for the particle system; outlines for scatter and point placement; edited supershapes leave their old meshes in the primitive cache.

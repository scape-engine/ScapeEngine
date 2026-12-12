# TODO

- **Component reference docs:** one docs file per component (description, fields, tooltips), built into the editor's help and inspector tooltips, and turned into a generated reference site.
- **Hierarchy object types:** every hierarchy row shows what the object is (static mesh, light, camera, planet, ...) by an icon or label taken from its components.
- **Graph nodes:** no 3D noise nodes (`FN2_Simplex3D`, `FN2_Perlin3D`) and no fractal domain warp (`DomainWarpFractal`); both are TODOs in `noise.h`. They matter once graphs make volumes: caves, overhangs, asteroid fields.
- **Planets:** water colour, moon terrain rules, per-planet texture inputs. The far-planet outline fix and the HDR shell were never captured again.
- **Weather particles:** wait on a particle system, worth building as an engine feature in its own right.
- **Ground settling:** the footprint fallback is all there is (collision is runtime in the source system); a physics-backed ray query would make it general.
- **Generic generators:** the WFC solver and the L-system as editor tools or graph nodes with no game data, for any game's buildings and plants.
- **Voxel world tools:** region object placement and navmesh-from-voxels usable for any voxel world, not only planets.
- **Lakes and rivers:** the waves list works beyond the sea, but lakes and rivers were never tried (and have no source system to port): bodies of water at their own heights, rivers along a path.
- **Superformula:** done: `Math::SuperFormula`, the Super Shape and Super Shape 3D nodes (CPU and GPU) and the `primitive:supershape:...` mesh (hierarchy Create, Mesh Renderer sliders, spawners). Left: Super Shape 3D reads only a slice at z until graphs have 3D inputs; model generator parts come only from a model's own meshes, so a supershape part needs primitive parts; an emitter shape for the particle system; outlines for scatter and point placement; edited supershapes leave their old meshes in the primitive cache.

# Inspector conditions

Settings that can't take effect are greyed out, and wrong wiring shows a
notice with a fix. Same idea as UE's `EditCondition` and Unity's `HelpBox`.

## Building blocks (`editor/gui/components/im_components.h`)

| Call | Does |
|---|---|
| `HelpBox(text, Message::Info/Warning/Error, action)` | Message box; returns true when its fix button is pressed |
| `BeginDisabledIf(disabled, reason)` / `EndDisabledIf()` | Greys out the fields between; hover shows `reason` |
| `Pick(..., empty)` | Dropdown; `empty` says why the list is empty |

## Rules

- **Hide** a setting that can't apply in the current mode (other source type).
- **Grey out** a setting that waits on another; the reason names what to set.
- **Notice** for conflicts; add a fix button when there is one fix.
- A new setting that depends on another gets its condition when it's written.

## Covered

- Spawner: template + components, neither set, generator-only fields, bindings that do nothing
- Spawner Instances: a model row per value of Models By; no point with that attribute; the source's Points list is its content's sets; Value Is Model greyed until Models By is chosen, and the table hidden while it is on
- Spawner StarSystem source: Grid Seed, Asteroid Level and Grid Centre greyed unless Points is voxel_asteroids
- Directional Light: clamp fades, Reference Distance greyed out off a system, another light is the sky's sun, a system sun not lighting the camera's planet, shadow placeholders
- Spin / Orbit / Look At: off, period 0
- Skylight: extra sky lights ignored
- Time of Day: sky follows another light, no length, no directional light
- Sky Atmosphere: Sun Lighting / Sun Index greyed out without system suns, All Suns greyed out unless lit by Position, no light with that index
- Spread: index 0 doesn't move
- Sky Disk: no directional light on its entity (adds one)
- Planet Terrain stage: Split Distance greyed out under Rings, Ladder greyed out under Split, Rings without a ladder
- Level assets: unreadable file; a mask streaming nothing; Replaces Parent greyed out on a level that doesn't stream; a band's missing mask file; band set problems (none, overlaps, empty range, no mask, Cover Share below 1)
- Planet sky stage: cloud scaling's Min Gap greyed out without a Reference Radius
- Height Fog: the distance fog, height fog and planet fields greyed out In Space
- Sun Darkening: Extent and Extent Scale greyed out with Distance 0 (never darkens)

## To add

- [ ] Planet, region, graph generators and the Fleet source: missing or unreadable content, stage dependencies
- [ ] Mesh Renderer: no model
- [ ] Volume: no generator
- [ ] Volumetric Cloud: no atmosphere to sit in
- [ ] Activation / HLOD: nothing to activate
- [ ] Object and model assets: dependent fields

## Next step (optional)

- Make each check a function returning `{text, severity, fix}`; the Inspector
  draws it with `HelpBox`.
- A scene-wide check (UE's Map Check) lists every problem from those functions.

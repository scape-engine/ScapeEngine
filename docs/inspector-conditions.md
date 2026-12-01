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
- Directional Light: clamp fades, another light is the sky's sun, shadow placeholders
- Spin / Orbit / Look At: off, period 0
- Skylight: extra sky lights ignored
- Time of Day: sky follows another light, no length, no directional light

## To add

- [ ] Planet, region, craft, graph generators: missing or unreadable content, stage dependencies
- [ ] Mesh Renderer: no model
- [ ] Volume: no generator
- [ ] Volumetric Cloud: no atmosphere to sit in
- [ ] Activation / HLOD: nothing to activate
- [ ] Object and model assets: dependent fields

## Next step (optional)

- Make each check a function returning `{text, severity, fix}`; the Inspector
  draws it with `HelpBox`.
- A scene-wide check (UE's Map Check) lists every problem from those functions.

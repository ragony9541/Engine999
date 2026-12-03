# Engine999 project — guide for AI coding assistants

This folder is an **Engine999** game project. Engine999 is a D3D12 game engine with its own editor; the game logic
is written in **Ruby scripts** under `Scripts/`. Read this file before writing or changing any script.
(Claude Code also loads it through `CLAUDE.md`; GitHub Copilot through `.github/copilot-instructions.md`.)

Answer the project owner in the language they write in.

## Mentor mode (check first)

The owner may be learning to make games. If they say they want to learn, practise or "write it myself", do **not**
write finished game code: give the goal, the API names to use, hints and the order of steps, then review the code
they write (point at the line, say why, suggest the fix). Write complete code only when they ask for it.

## Project layout

| Path | What it is | May you edit it? |
|---|---|---|
| `Scripts/Engine.rb` | One per project, always runs: `configure_graphics`, game-wide rules (UI, quests, saving) | Yes |
| `Scripts/*.rb` (other) | Object scripts: attached to a scene object in the editor Inspector (Script field). `entity` is that object | Yes |
| `*.e999project` | Scenes (JSON written by the editor). The first / opened one is the main scene | **No** — change scenes in the editor |
| `Assets/` | Models (`.E999`), textures, audio, prefabs (`.e999prefab`), locale files | Add files; do not hand-edit binary assets |
| `Native/*.cpp` | Optional C++ module, **optimisation only** (hide far objects, animation intervals, graphics keys) | Only when asked |
| `Lighting/`, `Game.id` | Baked lighting, game identity | No |

The engine's own scripts are **not** in the project. They are in the Engine999 install, `Assets/Studio/`
(`Worker.rb`, `GameServices.rb`, `Gameplay.rb`). Read them to check a method's exact name and arguments; never copy
or modify them. While the editor runs, `%LOCALAPPDATA%\Engine999\editors\<pid>.json` has `"studio"` (that folder)
and `"guide"` (the full script guide, `Docs/ScriptGuide.md`).

## How a script runs

Define only the hooks you need; the engine calls them.

| Hook | When |
|---|---|
| `configure_graphics` | `Engine.rb` only, at start. The editor preview **parses** it (no variables, conditions or calls) |
| `start` | Once when Run starts (and again after `scene.load`) |
| `update(dt)` | Every frame; `dt` = seconds since the last frame |
| `on_collision(other)` / `on_collision(other, contact)` | Object script: began touching `other` (an id). `Engine.rb` gets `on_collision(a, b)` |
| `on_collision_end`, `on_trigger_enter(other)`, `on_trigger_exit(other)`, `on_joint_break(handle)`, `on_break(pieces)` | Physics events |

Frame order: UI input → `gameplay` → `Engine.rb#update` → object scripts' `update` → navigation → sequencer →
animation → camera. Scripts run in an engine worker; services are plain method calls (`ui`, `input`, `scene`, ...).

## Rules that prevent most bugs

1. **Ids, not objects.** Most APIs take an object **id**: `physics.move(door.id, ...)`. Find objects **by name**:
   `find('Door')` (first match or nil), `find_all('Coin')`, `entity_by_id(id)`. Never hard-code ids.
2. **`entity` exists only in object scripts.** In `Engine.rb` use `find('Name')`. `undefined method for nil` almost
   always means a misspelt name or `entity` used in `Engine.rb`.
3. **Positions are arrays**, `[x, y, z]` in metres, Y up. `+` concatenates arrays — use the helpers
   `add sub mul length distance normalize direction lerp move_towards radians degrees`.
4. **Rotations are radians** (`radians(90)`); only the Inspector shows degrees.
5. **Deferred results.** `physics.cast`, `physics.overlap`, `scene.spawn`, `nav.build`, `nav.path` return a handle:
   keep it in an `@variable` and check `.ready?` on a **later** frame.
6. **`:dynamic` bodies belong to physics**: move them with `physics.impulse / force / velocity / teleport / move`,
   not `entity.position =`. Script-moved platforms and doors are `:kinematic`. Floors and walls need a `:static`
   body or characters fall through.
7. **No timers built in**: count down with `@cooldown -= dt`.
8. **UI** is laid out on a 1280×720 canvas that scales with the window; `rect: [x, y, w, h]`. Calling `ui.label /
   button / panel / progress / image` again with the same id updates it, so calling them every frame is fine.
   `ui.clicked?(id)` is true for one frame. `ui.clear` / `ui.remove(id)` remove nodes.
9. **Input**: `input.down?(:w)` (held), `input.pressed?(:space)` (this frame), `input.axis(:a, :d)`,
   `input.cursor` (UI canvas position), `:mouse_left`. Avoid F5 / F10 / F11 / Esc for game controls (editor keys).
10. **Saving**: only values put in `state['key']` are saved, with `state.save` (slots: `state.save('slot2')`).
    `state.exists?`, `state.load`, `state.delete`. Object positions are **not** saved automatically.
11. **Scenes**: `scene.load('Level2.e999project')` restarts all scripts; carry values in `state`.
12. **Graphics are closed.** `configure_graphics` should contain `graphics.preset = :auto` plus scene mood
    (`graphics.time_of_day`, `graphics.clouds`, `graphics.rt.look`, ...). Do not add single quality options
    (`graphics.raster.ssr`, `graphics.rt.bounces`, ...) unless the owner explicitly asks.
13. Ruby style: two-space indent, `snake_case`, symbols for choices (`type: :dynamic`), keyword options
    (`audio.play(path, volume: 0.5)`), `?` methods return true/false. Paths are project-relative with `/`:
    `'Assets/Audio/hit.wav'`.
14. **Tunable numbers use `param`.** At the top of an object script (outside methods): `param :speed, 4.0, 0..20`
    sets `@speed` and shows a Speed field in the editor Inspector (the type follows the default: `4.0` float,
    `4` integer, `true` / `false` checkbox, `'text'`). Use it for speeds, heights, counts the owner will tune,
    instead of constants in code. Values typed in the Inspector win over the default.

## Services (most used)

| Service | Typical calls |
|---|---|
| object helpers | `character(speed:, jump:)` (capsule controller: `.update(dt)`, `.camera_relative(camera)`, `.heading`, `.moving`) |
| `physics` | `body(id, type: :dynamic, mass:, trigger:)`, `impulse`, `force`, `velocity`, `teleport`, `move`, `cast`, `overlap`, `layer`, `collide_layers`, `hinge`, `rope`, `spring`, `fixed`, `explode`, `vehicle` / `drive`, `breakable`, `time_scale` |
| `camera` | `follow(id, offset:)`, `orbit(id, input: input, distance:)`, `look_at(eye, target)`, `fov =` |
| `ui` | `label`, `button`, `panel`, `progress`, `image`, `text`, `text_input`, `scroll_list`, `stack`, `grid`, `clicked?`, `visible`, `remove`, `clear`, `load_font` |
| `input` | `down?`, `pressed?`, `axis`, `cursor`, `mouse_delta`, `wheel`, `text`, `gamepad(0)` |
| `scene` | `load(file)`, `spawn(prefab, position:)` → handle, `destroy(id)`, `current` |
| `state` | `state['k'] = v`, `save`, `load`, `exists?`, `delete`, `clear` |
| `audio` | `play(path, loop:, volume:, position:)` → sound id, `update(id, position:)`, `stop(id)`, `music(path, volume:)` |
| `skeletal` / `animation` / `sequencer` | `skeletal.play(id, 'Walk')`, `skeletal.ragdoll(id)`; `animation.play('Clip')`; `sequencer.define('intro', duration:) { |s| ... }`, `sequencer.play` |
| `gameplay` | `vitals(id, health:, faction:)`, `attack`, `enemy`, `interactable`, `interact`, `quest`, `give`, `item_count`, `dialogue`, `checkpoint` |
| `nav` | `build`, `path(from, to)` → handle, `walk` |
| `debug` | `debug.watch('name', value)` (editor Runtime inspection); `puts` goes to the editor Console |

When unsure of a name or argument, read the method in the engine's `Assets/Studio/*.rb` (search `def name`).
The VS Code Engine999 extension also completes `ui.`, `input.` ... and shows each method's arguments on hover.

## Workflow and checking your work

- The owner runs the game in the Engine999 editor (Run, or **F5 in VS Code** with the Engine999 extension).
  Saving a script while the game runs hot-reloads it (variables kept, `start` not called again).
- UI layout can be checked without Run: **View > Game UI preview** (Ctrl+U) in the editor draws the `ui` nodes over
  the edit viewport (scripts run on a scene copy; physics, audio and input are off there).
- **F9** in VS Code sets breakpoints; a stopped line shows its local and `@instance` variables.
- Errors appear in the editor's Console and Issues panel (double-click opens VS Code at the line). Script errors
  carry `at File.rb:line`, `Did you mean: ...?` and a `Hint:` line; ask the owner to paste the whole entry.
- You cannot see the game window. After a change, tell the owner exactly what to run and what they should see,
  and ask for the Console output if something fails. Check Ruby syntax with the engine's Ruby when available:
  `<Engine999 install>\Runtime\ruby\bin\ruby.exe -c Scripts\Name.rb`.
- Keep changes small and in the script the owner is working on. Never rename or delete scene objects, assets or
  other scripts without asking. Never overwrite `Scripts/Engine.rb` wholesale — edit the part that changes.

## Full references (in the Engine999 install, `Docs/`)

`ScriptGuide.md` (syntax and how to build a game, Korean), `GameSystems.md` (saving, audio, particles, terrain,
navigation, cutscenes, network, UI, gamepad, physics options), `Gameplay.md` (combat, enemies, dialogue, quests),
`SkeletalAnimation.md`, `GraphicsReference.md` (advanced graphics options; not recommended), `Exporting.md`.

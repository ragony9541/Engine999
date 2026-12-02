---
name: engine999-scripting
description: Write, fix or review Engine999 Ruby game scripts (Scripts/*.rb in a folder with a .e999project file) - hooks start/update/on_collision, ui / input / physics / scene / state / audio / camera / gameplay services, saving, scene changes, Engine.rb configure_graphics. Use whenever a task touches an Engine999 script or asks how to make a game feature in Engine999.
---

# Engine999 scripting

Follow `AGENTS.md` in the project root; it holds the rules. This is the working order.

1. **Mentor mode?** If the owner wants to learn or write it themselves, give the goal, the API names, hints and
   the step order, and review their code instead of writing it.
2. **Find the script.** Game-wide rules go in `Scripts/Engine.rb`; behaviour of one object goes in an object script
   attached in the editor Inspector (`entity` is that object). A new object script also needs the owner to attach it
   (Inspector > Script) — say so.
3. **Check every API name** you are not sure of in the engine's `Assets/Studio/*.rb` (path: `"studio"` in
   `%LOCALAPPDATA%\Engine999\editors\*.json`, or `<Engine999 install>\Assets\Studio`). Search `def name`. Do not
   invent methods; if something is missing, build it from the existing calls in Ruby.
4. **Write the change** in the project's style: objects by name (`find('Door')`), ids into the APIs, vector helpers
   for positions, radians, `@variables` for state that lives across frames, deferred handles checked with
   `.ready?` on later frames, `dt` timers. Keep `configure_graphics` to `graphics.preset = :auto` plus scene mood.
5. **Check syntax** when the engine's Ruby is available:
   `"<Engine999 install>\Runtime\ruby\bin\ruby.exe" -c Scripts\Name.rb`.
6. **Hand it back**: what changed, which object needs which script, what to press (Run or F5 in VS Code) and what
   should happen on screen. Suggest `debug.watch('name', value)` or an F9 breakpoint for anything uncertain, and ask
   for the Console / Issues text if it fails.

Never edit `.e999project` scenes, binary assets, `Lighting/`, `Game.id` or the engine's own `Assets/Studio` files.

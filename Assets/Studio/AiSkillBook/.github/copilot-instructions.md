This is an Engine999 game project: game logic is Ruby in `Scripts/` (`Engine.rb` for game-wide rules, other
scripts attached to scene objects where `entity` is the object). Read `AGENTS.md` in the project root first.

Key rules: find objects by name (`find('Door')`) and pass ids to the APIs; positions are `[x, y, z]` arrays (use
`add sub mul distance normalize lerp move_towards`, never `+`); rotations are radians; `physics.cast`,
`physics.overlap`, `scene.spawn`, `nav.path` results are checked with `.ready?` on a later frame; move `:dynamic`
bodies through `physics`, not `entity.position`; only `state['key']` values are saved (`state.save`);
`configure_graphics` stays `graphics.preset = :auto` plus scene mood. Check method names in the engine's
`Assets/Studio/*.rb` instead of guessing. Do not edit `.e999project` scenes or the engine's files.
If the owner says they want to learn, give hints and review their code instead of writing it.

# Emberfall (Suevite sample, in progress)

A third-person dungeon adventure with real art: a knight fights through a ruined keep to rekindle its embers. This is
the first level, the Gatehouse; the crypt, the flooded halls and the necromancer's keep are to follow
(`ROADMAP-SESSIONS.md`, session 33). Like the other samples it is built only through the automation API.

| | Keyboard and mouse | Gamepad |
|---|---|---|
| Move, look | WASD, mouse | Left stick, right stick |
| Strike (three in a row hit hardest) | Left button | RB |
| Shield | Right button | LB |
| Dodge | Left Shift | B |
| Jump | Space | A |
| Drink from a flask | R | X |
| Use | E | Y |
| Lock on to an enemy | Tab, middle button | Right stick button |

Escape gives the mouse back; a click takes it again.

```bash
./build/bin/SueviteRuntime --project Samples/Emberfall
```

## How it is made

- **`Tools/prepare_assets.py`** takes what the game uses out of the asset packs ([CREDITS.md](CREDITS.md)): it keeps the
  animation clips that are played, drops the rig's control bones' channels and lets all models of a pack share one
  texture. It is only needed to add models or sounds; its output is in `Assets/`.
- **`Tools/build_level.py`** writes `build_scene.json`: the input actions, both animation graphs, the enemy prefabs and the
  level, drawn as a plan of 4 m cells from which walls, wall colliders and pillars follow. Change it, not the scene:

  ```bash
  python3 Tools/build_level.py && suevite --project . batch build_scene.json
  ```
- **`Assets/Scripts/Knight.lua`** decides what the knight does and for how long; `Knight.banimgraph` only shows it. An action
  sets the graph's `Busy` parameter and a trigger, and clears `Busy` when it ends. `Animator.HiddenNodes` hides the weapons
  that the model ships and the knight does not carry.
- **`Assets/Scripts/Skeleton.lua`** runs both kinds of enemies. At most two strike at a time (`World.TakeToken`); the others
  circle. They steer by short casts, as the engine has no navigation yet.
- **`Assets/Scripts/Lib/World.lua`** finds who a blow hits. A target's script answers with `TakeHit`: hit, blocked or dodged.

## The test

`test_game.json` (ctest `SampleEmberfall`) first plays with real keys and buttons: walking, looking, striking, dodging,
blocking, drinking, the locked gate, falling and coming back. Then `TestBot.lua` takes the place of `Knight:ReadIntent` and
plays the whole level by the game's own rules; the test fails if it gets stuck, or if an enemy, the ember or the exit is
left.

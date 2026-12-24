# Emberfall (Suevite sample, in progress)

A third-person dungeon adventure with real art: a knight fights through a ruined keep to rekindle its embers. Three levels
are there, the Gatehouse, the Crypt and the Flooded Halls; the necromancer's keep is to follow (`ROADMAP-SESSIONS.md`,
session 33). Like the other samples it is built only through the automation API.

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

Escape gives the mouse back; a click takes it again. The game saves at checkpoints and at embers, and the title screen
continues from there.

```bash
./build/bin/SueviteRuntime --project Samples/Emberfall
```

## How it is made

- **`Tools/prepare_assets.py`** takes what the game uses out of the asset packs ([CREDITS.md](CREDITS.md)): it keeps the
  animation clips that are played, drops the rig's control bones' channels and lets all models of a pack share one
  texture. It is only needed to add models or sounds; its output is in `Assets/`.
- **`Tools/build_level.py`** writes `build_scene.json`: the input actions, the animation graphs, the prefabs and the
  levels, each drawn as a plan of 4 m cells on two storeys from which floors, stairs, walls, colliders and pillars follow. Change it, not the scene:

  ```bash
  python3 Tools/build_level.py && suevite --project . batch build_scene.json
  ```
- **`Assets/Scripts/Knight.lua`** decides what the knight does and for how long; `Knight.banimgraph` only shows it. An action
  sets the graph's `Busy` parameter and a trigger, and clears `Busy` when it ends. `Animator.HiddenNodes` hides the weapons
  that the model ships and the knight does not carry.
- **`Assets/Scripts/Skeleton.lua`** runs all four kinds of enemies, whose differences are the numbers in its `Kinds`. Two
  minions or one warrior strike at a time (`World.TakeToken`); the others circle. They steer by short casts, as the engine
  has no navigation yet.
- **`Assets/Scripts/Lib/Save.lua`** holds the run: what the knight carries and the *marks* of a level, by entity name (who has
  fallen, which door is open). A mark that others wait for is a *flag*: a lever, a set of lamps or a beaten group raises it,
  and gates, water, seals and sleepers name the flags they answer to, so the puzzles are wired in the generator alone.
- **`Assets/Scripts/Lib/World.lua`** finds who a blow hits. A target's script answers with `TakeHit`: hit, blocked or dodged.

## The tests

One ctest per level, each a batch for the automation API. In all three `TestBot.lua` takes the place of
`Knight:ReadIntent` and plays the whole level by the game's own rules; a test fails if it gets stuck or does not reach the
end.

- `test_game.json` (`SampleEmberfall`) first plays the Gatehouse with real keys and buttons: walking, looking, striking,
  dodging, blocking, drinking, the locked gate, falling and coming back.
- `test_crypt.json` (`SampleEmberfallCrypt`) starts at the title screen: a new game, a checkpoint, quitting and
  continuing. It also falls in the ossuary, whose door must let the knight back in.
- `test_flooded_halls.json` (`SampleEmberfallFloodedHalls`) raises and lowers the water: the raft carries the knight, and deep
  water throws it back to the bank.

They start new games and save, so run them through ctest, or with `SUEVITE_USER_DATA_DIR` set to a scratch directory: run
directly, they overwrite your own saved game.

# Emberfall (Suevite sample)

A third-person dungeon adventure with real art: a knight fights through a ruined keep to rekindle its embers. Four
levels lead to the end: the Gatehouse, the Crypt, the Flooded Halls and the Keep, where the Necromancer waits. Like the
other samples it is built only through the automation API.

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
| Pause, settings | Escape | Start |

The game saves at checkpoints and at embers, and the title screen
continues from there. The settings, there or in the pause menu, hold the difficulty, which can change at any time.

```bash
./build/bin/SueviteRuntime --project Samples/Emberfall
```

To package it for the system you are on, as the releases do for macOS, Windows and Linux
([Shipping](../../Docs/Shipping.md)):

```bash
./build/bin/suevite --project Samples/Emberfall project.export '{"output": "Dist/Emberfall", "package": true, "archive": true}'
```

## How it is made

- **`Tools/prepare_assets.py`** takes what the game uses out of the asset packs ([CREDITS.md](CREDITS.md)): it keeps the
  animation clips that are played, drops the rig's control bones' channels and lets all models of a pack share one
  texture. It encodes the music with ffmpeg. It is only needed to add models or sounds; its output is in `Assets/`.
- **`Tools/build_level.py`** writes `build_scene.json`: the input actions, the animation graphs, the prefabs and the
  levels, each drawn as a plan of 4 m cells on two storeys from which floors, stairs, walls, colliders and pillars follow. Change it, not the scene:

  ```bash
  python3 Tools/build_level.py && suevite --project . batch build_scene.json
  ```
- **`Tools/make_icon.py`** renders the icon from the ending's scene.
- **`Assets/Scripts/Knight.lua`** decides what the knight does and for how long; `Knight.banimgraph` only shows it. An action
  sets the graph's `Busy` parameter and a trigger, and clears `Busy` when it ends. `Animator.HiddenNodes` hides the weapons
  that the model ships and the knight does not carry.
- **`Assets/Scripts/Skeleton.lua`** runs all four kinds of enemies, whose differences are the numbers in its `Kinds`. Two
  minions or one warrior strike at a time (`World.TakeToken`); the others circle. They steer by short casts, as the engine
  has no navigation yet.
- **`Assets/Scripts/Necromancer.lua`** is the boss. It answers to the same calls as a skeleton, so the lock, the blows and the
  tests' bot need not know it apart. Its three phases are the table `Phases`: how long it rests, what it casts and whom it
  raises. Its marks on the floor (`Eruption.lua`) and its bolts (`Arrow.lua`) are prefabs.
- **`Assets/Scripts/Menu.lua`** is the pause menu and the settings, on the title screen too. It pauses with
  `Time.SetScale(0)`: every script still runs, with a delta of 0, and what must not go on then checks for that.
- **`Assets/Scripts/Lib/Settings.lua`** keeps the settings apart from the saved game. The difficulty (Easy, Normal or Hard) is
  one: it scales what the knight takes, how long enemies wait between blows, and how forgiving the boss is. The numbers in
  the other scripts are Hard's.
- **`Assets/Scripts/Music.lua`** fades between a level's music and the boss', in real time.
- **`Assets/Scripts/Lib/Save.lua`** holds the run: what the knight carries and the *marks* of a level, by entity name (who has
  fallen, which door is open). A mark that others wait for is a *flag*: a lever, a set of lamps or a beaten group raises it,
  and gates, water, seals and sleepers name the flags they answer to, so the puzzles are wired in the generator alone.
- **`Assets/Scripts/Lib/World.lua`** finds who a blow hits. A target's script answers with `TakeHit`: hit, blocked or dodged.

## The tests

One ctest per level, each a batch for the automation API. In all of them `TestBot.lua` takes the place of
`Knight:ReadIntent` and plays the whole level by the game's own rules; a test fails if it gets stuck or does not reach the
end.

- `test_game.json` (`SampleEmberfall`) first plays the Gatehouse with real keys and buttons: walking, looking, striking,
  dodging, blocking, drinking, the locked gate, falling and coming back.
- `test_crypt.json` (`SampleEmberfallCrypt`) starts at the title screen: a new game, a checkpoint, quitting and
  continuing. It also falls in the ossuary, whose door must let the knight back in.
- `test_flooded_halls.json` (`SampleEmberfallFloodedHalls`) raises and lowers the water: the raft carries the knight, and deep
  water throws it back to the bank.
- `test_keep.json` (`SampleEmberfallKeep`) opens the pause menu, sets the difficulty and keeps the settings, then
  takes the Necromancer through its ward, a fall of the knight and the reset after it. The bot's run goes on
  to the ending, which must clear the saved game.
- `test_playthrough.json` (`SampleEmberfallPlaythrough`, Release builds only) plays the whole game in one session, from New Game
  to the ending and back to the title, with the physics steps the game ships with.

They start new games and save, so run them through ctest, or with `SUEVITE_USER_DATA_DIR` set to a scratch directory: run
directly, they overwrite your own saved game.

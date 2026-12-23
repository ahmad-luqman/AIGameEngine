# Rules for every game

`DESIGN.md` describes one small game. Build it completely in the project in this folder. It is played by a program that
presses keys and looks at the running game, so names, numbers and keys must be exactly as written.

- The game is 3D and starts playing when the project runs: no menu, no key to start, unless the design says so.
- Everything the design names is drawn with simple shapes in clearly different colors, and the main camera shows it.
  Text on the screen shows the values under "State". Beyond that, how it looks is your choice.
- Only the keyboard is used. A **press** is a key going down; holding it is one press. **Hold** means while it is down.
- The game runs at 60 frames per second in game time. Never use the clock of the computer: the game may be run faster
  or slower than real time.
- Positions are written `(x, north)` in units, on a flat ground at height 0. **East** is +x, and the camera looks so that
  north is up, or away, on the screen. `ENGINE.md` says which axis of the engine north is.
- **State:** the game publishes the listed values, under exactly these names, by the end of every frame. `ENGINE.md` says
  how. Numbers are numbers, not text.
- **Objects:** the listed objects exist in the running scene with their position, as the player sees it, as their world
  position. Where a name ends with `*`, there are several objects whose names start with that text, and nothing else has
  such a name. An object that leaves the game is removed from the scene within 0.25 seconds.
- Where no tolerance is given, times may be off by 0.1 seconds and distances by 0.1 units.
- The game never writes an error to the engine's log.

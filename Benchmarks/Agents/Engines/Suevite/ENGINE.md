# Suevite

The engine is in `../engine`, unpacked from its download: `bin/` (`suevite`, the command-line tool, `SueviteRuntime` and
`SueviteEditor`), `Docs/` and `Samples/`. Start with `Docs/GettingStarted.md`; `Docs/ScriptingAPI.md`,
`Docs/AutomationCommands.md` and `Docs/Components.md` are the references. This folder is a Suevite project: a scene
`Assets/Scenes/Main.bscene` with a camera, sun, sky and ground, and no scripts. Change anything in it.

- The MCP server `suevite` runs `../engine/bin/suevite mcp` on this project, if you prefer tools to the command line.
- **Running the game** opens the project's start scene. The program that plays your game does so with `suevite`, without a
  window, and presses keys as the `input.key` command does.
- **North is -Z**: the ground position `(x, north)` at height h is `Vec3(x, h, -north)`.
- **State** is the global Lua table `GameState`, for example `GameState = { phase = "playing", score = 10 }`. Set it at the end
  of every frame.
- **Objects** are entities; the name is the entity's name.
- **Saved data** belongs in `Storage`.

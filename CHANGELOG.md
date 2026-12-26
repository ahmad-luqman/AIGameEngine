# Changelog

What changed for people who use Suevite. Each version has a **Breaking** part when something needs work on your side
([what may break, and when](Docs/Stability.md)). Git holds the full history.

## 0.2.0

In development.

**Breaking**

- **The editor's automation server wants an access token first.** `scripts/mcp_editor.py` sends it by itself: use the new
  version of the script. A client that connects to the port itself must send `{"auth":"<token>"}` before anything else;
  [MCP.md](Docs/MCP.md) says where the token is. `suevite mcp` and the rest of the CLI are not affected.

**New and fixed**

- **Agents can do what the editor's buttons do:** `play.start {"simulate": true}`, `play.pause`, `play.resume`,
  `render.debug_view`, `asset.create_folder`, `asset.delete_folder` and `editor.clear_thumbnails`.
- **The `suevite` CLI renders:** `render.screenshot`, `render.compare` and `render.stats` work without the editor or a
  window, game UI included, on any machine with a Vulkan 1.3 GPU (or a software one). `--gpu` picks the GPU.
- **MCP clients see pictures:** screenshots, comparisons and previews come back as images, not only as file paths.
- `UI.MeasureText` in headless runs measures the built-in font that games are drawn with.
- **Sounds are limited to `MaxVoices`** (a project setting, 64 by default). Beyond it the lowest `AudioSource.Priority`, then
  the quietest, fall silent; sources keep their place and come back. `Audio.GetStats()` and `audio.stats` report it.
- **A limiter after the Master bus** keeps loud mixes from distorting. It delays audio by 2 ms.
- **`AudioSource.Occlusion`** lowers and muffles a sound while something solid is between it and the listener.
- **`Time.SetScale`** pauses the game from Lua while its menus go on, and slows it down or speeds it up.
- **`Animator.HiddenNodes`** hides parts of an animated model, such as the weapons a character does not hold.
- **A new sample, Emberfall:** a third-person dungeon adventure in four levels with real art, characters, music, saved
  games, three difficulties and a boss at the end ([Samples/Emberfall](Samples/Emberfall/README.md)).
- **Ogg Vorbis and Opus clips play**, streamed or not, in projects and exported games.
- A damaged or crafted `.wav` (RF64, Wave64) that claims an impossible length no longer writes past its buffer when it loads.
- A script whose `xpcall` message handler never returns no longer hangs the editor or the CLI.
- `play.step` steps a paused game and leaves it paused; before, it reported success without running a frame.
- Deleting a folder in the content browser is refused during Play and Simulate, as for a file, and the editor now shows a
  warning when a deleted file or folder was or held the project's start scene or icon.
- **`InterpolatePhysics`** (a project setting, off by default) shows bodies and characters between physics steps, so they move
  smoothly at any frame rate without a faster physics step ([how to follow them](Docs/ScriptingAPI.md#smooth-motion-at-any-frame-rate)).
- **Large levels run faster:** entities and physics bodies that stand still cost much less per frame, shadowed lights and
  textures cost less to prepare for drawing, and destroying thousands of entities at once no longer freezes the game.
- **Scenes with more than 256 lights keep the right ones:** the lights that matter most to the camera's view are drawn, and those
  out of view no longer take their place. Before, lights past the limit were dropped in scene order.
- **Meshes and textures share GPU memory** instead of taking a driver allocation each, which some drivers limit to 4,096.
- **Occlusion culling:** meshes, lights and shadows hidden behind walls are no longer drawn, without baking or setup and without
  changing the picture. Indoor levels run much faster. It is on by default; `OcclusionCulling` in the project's graphics
  settings or Lua's `Graphics` turns it off ([Rendering.md](Docs/Rendering.md#occlusion-culling)).
- **A GPU memory budget:** past it, meshes and textures not used lately are removed and uploaded again when needed. It follows
  the driver; the graphics setting `GpuMemoryBudget` sets it in MiB. `memory.stats` reports use, budget and evictions.
- **`Scene.Load` frees memory:** assets that only the previous scene used are released about a second after the switch. Before,
  everything a game had loaded stayed until it closed.
- **An agent benchmark** in [Benchmarks/Agents](Benchmarks/Agents/README.md): an agent builds the same six games in Suevite and
  Godot, and a program plays and scores them. It has no results yet.
- The repository moved to [github.com/ahmad-luqman/Suevite](https://github.com/ahmad-luqman/Suevite). Links to the old
  address, `AIGameEngine`, are redirected.

## 0.1.0

The first release: an early alpha. It has no shipped game behind it yet, so expect gaps ([ROADMAP.md](ROADMAP.md) lists
them) and please report what goes wrong.

- **Editor** for Windows, macOS and Linux: scenes, prefabs (nested ones and variants), materials, animation graphs,
  playing in the editor with script reloading, and export.
- **Rendering** with Vulkan: physically based materials, image-based lighting, many lights, soft shadows, ambient
  occlusion, temporal anti-aliasing, bloom, automatic exposure, FSR 1 upscaling and particles.
- **Physics** with Jolt: bodies, joints, character controllers, triggers and ragdolls, with the same results on every
  platform.
- **Animation:** glTF clips, blending, state machines, layers, inverse kinematics, spring bones, morph targets and
  retargeting.
- **Lua scripting** with input actions, timers, coroutines, events and saved data; **audio** with buses, reverb and spatial
  sound; a **game UI** for mouse, keyboard and gamepad.
- **Networking:** a host and clients over UDP, with replication, prediction and lag compensation.
- **For AI agents:** everything the editor does is a command, from the command line, over MCP or in the running editor,
  with checks an agent can assert on.
- **Export** to a macOS app, a Windows executable or a Linux AppImage (made with `appimagetool`), with the licenses of the
  third-party code in it.
- **A starter game** for new projects, which the editor offers to open or create when it starts without one, and a
  [tutorial](Docs/GettingStarted.md).

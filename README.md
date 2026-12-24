# Suevite

Formerly named Basalt (until #76), then Breccia: other engines already use both names.

A desktop 3D engine built for agent-driven development, for Windows, macOS and Linux: C++20, Vulkan through
[nvrhi](https://github.com/NVIDIA-RTX/NVRHI), PBR with image-based lighting, soft shadows and SSAO, Jolt
physics, Lua scripting, an editor — and a complete JSON automation API so AI agents can build and test games
without touching the GUI.

Suevite is early alpha (0.1). Its code is held to production standards (unit tests, fuzzing,
sanitizers and pinned physics determinism on every CI platform), but it has no users or shipped games yet. What is in
scope and what is not (consoles, for example) is in [ROADMAP.md](ROADMAP.md#scope).

New here? [Docs/GettingStarted.md](Docs/GettingStarted.md) goes from the download to an exported game.

## Build

Requirements: CMake ≥ 3.25, Ninja, a C++20 compiler, `glslc` (Vulkan SDK or shaderc) and a Vulkan 1.3
driver (MoltenVK on macOS). Dependencies are fetched by CMake at pinned versions.

```bash
scripts/build.sh            # Debug build into build/ (Release / Dist: scripts/build.sh Release)
scripts/test.sh             # unit tests, feature test, sample game, GPU render test
```

macOS with Homebrew: development builds load Homebrew's Vulkan validation layer by themselves (no environment setup).

## Use

```bash
build/bin/suevite project.create '{"path": "MyGame", "name": "My Game", "template": "starter"}'   # a small game to change
build/bin/SueviteEditor --project Samples/Tetris          # editor (automation server on 127.0.0.1:7420)
build/bin/SueviteRuntime --project Samples/Tetris         # play a project
build/bin/SueviteRuntime --project P --frames 60 --offscreen --screenshot shot.png
build/bin/suevite --project P --scene Assets/Scenes/Main.bscene render.screenshot '{"path":"shot.png"}'
build/bin/suevite help                                    # automation API from the command line
build/bin/suevite --project Samples/Tetris project.validate     # missing assets, broken scenes/scripts
build/bin/suevite --project Samples/Tetris project.export '{"output": "Dist/Tetris", "smokeTestFrames": 120}'
build/bin/suevite --project Samples/Tetris project.export '{"output": "Dist/Tetris", "package": true}'  # .app / .exe / AppImage
build/bin/suevite --project Samples/Tetris project.export '{"output": "Dist/Tetris", "archive": true}'  # Assets in one .bpak
```

## Documentation

- [CHANGELOG.md](CHANGELOG.md) — what changed in each version; [Docs/Stability.md](Docs/Stability.md) — what may break before 1.0
- [CONTRIBUTING.md](CONTRIBUTING.md) and [SECURITY.md](SECURITY.md) — reporting bugs, sending changes, reporting security problems
- [Docs/GettingStarted.md](Docs/GettingStarted.md) — from the download to a game of your own, in the editor, from the command line or with an AI agent
- [AGENTS.md](AGENTS.md) — architecture, conventions and development workflow
- [Docs/Rendering.md](Docs/Rendering.md) — FSR 1 settings, render-area handling and GPU tests
- [Docs/ScriptingAPI.md](Docs/ScriptingAPI.md) — Lua API
- [Docs/Shipping.md](Docs/Shipping.md) — icon, version and company, platform packages, the asset archive, signing, crash reports, the release pipeline
- [Docs/MCP.md](Docs/MCP.md) — schema-driven agent tools over stdio or the running editor
- [Docs/AutomationCommands.md](Docs/AutomationCommands.md), [Docs/Components.md](Docs/Components.md) — generated references
- [ROADMAP.md](ROADMAP.md) — scope, planned work and known gaps; [ROADMAP-SESSIONS.md](ROADMAP-SESSIONS.md) — the same work as session milestones
- [Docs/MaturityAssessment.md](Docs/MaturityAssessment.md) — measured maturity and gap analysis against other engines
- [Docs/TestedHardware.md](Docs/TestedHardware.md) — real-GPU smoke test procedure and results
- [.claude/skills/suevite-make-game](.claude/skills/suevite-make-game/SKILL.md) — building a game as an AI agent
- [Samples/Tetris](Samples/Tetris) — a game built entirely through the automation API
- [Samples/MarbleRun](Samples/MarbleRun) — a physics showcase (joints, triggers, particles, spatial audio, UI) whose
  test is written as `assert.*`, `events.poll` and `scene.diff` checks
- [Samples/Breakout](Samples/Breakout) — physics, game UI and input actions (keys, gamepad, mouse, rebinding from Lua)
- [Samples/FirstPerson](Samples/FirstPerson) — mouse look with a locked cursor, a character controller, raycast
  shooting and audio effects (low-pass occlusion, reverb zones, Doppler)
- [Samples/Joints](Samples/Joints) — every joint type
- [Samples/MovementDemo](Samples/MovementDemo) — a walking mannequin with foot placement, look-at and reach IK, a
  masked wave layer and additive breathing
- [Samples/Platformer](Samples/Platformer) — a 3D platformer: a character controller driven through an animation state
  machine with root motion, foot placement, spring-bone hair and cape, and a moving platform
- [Samples/Emberfall](Samples/Emberfall) — a third-person dungeon adventure with real art, music and a boss: melee
  combat, enemies, puzzles, lock-on camera, pause and settings menus, saved games, and a test bot that plays it through
- [Samples/Arena](Samples/Arena) — a multiplayer tag arena: a host (or dedicated server) and clients, predicted players,
  lag-compensated tags by RPC and scores sent by the host; its tests play it in one process and over UDP

## License

MIT — see [LICENSE](LICENSE). The libraries fetched at build time keep their own licenses, collected in
[THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt), which every exported game carries.

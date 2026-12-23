# Godot

The engine is in `../engine`: `godot` starts Godot 4.8 (the standard build, for GDScript), and `Docs/` holds its class reference as XML,
one file for each class. This folder is a Godot project: a scene `main.tscn` with a camera, sun, sky and ground, and the autoload
`game_state.gd`. Change anything in it but that autoload.

- `../engine/godot --headless --path . ...` runs without a window; without `--headless` a window opens.
- **Running the game** opens the project's main scene. The program that plays your game does so with `godot --fixed-fps 60`, from
  a `--script` of its own, and presses keys as `Input.parse_input_event` does.
- **North is -Z**: the ground position `(x, north)` at height h is `Vector3(x, h, -north)`.
- **State** is the dictionary `values` of the autoload `GameState`, for example `GameState.values["score"] = 10`. Set it at the
  end of every frame.
- **Objects** are `Node3D` nodes; the name is the node's name. Godot changes a name that is taken, to `@Node3D@2` unless
  `add_child(node, true)` asks for a readable one such as `Enemy2`.
- **Saved data** belongs in `user://`.

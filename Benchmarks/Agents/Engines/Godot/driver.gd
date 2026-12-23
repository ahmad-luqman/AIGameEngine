# Runs a project for the evaluator (Harness/engines.py): opens its main scene, then advances it by the frames each line on
# stdin asks for. Reading blocks the main loop, and --fixed-fps makes every frame 1/60 s, so the game cannot tell.
extends SceneTree

const MARK := "@bench "
var remaining := 0
var opened := false
var ready := false
var prefixes: Array


func _process(_delta: float) -> bool:
	if not opened:
		opened = true
		prefixes = JSON.parse_string(OS.get_cmdline_user_args()[0])
		var error := change_scene_to_file(ProjectSettings.get_setting("application/run/main_scene", ""))
		if error != OK:
			printerr("the main scene does not open: ", error_string(error))
			quit(1)
			return true
		return false
	if not ready:
		# The scene opens at the end of a frame. The first request then runs its first frame.
		if current_scene:
			ready = true
			print(MARK, "{}")
			return _read()
		return false
	remaining -= 1
	if remaining > 0:
		return false
	print(MARK, JSON.stringify(_look()))
	return _read()


# Runs requests until one advances the game. Returns whether to stop.
func _read() -> bool:
	while true:
		var line := OS.read_string_from_stdin(65536)
		if line.is_empty():
			return true
		var request: Dictionary = JSON.parse_string(line)
		if request.has("screenshot"):
			print(MARK, JSON.stringify({"error": root.get_texture().get_image().save_png(request.screenshot)}))
			continue
		for key in request.down:
			_send(key, true)
		for key in request.up:
			_send(key, false)
		Input.flush_buffered_events()
		remaining = int(request.frames)
		return false
	return true


func _send(key: String, pressed: bool) -> void:
	var event := InputEventKey.new()
	event.keycode = OS.find_keycode_from_string(key)
	event.physical_keycode = event.keycode
	event.key_label = event.keycode
	event.pressed = pressed
	Input.parse_input_event(event)


func _look() -> Dictionary:
	var state := {}
	var published = root.get_node_or_null("GameState")
	if published and published.get("values") is Dictionary:
		for key in published.values:
			var value = published.values[key]
			state[str(key)] = value if typeof(value) in [TYPE_BOOL, TYPE_INT, TYPE_FLOAT] else str(value)
	var objects := []
	_find(root, objects)
	return {"state": state, "objects": objects}


func _find(node: Node, objects: Array) -> void:
	if node.is_queued_for_deletion():
		return
	if node is Node3D:
		for prefix in prefixes:
			if String(node.name).begins_with(prefix):
				var place: Vector3 = node.global_position
				objects.append([String(node.name), place.x, place.y, -place.z])
				break
	for child in node.get_children():
		_find(child, objects)

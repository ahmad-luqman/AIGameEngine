# What the reference games share: colored shapes at (x, height, north), the camera and the text of the state.
class_name Stage
extends Node3D

var _camera := Camera3D.new()
var _label := Label.new()


func _ready() -> void:
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-55, 30, 0)
	sun.shadow_enabled = true
	add_child(sun)
	var surroundings := WorldEnvironment.new()
	surroundings.environment = Environment.new()
	surroundings.environment.background_mode = Environment.BG_COLOR
	surroundings.environment.background_color = Color(0.5, 0.65, 0.8)
	surroundings.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	surroundings.environment.ambient_light_color = Color(0.6, 0.6, 0.65)
	add_child(surroundings)
	add_child(_camera)
	_camera.make_current()
	_label.position = Vector2(12, 8)
	add_child(_label)
	begin()


# The game's own start, after the stage stands.
func begin() -> void:
	pass


func place(node: Node3D, x: float, height: float, north: float) -> void:
	node.position = Vector3(x, height, -north)


func shape(title: String, mesh: PrimitiveMesh, color: Color, x: float, height: float, north: float, size := Vector3.ONE) -> MeshInstance3D:
	var node := MeshInstance3D.new()
	var material := StandardMaterial3D.new()
	material.albedo_color = color
	mesh.material = material
	node.mesh = mesh
	node.name = title
	node.scale = size
	place(node, x, height, north)
	# Keeps the name readable when it is taken: Enemy2 rather than @MeshInstance3D@2.
	add_child(node, true)
	return node


func box(title: String, color: Color, x: float, height: float, north: float, width: float, tall: float, deep: float) -> MeshInstance3D:
	return shape(title, BoxMesh.new(), color, x, height, north, Vector3(width, tall, deep))


func ball(title: String, color: Color, x: float, height: float, north: float, size: float) -> MeshInstance3D:
	return shape(title, SphereMesh.new(), color, x, height, north, Vector3.ONE * size)


# Looks down at a place on the ground from the south.
func look(x: float, north: float, distance: float) -> void:
	_camera.rotation_degrees = Vector3(-65, 0, 0)
	_camera.position = Vector3(x, sin(deg_to_rad(65)) * distance, -north + cos(deg_to_rad(65)) * distance)


func publish(state: Dictionary) -> void:
	GameState.values = state
	var lines := PackedStringArray()
	for key in state:
		lines.append("%s: %s" % [key, state[key]])
	_label.text = "\n".join(lines)


func clear(nodes: Array) -> void:
	for node in nodes:
		node.queue_free()
	nodes.clear()


# -1, 0 or 1 for each direction, from the arrow keys.
func arrows() -> Vector2:
	return Vector2(Input.get_axis("ui_left", "ui_right"), Input.get_axis("ui_down", "ui_up"))


var _down := {}


# Whether the key went down since the last frame. Ask for each key every frame.
func pressed(key: Key) -> bool:
	var now := Input.is_physical_key_pressed(key)
	var before: bool = _down.get(key, false)
	_down[key] = now
	return now and not before

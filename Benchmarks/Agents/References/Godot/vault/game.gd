extends Stage

# Rectangles and points are (x, north).
const WALLS := [
	Rect2(-12.3, 4, 24.6, 0.3), Rect2(-12.3, -4.3, 24.6, 0.3), Rect2(-12.3, -4, 0.3, 8), Rect2(12, -4, 0.3, 8),
	Rect2(-4.15, 1, 0.3, 3), Rect2(-4.15, -4, 0.3, 3), Rect2(3.85, 1, 0.3, 3), Rect2(3.85, -4, 0.3, 3),
]
const KEYS := {"redKey": Vector2(-8, 3), "blueKey": Vector2(2, 3)}
const DOORS := {"door1": ["redKey", Vector2(-4, 0)], "door2": ["blueKey", Vector2(4, 0)]}
const TREASURE := Vector2(10, -3)
const SAVE_PATH := "user://progress.json"

var phase := "playing"
var health := 3
var at := Vector2.ZERO
var guard_north := -3.0
var guard_way := 1.0
var done := {}
var things := {}
var player: Node3D
var guard: Node3D


func begin() -> void:
	box("Floor", Color(0.55, 0.5, 0.45), 0, -0.05, 0, 24, 0.1, 8)
	for wall in WALLS:
		box("Wall", Color(0.3, 0.32, 0.4), wall.get_center().x, 0.5, wall.get_center().y, wall.size.x, 1, wall.size.y)
	player = box("Player", Color(0.1, 0.35, 0.95), 0, 0.5, 0, 0.8, 1, 0.8)
	guard = box("Guard", Color(0.9, 0.15, 0.1), 0, 0.6, 0, 0.8, 1.2, 0.8)
	box("Treasure", Color(1, 0.8, 0.1), TREASURE.x, 0.3, TREASURE.y, 0.8, 0.6, 0.6)
	look(0, 0, 21)
	go_on()


func go_on() -> void:
	var saved = null
	if FileAccess.file_exists(SAVE_PATH):
		saved = JSON.parse_string(FileAccess.get_file_as_string(SAVE_PATH))
	if not saved is Dictionary:
		saved = {"x": -10, "north": 0, "health": 3}
	at = Vector2(saved.x, saved.north)
	health = int(saved.health)
	done = {}
	for name_ in KEYS.keys() + DOORS.keys():
		done[name_] = saved.get(name_, false)
	phase = "playing"
	guard_north = -3.0
	guard_way = 1.0
	show_things()


# Makes the keys and doors in the scene match the progress.
func show_things() -> void:
	for node in things.values():
		# Frees the name at once: queue_free alone would leave it taken until the frame ends.
		remove_child(node)
		node.queue_free()
	things = {}
	if not done.redKey:
		things.redKey = ball("RedKey", Color(0.95, 0.2, 0.3), -8, 0.4, 3, 0.5)
	if not done.blueKey:
		things.blueKey = ball("BlueKey", Color(0.2, 0.7, 1), 2, 0.4, 3, 0.5)
	if not done.door1:
		things.door1 = box("Door1", Color(0.6, 0.1, 0.15), -4, 0.5, 0, 0.3, 1, 2)
	if not done.door2:
		things.door2 = box("Door2", Color(0.1, 0.35, 0.6), 4, 0.5, 0, 0.3, 1, 2)


func save() -> void:
	var file := FileAccess.open(SAVE_PATH, FileAccess.WRITE)
	if file == null:
		push_error("could not save: ", error_string(FileAccess.get_open_error()))
		return
	var progress := done.duplicate()
	progress.merge({"x": at.x, "north": at.y, "health": health})
	file.store_string(JSON.stringify(progress))
	file.close()


func forget() -> void:
	if FileAccess.file_exists(SAVE_PATH):
		DirAccess.remove_absolute(SAVE_PATH)


func blocked(spot: Vector2) -> bool:
	var body := Rect2(spot - Vector2(0.4, 0.4), Vector2(0.8, 0.8))
	for wall in WALLS:
		if body.intersects(wall):
			return true
	for door in DOORS:
		if not done[door] and body.intersects(Rect2(DOORS[door][1] - Vector2(0.15, 1), Vector2(0.3, 2))):
			return true
	return false


func play(delta: float) -> void:
	var step := arrows().normalized() * 5 * delta
	if not blocked(at + Vector2(step.x, 0)):
		at.x += step.x
	if not blocked(at + Vector2(0, step.y)):
		at.y += step.y
	guard_north += guard_way * 3 * delta
	if absf(guard_north) > 3:
		guard_north = clampf(guard_north, -3, 3)
		guard_way = -guard_way

	var changed := false
	for key in KEYS:
		if not done[key] and at.distance_to(KEYS[key]) <= 0.8:
			done[key] = true
			changed = true
	for door in DOORS:
		if not done[door] and done[DOORS[door][0]] and at.distance_to(DOORS[door][1]) <= 1.5:
			done[door] = true
			changed = true
	if changed:
		save()
		show_things()

	if at.distance_to(Vector2(0, guard_north)) <= 0.8:
		health -= 1
		at = Vector2(-3, 0)
		if health == 0:
			phase = "lost"
	elif at.distance_to(TREASURE) <= 0.8:
		phase = "won"
		forget()


func _process(delta: float) -> void:
	var restart := pressed(KEY_R)
	if pressed(KEY_N):
		forget()
		go_on()
	elif phase == "playing":
		play(delta)
	elif phase == "lost" and restart:
		go_on()
		health = 3
	place(player, at.x, 0.5, at.y)
	place(guard, 0, 0.6, guard_north)
	var state := done.duplicate()
	state.merge({"phase": phase, "health": health})
	publish(state)

extends Stage

# Rectangles and points are (x, north).
const HOLES := [
	{"green": Rect2(-2, 0, 4, 12), "cup": Vector2(0, 10)},
	{"green": Rect2(-2, 0, 10, 10), "cup": Vector2(6, 2), "block": Rect2(1.5, 0, 1, 5)},
	{"green": Rect2(-4, 0, 8, 14), "cup": Vector2(0, 12), "block": Rect2(-2, 6, 4, 1)},
]
const RADIUS := 0.2

var phase := "playing"
var hole := 0
var strokes := 0
var total := 0
var aim := 0.0
var power := 0.0
var holding := false
var moving := false
var at := Vector2.ZERO
var velocity := Vector2.ZERO
var wait := 0.0
var scenery := []
var ball_node: Node3D
var cup: Node3D
var arrow: Node3D


func begin() -> void:
	ball_node = ball("Ball", Color(0.95, 0.95, 0.95), 0, RADIUS, 1, 2 * RADIUS)
	cup = shape("Cup", CylinderMesh.new(), Color(0.05, 0.05, 0.05), 0, 0.01, 0, Vector3(0.8, 0.01, 0.8))
	arrow = box("Arrow", Color(1, 0.8, 0.1), 0, 0.1, 0, 0.1, 0.05, 1)
	open_hole(0)


func slab(title: String, color: Color, area: Rect2, tall: float) -> void:
	var middle := area.get_center()
	scenery.append(box(title, color, middle.x, tall / 2, middle.y, area.size.x, absf(tall), area.size.y))


func open_hole(number: int) -> void:
	clear(scenery)
	hole = number
	strokes = 0
	aim = 0.0
	power = 0.0
	wait = 0.0
	holding = false
	moving = false
	at = Vector2(0, 1)
	velocity = Vector2.ZERO
	var green: Rect2 = HOLES[hole].green
	var wood := Color(0.5, 0.3, 0.15)
	slab("Green", Color(0.1, 0.5, 0.2), green, -0.1)
	slab("Wall", wood, Rect2(green.position.x - 0.3, green.position.y, 0.3, green.size.y), 0.5)
	slab("Wall", wood, Rect2(green.end.x, green.position.y, 0.3, green.size.y), 0.5)
	slab("Wall", wood, Rect2(green.position.x, green.position.y - 0.3, green.size.x, 0.3), 0.5)
	slab("Wall", wood, Rect2(green.position.x, green.end.y, green.size.x, 0.3), 0.5)
	if HOLES[hole].has("block"):
		slab("Block", Color(0.7, 0.2, 0.15), HOLES[hole].block, 0.5)
	place(cup, HOLES[hole].cup.x, 0.01, HOLES[hole].cup.y)
	look(green.get_center().x, green.get_center().y, 15)


func solid(spot: Vector2) -> bool:
	return not HOLES[hole].green.grow(-RADIUS).has_point(spot) or HOLES[hole].has("block") and HOLES[hole].block.grow(RADIUS).has_point(spot)


func roll(delta: float) -> void:
	# The middle of the step's speed, so the way does not depend on the frame rate.
	var way := velocity.limit_length(maxf(velocity.length() - 1.5 * delta, 0)) * delta
	velocity = velocity.move_toward(Vector2.ZERO, 3 * delta)
	if velocity == Vector2.ZERO:
		moving = false
		return
	for step in 4:
		for axis in 2:
			var next := at
			next[axis] += way[axis] / 4
			if solid(next):
				velocity[axis] *= -1
				way[axis] *= -1
				velocity *= 0.7
				way *= 0.7
			else:
				at = next
		if at.distance_to(HOLES[hole].cup) <= 0.4 and velocity.length() < 7:
			at = HOLES[hole].cup
			moving = false
			if hole == HOLES.size() - 1:
				phase = "won"
			else:
				wait = 1.0
			return


func take_aim(delta: float) -> void:
	aim = fposmod(aim + arrows().x * 90 * delta, 360)
	if Input.is_physical_key_pressed(KEY_SPACE):
		holding = true
		power = minf(power + delta, 1)
	elif holding:
		velocity = Vector2(sin(deg_to_rad(aim)), cos(deg_to_rad(aim))) * (2 + 10 * power)
		moving = true
		holding = false
		power = 0.0
		strokes += 1
		total += 1


func _process(delta: float) -> void:
	if pressed(KEY_R):
		if phase == "won":
			phase = "playing"
			total = 0
			open_hole(0)
		else:
			total -= strokes
			open_hole(hole)
	elif wait > 0:
		wait -= delta
		if wait <= 0:
			open_hole(hole + 1)
	elif moving:
		roll(delta)
	elif phase == "playing":
		take_aim(delta)
	var turned := deg_to_rad(aim)
	place(ball_node, at.x, RADIUS, at.y)
	place(arrow, at.x + sin(turned) * 0.8, 0.1, at.y + cos(turned) * 0.8)
	arrow.rotation.y = -turned
	publish({"phase": phase, "hole": hole + 1, "strokes": strokes, "total": total, "aim": aim, "power": power, "moving": moving})

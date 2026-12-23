extends Stage

const LEVELS := [
	["#######", "#@ $ .#", "#######"],
	["######", "#@   #", "# $$ #", "# .. #", "######"],
	["#######", "#  .  #", "# #$# #", "#@ $ .#", "#  #  #", "#######"],
]
const STEPS := {KEY_UP: Vector2i(0, 1), KEY_DOWN: Vector2i(0, -1), KEY_LEFT: Vector2i(-1, 0), KEY_RIGHT: Vector2i(1, 0)}

var level := 1
var phase := "playing"
var history := []
var walls := {}
var goals := {}
var crates := []
var at := Vector2i.ZERO
var wait := 0.0
var scenery := []
var crate_nodes := []
var player: Node3D


func begin() -> void:
	player = ball("Player", Color(0.1, 0.35, 0.95), 0, 0.4, 0, 0.7)
	open_level(1)


func open_level(number: int) -> void:
	clear(scenery)
	clear(crate_nodes)
	level = number
	phase = "playing"
	history = []
	wait = 0.0
	walls = {}
	goals = {}
	crates = []
	var rows: Array = LEVELS[level - 1]
	for row in rows.size():
		for column in rows[row].length():
			var cell := Vector2i(column, -row)
			match rows[row][column]:
				"#":
					walls[cell] = true
					scenery.append(box("Wall", Color(0.25, 0.3, 0.4), cell.x, 0.4, cell.y, 1, 0.8, 1))
					continue
				"@":
					at = cell
				"$":
					crates.append(cell)
					crate_nodes.append(box("Crate", Color(0.75, 0.4, 0.1), cell.x, 0.35, cell.y, 0.7, 0.7, 0.7))
				".":
					goals[cell] = true
					scenery.append(box("Goal", Color(0.1, 0.8, 0.3), cell.x, 0.02, cell.y, 0.6, 0.06, 0.6))
			scenery.append(box("Floor", Color(0.6, 0.58, 0.5), cell.x, -0.05, cell.y, 0.96, 0.1, 0.96))
	look(rows[0].length() / 2.0 - 0.5, 0.5 - rows.size() / 2.0, 9)


func move(step: Vector2i) -> void:
	var to := at + step
	if walls.has(to):
		return
	var pushed := crates.find(to)
	if pushed >= 0:
		if walls.has(to + step) or crates.has(to + step):
			return
		crates[pushed] = to + step
	history.append([at, pushed, to])
	at = to


func take_back() -> void:
	if history.is_empty():
		return
	var last: Array = history.pop_back()
	at = last[0]
	if last[1] >= 0:
		crates[last[1]] = last[2]


func _process(delta: float) -> void:
	var restart := pressed(KEY_R)
	var back := pressed(KEY_Z)
	var steps := STEPS.keys().filter(pressed)
	if restart:
		open_level(1 if phase == "won" else level)
	elif wait > 0:
		wait -= delta
		if wait <= 0:
			open_level(level + 1)
	elif phase == "playing":
		for key in steps:
			move(STEPS[key])
		if back:
			take_back()

	var placed := 0
	for index in crates.size():
		place(crate_nodes[index], crates[index].x, 0.35, crates[index].y)
		if goals.has(crates[index]):
			placed += 1
	place(player, at.x, 0.4, at.y)
	if placed == crates.size() and wait <= 0 and phase == "playing":
		if level == LEVELS.size():
			phase = "won"
		else:
			wait = 1.0
	publish({"phase": phase, "level": level, "moves": history.size(), "placed": placed})

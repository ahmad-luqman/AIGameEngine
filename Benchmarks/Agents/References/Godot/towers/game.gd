extends Stage

# Points are (x, north).
const ROAD := [Vector2(-12, 0), Vector2(-12, 6), Vector2(-4, 6), Vector2(-4, -6), Vector2(4, -6), Vector2(4, 6), Vector2(12, 6)]
const SPOTS := [Vector2(-7, 3), Vector2(-7, -3), Vector2(0, 3), Vector2(0, -3), Vector2(7, -3), Vector2(7, 3)]
const WAVES := [[5, 3], [8, 5], [12, 8]]

var phase := "playing"
var wave := 0
var running := false
var gold := 100
var lives := 5
var spot := 0
var sent := 0
var clock := 0.0
var road := Curve2D.new()
var enemies := []
var towers := {}
var cursor: Node3D


func begin() -> void:
	box("Grass", Color(0.25, 0.45, 0.25), 0, -0.1, 0, 28, 0.2, 16)
	for index in ROAD.size():
		road.add_point(ROAD[index])
		if index > 0:
			var middle: Vector2 = (ROAD[index] + ROAD[index - 1]) / 2
			var size: Vector2 = (ROAD[index] - ROAD[index - 1]).abs() + Vector2.ONE
			box("Road", Color(0.6, 0.5, 0.35), middle.x, 0, middle.y, size.x, 0.05, size.y)
	for place_ in SPOTS:
		box("Spot", Color(0.5, 0.5, 0.55), place_.x, 0.05, place_.y, 1.6, 0.1, 1.6)
	cursor = box("Cursor", Color(1, 0.9, 0.1), 0, 0.12, 0, 2, 0.1, 2)
	look(0, 0, 21)
	start()


func start() -> void:
	for enemy in enemies:
		enemy.node.queue_free()
	for tower in towers.values():
		tower.node.queue_free()
	enemies = []
	towers = {}
	phase = "playing"
	wave = 0
	running = false
	gold = 100
	lives = 5
	spot = 0


func build() -> void:
	if towers.has(spot) or gold < 50:
		return
	gold -= 50
	towers[spot] = {"cooldown": 0.0, "node": box("Tower", Color(0.2, 0.3, 0.9), SPOTS[spot].x, 1, SPOTS[spot].y, 1, 2, 1)}


func run_wave(delta: float) -> void:
	for enemy in enemies.duplicate():
		enemy.way += 3 * delta
		if enemy.way > road.get_baked_length():
			enemies.erase(enemy)
			enemy.node.queue_free()
			lives -= 1
			if lives == 0:
				phase = "lost"
				return
		enemy.at = road.sample_baked(enemy.way)
		place(enemy.node, enemy.at.x, 0.5, enemy.at.y)
	if sent < WAVES[wave - 1][0] and clock >= sent:
		sent += 1
		enemies.append({"way": 0.0, "at": ROAD[0], "hits": WAVES[wave - 1][1], "node": ball("Enemy", Color(0.9, 0.15, 0.1), ROAD[0].x, 0.5, ROAD[0].y, 0.9)})
	clock += delta
	for index in SPOTS.size():
		if towers.has(index):
			shoot(towers[index], SPOTS[index], delta)
	if sent == WAVES[wave - 1][0] and enemies.is_empty():
		running = false
		if wave == WAVES.size():
			phase = "won"


func shoot(tower: Dictionary, from: Vector2, delta: float) -> void:
	tower.cooldown -= delta
	if tower.cooldown > 0.0001:
		return
	var target = null
	for enemy in enemies:
		if from.distance_to(enemy.at) <= 5 and (target == null or enemy.way > target.way):
			target = enemy
	if target == null:
		return
	tower.cooldown = 0.5
	target.hits -= 1
	if target.hits == 0:
		enemies.erase(target)
		target.node.queue_free()
		gold += 10


func _process(delta: float) -> void:
	var step := int(pressed(KEY_RIGHT)) - int(pressed(KEY_LEFT))
	var build_now := pressed(KEY_SPACE)
	var send := pressed(KEY_ENTER)
	var restart := pressed(KEY_R)
	if phase == "playing":
		spot = clampi(spot + step, 0, SPOTS.size() - 1)
		if build_now:
			build()
		if send and not running:
			wave += 1
			running = true
			sent = 0
			clock = 0.0
		if running:
			run_wave(delta)
	elif restart:
		start()
	place(cursor, SPOTS[spot].x, 0.12, SPOTS[spot].y)
	publish({"phase": phase, "wave": wave, "running": running, "gold": gold, "lives": lives, "spot": spot + 1})

extends Stage

const COUNTS := [4, 6, 8]

var phase := "playing"
var wave := 0
var health := 3
var score := 0
var pause := 0.5
var cooldown := 0.0
var at := Vector2.ZERO
var facing := Vector2.DOWN
var enemies := []
var bullets := []
var player: Node3D


func begin() -> void:
	box("Arena", Color(0.3, 0.45, 0.35), 0, -0.1, 0, 21, 0.2, 21)
	player = box("Player", Color(0.1, 0.35, 0.95), 0, 0.5, 0, 0.8, 1, 0.8)
	look(0, 0, 21)
	start()


func start() -> void:
	clear(enemies)
	clear(bullets)
	# Vectors here are (x, north).
	at = Vector2.ZERO
	facing = Vector2(0, 1)
	phase = "playing"
	wave = 0
	health = 3
	score = 0
	pause = 0.5
	cooldown = 0.0


func ground(node: Node3D) -> Vector2:
	return Vector2(node.position.x, -node.position.z)


func start_wave() -> void:
	wave += 1
	var step: float = 80.0 / COUNTS[wave - 1]
	var along := randf() * 80
	for number in COUNTS[wave - 1]:
		var spot := edge(along)
		# Around the edge, leaving out what is too near the player.
		while spot.distance_to(at) < 7.5:
			along += 1
			spot = edge(along)
		along += step
		enemies.append(box("Enemy", Color(0.9, 0.15, 0.1), spot.x, 0.5, spot.y, 0.8, 1, 0.8))


func edge(along: float) -> Vector2:
	var offset := fmod(along, 20) - 10
	return [Vector2(offset, 10), Vector2(10, -offset), Vector2(-offset, -10), Vector2(-10, offset)][int(along / 20) % 4]


func play(delta: float) -> void:
	var walk := arrows()
	if walk != Vector2.ZERO:
		facing = walk.normalized()
		at = (at + facing * 6 * delta).clamp(Vector2(-10, -10), Vector2(10, 10))

	for bullet in bullets.duplicate():
		var spot: Vector2 = ground(bullet) + bullet.get_meta("way") * 16 * delta
		place(bullet, spot.x, 0.5, spot.y)
		var gone := absf(spot.x) > 10 or absf(spot.y) > 10
		for enemy in enemies:
			if not gone and ground(enemy).distance_to(spot) <= 0.7:
				enemies.erase(enemy)
				enemy.queue_free()
				score += 10
				gone = true
				break
		if gone:
			bullets.erase(bullet)
			bullet.queue_free()

	for enemy in enemies.duplicate():
		var spot := ground(enemy)
		if spot.distance_to(at) <= 0.9:
			enemies.erase(enemy)
			enemy.queue_free()
			health = maxi(health - 1, 0)
		else:
			spot = spot.move_toward(at, 2.5 * delta)
			place(enemy, spot.x, 0.5, spot.y)

	cooldown -= delta
	if Input.is_physical_key_pressed(KEY_SPACE) and cooldown <= 0.0001:
		cooldown = 0.25
		var bullet := ball("Bullet", Color(1, 0.85, 0.1), at.x, 0.5, at.y, 0.3)
		bullet.set_meta("way", facing)
		bullets.append(bullet)

	if health == 0:
		phase = "lost"
	elif enemies.is_empty():
		if wave == COUNTS.size():
			phase = "won"
			return
		pause -= delta
		if pause <= 0:
			pause = 2.0
			start_wave()


func _process(delta: float) -> void:
	var restart := pressed(KEY_R)
	if phase == "playing":
		play(delta)
	elif restart:
		start()
	place(player, at.x, 0.5, at.y)
	publish({"phase": phase, "wave": maxi(wave, 1), "health": health, "score": score, "enemies": enemies.size()})

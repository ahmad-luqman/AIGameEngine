extends Stage

# Where, lanes with a wall, lanes with a bar.
const COURSE := [
	[20, [2], []], [35, [], [1, 2, 3]], [50, [1, 2], []], [65, [3], [2]], [80, [2, 3], []], [95, [], [1, 2, 3]],
	[110, [1], [2]], [125, [1, 2], []], [140, [1, 3], [2]], [155, [2], []], [170, [2, 3], [1]], [185, [], [1, 2, 3]],
]
const COINS := [[12, 2], [28, 1], [43, 2], [57, 3], [73, 1], [88, 1], [102, 3], [118, 3], [148, 2], [178, 1]]
# A jump of 1.5 units that takes 0.7 seconds.
const GRAVITY := 8 * 1.5 / (0.7 * 0.7)
const JUMP_SPEED := GRAVITY * 0.35

var phase := "playing"
var way := 0.0
var lane := 2
var x := 0.0
var height := 0.0
var speed := 0.0
var coins := 0
var coin_nodes := {}
var player: Node3D


func lane_x(number: int) -> float:
	return (number - 2) * 2.0


func begin() -> void:
	box("Ground", Color(0.35, 0.4, 0.45), 0, -0.1, 100, 6.4, 0.2, 220)
	for row in COURSE:
		for number in row[1]:
			box("Wall", Color(0.8, 0.15, 0.1), lane_x(number), 1.5, row[0], 1.9, 3, 0.4)
		for number in row[2]:
			box("Bar", Color(0.95, 0.5, 0.1), lane_x(number), 0.3, row[0], 1.9, 0.6, 0.4)
	player = box("Player", Color(0.1, 0.35, 0.95), 0, 0.6, 0, 0.8, 1.2, 0.8)
	start()


func start() -> void:
	clear(coin_nodes.values())
	coin_nodes = {}
	for coin in COINS:
		coin_nodes[coin] = ball("Coin", Color(1, 0.85, 0.1), lane_x(coin[1]), 0.8, coin[0], 0.6)
	phase = "playing"
	way = 0.0
	lane = 2
	x = 0.0
	height = 0.0
	speed = 0.0
	coins = 0


func run(delta: float) -> void:
	x = move_toward(x, lane_x(lane), 14 * delta)
	if speed != 0 or height > 0:
		height += speed * delta - GRAVITY * delta * delta / 2
		speed -= GRAVITY * delta
		if height <= 0:
			height = 0
			speed = 0
	var before := way
	way += 10 * delta
	for coin in coin_nodes.keys():
		if before < coin[0] and way >= coin[0] and lane == coin[1] and height <= 1:
			coin_nodes[coin].queue_free()
			coin_nodes.erase(coin)
			coins += 1
	for row in COURSE:
		# Half the depth of the obstacle and of the player.
		if absf(way - row[0]) <= 0.6 and (lane in row[1] or lane in row[2] and height < 0.6):
			phase = "lost"
	if way >= 200:
		way = 200
		phase = "won"


func _process(delta: float) -> void:
	var step := int(pressed(KEY_RIGHT)) - int(pressed(KEY_LEFT))
	var jump := pressed(KEY_SPACE)
	var restart := pressed(KEY_R)
	if phase == "playing":
		lane = clampi(lane + step, 1, 3)
		if jump and height == 0:
			speed = JUMP_SPEED
		run(delta)
	elif restart:
		start()
	place(player, x, height + 0.6, way)
	look(0, way + 4, 12)
	publish({"phase": phase, "distance": way, "lane": lane, "coins": coins})

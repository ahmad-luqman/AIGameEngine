from framework import REMOVAL_FRAMES, Task, expect

task = Task("runner", ["Player", "Coin*"], ["phase", "distance", "lane", "coins"])

LANES = {1: -2, 2: 0, 3: 2}
# (north of which to act, lane to be in, whether to jump there). Takes every coin.
PLAN = [(14, 1, False), (31.6, 1, True), (37, 2, False), (45, 3, False), (59, 1, False), (91.6, 1, True), (97, 3, False),
        (129, 2, False), (136.6, 2, True), (150, 1, False), (166.6, 1, True), (181.6, 1, True)]


def run_to(game, north):
    game.wait(lambda: game.ground("Player")[1] >= north or game.state.get("phase") != "playing", 25, f"reaching {north}", hold=[])


def change(game, lane):
    for _ in range(4):
        at = game.state.get("lane")
        if at == lane:
            return
        game.press("Right" if isinstance(at, (int, float)) and at < lane else "Left")
    game.expect_state(lane=lane)


def run_plan(game, until=200):
    for north, lane, jump in PLAN:
        if north > until:
            break
        run_to(game, north)
        change(game, lane)
        if jump:
            game.press("Space")


@task.check("start")
def starts_running(game):
    game.expect_state(phase="playing", lane=2, coins=0)
    expect(len(game.all("Coin*")) == 10, f"there should be 10 coins, not {len(game.all('Coin*'))}")
    x, north = game.ground("Player")
    expect(abs(x) < 0.1 and north < 0.6, f"the player should start at (0, 0), not ({x:.1f}, {north:.1f})")
    game.expect_no_errors()


@task.check("rules")
def runs_at_10_units_per_second(game):
    before = game.ground("Player")[1]
    game.seconds(1)
    after = game.ground("Player")[1]
    game.expect_number("the way run in 1 s", after - before, 10, 0.2)
    game.expect_number("distance", game.state.get("distance"), after, 0.2)


@task.check("rules")
def changes_lanes(game):
    for key, lane in (("Left", 1), ("Left", 1), ("Right", 2), ("Right", 3), ("Right", 3)):
        game.press(key, settle=11)
        game.expect_state(lane=lane)
        game.expect_number("the player's x", game.ground("Player")[0], LANES[lane], 0.15)


@task.check("rules")
def jumps(game):
    ground = game.one("Player")[1]
    heights = []
    game.step(1, ["Space"])
    for frame in range(60):
        heights.append(game.one("Player")[1] - ground)
        game.step(1, [] if frame > 4 else None)
    game.expect_number("the height of a jump", max(heights), 1.5, 0.15)
    airborne = sum(height > 0.03 for height in heights) / 60
    game.expect_number("the time in the air", airborne, 0.7, 0.1)
    expect(abs(heights[-1]) < 0.05, "the player should be back on the ground")


@task.check("rules")
def collects_coins(game):
    run_to(game, 11)
    game.expect_state(coins=0)
    run_to(game, 13.5)
    game.expect_state(coins=1)
    game.expect_count("Coin*", 9, "a collected coin should be removed")


@task.check("rules")
def misses_coins_beside_and_below(game):
    change(game, 3)
    run_to(game, 14)
    game.expect_state(coins=0)
    expect(len(game.all("Coin*")) == 10, "a coin in another lane should stay")
    game.launch()
    run_to(game, 8.4)
    game.press("Space")
    run_to(game, 14)
    game.expect_state(coins=0)


@task.check("rules")
def a_wall_crashes(game):
    run_to(game, 16.5)
    game.press("Space")
    game.wait(lambda: game.state.get("phase") == "lost", 1, "the crash into the wall at 20")
    game.expect_number("the place of the crash", game.ground("Player")[1], 19.4, 0.4)
    game.expect_number("distance", game.state.get("distance"), game.ground("Player")[1], 0.2)


@task.check("rules")
def a_bar_crashes_who_does_not_jump(game):
    change(game, 1)
    run_to(game, 25)
    game.expect_state(phase="playing")
    game.wait(lambda: game.state.get("phase") == "lost", 1.5, "the crash into the bar at 35")
    game.expect_number("the place of the crash", game.ground("Player")[1], 34.4, 0.4)
    game.expect_state(coins=1)


@task.check("lifecycle")
def stands_still_and_restarts(game):
    game.wait(lambda: game.state.get("phase") == "lost", 3, "the crash into the wall at 20")
    place = game.ground("Player")
    game.press("Left", settle=20)
    game.expect_near("Player", place, 0.05)
    game.press("R", settle=REMOVAL_FRAMES)
    game.expect_state(phase="playing", lane=2, coins=0)
    expect(game.ground("Player")[1] < 4, "the course should start again")
    game.expect_count("Coin*", 10, "a new course should have every coin")


@task.check("journey")
def finishes_with_every_coin(game):
    run_plan(game)
    game.wait(lambda: game.state.get("phase") != "playing", 5, "the end of the course")
    game.expect_state(phase="won", coins=10)
    game.expect_number("distance", game.state.get("distance"), 200, 0.4)
    game.expect_count("Coin*", 0, "collected coins should be removed")
    game.press("R")
    game.expect_state(phase="playing", coins=0)
    game.expect_no_errors()


def act(game):
    change(game, 1)
    game.seconds(1)

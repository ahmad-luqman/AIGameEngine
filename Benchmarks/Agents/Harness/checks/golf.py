import math

from framework import REMOVAL_FRAMES, Task, expect

task = Task("golf", ["Ball", "Cup"], ["phase", "hole", "strokes", "total", "aim", "power", "moving"])

CUPS = {1: (0, 10), 2: (6, 2), 3: (0, 12)}
# Places to roll to before the cup is in sight.
WAYS = {1: [], 2: [(1, 8)], 3: [(-3, 7.4)]}


def turned(game):
    aim = game.state.get("aim")
    expect(isinstance(aim, (int, float)) and not isinstance(aim, bool), f"aim should be a number, not {aim!r}")
    return aim


def aim_at(game, degrees):
    for _ in range(150):
        away = (degrees - turned(game) + 180) % 360 - 180
        if abs(away) <= 0.8:
            break
        game.step(1, ["Right" if away > 0 else "Left"])
    game.step(2, [])


def hit(game, speed):
    """Holds Space until the power gives this speed."""
    power = min(max((speed - 2) / 10, 0.02), 1)
    game.wait(lambda: game.state.get("power", 0) >= power - 0.008, 1.5, f"power {power:.2f}", hold=["Space"])
    game.step(1, [])


def rest(game, seconds=8):
    game.step(3, [])
    game.wait(lambda: game.state.get("moving") is False, seconds, "the ball's rest")


def play_to(game, place, speed_there):
    x, north = game.ground("Ball")
    aim_at(game, math.degrees(math.atan2(place[0] - x, place[1] - north)) % 360)
    hit(game, math.sqrt(speed_there ** 2 + 6 * math.dist((x, north), place)))


def play_hole(game, number):
    game.expect_state(hole=number)
    for place in WAYS[number]:
        play_to(game, place, 0)
        rest(game)
    for _ in range(6):
        play_to(game, CUPS[number], 2.5)
        strokes = game.state.get("strokes")
        rest(game)
        # Long enough for the next hole to begin after a ball in the cup.
        for _ in range(75):
            if game.state.get("hole") != number or game.state.get("phase") == "won":
                game.step(REMOVAL_FRAMES)
                return strokes
            game.step(1)
    expect(False, f"hole {number} did not count the ball in the cup")


@task.check("start")
def starts_on_the_first_tee(game):
    game.step(10)
    game.expect_state(phase="playing", hole=1, strokes=0, total=0, moving=False)
    game.expect_number("aim", turned(game), 0, 0.5)
    game.expect_near("Ball", (0, 1))
    game.expect_near("Cup", (0, 10))
    game.expect_no_errors()


@task.check("rules")
def turns_the_aim(game):
    game.seconds(0.5, ["Right"])
    game.expect_number("aim after 0.5 s to the right", turned(game), 45, 3)
    game.seconds(1, ["Left"])
    game.expect_number("aim after 1 s back to the left", turned(game), 315, 4)


@task.check("rules")
def power_grows_while_held(game):
    game.seconds(0.5, ["Space"])
    game.expect_number("power after 0.5 s", game.state.get("power"), 0.5, 0.05)
    game.expect_state(strokes=0, moving=False)
    game.seconds(1)
    game.expect_number("power after 1.5 s", game.state.get("power"), 1, 0.01)
    game.step(2, [])
    game.expect_state(strokes=1, moving=True)
    game.expect_number("power after the hit", game.state.get("power"), 0, 0.01)


@task.check("rules")
def rolls_as_far_as_the_power_says(game):
    hit(game, 5)
    x, north = game.ground("Ball")
    game.step(6)
    game.expect_number("the speed after a hit at 5 units per second", (game.ground("Ball")[1] - north) * 10, 4.8, 0.7)
    rest(game)
    x, north = game.ground("Ball")
    game.expect_number("the way of a hit at 5 units per second", north - 1, 25 / 6, 0.7)
    expect(abs(x) < 0.1, "the ball should roll north")
    game.expect_state(strokes=1, total=1, hole=1)


@task.check("rules")
def bounces_off_walls(game):
    aim_at(game, 45)
    hit(game, 7)
    highest = 0
    for _ in range(300):
        game.step(1)
        highest = max(highest, game.ground("Ball")[0])
        if game.state.get("moving") is False:
            break
    game.expect_number("how far east the ball came", highest, 1.8, 0.2)
    x, north = game.ground("Ball")
    # To the wall 2.55 units, then with 70% of the speed left there 2.75 units north-west.
    expect(math.dist((x, north), (-0.15, 4.75)) < 1, f"the ball should rest near (-0.15, 4.75), not ({x:.2f}, {north:.2f})")


@task.check("rules")
def bounces_off_the_block(game):
    play_hole(game, 1)
    game.step(5)
    aim_at(game, 90)
    hit(game, 6)
    east = []
    for _ in range(240):
        game.step(1)
        east.append(game.ground("Ball")[0])
        if game.state.get("moving") is False:
            break
    game.expect_number("how far east the ball came", max(east), 1.3, 0.2)
    expect(east[-1] < 0.5, "the ball should come back from the block")


@task.check("rules")
def a_fast_ball_passes_the_cup(game):
    hit(game, 12)
    game.wait(lambda: game.ground("Ball")[1] > 10.7, 2, "passing the cup")
    game.expect_state(hole=1, moving=True)


@task.check("rules")
def keys_wait_for_the_ball(game):
    hit(game, 9)
    aim = turned(game)
    game.step(12, ["Space"])
    game.step(6, ["Right"])
    game.step(2, [])
    game.expect_state(strokes=1, moving=True)
    game.expect_number("aim", turned(game), aim, 0.1)


@task.check("lifecycle")
def restarts_the_hole(game):
    aim_at(game, 30)
    hit(game, 5)
    game.step(20)
    game.press("R", settle=REMOVAL_FRAMES)
    game.expect_near("Ball", (0, 1))
    game.expect_state(phase="playing", hole=1, strokes=0, total=0, moving=False)
    game.expect_number("aim", turned(game), 0, 0.5)


@task.check("lifecycle")
def the_next_hole_follows(game):
    strokes = play_hole(game, 1)
    game.step(5)
    game.expect_state(hole=2, strokes=0, total=strokes, moving=False)
    game.expect_near("Ball", (0, 1))
    game.expect_near("Cup", (6, 2))
    game.expect_number("aim", turned(game), 0, 0.5)


@task.check("journey")
def plays_all_holes(game):
    strokes = sum(play_hole(game, number) for number in (1, 2, 3))
    game.expect_state(phase="won", hole=3, total=strokes)
    game.press("R", settle=REMOVAL_FRAMES)
    game.expect_state(phase="playing", hole=1, strokes=0, total=0)
    game.expect_near("Ball", (0, 1))
    game.expect_no_errors()


def act(game):
    aim_at(game, 20)
    hit(game, 6)
    rest(game)

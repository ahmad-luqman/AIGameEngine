import math

from framework import REMOVAL_FRAMES, Task, expect

task = Task("vault", ["Player", "Guard", "RedKey", "BlueKey", "Treasure", "Door1", "Door2"],
            ["phase", "health", "redKey", "blueKey", "door1", "door2"])

SPEED = 5


def walk(game, *places, stop=lambda: False):
    for place in places:
        arrived = game.walk(place, SPEED, stop=stop)
        if stop():
            return
        expect(arrived, f"the player did not reach {place}; it is at {game.ground('Player')}")


def take_red(game):
    walk(game, (-8, 2.5))
    game.expect_state(redKey=True)


def open_first(game):
    take_red(game)
    walk(game, (-6, 0), (-5.2, 0))
    game.expect_state(door1=True)


def pass_guard(game, east):
    """Crosses the guard's path from two units beside it, when it has just turned back into its corner."""
    side = 2 if east else -2
    walk(game, (-side, 0))
    game.wait(lambda: game.ground("Guard")[1] > 2.3, 5, "the guard's walk north")
    walk(game, (side, 0))
    game.expect_state(health=3)


def take_blue(game):
    open_first(game)
    pass_guard(game, True)
    walk(game, (2.4, 2.5))
    game.expect_state(blueKey=True)


def meet_guard(game):
    health = game.state.get("health")
    game.wait(lambda: game.state.get("health") != health, 3, "the guard's touch")


@task.check("start")
def starts_in_the_west_room(game):
    game.expect_state(phase="playing", health=3, redKey=False, blueKey=False, door1=False, door2=False)
    for name, place in (("Player", (-10, 0)), ("RedKey", (-8, 3)), ("BlueKey", (2, 3)), ("Treasure", (10, -3)), ("Door1", (-4, 0)), ("Door2", (4, 0))):
        game.expect_near(name, place, 0.2)
    game.expect_no_errors()


@task.check("rules")
def walks_at_5_units_per_second(game):
    game.step(3)
    for keys, wanted in ((["Right"], (2.5, 0)), (["Up"], (0, 2.5)), (["Down", "Right"], (1.77, -1.77))):
        x, north = game.ground("Player")
        game.seconds(0.5, keys)
        to_x, to_north = game.ground("Player")
        expect(math.dist((to_x - x, to_north - north), wanted) < 0.35, f"{keys} for 0.5 s should move {wanted}, not ({to_x - x:.2f}, {to_north - north:.2f})")


@task.check("rules")
def walls_and_doors_stop_the_player(game):
    game.seconds(2, ["Right"])
    x, _ = game.ground("Player")
    expect(-5.2 <= x <= -4.2, f"the closed door should stop the player, not at x = {x:.2f}")
    game.expect_state(door1=False)
    game.seconds(1, ["Right", "Down"])
    x, north = game.ground("Player")
    expect(-5.2 <= x <= -4.2 and -3.9 <= north <= -3, f"the player should slide along the wall into the corner, not to ({x:.2f}, {north:.2f})")
    game.seconds(2, ["Left"])
    x, _ = game.ground("Player")
    expect(-11.9 <= x <= -11, f"the west wall should stop the player, not at x = {x:.2f}")


@task.check("rules")
def takes_the_red_key_and_opens_the_first_door(game):
    take_red(game)
    game.expect_count("RedKey", 0, "a taken key should be removed")
    walk(game, (-6.5, 0))
    game.expect_state(door1=False)
    walk(game, (-5.2, 0))
    game.expect_state(door1=True, door2=False)
    walk(game, (-3, 0))
    game.expect_count("Door1", 0, "an open door should be removed")


@task.check("rules")
def the_guard_walks_its_path(game):
    game.wait(lambda: game.ground("Guard")[1] > 2.8, 4, "the guard's walk north")
    game.wait(lambda: game.ground("Guard")[1] < 2.7, 1, "the guard's turn")
    before = game.ground("Guard")
    game.seconds(1)
    after = game.ground("Guard")
    expect(abs(after[0]) < 0.15, "the guard should walk along x = 0")
    game.expect_number("the guard's way in 1 s", before[1] - after[1], 3, 0.2)


@task.check("rules")
def the_guard_costs_health(game):
    open_first(game)
    walk(game, (0, 0), stop=lambda: game.state.get("health") != 3)
    if game.state.get("health") == 3:
        meet_guard(game)
    game.expect_state(health=2, phase="playing")
    game.expect_near("Player", (-3, 0), 0.3)


@task.check("lifecycle")
def loses_and_goes_on(game):
    open_first(game)
    for left in (2, 1, 0):
        walk(game, (0, 0), stop=lambda: game.state.get("health") == left)
        if game.state.get("health") != left:
            meet_guard(game)
        game.expect_state(health=left)
    game.expect_state(phase="lost")
    place = game.ground("Player")
    game.seconds(0.3, ["Left"])
    game.expect_near("Player", place, 0.05)
    game.press("R", settle=REMOVAL_FRAMES)
    game.expect_state(phase="playing", health=3, redKey=True, door1=True, blueKey=False)
    game.expect_near("Player", (-5.5, 0), 0.5)


@task.check("lifecycle")
def goes_on_from_a_saved_key(game):
    take_red(game)
    place = game.ground("Player")
    game.step(5)
    game.launch()
    game.expect_state(phase="playing", health=3, redKey=True, blueKey=False, door1=False, door2=False)
    game.expect_near("Player", place, 1)
    expect(not game.all("RedKey"), "the saved key should not be there again")


@task.check("lifecycle")
def goes_on_from_the_saved_health_and_doors(game):
    open_first(game)
    walk(game, (0, 0), stop=lambda: game.state.get("health") != 3)
    if game.state.get("health") == 3:
        meet_guard(game)
    # Past the guard to the second key, which saves.
    walk(game, (-2, 0))
    game.wait(lambda: game.ground("Guard")[1] > 2.3, 5, "the guard's walk north")
    walk(game, (2, 0), (2.4, 2.5))
    game.expect_state(health=2, blueKey=True)
    game.step(5)
    game.launch()
    game.expect_state(phase="playing", health=2, redKey=True, blueKey=True, door1=True, door2=False)
    expect(not game.all("Door1") and len(game.all("Door2")) == 1, "the first door should be open and the second closed")


@task.check("lifecycle")
def new_game_forgets(game):
    game.launch()
    game.expect_near("Player", (-10, 0), 0.3)
    take_red(game)
    game.press("N", settle=REMOVAL_FRAMES)
    game.expect_state(phase="playing", health=3, redKey=False)
    game.expect_near("Player", (-10, 0), 0.3)
    game.step(5)
    game.expect_count("RedKey", 1, "a new game should have the red key again")
    game.launch()
    game.expect_state(redKey=False)


@task.check("journey")
def takes_the_treasure(game):
    take_blue(game)
    walk(game, (2.4, 0), (5.5, 0))
    game.expect_state(door2=True)
    walk(game, (9.6, -2.6), stop=lambda: game.state.get("phase") == "won")
    game.expect_state(phase="won")
    game.expect_no_errors()
    game.step(5)
    game.launch()
    game.expect_state(phase="playing", health=3, redKey=False, blueKey=False, door1=False, door2=False)
    game.expect_near("Player", (-10, 0), 0.3)


def act(game):
    take_red(game)

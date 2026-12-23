from collections import deque

from framework import REMOVAL_FRAMES, Task, expect

task = Task("crates", ["Player", "Crate*"], ["phase", "level", "moves", "placed"])

LEVELS = [
    ["#######", "#@ $ .#", "#######"],
    ["######", "#@   #", "# $$ #", "# .. #", "######"],
    ["#######", "#  .  #", "# #$# #", "#@ $ .#", "#  #  #", "#######"],
]
STEPS = {"Up": (0, 1), "Down": (0, -1), "Left": (-1, 0), "Right": (1, 0)}


def cells(level, kind):
    return {(column, -row) for row, line in enumerate(LEVELS[level - 1]) for column, letter in enumerate(line) if letter == kind}


def solve(level):
    """The shortest solution, as keys."""
    walls, goals = cells(level, "#"), cells(level, ".")
    start = (next(iter(cells(level, "@"))), frozenset(cells(level, "$")))
    paths = {start: []}
    waiting = deque([start])
    while waiting:
        player, crates = state = waiting.popleft()
        if crates == goals:
            return paths[state]
        for key, (east, north) in STEPS.items():
            to, behind = (player[0] + east, player[1] + north), (player[0] + 2 * east, player[1] + 2 * north)
            if to in walls or to in crates and (behind in walls or behind in crates):
                continue
            following = (to, (crates - {to}) | {behind} if to in crates else crates)
            if following not in paths:
                paths[following] = paths[state] + [key]
                waiting.append(following)
    raise ValueError(f"level {level} has no solution")


def move(game, *keys):
    game.press(*keys, settle=14)


def finish(game, level):
    move(game, *solve(level))


def reach(game, level):
    for solved in range(1, level):
        finish(game, solved)
        game.wait(lambda: game.state.get("level") == solved + 1, 2, f"level {solved + 1}")
        game.step(REMOVAL_FRAMES)


def expect_crates(game, wanted):
    def found():
        return sorted((round(x, 1), round(north, 1)) for x, _, north in game.all("Crate*"))

    # Crates of the level before may still be going.
    for _ in range(REMOVAL_FRAMES):
        if found() == sorted(wanted):
            return
        game.step(1)
    expect(found() == sorted(wanted), f"the crates should be at {sorted(wanted)}, not at {found()}")


@task.check("start")
def starts_at_level_1(game):
    game.step(10)
    game.expect_state(phase="playing", level=1, moves=0, placed=0)
    game.expect_near("Player", (1, -1))
    expect_crates(game, [(3, -1)])
    game.expect_no_errors()


@task.check("rules")
def walks_cell_by_cell(game):
    reach(game, 2)
    for key, place in (("Right", (2, -1)), ("Right", (3, -1)), ("Left", (2, -1)), ("Left", (1, -1)), ("Down", (1, -2)), ("Up", (1, -1))):
        move(game, key)
        game.expect_near("Player", place)
    game.expect_state(moves=6)
    game.seconds(0.5, ["Right"])
    game.expect_near("Player", (2, -1))
    game.expect_state(moves=7)


@task.check("rules")
def walls_stop_the_player(game):
    move(game, "Up", "Left", "Down")
    game.expect_near("Player", (1, -1))
    game.expect_state(moves=0)


@task.check("rules")
def pushes_a_crate(game):
    move(game, "Right", "Right")
    game.expect_near("Player", (3, -1))
    expect_crates(game, [(4, -1)])
    game.expect_state(moves=2, placed=0)


@task.check("rules")
def crate_and_wall_stop_a_crate(game):
    reach(game, 2)
    move(game, "Down", "Right")
    game.expect_near("Player", (1, -2))
    expect_crates(game, [(2, -2), (3, -2)])
    game.expect_state(moves=1)
    move(game, "Up", "Right", "Down")
    game.expect_state(moves=4, placed=1)
    move(game, "Down")
    game.expect_near("Player", (2, -2))
    expect_crates(game, [(2, -3), (3, -2)])
    game.expect_state(moves=4)


@task.check("rules")
def takes_moves_back(game):
    move(game, "Right", "Right")
    move(game, "Z")
    game.expect_near("Player", (2, -1))
    expect_crates(game, [(3, -1)])
    game.expect_state(moves=1)
    move(game, "Z", "Z")
    game.expect_near("Player", (1, -1))
    game.expect_state(moves=0)


@task.check("lifecycle")
def restarts_the_level(game):
    reach(game, 2)
    move(game, "Right", "Down", "R")
    game.expect_near("Player", (1, -1))
    expect_crates(game, [(2, -2), (3, -2)])
    game.expect_state(phase="playing", level=2, moves=0, placed=0)
    move(game, "Z")
    game.expect_near("Player", (1, -1))


@task.check("lifecycle")
def next_level_follows_after_a_second(game):
    finish(game, 1)
    game.expect_state(level=1, placed=1)
    place = game.ground("Player")
    game.press("Left")
    game.expect_near("Player", place)
    # Counted from the last move, whose key was pressed 20 frames before now.
    passed = 20 / 60 + game.wait(lambda: game.state.get("level") == 2, 2, "level 2")
    expect(0.9 <= passed <= 1.4, f"level 2 should start 1 second after level 1 is solved, not {passed:.2f}")
    game.step(REMOVAL_FRAMES)
    game.expect_near("Player", (1, -1))
    expect_crates(game, [(2, -2), (3, -2)])
    game.expect_state(moves=0, placed=0)


@task.check("journey")
def solves_every_level_and_plays_again(game):
    reach(game, 3)
    game.expect_near("Player", (1, -3))
    finish(game, 3)
    game.expect_state(phase="won", level=3, placed=2)
    move(game, "R")
    game.expect_state(phase="playing", level=1, moves=0, placed=0)
    expect_crates(game, [(3, -1)])
    game.expect_no_errors()


def act(game):
    move(game, "Right", "Right")

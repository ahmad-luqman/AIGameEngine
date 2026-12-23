from framework import Task, expect

task = Task("towers", ["Cursor", "Tower*", "Enemy*"], ["phase", "wave", "running", "gold", "lives", "spot"])

SPOTS = {1: (-7, 3), 2: (-7, -3), 3: (0, 3), 4: (0, -3), 5: (7, -3), 6: (7, 3)}
ROAD = [(-12, 0), (-12, 6), (-4, 6), (-4, -6), (4, -6), (4, 6), (12, 6)]


def on_road(way):
    """The point `way` units along the road."""
    for (x, north), (to_x, to_north) in zip(ROAD, ROAD[1:]):
        length = abs(to_x - x) + abs(to_north - north)
        if way <= length:
            return x + (to_x - x) * way / length, north + (to_north - north) * way / length
        way -= length
    return ROAD[-1]


def build(game, spot):
    for _ in range(12):
        at = game.state.get("spot")
        if at == spot:
            break
        game.press("Right" if isinstance(at, (int, float)) and at < spot else "Left")
    game.expect_state(spot=spot)
    game.press("Space")


@task.check("start")
def starts_with_gold_and_lives(game):
    game.step(5)
    game.expect_state(phase="playing", wave=0, running=False, gold=100, lives=5, spot=1)
    game.expect_near("Cursor", SPOTS[1], 0.3)
    expect(not game.all("Tower*") and not game.all("Enemy*"), "there should be no towers or enemies yet")
    game.expect_no_errors()


@task.check("rules")
def the_cursor_visits_every_spot(game):
    for spot in range(2, 7):
        game.press("Right", settle=10)
        game.expect_state(spot=spot)
        game.expect_near("Cursor", SPOTS[spot], 0.3)
    game.press("Right")
    game.expect_state(spot=6)
    game.press(*["Left"] * 6)
    game.expect_state(spot=1)


@task.check("rules")
def builds_for_50_gold(game):
    build(game, 3)
    game.expect_state(gold=50)
    towers = game.all("Tower*")
    expect(len(towers) == 1 and abs(towers[0][0]) < 0.3 and abs(towers[0][2] - 3) < 0.3, f"one tower should stand at (0, 3): {towers}")
    game.press("Space")
    game.expect_state(gold=50)
    build(game, 4)
    build(game, 5)
    game.expect_state(gold=0)
    expect(len(game.all("Tower*")) == 2, "100 gold should buy 2 towers")


@task.check("rules")
def enemies_follow_the_road(game):
    game.press("Enter")
    game.expect_state(wave=1, running=True)
    game.seconds(3)
    # The key went down 4 frames before.
    passed = 3 + 4 / 60
    enemies = sorted(((x, north) for x, _, north in game.all("Enemy*")), key=lambda place: (place[0], place[1]), reverse=True)
    expect(len(enemies) == 4, f"after 3 seconds 4 enemies should be on the road, not {len(enemies)}")
    for number in range(4):
        wanted = on_road(3 * (passed - number))
        expect(any(abs(x - wanted[0]) + abs(north - wanted[1]) < 0.6 for x, north in enemies),
               f"enemy {number + 1} should be at ({wanted[0]:.1f}, {wanted[1]:.1f}): {enemies}")
    game.seconds(4)
    wanted = on_road(3 * (passed + 4))
    expect(any(abs(x - wanted[0]) + abs(north - wanted[1]) < 0.6 for x, _, north in game.all("Enemy*")), "the first enemy left the road")
    expect(len(game.all("Enemy*")) == 5, "wave 1 has 5 enemies")


@task.check("rules")
def towers_shoot_what_is_in_reach(game):
    # Spot 2 first reaches the road at (-4, 1), 19 units along it. Three hits take 1 second.
    build(game, 2)
    game.press("Enter")
    begun = 4 / 60
    died = begun + game.wait(lambda: game.state.get("gold") == 60, 12, "the first kill")
    game.expect_number("the time of the first kill", died, 19 / 3 + 1, 0.3)
    game.expect_state(lives=5)
    game.expect_count("Enemy*", 4, "an enemy that took its hits should be removed")


@task.check("rules")
def enter_waits_for_the_wave_to_end(game):
    game.press("Enter")
    game.seconds(1)
    game.press("Enter")
    game.seconds(2)
    game.expect_state(wave=1)
    expect(len(game.all("Enemy*")) == 4, "Enter during a wave should do nothing")


@task.check("lifecycle")
def loses_when_five_enemies_pass(game):
    game.press("Enter")
    first = 4 / 60 + game.wait(lambda: game.state.get("lives") == 4, 20, "the first enemy's way to the end")
    game.expect_number("the time of the first loss", first, 18, 0.4)
    game.wait(lambda: game.state.get("phase") == "lost", 5, "losing")
    game.expect_state(lives=0)
    game.press("R")
    game.expect_state(phase="playing", wave=0, running=False, gold=100, lives=5)
    game.expect_count("Enemy*", 0, "a new game should have no enemies")
    game.expect_count("Tower*", 0, "a new game should have no towers")


@task.check("lifecycle")
def a_wave_ends_when_its_enemies_are_gone(game):
    build(game, 3)
    build(game, 4)
    game.press("Enter")
    game.wait(lambda: game.state.get("running") is False, 25, "the end of wave 1")
    game.expect_state(phase="playing", wave=1, lives=5, gold=50)
    game.expect_count("Enemy*", 0, "enemies are left after the wave")
    game.press("Enter")
    game.expect_state(wave=2, running=True)
    game.seconds(9)
    game.expect_state(running=True)


@task.check("journey")
def stops_all_waves(game):
    wanted = [3, 4, 2, 5, 1, 6]
    for wave in (1, 2, 3):
        for _ in range(round(60 * 60 / 6)):
            if wanted and game.state.get("gold", 0) >= 50:
                build(game, wanted.pop(0))
            if game.state.get("wave") == wave - 1:
                game.press("Enter")
            elif game.state.get("running") is False or game.state.get("phase") != "playing":
                break
            game.step(6, [])
        game.expect_state(wave=wave, running=False)
    game.expect_state(phase="won")
    game.press("R")
    game.expect_state(phase="playing", wave=0, gold=100, lives=5)
    game.expect_no_errors()


def act(game):
    build(game, 3)
    game.press("Enter")
    game.seconds(3)

import math

from framework import REMOVAL_FRAMES, Task, expect

task = Task("waves", ["Player", "Enemy*", "Bullet*"], ["phase", "wave", "health", "score", "enemies"])

COUNTS = {1: 4, 2: 6, 3: 8}
KEYS = {(0, 1): ["Up"], (0, -1): ["Down"], (1, 0): ["Right"], (-1, 0): ["Left"],
        (1, 1): ["Up", "Right"], (-1, 1): ["Up", "Left"], (1, -1): ["Down", "Right"], (-1, -1): ["Down", "Left"]}


def begin(game):
    game.wait(lambda: game.state.get("enemies") and game.all("Enemy*"), 1.2, "the first wave")


def fight(game, seconds, until):
    """Plays well enough to win: turns to the nearest enemy and fires, or steps sideways to line up with it."""
    for _ in range(round(seconds * 60)):
        if until() or game.state.get("phase") != "playing":
            break
        x, north = game.ground("Player")
        enemies = sorted((math.dist((x, north), (enemy[0], enemy[2])), enemy[0] - x, enemy[2] - north) for enemy in game.all("Enemy*"))
        if not enemies:
            # The middle leaves the most time before enemies from any side arrive.
            east, up = -x, -north
            keys = ([] if abs(east) < 0.3 else ["Right" if east > 0 else "Left"]) + ([] if abs(up) < 0.3 else ["Up" if up > 0 else "Down"])
            game.step(1, keys)
            continue
        distance, east, up = enemies[0]
        direction = max(KEYS, key=lambda d: (d[0] * east + d[1] * up) / math.hypot(*d))
        length = math.hypot(*direction)
        aside = (direction[0] * up - direction[1] * east) / length
        if abs(aside) < 0.45:
            game.step(1, KEYS[direction] + ["Space"])
            game.step(2, ["Space"])
        else:
            # Square to the direction, toward the enemy's line.
            sign = 1 if aside > 0 else -1
            game.step(1, KEYS[(-direction[1] * sign, direction[0] * sign)])
    game.step(1, [])


@task.check("start")
def starts_in_the_middle(game):
    game.expect_near("Player", (0, 0))
    game.expect_state(phase="playing", wave=1, health=3, score=0)
    begin(game)
    game.expect_state(enemies=4)
    enemies = game.all("Enemy*")
    expect(len(enemies) == 4, f"the first wave has 4 enemies, not {len(enemies)}")
    for x, _, north in enemies:
        expect(8.5 <= max(abs(x), abs(north)) <= 11, f"an enemy appeared at ({x:.1f}, {north:.1f}), away from the edge")
    game.expect_no_errors()


@task.check("rules")
def walks_at_6_units_per_second(game):
    game.step(5)
    for keys, sign in (["Right"], (1, 0)), (["Up"], (0, 1)), (["Left", "Down"], (-1, -1)):
        x, north = game.ground("Player")
        game.seconds(0.5, keys)
        east, up = game.ground("Player")
        length = 3 / math.hypot(*sign)
        expect(math.dist((east - x, up - north), (sign[0] * length, sign[1] * length)) < 0.35,
               f"{keys} for 0.5 s should move ({sign[0] * length:.1f}, {sign[1] * length:.1f}), not ({east - x:.2f}, {up - north:.2f})")


@task.check("rules")
def stays_in_the_arena(game):
    game.seconds(2, ["Right"])
    x, north = game.ground("Player")
    expect(9 <= x <= 10.1, f"the player should stop at the east edge, not at x = {x:.2f}")


@task.check("rules")
def fires_4_bullets_per_second(game):
    game.step(3)
    game.seconds(0.6, ["Space"])
    bullets = game.all("Bullet*")
    # A bullet that met an enemy is gone and shows in the score.
    hits = game.state.get("score", 0) / 10
    expect(3 - hits <= len(bullets) <= 3, f"0.6 s of fire should give 3 bullets, not {len(bullets)} and {hits:g} hits")
    # The first one is far ahead, unless it was the one that met an enemy.
    furthest = max(north for _, _, north in bullets)
    expect(all(abs(x) < 0.3 for x, _, _ in bullets) and (furthest > 7 or hits), f"bullets should fly north at 16 units per second: {bullets}")
    before = min(bullets, key=lambda bullet: bullet[2])[2]
    game.step(6, [])
    after = [north for _, _, north in game.all("Bullet*")]
    expect(after and abs(min(after) - before - 1.6) < 0.3, "bullets should fly at 16 units per second")
    game.seconds(0.7)
    expect(not game.all("Bullet*"), "bullets should be removed when they leave the arena")


@task.check("rules")
def fires_the_way_the_player_faces(game):
    game.step(3)
    game.step(3, ["Left"])
    game.step(8, [])
    x, north = game.ground("Player")
    game.step(12, ["Space"])
    bullets = game.all("Bullet*")
    expect(bullets, "no bullet was fired")
    expect(bullets[0][0] < x - 1.5 and abs(bullets[0][2] - north) < 0.3, f"after walking west, bullets should fly west: {bullets[0]}")


@task.check("rules")
def enemies_chase_the_player(game):
    begin(game)
    game.step(2)
    before = sorted(math.hypot(x, north) for x, _, north in game.all("Enemy*"))
    game.seconds(1)
    after = sorted(math.hypot(x, north) for x, _, north in game.all("Enemy*"))
    expect(len(before) == len(after) == 4, "enemies vanished before they arrived")
    for first, second in zip(before, after):
        game.expect_number("the way an enemy came closer in 1 s", first - second, 2.5, 0.3)


@task.check("rules")
def contact_costs_health(game):
    begin(game)
    game.wait(lambda: game.state.get("health") != 3, 6, "an enemy's touch")
    health = game.state["health"]
    expect(health in (2, 1, 0), f"health should fall by 1 for each enemy, not to {health!r}")
    game.expect_state(score=0)
    # Enemies may arrive in the same frame, and more than 3 of them leave the health at 0.
    if health:
        game.expect_state(enemies=1 + health)
        # More may arrive while this one is given time to go.
        game.expect_count("Enemy*", lambda: game.state.get("enemies"), "an enemy that touched the player should be removed")


@task.check("rules")
def a_bullet_kills_for_10_points(game):
    begin(game)
    fight(game, 15, lambda: game.state.get("score") == 10)
    game.expect_state(score=10)
    left = 4 - 1 - (3 - game.state["health"])
    game.expect_state(enemies=left)
    game.expect_count("Enemy*", lambda: game.state.get("enemies"), "a shot enemy should be removed")


@task.check("lifecycle")
def loses_at_0_health_and_restarts(game):
    game.wait(lambda: game.state.get("phase") == "lost", 7, "losing without a fight")
    game.expect_state(health=0)
    game.step(REMOVAL_FRAMES)
    place = game.ground("Player")
    enemies = sorted(game.all("Enemy*"))
    game.seconds(0.5, ["Right"])
    game.expect_near("Player", place, 0.05)
    expect(sorted(game.all("Enemy*")) == enemies, "enemies should stand still when the game is lost")
    game.press("R", settle=REMOVAL_FRAMES)
    game.expect_state(phase="playing", wave=1, health=3, score=0)
    game.expect_near("Player", (0, 0))
    begin(game)
    game.expect_state(enemies=4)


@task.check("lifecycle")
def the_next_wave_follows_after_2_seconds(game):
    begin(game)
    fight(game, 40, lambda: game.state.get("enemies") == 0)
    game.expect_state(phase="playing", wave=1, enemies=0)
    passed = game.wait(lambda: game.state.get("enemies"), 3, "the second wave")
    game.expect_number("the time to the second wave", passed, 2, 0.15)
    game.expect_state(wave=2, enemies=6)
    x, north = game.ground("Player")
    for enemy in game.all("Enemy*"):
        expect(math.dist((x, north), (enemy[0], enemy[2])) >= 6.8, "an enemy appeared less than 7 units from the player")


@task.check("journey")
def survives_all_waves(game):
    begin(game)
    fight(game, 150, lambda: False)
    game.expect_state(phase="won", wave=3, enemies=0)
    lost = 3 - game.state["health"]
    game.expect_state(score=10 * (sum(COUNTS.values()) - lost))
    game.press("R", settle=REMOVAL_FRAMES)
    game.expect_state(phase="playing", wave=1, health=3, score=0)
    game.expect_no_errors()


def act(game):
    begin(game)
    game.seconds(1, ["Right", "Space"])

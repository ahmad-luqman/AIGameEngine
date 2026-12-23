#!/usr/bin/env python3
"""Tests the evaluator itself, without an agent: each reference game must score full marks, each untouched starter project
next to nothing, and each broken copy of a reference must fail the check that is there to catch it.

  calibrate.py --engine suevite --engine-path <folder of Suevite's download> [--task crates] [--repeat 5] [--picture]"""

import argparse
import os
import re
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from engines import ENGINES, GameError, LineProcess
from evaluate import TASKS, evaluate, load
from references import build_reference

# A starter opens and logs no error, but no check may count that as part of a game.
STARTER_LIMIT = 0

SOURCES = {"Suevite": "Assets/Scripts/Game.lua", "Godot": "game.gd"}

# Task, check that must fail, and for each engine the text to replace and its replacement.
MUTANTS = [
    ("crates", "crate_and_wall_stop_a_crate", {
        "Suevite": ("or self:CrateAt(x + east, north + up)", ""),
        "Godot": ("or crates.has(to + step)", "")}),
    ("crates", "takes_moves_back", {
        "Suevite": ("if last[3] then", "if false then"),
        "Godot": ("if last[1] >= 0:", "if false:")}),
    ("crates", "walls_stop_the_player", {
        "Suevite": ("if self.Walls[Key(x, north)] then return end", "if self.Walls[Key(x, north)] then self.Moves = self.Moves + 1 return end"),
        "Godot": ("\tif walls.has(to):\n", "\tif walls.has(to):\n\t\thistory.append([at, -1, to])\n")}),
    ("crates", "next_level_follows_after_a_second", {
        "Suevite": ("self.Wait = 1 end", "self.Wait = 0.2 end"),
        "Godot": ("wait = 1.0", "wait = 0.2")}),
    ("crates", "solves_every_level_and_plays_again", {
        "Suevite": ('self.Phase == "won" and 1 or self.Level', "self.Level"),
        "Godot": ('1 if phase == "won" else level', "level")}),
    ("waves", "walks_at_6_units_per_second", {
        "Suevite": ("self.FaceX, self.FaceNorth = east / length, up / length", "self.FaceX, self.FaceNorth = east, up"),
        "Godot": ("facing = walk.normalized()", "facing = walk")}),
    ("waves", "fires_4_bullets_per_second", {
        "Suevite": ("self.Cooldown = 0.25", "self.Cooldown = 0.15"),
        "Godot": ("cooldown = 0.25", "cooldown = 0.15")}),
    ("waves", "contact_costs_health", {
        "Suevite": ("self.Health = math.max(self.Health - 1, 0)", "self.Health = math.max(self.Health - 1, 0) self.Score = self.Score + 10"),
        "Godot": ("\t\t\thealth = maxi(health - 1, 0)\n", "\t\t\thealth = maxi(health - 1, 0)\n\t\t\tscore += 10\n")}),
    ("waves", "the_next_wave_follows_after_2_seconds", {
        "Suevite": ("(self.Pause or 2)", "(self.Pause or 0.5)"),
        "Godot": ("pause = 2.0", "pause = 0.5")}),
    ("waves", "survives_all_waves", {
        "Suevite": ("local Counts = { 4, 6, 8 }", "local Counts = { 4, 6, 7 }"),
        "Godot": ("const COUNTS := [4, 6, 8]", "const COUNTS := [4, 6, 7]")}),
    ("towers", "builds_for_50_gold", {
        "Suevite": ("not self.Towers[self.Spot] and self.Gold >= 50", "not self.Towers[self.Spot]"),
        "Godot": ("if towers.has(spot) or gold < 50:", "if towers.has(spot):")}),
    ("towers", "towers_shoot_what_is_in_reach", {
        "Suevite": ("enemy.North) <= 5", "enemy.North) <= 6.5"),
        "Godot": ("(enemy.at) <= 5", "(enemy.at) <= 6.5")}),
    ("towers", "enter_waits_for_the_wave_to_end", {
        "Suevite": ('Input.IsKeyPressed("Enter") and not self.Running', 'Input.IsKeyPressed("Enter")'),
        "Godot": ("if send and not running:", "if send:")}),
    ("towers", "stops_all_waves", {
        "Suevite": ('if self.Wave == #Waves then self.Phase = "won" end', ""),
        "Godot": ("if wave == WAVES.size():", "if false:")}),
    ("runner", "misses_coins_beside_and_below", {
        "Suevite": ("self.Lane == coin[2] and self.Height <= 1", "self.Lane == coin[2]"),
        "Godot": ("lane == coin[1] and height <= 1", "lane == coin[1]")}),
    ("runner", "a_wall_crashes", {
        "Suevite": ("if lane == self.Lane then", "if lane == self.Lane and self.Height < 0.6 then"),
        "Godot": ("(lane in row[1] or lane in row[2] and height < 0.6)", "(lane in row[1] or lane in row[2]) and height < 0.6")}),
    ("runner", "jumps", {
        "Suevite": ("0.7 ^ 2", "1.1 ^ 2"),
        "Godot": ("(0.7 * 0.7)", "(1.1 * 1.1)")}),
    ("golf", "bounces_off_walls", {
        "Suevite": ("self.East * 0.7, self.Up * 0.7", "self.East, self.Up"),
        "Godot": ("velocity *= 0.7", "velocity *= 1.0")}),
    ("golf", "a_fast_ball_passes_the_cup", {
        "Suevite": ("self.Up ^ 2) < 7 then", "self.Up ^ 2) < 70 then"),
        "Godot": ("velocity.length() < 7:", "velocity.length() < 70:")}),
    ("golf", "bounces_off_the_block", {
        "Suevite": ("return block and", "return false and"),
        "Godot": ('or HOLES[hole].has("block") and', "or false and")}),
    ("golf", "restarts_the_hole", {
        "Suevite": ("self.Total = self.Total - self.Strokes", ""),
        "Godot": ("total -= strokes", "pass")}),
    ("vault", "walls_and_doors_stop_the_player", {
        "Suevite": ("if not self.Open[index] and Touches(", "if false and Touches("),
        "Godot": ("if not done[door] and body.intersects(", "if false and body.intersects(")}),
    ("vault", "goes_on_from_a_saved_key", {
        "Suevite": ("local saved, reason = Storage.Save()", "local saved, reason = true"),
        "Godot": ('const SAVE_PATH := "user://progress.json"', 'const SAVE_PATH := "res://progress.json"')}),
    ("vault", "goes_on_from_the_saved_health_and_doors", {
        "Suevite": ("saved.X, saved.North, saved.Health", "saved.X, saved.North, 3"),
        "Godot": ("health = int(saved.health)", "health = 3")}),
    ("vault", "takes_the_treasure", {
        "Suevite": ('self.Phase = "won"\n\t\tself:Forget()', 'self.Phase = "won"'),
        "Godot": ('phase = "won"\n\t\tforget()', 'phase = "won"')}),
]


def failures(result):
    return {check["name"]: check["message"] for check in result["checks"] if not check["passed"]}


def check_reference(engine, task, picture):
    with tempfile.TemporaryDirectory() as folder:
        project = Path(folder, "game")
        build_reference(engine, task, project)
        failed = failures(evaluate(engine, task, project, picture))
    return [f"the {task} reference fails {name}: {message}" for name, message in failed.items()]


# Removes objects 0.2 seconds late, which RULES.md allows.
SLOW_REMOVAL = {
    "Suevite": (r"([\w.\[\]]+):Destroy\(\)", r"Stage.Remove(\1)", "Assets/Scripts/Stage.lua", "return Stage",
                "function Stage.Remove(entity) Timer.After(0.2, function() entity:Destroy() end) end\n\nreturn Stage"),
    "Godot": (r"([\w.\[\]]+)\.queue_free\(\)", r"remove(\1)", "stage.gd", "func begin()",
              "func remove(node: Node) -> void:\n\tget_tree().create_timer(0.2).timeout.connect(node.queue_free)\n\n\nfunc begin()"),
}


def check_slow_removal(engine, task):
    pattern, call, shared, before, after = SLOW_REMOVAL[engine.name]
    with tempfile.TemporaryDirectory() as folder:
        project = Path(folder, "game")
        build_reference(engine, task, project)
        for source in (project / SOURCES[engine.name], project / shared):
            text = re.sub(pattern, call, source.read_text(encoding="utf-8"))
            source.write_text(text.replace(before, after) if source.name == Path(shared).name else text, encoding="utf-8", newline="")
        failed = failures(evaluate(engine, task, project, False))
    return [f"{task}: {name} fails a game that removes objects within the time allowed: {message}" for name, message in failed.items()]


class Stub:
    """An engine whose games answer the start and then fail, to see that nothing is left running."""

    name = "Stub"

    def __init__(self):
        self.started = []

    def version(self):
        return "Stub"

    def prepare(self, project):
        pass

    def start(self, project, saves, prefixes, picture):
        self.child = LineProcess([sys.executable, "-c", "import time; time.sleep(60)"], dict(os.environ))
        self.started.append(self.child.process)
        return self

    def step(self, frames, down, up):
        raise GameError("the first step fails")


def check_faults(engine):
    """Submissions that do not even start get 0 points, and none outlives its check."""
    problems = []
    with tempfile.TemporaryDirectory() as folder:
        score = evaluate(engine, "crates", Path(folder), False)["score"]
        if score:
            problems.append(f"an empty folder scores {score}")
        stub = Stub()
        evaluate(stub, "crates", Path(folder), False)
        running = [process for process in stub.started if process.poll() is None]
        if running or not stub.started:
            problems.append(f"{len(running)} of {len(stub.started)} games outlive a failed start")
    noisy = LineProcess([sys.executable, "-u", "-c", "import time\nwhile True: print('noise'); time.sleep(0.05)"], dict(os.environ))
    begun = time.monotonic()
    try:
        noisy.receive("@bench ", seconds=1)
    except GameError:
        pass
    finally:
        noisy.kill()
    if time.monotonic() - begun > 10:
        problems.append("a game that keeps printing holds up its reply's deadline")
    return problems


def check_starter(engine, task):
    with tempfile.TemporaryDirectory() as folder:
        project = Path(folder, "game")
        engine.create_starter(project)
        score = evaluate(engine, task, project, False)["score"]
    return [f"the untouched starter scores {score} in {task}"] if score > STARTER_LIMIT else []


def check_mutant(engine, task, check, change):
    with tempfile.TemporaryDirectory() as folder:
        project = Path(folder, "game")
        build_reference(engine, task, project)
        source = project / SOURCES[engine.name]
        text = source.read_text(encoding="utf-8")
        if text.count(change[0]) != 1:
            return [f"the {task} reference holds {change[0]!r} {text.count(change[0])} times, not once"]
        source.write_text(text.replace(*change), encoding="utf-8", newline="")
        failed = failures(evaluate(engine, task, project, False))
    if check not in failed:
        return [f"{task}: {check} passes with {change[1]!r} for {change[0]!r}; failed: {list(failed) or 'nothing'}"]
    # A game that no longer runs fails every check and would prove nothing.
    return [f"{task}: every check fails with {change[1]!r}: {failed[check]}"] if len(failed) == len(load(task).task.checks) else []


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--engine", choices=ENGINES, required=True)
    parser.add_argument("--engine-path", required=True)
    parser.add_argument("--task", choices=TASKS, action="append")
    parser.add_argument("--repeat", type=int, default=1, help="how often each reference is played (games may use random numbers)")
    parser.add_argument("--picture", action="store_true", help="also check the rendered frame of the references")
    parser.add_argument("--jobs", type=int, default=4)
    options = parser.parse_args()
    engine, tasks = ENGINES[options.engine](options.engine_path), options.task or TASKS

    work = [(check_reference, engine, task, options.picture) for task in tasks for _ in range(options.repeat)]
    work += [(check_slow_removal, engine, task) for task in tasks]
    work += [(check_starter, engine, task) for task in tasks]
    work.append((check_faults, engine))
    work += [(check_mutant, engine, task, check, changes[engine.name]) for task, check, changes in MUTANTS if task in tasks]
    with ThreadPoolExecutor(options.jobs) as pool:
        problems = [problem for found in pool.map(lambda item: item[0](*item[1:]), work) for problem in found]
    for problem in problems:
        print(problem, file=sys.stderr)
    print(f"{engine.name}: {len(work)} evaluations, {len(problems)} problems")
    return bool(problems)


if __name__ == "__main__":
    sys.exit(main())

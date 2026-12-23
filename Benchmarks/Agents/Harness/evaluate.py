#!/usr/bin/env python3
"""Plays a finished project and scores it.

  evaluate.py --engine suevite --engine-path <folder of Suevite's download> --task crates --project <folder> [--output result.json]

Every check runs in a new process with a new copy of the project and no saved data. Without --no-picture the last check
looks at a rendered frame, which needs a GPU (and, for Godot, a display). The exit code is 0 whatever the score; 2 means
the evaluation itself could not run."""

import argparse
import importlib
import json
import shutil
import struct
import sys
import tempfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from engines import ENGINES, GameError
from framework import GROUPS, CheckFailed, Game, expect

TASKS = ["crates", "waves", "towers", "runner", "golf", "vault"]


def load(name):
    return importlib.import_module(f"checks.{name}")


def read_png(path):
    """The pixels of an 8-bit RGB or RGBA PNG, as (r, g, b)."""
    data = Path(path).read_bytes()
    place, packed = 8, b""
    while place < len(data):
        length, kind = struct.unpack(">I4s", data[place:place + 8])
        body = data[place + 8:place + 8 + length]
        if kind == b"IHDR":
            width, height, depth, color, _, _, interlaced = struct.unpack(">IIBBBBB", body)
            if depth != 8 or color not in (2, 6) or interlaced:
                raise ValueError(f"{path} is no plain 8-bit RGB picture")
        elif kind == b"IDAT":
            packed += body
        place += length + 12
    size = 3 if color == 2 else 4
    raw, line_bytes = zlib.decompress(packed), width * size
    above, pixels = bytearray(line_bytes), []
    for row in range(height):
        start = row * (line_bytes + 1)
        method, line = raw[start], bytearray(raw[start + 1:start + 1 + line_bytes])
        for index in range(line_bytes):
            left = line[index - size] if index >= size else 0
            up = above[index]
            corner = above[index - size] if index >= size else 0
            if method == 1:
                line[index] = (line[index] + left) & 255
            elif method == 2:
                line[index] = (line[index] + up) & 255
            elif method == 3:
                line[index] = (line[index] + (left + up) // 2) & 255
            elif method == 4:
                guess = left + up - corner
                nearest = min((abs(guess - left), 0, left), (abs(guess - up), 1, up), (abs(guess - corner), 2, corner))[2]
                line[index] = (line[index] + nearest) & 255
        pixels += [tuple(line[index:index + 3]) for index in range(0, line_bytes, size)]
        above = line
    return pixels


def make_picture_check(module, keep):
    def the_game_is_visible(game):
        game.step(30)
        before, after = game.scratch / "before.png", game.scratch / "after.png"
        game.process.screenshot(before)
        module.act(game)
        game.process.screenshot(after)
        if keep:
            Path(keep).parent.mkdir(parents=True, exist_ok=True)
            Path(keep).write_bytes(after.read_bytes())
        first, second = read_png(before), read_png(after)
        # A flat picture, or only sky and ground, has fewer coarse colors than a game with its objects.
        colors = {}
        for red, green, blue in second:
            coarse = red // 48, green // 48, blue // 48
            colors[coarse] = colors.get(coarse, 0) + 1
        shown = sum(count >= 40 for count in colors.values())
        expect(shown >= 5, f"the picture shows only {shown} different colors")
        changed = sum(max(abs(a - b) for a, b in zip(one, other)) > 24 for one, other in zip(first, second)) / len(first)
        expect(changed > 0.001, "playing changes nothing in the picture")

    return the_game_is_visible


def evaluate(engine, name, project, picture=True, keep_picture=None, only=None):
    """Returns {"score", "solved", "checks": [{"name", "group", "points", "passed", "message"}]}."""
    module = load(name)
    checks = list(module.task.checks)
    if picture:
        checks.append(("picture", make_picture_check(module, keep_picture)))
    sizes = {group: sum(check[0] == group for check in checks) for group in GROUPS}
    results = []
    with tempfile.TemporaryDirectory(prefix="agent-benchmark-") as temporary:
        broken = None
        prepared = Path(temporary, "project")

        shutil.copytree(project, prepared)
        try:
            engine.prepare(prepared)
        except GameError as error:
            broken = str(error)
        for number, (group, function) in enumerate(checks):
            if only and function.__name__ not in only:
                continue
            message, game = broken, None
            if not broken:
                scratch = Path(temporary, str(number))
                scratch.mkdir()
                try:
                    game = Game(engine, module.task, prepared, scratch, picture=group == "picture")
                    function(game)
                except (CheckFailed, GameError) as error:
                    message = str(error)
                except (TypeError, KeyError, AttributeError, ValueError) as error:
                    # A state of the wrong kind, such as text for a number, stops the arithmetic of a check.
                    message = f"{type(error).__name__}: {error}; state {getattr(game, 'state', None)}"
                finally:
                    if game:
                        game.close()
            results.append({"name": function.__name__, "group": group, "points": GROUPS[group] / sizes[group], "passed": message is None, "message": message})
    score = sum(result["points"] for result in results if result["passed"])
    return {"task": name, "engine": engine.name, "engineVersion": engine.version(), "picture": picture, "score": round(score, 1),
            "solved": all(result["passed"] for result in results), "checks": results}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--engine", choices=ENGINES, required=True)
    parser.add_argument("--engine-path", required=True)
    parser.add_argument("--task", choices=TASKS, required=True)
    parser.add_argument("--project", type=Path, required=True)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--no-picture", action="store_true")
    parser.add_argument("--picture", type=Path, help="keep the rendered frame here")
    parser.add_argument("--check", action="append", help="run only this check (repeatable)")
    options = parser.parse_args()
    if not options.project.is_dir():
        print(f"evaluate.py: no folder {options.project}", file=sys.stderr)
        return 2
    result = evaluate(ENGINES[options.engine](options.engine_path), options.task, options.project, not options.no_picture, options.picture, options.check)
    for check in result["checks"]:
        print(f"{'pass' if check['passed'] else 'FAIL'}  {check['group']:<9} {check['name']}{'' if check['passed'] else ': ' + check['message']}")
    print(f"{result['engine']} {result['task']}: {result['score']} points{', solved' if result['solved'] else ''}")
    if options.output:
        options.output.write_text(json.dumps(result, indent=1) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())

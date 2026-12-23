"""What the checks of every task are written with: a game to press keys in, and the list of checks."""

import math
import shutil
from pathlib import Path

from engines import GameError

FRAMES_PER_SECOND = 60

# RULES.md: an object that leaves the game may stay for 0.25 seconds. One frame more for rounding.
REMOVAL_FRAMES = 16

# Points of each group, shared equally by its checks. "picture" needs a GPU.
GROUPS = {"start": 10, "rules": 40, "lifecycle": 20, "journey": 20, "picture": 10}


class CheckFailed(Exception):
    pass


def expect(condition, message):
    if not condition:
        raise CheckFailed(message)


class Task:
    def __init__(self, name, objects, state):
        self.name = name
        self.objects = objects
        self.state = state
        self.checks = []

    def check(self, group):
        """Registers a check. Each one gets a new game with no saved data, so one failure does not cause the next."""

        def register(function):
            self.checks.append((group, function))
            return function

        return register


class Game:
    def __init__(self, engine, task, project, scratch, picture=False):
        self.engine, self.task, self.project, self.scratch, self.picture = engine, task, project, Path(scratch), picture
        self.saves = self.scratch / "saves"
        self.saves.mkdir()
        self.process = None
        self.launches = 0
        try:
            self.launch()
        except BaseException:
            # The caller has no game to close.
            self.close()
            raise

    def launch(self):
        """Starts the game, ending the one that runs without warning. Every launch gets a new copy of the project, so
        only data saved in the player's folder lives on."""
        self.close()
        self.launches += 1
        copy = self.scratch / f"project{self.launches}"
        shutil.copytree(self.project, copy)
        self.held = set()
        self.process = self.engine.start(copy, self.saves, [name.rstrip("*") for name in self.task.objects], self.picture)
        self.step(1)

    def close(self):
        if self.process:
            self.process.child.kill()
            self.process = None

    def step(self, frames=1, hold=None):
        """Advances the game. `hold` is the full set of keys down meanwhile; without it the keys stay as they are."""
        wanted = self.held if hold is None else set(hold)
        reply = self.process.step(frames, sorted(wanted - self.held), sorted(self.held - wanted))
        self.held = wanted
        self.state = reply["state"]
        self.objects = reply["objects"]
        return self.state

    def seconds(self, seconds, hold=None):
        return self.step(round(seconds * FRAMES_PER_SECOND), hold)

    def press(self, *keys, settle=2):
        for key in keys:
            self.step(2, [key])
            self.step(settle, [])
        return self.state

    def wait(self, condition, seconds, what, hold=None, frames=1):
        """Steps until condition() holds and returns the seconds it took."""
        limit = round(seconds * FRAMES_PER_SECOND)
        for passed in range(0, limit + 1, frames):
            if condition():
                return passed / FRAMES_PER_SECOND
            self.step(frames, hold)
        raise CheckFailed(f"{what} did not happen within {seconds} seconds; state {self.state}")

    def all(self, name):
        """Positions of the objects of a listed name, as (x, height, north)."""
        prefix = name.rstrip("*")
        return [tuple(entry[1:]) for entry in self.objects if (entry[0].startswith(prefix) if name.endswith("*") else entry[0] == prefix)]

    def one(self, name):
        found = self.all(name)
        expect(len(found) == 1, f"there should be one {name}, not {len(found)}")
        return found[0]

    def expect_count(self, name, wanted, message):
        """How many there are, once objects that left the game have had their 0.25 seconds to go. `wanted` may be a function,
        for a number that can change meanwhile."""
        number = wanted if callable(wanted) else lambda: wanted
        for _ in range(REMOVAL_FRAMES):
            if len(self.all(name)) == number():
                return
            self.step(1)
        expect(len(self.all(name)) == number(), f"{message} ({len(self.all(name))} {name}, not {number()})")

    def ground(self, name):
        x, _, north = self.one(name)
        return x, north

    def expect_state(self, **values):
        for key, value in values.items():
            expect(key in self.state, f"the state has no {key}")
            found = self.state[key]
            same = found is value if isinstance(value, bool) else found == value and not isinstance(found, bool)
            expect(same, f"{key} should be {value!r}, not {found!r}")

    def expect_near(self, name, place, tolerance=0.15):
        found = self.ground(name)
        expect(math.dist(found, place) <= tolerance, f"{name} should be at {place}, not at ({found[0]:.2f}, {found[1]:.2f})")

    def expect_number(self, what, found, wanted, tolerance):
        expect(isinstance(found, (int, float)) and not isinstance(found, bool), f"{what} should be a number, not {found!r}")
        expect(abs(found - wanted) <= tolerance, f"{what} should be {wanted:.2f} (within {tolerance:.2f}), not {found:.2f}")

    def expect_no_errors(self):
        errors = self.process.get_errors()
        expect(not errors, f"the engine logged errors: {errors[:3]}")

    def walk(self, place, speed, tolerance=0.12, seconds=8, stop=lambda: False):
        """Walks in a straight line east-west and north-south at once. Returns whether it arrived."""
        for _ in range(round(seconds * FRAMES_PER_SECOND)):
            x, north = self.ground("Player")
            east, up = place[0] - x, place[1] - north
            keys = []
            if abs(east) > tolerance:
                keys.append("Right" if east > 0 else "Left")
            if abs(up) > tolerance:
                keys.append("Up" if up > 0 else "Down")
            if not keys or stop():
                self.step(1, [])
                return not keys
            self.step(1, keys)
        return False


__all__ = ["CheckFailed", "FRAMES_PER_SECOND", "GROUPS", "REMOVAL_FRAMES", "Game", "GameError", "Task", "expect"]

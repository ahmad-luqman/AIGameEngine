"""One adapter per engine: starts a project, presses keys, advances exact 1/60 s frames and reads the published state and
the world positions of the listed objects. Checks see only `Process.request`, so every engine is judged by the same code.

Positions are returned as [name, x, height, north]; an adapter turns the engine's axes into these."""

import contextlib
import json
import os
import queue
import re
import shutil
import subprocess
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# A game stuck in a loop must fail its check, not hold up the evaluation.
REPLY_SECONDS = 60


class GameError(Exception):
    """The game cannot go on: it did not start, stopped answering or ended."""


class LineProcess:
    """A child process answering lines on stdout. Its stderr is kept for errors."""

    def __init__(self, command, environment, cwd=None):
        self.process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                        text=True, encoding="utf-8", errors="replace", env=environment, cwd=cwd)
        self.lines = queue.Queue()
        self.stderr = []
        self.readers = [threading.Thread(target=self._read_output, daemon=True), threading.Thread(target=self._read_errors, daemon=True)]
        for reader in self.readers:
            reader.start()

    def _read_output(self):
        for line in self.process.stdout:
            self.lines.put(line)
        self.lines.put(None)

    def _read_errors(self):
        for line in self.process.stderr:
            self.stderr.append(line.rstrip("\n"))

    def send(self, value):
        try:
            self.process.stdin.write(json.dumps(value) + "\n")
            self.process.stdin.flush()
        except OSError as error:
            raise GameError(f"the game ended: {self.last_errors()}") from error

    def receive(self, prefix="", seconds=REPLY_SECONDS):
        # One deadline for the whole answer: a stuck game may go on printing lines of its own.
        deadline = time.monotonic() + seconds
        while True:
            try:
                line = self.lines.get(timeout=max(deadline - time.monotonic(), 0))
            except queue.Empty:
                raise GameError(f"the game did not answer for {seconds} seconds") from None
            if time.monotonic() > deadline:
                raise GameError(f"the game did not answer for {seconds} seconds")
            if line is None:
                raise GameError(f"the game ended: {self.last_errors()}")
            if line.startswith(prefix):
                return json.loads(line[len(prefix):])

    @contextlib.contextmanager
    def killed_on_error(self):
        """For starting up: nobody else knows the process yet, so a failure here must end it."""
        try:
            yield
        except BaseException:
            self.kill()
            raise

    def last_errors(self):
        return " | ".join(self.stderr[-5:]) or "no message"

    def kill(self):
        """Ends the game as a crash or a power cut would, so only what it saved remains."""
        self.process.kill()
        self.process.wait()
        for reader in self.readers:
            reader.join(timeout=5)
        for stream in (self.process.stdin, self.process.stdout, self.process.stderr):
            try:
                stream.close()
            except OSError:
                pass


class SueviteProcess:
    # Encodes only what a state may hold; anything else becomes text, so a check can say what it found.
    READ = """
local function text(value) return '"' .. tostring(value):gsub('[%c"\\\\]', '?') .. '"' end
local function number(value) return value == value and math.abs(value) ~= math.huge and string.format('%.9g', value) or text(value) end
local state, objects, prefixes = {}, {}, {PREFIXES}
for key, value in pairs(type(GameState) == 'table' and GameState or {}) do
  local kind = type(value)
  state[#state + 1] = text(key) .. ':' .. (kind == 'number' and number(value) or kind == 'boolean' and tostring(value) or text(value))
end
for _, entity in ipairs(Scene.GetEntitiesWith('Transform')) do
  local name = entity.Name
  for _, prefix in ipairs(prefixes) do
    if name:sub(1, #prefix) == prefix then
      local p = entity.WorldPosition
      objects[#objects + 1] = '[' .. text(name) .. ',' .. number(p.x) .. ',' .. number(p.y) .. ',' .. number(-p.z) .. ']'
      break
    end
  end
end
return '{"state":{' .. table.concat(state, ',') .. '},"objects":[' .. table.concat(objects, ',') .. ']}'
"""

    def __init__(self, engine, project, saves, prefixes, picture):
        self.errors = []
        self.read_code = self.READ.replace("PREFIXES", ",".join(f"'{prefix}'" for prefix in prefixes))
        # The start scene is what running the game opens, so the evaluator opens that one too.
        files = sorted(project.glob("*.bproject"))
        if not files:
            raise GameError("the folder holds no .bproject file")
        try:
            config = json.loads(files[0].read_text(encoding="utf-8"))
        except ValueError as error:
            raise GameError(f"{files[0].name} is damaged: {error}") from error
        start = config.get("StartScene")
        start = start.get("Path") if isinstance(start, dict) else start
        if not start:
            raise GameError("the project has no start scene")
        self.child = LineProcess([str(engine.cli), "--project", str(project), "--scene", start, "--no-save", "serve"],
                                 dict(os.environ, SUEVITE_USER_DATA_DIR=str(saves)), cwd=project)
        with self.child.killed_on_error():
            self.command("play.start")

    def command(self, name, **parameters):
        self.child.send({"command": name, "params": parameters})
        reply = self.child.receive()
        if not reply.get("ok"):
            raise GameError(f"{name}: {reply.get('error')}")
        return reply.get("result")

    def step(self, frames, down, up):
        for key in down:
            self.command("input.key", key=key, down=True)
        for key in up:
            self.command("input.key", key=key, down=False)
        stepped = self.command("play.step", frames=frames)
        self.errors += [json.dumps(error) for error in stepped["scriptErrors"]]
        return json.loads(self.command("lua.exec", code=self.read_code)["result"])

    def screenshot(self, path):
        self.command("render.screenshot", path=str(path), width=640, height=360)

    def get_errors(self):
        logged = self.command("log.get", errorsOnly=True)["messages"]
        return self.errors + [str(message.get("message", message)) for message in logged]


class Suevite:
    name = "Suevite"

    def __init__(self, path):
        self.root = Path(path).resolve()
        self.cli = next((candidate for candidate in (self.root, self.root / "bin/suevite", self.root / "suevite", self.root / "bin/suevite.exe", self.root / "suevite.exe")
                         if candidate.is_file()), None)
        if not self.cli:
            raise SystemExit(f"no suevite CLI at {path}")

    def version(self):
        text = (self.root / "CHANGELOG.md").read_text(encoding="utf-8") if (self.root / "CHANGELOG.md").is_file() else ""
        found = re.search(r"^## .*$", text, re.MULTILINE)
        return f"Suevite {found.group(0)[3:] if found else self.cli}"

    def create_starter(self, project):
        with tempfile.TemporaryDirectory() as saves:
            result = subprocess.run([str(self.cli), "project.create", json.dumps({"path": str(project), "name": "Game", "template": "basic"})],
                                    capture_output=True, text=True, timeout=120, env=dict(os.environ, SUEVITE_USER_DATA_DIR=saves))
        if result.returncode:
            raise SystemExit(f"project.create: {result.stdout}{result.stderr}")

    def install(self, folder):
        """Gives an agent the engine as its download has it. Returns the MCP servers the engine brings along."""
        if not (self.root / "bin").is_dir() or not (self.root / "Docs").is_dir():
            raise SystemExit(f"{self.root} is no unpacked download of Suevite (scripts/package_release.py makes one)")
        shutil.copytree(self.root, folder, symlinks=True)
        return {"suevite": {"command": str(folder / "bin/suevite"), "args": ["--project", str(folder.parent / "game"), "mcp"],
                            "env": {"SUEVITE_USER_DATA_DIR": str(folder.parent / "saves")}}}

    def prepare(self, project):
        """Nothing to import: the engine reads the source files."""

    def start(self, project, saves, prefixes, picture):
        return SueviteProcess(self, project, saves, prefixes, picture)


class GodotProcess:
    MARK = "@bench "

    def __init__(self, engine, project, saves, prefixes, picture):
        # The dummy display server cannot draw. Input and stepping are the same with a window.
        display = [] if picture else ["--headless"]
        # Godot keeps user:// below HOME and has no option for another place.
        environment = dict(os.environ, HOME=str(saves), APPDATA=str(saves), XDG_DATA_HOME=str(saves))
        self.child = LineProcess([str(engine.binary), *display, "--fixed-fps", "60", "--disable-vsync", "--resolution", "640x360",
                                  "--path", str(project), "--script", str(ROOT / "Engines/Godot/driver.gd"), "--", json.dumps(prefixes)], environment)
        with self.child.killed_on_error():
            self.child.receive(self.MARK)

    def step(self, frames, down, up):
        self.child.send({"frames": frames, "down": down, "up": up})
        return self.child.receive(self.MARK)

    def screenshot(self, path):
        self.child.send({"screenshot": str(path)})
        reply = self.child.receive(self.MARK)
        if reply["error"]:
            raise GameError(f"screenshot: error {reply['error']}")

    def get_errors(self):
        return [line for line in self.child.stderr if re.match(r"\s*(SCRIPT |USER )?ERROR:", line)]


class Godot:
    name = "Godot"

    def __init__(self, path):
        self.root = Path(path).resolve()
        inside = self.root / "Godot.app/Contents/MacOS/Godot"
        self.binary = self.root if self.root.is_file() else inside
        if not self.binary.is_file():
            raise SystemExit(f"no Godot at {path}")

    def version(self):
        return "Godot " + subprocess.run([str(self.binary), "--version"], capture_output=True, text=True, timeout=60).stdout.strip()

    def create_starter(self, project):
        shutil.copytree(ROOT / "Engines/Godot/Starter", project)

    def install(self, folder):
        """Gives an agent the engine and its class reference, which the engine itself writes. Godot brings no MCP server."""
        shutil.copytree(self.root / "Godot.app", folder / "Godot.app", symlinks=True)
        (folder / "Docs").mkdir()
        saves = folder.parent / "saves"
        saves.mkdir()
        with tempfile.TemporaryDirectory() as written:
            subprocess.run([str(self.binary), "--headless", "--doctool", written], capture_output=True, timeout=300, check=True,
                           env=dict(os.environ, HOME=str(saves)))
            for page in Path(written).rglob("*.xml"):
                shutil.copy(page, folder / "Docs" / page.name)
        # user:// is below HOME, which must stay the user's own for the agent's sign-in.
        start = folder / "godot"
        start.write_text(f'#!/bin/sh\nHOME="{saves}" exec "{folder}/Godot.app/Contents/MacOS/Godot" "$@"\n', encoding="utf-8")
        start.chmod(0o755)
        return {}

    def prepare(self, project):
        """Imports assets and registers class names, which opening the project in the editor would have done."""
        with tempfile.TemporaryDirectory() as home:
            result = subprocess.run([str(self.binary), "--headless", "--path", str(project), "--import"], capture_output=True, text=True,
                                    timeout=300, env=dict(os.environ, HOME=home, APPDATA=home, XDG_DATA_HOME=home))
        if result.returncode:
            raise GameError(f"the project does not import: {result.stderr[-1000:]}")

    def start(self, project, saves, prefixes, picture):
        return GodotProcess(self, project, saves, prefixes, picture)


ENGINES = {"suevite": Suevite, "godot": Godot}

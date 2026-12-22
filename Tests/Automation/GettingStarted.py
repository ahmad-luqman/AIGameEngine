#!/usr/bin/env python3
"""Follows Docs/GettingStarted.md: runs its commands in order, puts its Lua into the starter game, and plays the result.
Argument: the suevite CLI."""

import json
import os
import re
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def require(condition, message):
    if not condition:
        sys.exit(f"GettingStarted: {message}")


def blocks(text, language):
    return re.findall(rf"^```{language}\n(.*?)^```$", text, re.M | re.S)


def functions(source):
    """The top-level Lua functions of source by name; each ends with an unindented 'end'."""
    return {match.group(1): match.group(0) for match in re.finditer(r"^function ([\w.:]+)\(.*?^end$", source, re.M | re.S)}


def main():
    cli = str(Path(sys.argv[1]).resolve())
    text = (ROOT / "Docs" / "GettingStarted.md").read_text(encoding="utf-8")
    commands = [shlex.split(line) for block in blocks(text, "bash") for line in block.splitlines()]
    require(len(commands) == 5 and all(command[0] == "suevite" for command in commands), f"cannot read the commands: {commands}")
    # Windows can keep a program that just ran open for a moment (a virus scanner): that must not fail the test.
    with tempfile.TemporaryDirectory(prefix="Suevite Tutorial ", ignore_cleanup_errors=True) as temp:
        env = dict(os.environ, SUEVITE_USER_DATA_DIR=str(Path(temp, "User Data")))

        if sys.platform == "darwin":
            # Export bundles the Vulkan loader and MoltenVK; headless runs never load them, so stand-ins do.
            sdk = Path(temp, "Vulkan SDK", "lib")
            sdk.mkdir(parents=True)
            for name in ("libvulkan.1.dylib", "libMoltenVK.dylib"):
                (sdk / name).write_text("stand-in")
            env["VULKAN_SDK"] = str(sdk.parent)

        def run(*arguments):
            result = subprocess.run([cli, *arguments], capture_output=True, text=True, encoding="utf-8", timeout=240, env=env, cwd=temp)
            require(result.returncode == 0, f"{arguments}: {result.stdout}{result.stderr}")
            return result.stdout

        for command in commands:
            output = run(*command[1:])
            require("project.validate" not in command or '"valid": true' in output, f"the project is not valid: {output}")
        require(any(Path(temp, "Dist", "MyGame").iterdir()), "nothing was exported")

        # The scripts of the editor half, in the game with the sixth coin.
        game = Path(temp, "MyGame", "Assets", "Scripts", "Game.lua")
        source = game.read_text(encoding="utf-8")
        replaced = [(name, function) for block in blocks(text, "lua") for name, function in functions(block).items()]
        require(replaced, "the guide has no Lua function")
        for name, function in replaced:
            old = functions(source).get(name)
            require(old, f"Game.lua has no function {name} to replace")
            source = source.replace(old, function)
        game.write_text(source, encoding="utf-8", newline="\n")

        def message(expected):
            return {"command": "assert.component", "params": {"entity": "MessageText", "component": "UIText", "fields": {"Text": expected}}}

        def step(frames):
            return {"command": "play.step", "params": {"frames": frames, "assertNoErrors": True}}

        take = {"command": "lua.exec", "params": {"code": "Scene.FindEntityByName('Player').WorldPosition = Scene.FindEntityByName('Coin').WorldPosition"}}
        play = [{"command": "scene.open", "params": {"path": "Assets/Scenes/Main.bscene"}}, {"command": "play.start"}, step(30),
                {"command": "assert.entity_exists", "params": {"entity": "Coin", "count": 6}}, take, step(5), message("Nice!"), step(70), message("")]
        play += [take, step(5)] * 5 + [step(70), message("You win! Press R to play again")]
        batch = Path(temp, "play.json")
        batch.write_text(json.dumps(play), encoding="utf-8")
        run("--project", "MyGame", "batch", str(batch))
    print(f"GettingStarted: {len(commands)} commands and {len(replaced)} Lua function work as written")


if __name__ == "__main__":
    main()

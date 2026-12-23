"""The CLI renders like the runtime: screenshots with game UI, comparisons, statistics and debug views, without a window."""
import argparse
import base64
import json
import os
from pathlib import Path
import subprocess
import tempfile


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def cli(path, *arguments, requests=None, fails=False):
    command = [path, *map(str, arguments)]
    result = subprocess.run(command, input=None if requests is None else json.dumps(requests), capture_output=True, text=True, encoding="utf-8", timeout=120)
    require((result.returncode != 0) == fails, f"{command} exited {result.returncode}:\n{result.stdout}\n{result.stderr}")
    return json.loads(result.stdout), result.stderr


SCRIPT = """
local Hud = {}
function Hud:OnUpdate(dt)
    UI.Rect(40, 40, 400, 120, { Color = Vec4(1, 0, 0, 1) })
    UI.Text("Score 42", 60, 60, { Size = 48 })
end
return Hud
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("cli", "runtime", "font", "output"):
        parser.add_argument("--" + name, required=True)
    args = parser.parse_args()
    output = Path(args.output).resolve()
    output.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as temp:
        os.environ["SUEVITE_USER_DATA_DIR"] = str(Path(temp, "user"))
        project = Path(temp, "Game")
        cli(args.cli, "project.create", json.dumps({"path": str(project), "name": "Game", "template": "basic"}))
        Path(project, "Assets", "Hud.lua").write_text(SCRIPT, encoding="utf-8")
        Path(project, "Assets", "Hud.ttf").write_bytes(Path(args.font).read_bytes())
        scene = cli(args.cli, "--project", project, "project.info")[0]["result"]["startScene"]
        opened = ("--project", project, "--scene", scene)

        # The scene the runtime plays too. The label uses a project font.
        cli(args.cli, *opened, "batch", "-", requests=[
            {"command": "entity.create", "params": {"name": "Hud", "components": {"Script": {"Script": "Assets/Hud.lua"}}}},
            {"command": "entity.create", "params": {"name": "Label", "components": {
                "UIRect": {"AnchorMin": [0, 1], "AnchorMax": [0, 1], "Pivot": [0, 1], "Position": [40, -40], "Size": [600, 80]},
                "UIText": {"Text": "Label in Karla", "Font": "Assets/Hud.ttf", "FontSize": 64}}}},
        ])

        shots = {name: str(output / f"{name}.png") for name in ("edit", "play", "again", "normals", "runtime")}
        size = {"width": 640, "height": 360}
        shot = lambda name: {"command": "render.screenshot", "params": {"path": shots[name], **size}}
        steps = {"command": "play.step", "params": {"frames": 10}}
        measure = {"command": "lua.exec", "params": {"code": "UI.MeasureText('Label in Karla', { Size = 64, Font = 'Assets/Hud.ttf' }).x"}}
        responses, log = cli(args.cli, *opened, "--no-save", "--verbose", "batch", "-", requests=[
            shot("edit"), {"command": "play.start"}, measure, steps, shot("play"), measure,
            {"command": "render.compare", "params": {"reference": shots["play"], "output": shots["again"], "assertMatch": True, "maxPercent": 0, **size}},
            {"command": "render.stats"}, {"command": "render.debug_view", "params": {"view": "Normals"}}, shot("normals"),
            steps, {"command": "scene.hash"}, {"command": "render.stats"},
        ])
        results = [response["result"] for response in responses]
        require(results[2] == results[5], f"a screenshot changed how text is measured: {results[2]}, then {results[5]}")
        require(results[6]["similarity"] == 1, f"two renders of the same frame differ: {results[6]}")
        stats = results[7]
        require(stats["drawCalls"] > 0, f"no draws were counted: {stats}")
        # None (no validation layer) fails too: it would check nothing.
        require(results[-1]["validationErrors"] == 0, f"GPU validation: {results[-1]['validationErrors']} errors\n{log}")

        # Rendering only looks: the game goes on exactly as without it.
        blind, _ = cli(args.cli, *opened, "--no-save", "batch", "-", requests=[{"command": "play.start"}, steps, steps, {"command": "scene.hash"}])
        require(blind[-1]["result"]["hash"] == results[-2]["hash"], "rendering changed the simulation")

        # Script UI shows in Play only, and debug views hide the game UI.
        def differ(a, b):
            return cli(args.cli, "image.compare", json.dumps({"actual": shots[a], "reference": shots[b]}))[0]["result"]
        require(not differ("edit", "play")["matches"], "the scripts' UI is missing from the play screenshot")
        require(not differ("normals", "play")["matches"], "the debug view was not rendered")

        # The runtime's own picture of the same frame.
        subprocess.run([args.runtime, "--project", str(project), "--offscreen", "--frames", "10", "--width", "640", "--height", "360",
                        "--screenshot", shots["runtime"], "--require-validation", "--fail-on-script-errors"], check=True, timeout=120)
        same = differ("play", "runtime")
        # Tight enough to notice another font: that alone changes 0.17 percent of the pixels.
        require(same["differingPercent"] < 0.02, f"the CLI's picture differs from the runtime's: {same}")

        # Clear failures, which leave everything else working.
        empty, _ = cli(args.cli, "--project", project, "batch", "-", fails=True, requests=[{"command": "scene.new", "params": {"empty": True}}, shot("edit")])
        require("no primary camera" in empty[1]["error"], f"unexpected error: {empty[1]}")
        blind, _ = cli(args.cli, *opened, "--no-save", "--gpu", "no such gpu", "batch", "-", fails=True, requests=[
            {"command": "render.stats"}, shot("edit"), {"command": "scene.info"}])
        require("nothing has been rendered" in blind[0]["error"], f"unexpected error: {blind[0]}")
        require("needs a GPU" in blind[1]["error"] and blind[2]["ok"], f"unexpected replies without a GPU: {blind}")
        # Over MCP the picture comes back with the reply.
        call = lambda number, arguments: {"jsonrpc": "2.0", "id": number, "method": "tools/call", "params": {"name": "render.screenshot", "arguments": arguments}}
        messages = [
            {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-11-25", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}}},
            {"jsonrpc": "2.0", "method": "notifications/initialized"},
            call(2, {"path": shots["edit"], **size}), call(3, {"path": shots["edit"], **size, "includeImage": False})]
        result = subprocess.run([args.cli, *map(str, opened), "--no-save", "mcp"], input="".join(json.dumps(message) + "\n" for message in messages),
                                capture_output=True, text=True, encoding="utf-8", timeout=120, check=True)
        replies = {reply["id"]: reply["result"] for reply in map(json.loads, result.stdout.splitlines())}
        image = replies[2]["content"][1]
        require(image["type"] == "image" and base64.b64decode(image["data"]) == Path(shots["edit"]).read_bytes(), "MCP did not return the picture")
        require(len(replies[3]["content"]) == 1, "includeImage: false still returned the picture")
    print("CLI rendering passed")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""A new user's first minutes, headless: create a basic and a starter project with the CLI, check that each is valid,
play both, and play the starter game to its end with the test it comes with. Argument: the suevite CLI."""

import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path


def require(condition, message):
    if not condition:
        sys.exit(f"StarterTemplate: {message}")


def main():
    cli = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory(prefix="Suevite Starter ") as temp:
        env = dict(os.environ, SUEVITE_USER_DATA_DIR=str(Path(temp, "User Data")))

        def run(*arguments):
            return subprocess.run([cli, *map(str, arguments)], capture_output=True, text=True, encoding="utf-8", timeout=120, env=env)

        def succeed(what, *arguments):
            result = run(*arguments)
            require(result.returncode == 0, f"{what}: {result.stdout}{result.stderr}")
            return result.stdout

        for template in ("basic", "starter"):
            project = Path(temp, template)
            created = succeed(f"project.create {template}", "project.create", json.dumps({"path": str(project), "name": f"My {template}", "template": template}))
            require('"scene": "Assets/Scenes/Main.bscene"' in created, f"project.create {template}: {created}")
            validated = run("--project", project, "project.validate")
            require('"result"' in validated.stdout, f"project.validate {template}: {validated.stdout}{validated.stderr}")
            report = json.loads(validated.stdout[validated.stdout.find("{"):])["result"]
            require(report["valid"] and report["errors"] == 0 and report["warnings"] == 0, f"the {template} project is not clean: {report}")
            batch = Path(temp, f"{template}.json")
            batch.write_text(json.dumps([{"command": "play.start"}, {"command": "play.step", "params": {"frames": 30, "assertNoErrors": True}}]), encoding="utf-8")
            succeed(f"the {template} project does not play", "--project", project, "batch", batch)

        starter = Path(temp, "starter")
        succeed("play_test.json", "--project", starter, "batch", starter / "play_test.json")
    print("StarterTemplate: the basic and starter projects are valid and play")


if __name__ == "__main__":
    main()

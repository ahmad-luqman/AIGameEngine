"""Builds the reference games: an engine's starter project with References/<Engine>/Shared and the task's folder over it."""

import shutil
import subprocess

from engines import ROOT


def build_reference(engine, task, project):
    folder = ROOT / "References" / engine.name
    if not (folder / task).is_dir():
        raise SystemExit(f"no {engine.name} reference for {task}")
    engine.create_starter(project)
    for layer in (folder / "Shared", folder / task):
        shutil.copytree(layer, project, dirs_exist_ok=True)
    batch = project / "build.json"
    if batch.is_file():
        result = subprocess.run([str(engine.cli), "--project", str(project), "batch", str(batch)], capture_output=True, text=True, timeout=120)
        if result.returncode:
            raise SystemExit(f"{batch}: {result.stdout}{result.stderr}")
        batch.unlink()

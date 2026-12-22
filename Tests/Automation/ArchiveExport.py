"""Exports the feature test project as a folder and as an archive and plays both (ctest ArchiveExport).

The feature project covers most asset kinds (scenes, prefabs, a material file, animation graphs, glTF/GLB, PNG/HDR
textures, audio, particles, required Lua modules). Its scenes are saved again in the copy first, which stores their
asset references (and the start scene) by UUID, so the archived game must resolve them from the archive's index. Both
exports run headless for the same frames; their log lines (timestamps stripped, the export path replaced) must match,
each as often, apart from the archive's mount message, so any loader that bypassed the archive (and logged a failed
load while the game still exited) shows up as a difference. Script errors fail either run (--fail-on-script-errors),
so a module that fails to load from both exports alike does not pass unnoticed. The project first gains a Replaced.png
beside its compressed Replaced.ktx2: the archive must report it as omitted and the folder must copy it. A third export
with keepOriginals must omit nothing, and that archive, once broken, must stop the game with exit code 1 and the reason.

Usage: ArchiveExport.py <suevite CLI> <feature test project>
"""
import collections
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

FRAMES = 200


def fail(message):
    print(f"FAIL: {message}")
    sys.exit(1)


def main():
    cli, source = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    # Windows can keep a program that just ran open for a moment (a virus scanner): that must not fail the test.
    with tempfile.TemporaryDirectory(prefix="SueviteArchive-", ignore_cleanup_errors=True) as temp:
        root = Path(temp)
        env = dict(os.environ, SUEVITE_USER_DATA_DIR=str(root / "UserData"))
        if sys.platform == "darwin":
            # Export bundles the Vulkan loader and MoltenVK; headless runs never load them, so stand-ins do.
            sdk = root / "VulkanSDK" / "lib"
            sdk.mkdir(parents=True)
            for name in ("libvulkan.1.dylib", "libMoltenVK.dylib"):
                (sdk / name).write_text("stand-in")
            env["VULKAN_SDK"] = str(sdk.parent)
        project = root / "FeatureTest"
        # Saved/ holds the FeatureTest batch's replay, which that test may be writing right now (ctest -j).
        shutil.copytree(source, project, ignore=shutil.ignore_patterns("Cache", "Saved", "*.batch.json"))
        # Saving the scenes (and the project) stores their references as UUID/path objects, with .meta files.
        scenes = sorted(str(path.relative_to(project).as_posix()) for path in (project / "Assets" / "Scenes").glob("*.bscene"))
        batch = [step for scene in scenes for step in ({"command": "scene.open", "params": {"path": scene}}, {"command": "scene.save"})]
        # The same for prefabs that nest or inherit, so the archive resolves those links through its index.
        for prefab in ("LampPair", "LampVariant"):
            batch += [{"command": "prefab.open", "params": {"path": f"Assets/Prefabs/{prefab}.bprefab"}}, {"command": "prefab.save"}, {"command": "prefab.close"}]
        batch.append({"command": "project.set", "params": {"startScene": "Assets/Scenes/FeatureTest.bscene"}})
        (root / "Resave.batch.json").write_text(json.dumps(batch))
        resaved = subprocess.run([str(cli), "--project", str(project), "batch", str(root / "Resave.batch.json")], capture_output=True, text=True, timeout=300, env=env)
        if resaved.returncode != 0:
            fail(f"saving the scenes again failed: {resaved.stdout}{resaved.stderr}")
        if '"UUID"' not in (project / "Assets" / "Prefabs" / "LampPair.bprefab").read_text() or '"UUID"' not in (project / "Assets" / "Scenes" / "FeatureTest.bscene").read_text() or '"UUID"' not in (project / "Project.bproject").read_text():
            fail("the saved scene or project holds no UUID references")

        # A real compressed replacement beside an image nothing mentions: the archive leaves the image out, and the game must
        # not miss it. The folder form still copies every file.
        shutil.copyfile(project / "Assets" / "Textures" / "UIPanel.png", project / "Assets" / "Textures" / "Replaced.png")
        compressed = subprocess.run([str(cli), "--project", str(project), "asset.compress_texture", json.dumps({"path": "Assets/Textures/Replaced.png", "output": "Assets/Textures/Replaced.ktx2"})], capture_output=True, text=True, timeout=300, env=env)
        if compressed.returncode != 0:
            fail(f"compressing the replacement failed: {compressed.stdout}{compressed.stderr}")
        replaced = "Assets/Textures/Replaced.png"

        logs = {}
        for form, archive in (("folder", False), ("archive", True)):
            output = root / form
            run = subprocess.run([str(cli), "--project", str(project), "--no-save", "project.export", json.dumps({"output": str(output), "archive": archive})], capture_output=True, text=True, timeout=300, env=env)
            start = run.stdout.find("{")
            response = json.loads(run.stdout[start:]) if start >= 0 else {}
            if not response.get("ok"):
                fail(f"{form} export: {run.stdout}{run.stderr}")
            if archive != (output / "Assets.bpak").is_file() or archive == (output / "Assets").is_dir():
                fail(f"{form} export has the wrong layout: {sorted(p.name for p in output.iterdir())}")
            if archive and response["result"]["archive"]["omitted"] != [replaced]:
                fail(f"the archive left out {response['result']['archive']['omitted']}, not {replaced}")
            if not archive and not (output / replaced).is_file():
                fail(f"the folder export lacks {replaced}")
            game = subprocess.run([response["result"]["executable"], "--headless", "--frames", str(FRAMES), "--fail-on-script-errors"], capture_output=True, text=True, errors="replace", timeout=300, env=env, cwd=output)
            if game.returncode != 0:
                fail(f"the {form} export exited with {game.returncode}: {game.stdout}{game.stderr}")
            lines = []
            for line in (game.stdout + game.stderr).splitlines():
                line = re.sub(r"^\[\d\d:\d\d:\d\d\] ", "", line).replace(str(output), "<export>")
                if "reading assets from" in line:
                    continue
                lines.append(line)
            logs[form] = collections.Counter(lines)

        only_archive = sorted((logs["archive"] - logs["folder"]).elements())
        only_folder = sorted((logs["folder"] - logs["archive"]).elements())
        if only_archive or only_folder:
            fail("the exports' logs differ:\n  only archived:\n    " + "\n    ".join(only_archive) + "\n  only folder:\n    " + "\n    ".join(only_folder))
        kept = root / "kept"
        run = subprocess.run([str(cli), "--project", str(project), "--no-save", "project.export", json.dumps({"output": str(kept), "archive": True, "keepOriginals": True})], capture_output=True, text=True, timeout=300, env=env)
        start = run.stdout.find("{")
        response = json.loads(run.stdout[start:]) if start >= 0 else {}
        if not response.get("ok") or response["result"]["archive"]["omitted"]:
            fail(f"keepOriginals still left files out: {run.stdout}{run.stderr}")
        # An archive that does not open stops the game with the reason; automated runs never wait on a dialog for it.
        (kept / "Assets.bpak").write_bytes(b"not an archive at all, but long enough for its header to be read")
        broken = subprocess.run([response["result"]["executable"], "--headless", "--frames", "1"], capture_output=True, text=True, errors="replace", timeout=60, env=env, cwd=kept)
        if broken.returncode != 1 or "not a .bpak archive" not in broken.stdout + broken.stderr:
            fail(f"a broken archive: exit code {broken.returncode}: {broken.stdout}{broken.stderr}")
        print(f"ArchiveExport: both exports logged the same {sum(logs['folder'].values())} lines over {FRAMES} frames")


if __name__ == "__main__":
    main()

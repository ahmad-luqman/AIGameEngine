"""The first launch, with no project and no saved layout: the Open Project prompt (and its New Project button) must stay up."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time


def check_first_launch(editor, require, output):
    with tempfile.TemporaryDirectory(prefix="SueviteFirstLaunch-", ignore_cleanup_errors=True) as temp:
        env = dict(os.environ, SUEVITE_USER_DATA_DIR=str(Path(temp, "UserData")))
        with Path(output, "first-launch.log").open("w") as log:
            process = subprocess.Popen([editor, "--no-server"], cwd=temp, stdout=log, stderr=log, env=env)
            try:
                # ImGui saves the layout a few seconds after it changes. A prompt closed in its first frame, as the default
                # layout's windows took focus, is saved at the size of an empty window.
                size = None
                deadline = time.monotonic() + 60
                while size is None and time.monotonic() < deadline:
                    require(process.poll() is None, "Editor exited during its first launch")
                    time.sleep(0.25)
                    for layout in Path(temp).rglob("imgui.ini"):
                        size = re.search(r"\[Window\]\[Open Project\]\nPos=\S+\nSize=(\d+),(\d+)", layout.read_text(encoding="utf-8"))
                require(size is not None, "the first launch saved no Open Project prompt")
                width, height = map(int, size.groups())
                require(width > 300 and height > 60, f"the Open Project prompt closed on the first launch ({width}x{height})")
            finally:
                process.terminate()
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=10)

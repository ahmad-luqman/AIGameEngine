"""The toolbar's Simulate and Pause, View > Debug View and the content browser's cache clearing, through their commands."""
import time
from pathlib import Path


def check_play_controls(call, require, output, project):
    call("scene.new", {"empty": True})
    camera = call("entity.create", {"name": "Camera"})["id"]
    call("component.set", {"entity": camera, "component": "Transform", "data": {"Translation": [0, 0, 5]}})
    call("component.set", {"entity": camera, "component": "Camera", "data": {"Primary": True}})
    cube = call("entity.create", {"name": "Cube"})["id"]
    call("component.set", {"entity": cube, "component": "Mesh", "data": {"Mesh": "builtin://Cube"}})

    def frame():
        return call("play.step", {"frames": 1})["frame"]

    # Paused, the editor's own frames leave the game alone; play.step runs exactly what it is told.
    call("play.start", {"simulate": True})
    require(call("editor.game_view")["mode"] == "Simulate", "play.start did not simulate")
    call("play.pause")
    first = frame()
    time.sleep(0.5)
    require(frame() == first + 1, "a paused game ran frames of its own")
    call("play.resume")
    time.sleep(0.5)
    require(frame() > first + 3, "play.resume did not continue the game")
    call("play.stop")

    lit, normals, again = (str(Path(output, f"debug-view-{name}.png")) for name in ("lit", "normals", "again"))
    size = {"width": 320, "height": 180}
    call("render.screenshot", {"path": lit, **size})
    call("render.debug_view", {"view": "Normals"})
    call("render.screenshot", {"path": normals, **size})
    require(not call("image.compare", {"actual": normals, "reference": lit})["matches"], "the debug view did not change the capture")
    require(call("render.debug_view", {"view": "None"}) == {"view": "None"}, "the debug view did not reset")
    call("render.screenshot", {"path": again, **size})
    call("image.compare", {"actual": again, "reference": lit, "assertMatch": True})

    cache = Path(project, "Cache", "Thumbnails")

    def previews():
        found = {}
        for path in cache.rglob("*.png"):
            try:
                status = path.stat()
            except FileNotFoundError:
                continue
            found[path] = (status.st_ino, status.st_mtime_ns)
        return found

    # The old files must go; the editor makes new ones for what the content browser shows, perhaps before this looks again.
    before = previews()
    require(before, "no cached previews to clear")
    call("editor.clear_thumbnails")
    deadline = time.monotonic() + 15
    while before.items() & previews().items():
        require(time.monotonic() < deadline, "editor.clear_thumbnails left cached previews")
        time.sleep(0.05)

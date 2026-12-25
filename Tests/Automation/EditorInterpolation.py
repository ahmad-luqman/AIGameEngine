"""The editor's helpers stand where interpolated physics shows an entity, not where the simulation has it."""
from pathlib import Path

from LocalShadows import read_png


def changed_columns(first, second):
    """The first and last pixel column in which two screenshots differ."""
    width, _, before = read_png(first)
    _, _, after = read_png(second)
    columns = [index % width for index, (a, b) in enumerate(zip(before, after)) if a != b]
    return (min(columns), max(columns)) if columns else None


def check_interpolation(call, require, output):
    before = call("project.info")
    call("project.set", {"interpolatePhysics": True})
    call("scene.new", {"empty": True})
    call("scene.settings", {"Physics": {"Gravity": [0, 0, 0], "FixedTimestep": 0.1}})
    box = call("entity.create", {"name": "Sliding"})["id"]
    for component, data in [("Mesh", {"Mesh": "builtin://Cube"}), ("RigidBody", {"Type": "Dynamic", "LinearDamping": 0}), ("BoxCollider", {})]:
        call("component.set", {"entity": box, "component": component, "data": data})
    call("editor.camera", {"position": [0, 0, 8], "target": [0, 0, 0]})
    call("editor.viewport", {"grid": False, "colliders": False, "lightGizmos": False, "cameraGizmos": False, "debugLines": False})
    call("play.start")
    call("play.pause")
    call("lua.exec", {"code": "Scene.FindEntityByName('Sliding'):SetLinearVelocity(Vec3(5, 0, 0))"})
    call("play.step", {"frames": 1, "dt": 0.1})

    def shot(name):
        path = Path(output, f"interpolation-{name}.png")
        call("editor.screenshot", {"path": str(path), "width": 640, "height": 480})
        return path

    # The frames before the pause leave an unknown part of a step, so look at two moments half a step apart: in one of them
    # at least, the shown pose is half a step (0.25 m) or more behind the simulated one.
    for moment in range(2):
        call("play.step", {"frames": 1, "dt": 0.05})
        plain = shot(f"plain-{moment}")
        call("editor.viewport", {"colliders": True})
        outlined = shot(f"outlined-{moment}")
        call("editor.viewport", {"colliders": False})
        call("component.set", {"entity": box, "component": "Mesh", "data": {"Mesh": ""}})
        empty = shot(f"empty-{moment}")
        call("component.set", {"entity": box, "component": "Mesh", "data": {"Mesh": "builtin://Cube"}})
        mesh, outline = changed_columns(plain, empty), changed_columns(plain, outlined)
        require(mesh and outline and all(abs(a - b) <= 3 for a, b in zip(mesh, outline)),
                f"The collider outline {outline} is not around the interpolated mesh {mesh}")
    call("play.stop")
    call("project.set", {"interpolatePhysics": before["interpolatePhysics"]})

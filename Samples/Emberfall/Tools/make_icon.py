# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow"]
# ///
"""Renders the game's icon, Assets/Textures/Icon.png: the knight beside the ember, from the ending's scene.

  uv run Tools/make_icon.py <suevite>      (needs a GPU; <suevite> is the CLI, such as ../../build/bin/suevite)

The render differs a little between GPUs, so the icon is committed and made again only to change it."""
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw

PROJECT = Path(__file__).resolve().parent.parent
SIZE = 1024

with tempfile.TemporaryDirectory() as folder:
	shot, batch = Path(folder) / "shot.png", Path(folder) / "batch.json"
	batch.write_text(json.dumps([{"command": command, "params": params} for command, params in (
		("scene.open", {"path": "Assets/Scenes/Ending.bscene"}),
		("component.set", {"entity": "Camera", "component": "Transform", "data": {"Translation": [-0.25, 1.75, 1.75], "Rotation": [-3, 180, 0]}}),
		("component.set", {"entity": "Camera", "component": "Camera", "data": {"FOV": 36}}),
		("component.set", {"entity": "Hero", "component": "Transform", "data": {"Translation": [-0.85, 0, 5.0], "Rotation": [0, 172, 0]}}),
		("component.set", {"entity": "Ember", "component": "Transform", "data": {"Translation": [0.75, -0.2, 5.5]}}),
		("component.set", {"entity": "Sun", "component": "DirectionalLight", "data": {"Intensity": 2.2}}),
		("component.set", {"entity": "Credits", "component": "UIRect", "data": {"Visible": False}}),
		("play.start", {}),
		("play.step", {"frames": 40}),
		("render.screenshot", {"path": str(shot), "width": SIZE, "height": SIZE}),
	)]))
	# The ending puts the finished saved game away: not the one of whoever runs this.
	environment = {**os.environ, "SUEVITE_USER_DATA_DIR": folder}
	subprocess.run([sys.argv[1], "--project", str(PROJECT), "--no-save", "batch", str(batch)], check=True, stdout=subprocess.DEVNULL, env=environment)
	picture = Image.open(shot).convert("RGB")

# A rounded plate with a margin, as desktop icons have, drawn large and scaled down for smooth edges.
margin, radius, rim = 84, 190, 14
mask = Image.new("L", (SIZE * 4, SIZE * 4))
ImageDraw.Draw(mask).rounded_rectangle([margin * 4, margin * 4, (SIZE - margin) * 4, (SIZE - margin) * 4], radius * 4, fill=255)
inner = Image.new("L", mask.size)
ImageDraw.Draw(inner).rounded_rectangle([(margin + rim) * 4, (margin + rim) * 4, (SIZE - margin - rim) * 4, (SIZE - margin - rim) * 4], (radius - rim) * 4, fill=255)
mask, inner = (image.resize((SIZE, SIZE), Image.LANCZOS) for image in (mask, inner))
plate = SIZE - 2 * margin
icon = Image.new("RGB", (SIZE, SIZE), (222, 130, 44))
scene = Image.new("RGB", (SIZE, SIZE))
scene.paste(picture.resize((plate, plate), Image.LANCZOS), (margin, margin))
icon.paste(scene, mask=inner)
icon.putalpha(mask)
icon.resize((512, 512), Image.LANCZOS).save(PROJECT / "Assets/Textures/Icon.png", optimize=True)

#!/usr/bin/env python3
"""Turns the CC0 packs Emberfall is made of into the files under Assets/ (see ../CREDITS.md for where they come from).

Usage: python3 prepare_assets.py <folder holding the unpacked packs>

The packs are not in the repository. This script takes only what the game uses:
- characters keep the clips named below (each file ships 76 to 95), without the rig's control bones' channels;
- every model of a pack shares that pack's one texture as a file, where the originals embed a copy each;
- weapons and props become .glb files next to the rest.
- music is encoded as Opus by ffmpeg, which must be on the PATH, at levels that match each other.
It also computes the one texture that is in no pack: the ripples of the water.
Running it again on the same packs writes the same bytes (the music: with the same ffmpeg)."""

import json
import math
import pathlib
import shutil
import struct
import subprocess
import sys
import zlib

ASSETS = pathlib.Path(__file__).resolve().parent.parent / "Assets"
HERO_CLIPS = """Idle Walking_A Walking_Backwards Running_A Running_Strafe_Left Running_Strafe_Right Jump_Start Jump_Idle Jump_Land
Dodge_Forward Dodge_Backward Dodge_Left Dodge_Right 1H_Melee_Attack_Slice_Diagonal 1H_Melee_Attack_Slice_Horizontal
1H_Melee_Attack_Chop Block Blocking Block_Hit Hit_A Hit_B Death_A Interact Use_Item Cheer""".split()
FOE_CLIPS = """Idle Idle_Combat Walking_D_Skeletons Running_A Running_C Running_Strafe_Left Running_Strafe_Right Walking_Backwards
1H_Melee_Attack_Chop 1H_Melee_Attack_Slice_Horizontal 2H_Melee_Attack_Chop 2H_Melee_Attack_Slice Hit_A Hit_B Block_Hit
Skeletons_Awaken_Floor Skeletons_Inactive_Floor_Pose Skeletons_Awaken_Standing Skeleton_Inactive_Standing_Pose
Spawn_Ground_Skeletons Death_C_Skeletons Taunt""".split()
GUARD_CLIPS = [*FOE_CLIPS, "Blocking"]
ARCHER_CLIPS = [clip for clip in FOE_CLIPS if not clip.startswith(("1H_", "2H_", "Spawn", "Taunt"))] + ["2H_Ranged_Shoot", "2H_Ranged_Aiming"]
MAGE_CLIPS = """Idle_Combat Walking_D_Skeletons Running_A Running_Strafe_Left Running_Strafe_Right Walking_Backwards Hit_A Hit_B
Spellcasting Spellcast_Shoot Spellcast_Raise 2H_Melee_Attack_Slice Sit_Chair_Idle Sit_Chair_StandUp
Skeleton_Inactive_Standing_Pose Death_C_Skeletons""".split()
CHARACTERS = {
	"KayKit-Character-Pack-Adventures-1.0": {"Knight": HERO_CLIPS},
	"KayKit-Character-Pack-Skeletons-1.0": {"Skeleton_Minion": FOE_CLIPS, "Skeleton_Warrior": GUARD_CLIPS, "Skeleton_Rogue": ARCHER_CLIPS, "Skeleton_Mage": MAGE_CLIPS},
}
WEAPONS = {"KayKit-Character-Pack-Skeletons-1.0": ["Skeleton_Blade", "Skeleton_Axe", "Skeleton_Shield_Small_A", "Skeleton_Shield_Large_A", "Skeleton_Crossbow", "Skeleton_Arrow", "Skeleton_Staff"]}
DUNGEON = """wall wall_arched wall_broken wall_cracked wall_corner wall_doorway wall_gated wall_half wall_pillar wall_shelves
wall_endcap wall_window_closed wall_archedwindow_gated floor_tile_large floor_tile_large_rocks floor_tile_small_broken_A
floor_tile_small_weeds_A floor_dirt_large floor_dirt_large_rocky floor_tile_big_grate floor_tile_big_spikes floor_wood_large_dark stairs_narrow torch_mounted torch_lit pillar pillar_decorated column
barrel_large barrel_small barrel_small_stack box_large box_small box_stacked crates_stacked keg rubble_half rubble_large
banner_red banner_patternA_red banner_thin_red banner_shield_red table_long table_long_broken table_long_decorated_A table_medium_broken chair stool
trunk_large_A chest key keyring_hanging sword_shield sword_shield_broken shelf_small_candles candle_lit candle_triple stairs_wide barrier barrier_column
bed_floor shelves bottle_A_brown plate_stack coin_stack_small""".split()
SOUNDS = {
	"RPGsounds_Kenney": """footstep00 footstep01 footstep02 footstep03 knifeSlice knifeSlice2 drawKnife1 metalClick metalLatch metalPot1
metalPot2 metalPot3 chop doorOpen_1 creak1 cloth1 cloth2 handleSmallLeather bookFlip1""".split(),
	"100-CC0-SFX_0": "hit_01 hit_02 slam_01 slam_03 gong_01 key_open_01 wooden_01 bell_01 shot_01 splash_01 splash_02 switch_01 explosion gong_02 bell_03 glass_01".split(),
}
# Name: the downloaded file, and the decibels that bring it to the others' level.
MUSIC = {
	"Title": ("FantasyOrchestralTheme_1.mp3", -2),
	"Dungeon": ("dungeon002_0.ogg", 18),
	"Shrine": ("qubodup-yd-DarkShrineLoop-OpenGameArt.ogg", 3),
	"Cavern": ("dark_cavern_ambient_002.ogg", -6),
	"Boss": ("boss_battle.wav", -9),
}


def read_glb(path):
	data = path.read_bytes()
	length = struct.unpack_from("<I", data, 12)[0]
	return json.loads(data[20:20 + length]), data[28 + length:]


def read_model(path):
	if path.suffix == ".glb":
		return read_glb(path)
	model = json.loads(path.read_text(encoding="utf-8"))
	return model, (path.parent / model["buffers"][0]["uri"]).read_bytes()


def write_model(path, model, binary, texture, clips=None):
	"""Writes a .glb holding only what its nodes and the named clips use, its image a reference to `texture`."""
	if clips is not None:
		found = {clip["name"]: clip for clip in model.get("animations", [])}
		missing = [name for name in clips if name not in found]
		if missing:
			sys.exit(f"{path.name}: the pack has no clip named {', '.join(missing)}")
		model["animations"] = [found[name] for name in clips]
		# The control bones drive the authors' rig, not the skin: no vertex follows them.
		control = {i for i, node in enumerate(model["nodes"]) if "IK" in node["name"] or node["name"].startswith("control-")}
		for clip in model["animations"]:
			clip["channels"] = [channel for channel in clip["channels"] if channel["target"]["node"] not in control]
			used = sorted({channel["sampler"] for channel in clip["channels"]})
			clip["samplers"] = [clip["samplers"][i] for i in used]
			for channel in clip["channels"]:
				channel["sampler"] = used.index(channel["sampler"])
	else:
		model.pop("animations", None)
	if len(model.get("images", [])) != 1:
		sys.exit(f"{path.name}: expected one texture, found {len(model.get('images', []))}")
	model["images"] = [{"uri": texture}]

	# Copy the accessors still referenced, each into a tightly packed view of its own.
	accessors, views, output, moved = [], [], bytearray(), {}
	components = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
	sizes = {5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4}

	def move(index, target=None):
		if index in moved:
			return moved[index]
		accessor = dict(model["accessors"][index])
		if "sparse" in accessor:
			sys.exit(f"{path.name}: sparse accessors are not handled")
		view = model["bufferViews"][accessor["bufferView"]]
		element = components[accessor["type"]] * sizes[accessor["componentType"]]
		stride = view.get("byteStride", element)
		start = view.get("byteOffset", 0) + accessor.pop("byteOffset", 0)
		packed = b"".join(binary[start + i * stride:start + i * stride + element] for i in range(accessor["count"]))
		entry = {"buffer": 0, "byteOffset": len(output), "byteLength": len(packed)}
		if target:
			entry["target"] = target
			if target == 34962 and element % 4:
				sys.exit(f"{path.name}: a vertex attribute of {element} bytes would need padding")
		views.append(entry)
		output.extend(packed + b"\0" * (-len(packed) % 4))
		accessor["bufferView"] = len(views) - 1
		accessors.append(accessor)
		moved[index] = len(accessors) - 1
		return moved[index]

	for mesh in model["meshes"]:
		for primitive in mesh["primitives"]:
			primitive["attributes"] = {name: move(index, 34962) for name, index in primitive["attributes"].items()}
			if "indices" in primitive:
				primitive["indices"] = move(primitive["indices"], 34963)
	for skin in model.get("skins", []):
		skin["inverseBindMatrices"] = move(skin["inverseBindMatrices"])
	for clip in model.get("animations", []):
		for sampler in clip["samplers"]:
			sampler["input"], sampler["output"] = move(sampler["input"]), move(sampler["output"])
	model["accessors"], model["bufferViews"], model["buffers"] = accessors, views, [{"byteLength": len(output)}]

	text = json.dumps(model, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
	text += b" " * (-len(text) % 4)
	path.parent.mkdir(parents=True, exist_ok=True)
	path.write_bytes(struct.pack("<III", 0x46546C67, 2, 28 + len(text) + len(output)) + struct.pack("<II", len(text), 0x4E4F534A) + text + struct.pack("<II", len(output), 0x004E4942) + output)


def find(root, pattern):
	matches = sorted(root.rglob(pattern))
	if not matches:
		sys.exit(f"nothing matches {pattern} under {root}")
	return matches[0]


def write_ripples(path, size=256):
	"""A normal map of crossing waves that repeats without a seam: every wave fits the tile a whole number of times."""
	waves = [(3, 1, 0.9, 0.3), (-2, 3, 0.8, 1.9), (5, -4, 0.45, 4.1), (1, 7, 0.35, 2.2), (-8, 3, 0.25, 5.3), (9, 8, 0.16, 0.8)]
	rows = bytearray()
	for y in range(size):
		rows.append(0)
		for x in range(size):
			dx = dy = 0.0
			for kx, ky, height, phase in waves:
				slope = height * math.cos(2 * math.pi * (kx * x + ky * y) / size + phase)
				dx += slope * kx
				dy += slope * ky
			dx, dy = dx * -0.045, dy * -0.045
			length = math.sqrt(dx * dx + dy * dy + 1)
			rows += bytes(round((c / length * 0.5 + 0.5) * 255) for c in (dx, dy, 1.0))
	chunk = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
	path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


def main():
	if len(sys.argv) != 2:
		sys.exit(__doc__)
	packs = pathlib.Path(sys.argv[1])
	textures = ASSETS / "Textures"
	textures.mkdir(parents=True, exist_ok=True)

	def share_texture(model, binary, name):
		"""Writes the model's embedded or neighbouring texture once, and returns the path models use for it."""
		target = textures / f"{name}.png"
		view = model["bufferViews"][model["images"][0]["bufferView"]]
		start = view.get("byteOffset", 0)
		data = binary[start:start + view["byteLength"]]
		if target.exists() and target.read_bytes() != data and target in written:
			sys.exit(f"{name}: two models of the pack embed different textures")
		target.write_bytes(data)
		written.add(target)
		return f"../../Textures/{name}.png"

	write_ripples(textures / "Ripples.png")
	written = set()
	for pack, characters in CHARACTERS.items():
		for name, clips in characters.items():
			model, binary = read_model(find(packs / pack, f"{name}.glb"))
			texture = share_texture(model, binary, "Knight" if name == "Knight" else "Skeleton")
			write_model(ASSETS / "Models/Characters" / f"{name}.glb", model, binary, texture, clips)
	for pack, weapons in WEAPONS.items():
		for name in weapons:
			model, binary = read_model(find(packs / pack, f"{name}.gltf"))
			write_model(ASSETS / "Models/Weapons" / f"{name}.glb", model, binary, "../../Textures/Skeleton.png")
	for name in DUNGEON:
		folder = packs / "KayKit-Dungeon-Remastered-1.0"
		source = next((path for path in sorted(folder.rglob(f"{name}.g*lb")) if path.name in (f"{name}.glb", f"{name}.gltf.glb")), None)
		if not source:
			sys.exit(f"the dungeon pack has no {name}")
		model, binary = read_model(source)
		write_model(ASSETS / "Models/Dungeon" / f"{name}.glb", model, binary, share_texture(model, binary, "Dungeon"))
	for pack, sounds in SOUNDS.items():
		for name in sounds:
			(ASSETS / "Audio").mkdir(parents=True, exist_ok=True)
			shutil.copyfile(find(packs / "audio" / pack, f"{name}.ogg"), ASSETS / "Audio" / f"{name}.ogg")
	(ASSETS / "Music").mkdir(parents=True, exist_ok=True)
	for name, (source, gain) in MUSIC.items():
		subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(find(packs / "audio", source)), "-map", "0:a", "-map_metadata", "-1", "-fflags", "+bitexact", "-flags:a", "+bitexact",
			"-af", f"volume={gain}dB", "-c:a", "libopus", "-b:a", "64k", str(ASSETS / "Music" / f"{name}.opus")], check=True)
	total = sum(path.stat().st_size for path in ASSETS.rglob("*") if path.is_file())
	print(f"Assets/ holds {total / 1e6:.1f} MB")


if __name__ == "__main__":
	main()

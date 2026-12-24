#!/usr/bin/env python3
"""Writes ../build_scene.json, the automation batch that builds the game: input, layers, animation graphs, prefabs and
the Gatehouse. Levels are drawn as plans of 4 m cells, and walls, their colliders and the pillars at the corners follow
from the plan.

Rebuild: python3 Tools/build_level.py, then suevite --project . batch build_scene.json"""

import json
import pathlib
import struct

ROOT = pathlib.Path(__file__).resolve().parent.parent
DUNGEON = "Assets/Models/Dungeon/"
CELL = 4.0
WALL_HEIGHT = 4.0
requests = []


def command(command_name, /, **params):
	requests.append({"command": command_name, "params": params})


def entity(name, parent=None, /, **components):
	params = {"name": name, "components": components}
	if parent:
		params["parent"] = parent
	command("entity.create", **params)


def place(x, y, z, yaw=0.0, scale=None):
	transform = {"Translation": [round(x, 3), round(y, 3), round(z, 3)]}
	if yaw:
		transform["Rotation"] = [0, yaw, 0]
	if scale:
		transform["Scale"] = scale
	return transform


def bounds(piece):
	"""The box around a one-mesh dungeon piece, for its collider."""
	data = (ROOT / DUNGEON / f"{piece}.glb").read_bytes()
	model = json.loads(data[20:20 + struct.unpack_from("<I", data, 12)[0]])
	boxes = [model["accessors"][primitive["attributes"]["POSITION"]] for mesh in model["meshes"] for primitive in mesh["primitives"]]
	return [min(box["min"][i] for box in boxes) for i in range(3)], [max(box["max"][i] for box in boxes) for i in range(3)]


# --- Animation graphs --------------------------------------------------------------------------------------------------

def locomotion(walk, back, left, right, run, idle):
	"""A blend space over the shares of the top speed that the scripts set: X to the model's left, Y ahead."""
	return {"Name": "Locomotion", "Type": "2D", "Samples": [
		{"Clip": idle, "X": 0, "Y": 0},
		{"Clip": walk, "X": 0, "Y": 0.3, "Speed": 0.75},
		{"Clip": run, "X": 0, "Y": 1, "Speed": 3.4},
		{"Clip": left, "X": 1, "Y": 0, "Speed": 3.4},
		{"Clip": right, "X": -1, "Y": 0, "Speed": 3.4},
		{"Clip": back, "X": 0, "Y": -0.6, "Speed": 1.3},
	]}


def action_graph(actions, bools, extra_states=(), extra_transitions=()):
	"""Locomotion plus states entered from anywhere by a trigger of their name and left when the script clears Busy."""
	states = [{"Name": "Locomotion", "BlendSpace": "Locomotion", "ParameterX": "MoveX", "ParameterY": "MoveY"}]
	transitions = [{"To": "Death", "Duration": 0.1, "Conditions": [{"Parameter": "Dead"}]}]
	states.append({"Name": "Death", "Clip": actions.pop("Death"), "Looping": False})
	transitions.append({"From": "Death", "To": "Locomotion", "Duration": 0, "Conditions": [{"Parameter": "Dead", "Value": False}]})
	states += extra_states
	transitions += extra_transitions
	for name, (clip, fade) in actions.items():
		states.append({"Name": name, "Clip": clip, "Looping": False})
		transitions.append({"To": name, "Duration": fade, "Conditions": [{"Parameter": name}, {"Parameter": "Dead", "Value": False}]})
	for name in actions:
		transitions.append({"From": name, "To": "Locomotion", "Duration": 0.16, "Conditions": [{"Parameter": "Busy", "Value": False}]})
	parameters = [{"Name": name, "Type": "Float"} for name in ("MoveX", "MoveY")]
	parameters += [{"Name": name, "Type": "Bool"} for name in ["Busy", "Dead", *bools]]
	parameters += [{"Name": name, "Type": "Trigger"} for name in actions]
	return json.dumps({"InitialState": "Locomotion", "Parameters": parameters, "States": states, "Transitions": transitions}, indent="\t") + "\n"


def write_graphs():
	command("asset.write", path="Assets/Animations/Knight.banimgraph", content=action_graph(
		{
			"Death": "Death_A",
			"Attack1": ("1H_Melee_Attack_Slice_Diagonal", 0.06),
			"Attack2": ("1H_Melee_Attack_Slice_Horizontal", 0.08),
			"Attack3": ("1H_Melee_Attack_Chop", 0.1),
			"Dodge": ("Dodge_Forward", 0.05),
			"Backstep": ("Dodge_Backward", 0.05),
			"Hit1": ("Hit_A", 0.05),
			"Hit2": ("Hit_B", 0.05),
			"Guarded": ("Block_Hit", 0.04),
			"Use": ("Interact", 0.12),
			"Drink": ("Use_Item", 0.12),
		}, ["Airborne"],
		[{"Name": "Air", "Clip": "Jump_Idle"}],
		[{"From": "Locomotion", "To": "Air", "Duration": 0.12, "Conditions": [{"Parameter": "Airborne"}]},
		 {"From": "Air", "To": "Locomotion", "Duration": 0.12, "Conditions": [{"Parameter": "Airborne", "Value": False}]}]))
	sleep = [("Floor", "Skeletons_Inactive_Floor_Pose", "Skeletons_Awaken_Floor"), ("Standing", "Skeleton_Inactive_Standing_Pose", "Skeletons_Awaken_Standing")]
	command("asset.write", path="Assets/Animations/Skeleton.banimgraph", content=action_graph(
		{
			"Death": "Death_C_Skeletons",
			"Chop": ("1H_Melee_Attack_Chop", 0.12),
			"Slice": ("1H_Melee_Attack_Slice_Horizontal", 0.12),
			"HeavyChop": ("2H_Melee_Attack_Chop", 0.15),
			"HeavySlice": ("2H_Melee_Attack_Slice", 0.15),
			"Hit1": ("Hit_A", 0.05),
			"Hit2": ("Hit_B", 0.05),
		}, ["SleepFloor", "SleepStanding"],
		[state for place, pose, rise in sleep for state in ({"Name": f"Asleep{place}", "Clip": pose}, {"Name": f"Rise{place}", "Clip": rise, "Looping": False})],
		[transition for place, _, _ in sleep for transition in (
			{"From": "Locomotion", "To": f"Asleep{place}", "Duration": 0, "Conditions": [{"Parameter": f"Sleep{place}"}]},
			{"From": f"Asleep{place}", "To": f"Rise{place}", "Duration": 0.1, "Conditions": [{"Parameter": f"Sleep{place}", "Value": False}]},
			{"From": f"Rise{place}", "To": f"Asleep{place}", "Duration": 0, "Conditions": [{"Parameter": f"Sleep{place}"}]},
			{"From": f"Rise{place}", "To": "Locomotion", "Duration": 0.2, "ExitTime": 0.95})]))


# --- Prefabs -----------------------------------------------------------------------------------------------------------

def steps(*clips):
	return [{"Name": "Step", "Clip": clip, "Time": time} for clip, times in clips for time in times]


def write_prefabs():
	dust = {"Transform": place(0, 1.1, 0), "ParticleEmitter": {
		"PlayOnStart": False, "Looping": False, "Rate": 0, "MaxParticles": 60, "Shape": "Sphere", "ShapeRadius": 0.25, "LifetimeMin": 0.25, "LifetimeMax": 0.6,
		"SpeedMin": 1.5, "SpeedMax": 4.5, "GravityScale": 0.8, "Drag": 1.5, "StartSize": 0.16, "EndSize": 0.02, "StartColor": [0.95, 0.9, 0.78, 1], "EndColor": [0.7, 0.62, 0.5, 0]}}
	for kind, model, weapon, shield, scale in (("Minion", "Skeleton_Minion", "Skeleton_Blade", None, 1.0), ("Warrior", "Skeleton_Warrior", "Skeleton_Axe", None, 1.15)):
		entity(kind, Transform=place(0, 0, 0, 0, [scale] * 3),
			Animator={"Mesh": f"Assets/Models/Characters/{model}.glb", "StateMachine": "Assets/Animations/Skeleton.banimgraph", "MatchVelocity": True,
				"BlendSpaces": [locomotion("Walking_D_Skeletons", "Walking_Backwards", "Running_Strafe_Left", "Running_Strafe_Right", "Running_C" if kind == "Minion" else "Running_A", "Idle_Combat")],
				"LODDistance": 30, "LODInterval": 3},
			CapsuleCollider={"Radius": 0.45, "HalfHeight": 0.6, "Offset": [0, 1.07, 0]},
			CharacterController={"StepHeight": 0.35, "Layer": "Enemy"},
			Script={"Script": "Assets/Scripts/Skeleton.lua", "Properties": {"Kind": kind}})
		entity("Weapon", kind, Mesh={"Mesh": f"Assets/Models/Weapons/{weapon}.glb"}, BoneAttachment={"Joint": "handslot.r"})
		entity("Dust", kind, **dust)
		command("prefab.create", entity=kind, path=f"Assets/Prefabs/{kind}.bprefab")
		command("entity.destroy", entity=kind)


# --- Levels ------------------------------------------------------------------------------------------------------------

class Level:
	"""A plan: rows of characters from north (+Z) to south, any character but a space being floor."""

	def __init__(self, rows, origin_column):
		self.cells = {(column - origin_column, len(rows) - 1 - i) for i, row in enumerate(rows) for column, mark in enumerate(row) if mark != " "}
		self.doors = {}
		self.count = 0

	def name(self, piece):
		self.count += 1
		return f"{piece}_{self.count}"

	def door(self, column, row, side, opens_on=None, locked=""):
		"""A doorway in the wall north ("N") or east ("E") of a cell; opens_on hangs a door in it (Gate.lua)."""
		self.doors[(column, row, side)] = (opens_on, locked)

	def piece(self, piece, x, z, yaw=0.0, y=0.0, solid=False, parent="Decor"):
		name = self.name(piece)
		components = {"Transform": place(x, y, z, yaw), "Mesh": {"Mesh": f"{DUNGEON}{piece}.glb"}}
		if solid:
			low, high = bounds(piece)
			components["RigidBody"] = {"Type": "Static"}
			components["BoxCollider"] = {"HalfExtents": [round((b - a) / 2, 3) for a, b in zip(low, high)], "Offset": [round((a + b) / 2, 3) for a, b in zip(low, high)]}
		entity(name, parent, **components)
		return name

	def build(self):
		for group in ("Floor", "Walls", "Decor", "Colliders"):
			entity(group)
		columns = [c for c, _ in self.cells]
		rows = [r for _, r in self.cells]
		for column, row in sorted(self.cells):
			# A fixed scatter: the same plan always gives the same floor.
			roll = (column * 7 + row * 13) % 11
			self.piece("floor_dirt_large_rocky" if roll == 4 else "floor_dirt_large" if roll == 7 else "floor_tile_large", column * CELL, row * CELL, 90 * (roll % 4), parent="Floor")
		width, depth = max(columns) - min(columns) + 1, max(rows) - min(rows) + 1
		entity("Ground", "Colliders", Transform=place((min(columns) + max(columns)) / 2 * CELL, -0.5, (min(rows) + max(rows)) / 2 * CELL),
			RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [width * CELL / 2 + 1, 0.5, depth * CELL / 2 + 1]})

		# Walls stand on the edges between a cell and nothing, and where a door is asked for between two cells.
		edges = set()
		for column, row in self.cells:
			for side, other, edge in (("N", (column, row + 1), (column, row, "N")), ("E", (column + 1, row), (column, row, "E")),
					("S", (column, row - 1), (column, row - 1, "N")), ("W", (column - 1, row), (column - 1, row, "E"))):
				if other not in self.cells:
					edges.add(edge)
		corners = {}
		solid = []
		for column, row, side in sorted(edges | set(self.doors)):
			along_x = side == "N"
			x, z = (column * CELL, (row + 0.5) * CELL) if along_x else ((column + 0.5) * CELL, row * CELL)
			ends = [(x - 2, z), (x + 2, z)] if along_x else [(x, z - 2), (x, z + 2)]
			for end in ends:
				corners.setdefault(end, []).append(along_x)
			yaw = 0 if along_x else 90
			if (column, row, side) in self.doors:
				self.doorway(x, z, yaw, *self.doors[(column, row, side)])
				continue
			roll = (column * 5 + row * 3 + (0 if along_x else 2)) % 9
			self.piece("wall_cracked" if roll == 4 else "wall_arched" if roll in (1, 6) else "wall", x, z, yaw, parent="Walls")
			solid.append((along_x, z if along_x else x, x if along_x else z))
		for (x, z), directions in sorted(corners.items()):
			if len(set(directions)) == 2:
				self.piece("pillar", x, z, parent="Walls", solid=True)

		# One box per straight run of wall: a character sliding along it meets no seams.
		solid.sort()
		runs = []
		for along_x, line, at in solid:
			if runs and runs[-1][0] == along_x and runs[-1][1] == line and runs[-1][3] == at - CELL / 2:
				runs[-1][3] = at + CELL / 2
			else:
				runs.append([along_x, line, at - CELL / 2, at + CELL / 2])
		for along_x, line, start, end in runs:
			middle, half = (start + end) / 2, (end - start) / 2
			entity(self.name("Wall"), "Colliders", Transform=place(*((middle, WALL_HEIGHT / 2, line) if along_x else (line, WALL_HEIGHT / 2, middle))),
				RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [half, WALL_HEIGHT / 2, 0.5] if along_x else [0.5, WALL_HEIGHT / 2, half]})

	def doorway(self, x, z, yaw, opens_on, locked):
		name = self.name("Gate" if opens_on else "Doorway")
		components = {"Transform": place(x, 0, z, yaw), "Mesh": {"Mesh": f"{DUNGEON}wall_doorway.glb", "MeshIndex": 1}}
		if opens_on:
			properties = {"OpensOn": opens_on}
			if locked:
				properties["Locked"] = locked
			components["Script"] = {"Script": "Assets/Scripts/Gate.lua", "Properties": properties}
		entity(name, "Walls", **components)
		# The opening is 1.7 m wide and 2.75 m high.
		for part, offset, half in (("Left", -1.45, [0.55, 2, 0.5]), ("Right", 1.45, [0.55, 2, 0.5]), ("Lintel", 0, [0.9, 0.62, 0.5])):
			entity(f"{name}_{part}", name, Transform=place(offset, 3.38 if part == "Lintel" else 2, 0), RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": half})
		if opens_on:
			entity("Leaf", name, Transform=place(-0.82, 0, 0), Mesh={"Mesh": f"{DUNGEON}wall_doorway.glb", "MeshIndex": 0})
			entity("Blocker", name, Transform=place(0, 1.4, 0), RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [0.95, 1.4, 0.25]})

	def torch(self, column, row, side, shadows=False):
		"""On the inside of the cell's wall on that side."""
		dx, dz, yaw = {"N": (0, 1, 180), "S": (0, -1, 0), "E": (1, 0, 270), "W": (-1, 0, 90)}[side]
		x, z = column * CELL + dx * 1.5, row * CELL + dz * 1.5
		self.piece("torch_mounted", x, z, yaw, 2.2)
		entity(self.name("TorchLight"), "Decor", Transform=place(x - dx * 0.7, 3.0, z - dz * 0.7), PointLight={"Color": [1.0, 0.56, 0.22], "Intensity": 26, "Radius": 11, "CastShadows": shadows},
			Script={"Script": "Assets/Scripts/Torch.lua"})
		entity(self.name("TorchFire"), "Decor", Transform=place(x - dx * 0.35, 2.85, z - dz * 0.35), ParticleEmitter=flame(0.12, 14, 0.3))

	def enemy(self, kind, x, z, yaw, group, sleep=""):
		name = self.name(kind)
		command("prefab.instantiate", path=f"Assets/Prefabs/{kind}.bprefab", position=[x, 0, z])
		# The new instance is the last entity of that name.
		command("entity.rename", entity=kind, name=name)
		command("component.set", entity=name, component="Transform", data={"Rotation": [0, yaw, 0]})
		command("component.set", entity=name, component="Script", data={"Properties": {"Kind": kind, "Group": group, "Sleep": sleep}})

	def trigger(self, name, script, x, z, half, properties, extra=None):
		entity(name, Transform=place(x, half[1], z), RigidBody={"Type": "Static", "IsTrigger": True}, BoxCollider={"HalfExtents": half},
			Script={"Script": f"Assets/Scripts/{script}.lua", "Properties": properties}, **(extra or {}))


def flame(radius, rate, size, play=True):
	return {"PlayOnStart": play, "Looping": True, "Rate": rate, "MaxParticles": 80, "Shape": "Sphere", "ShapeRadius": radius, "LifetimeMin": 0.35, "LifetimeMax": 0.8,
		"SpeedMin": 0.1, "SpeedMax": 0.4, "Velocity": [0, 1.3, 0], "GravityScale": 0, "StartSize": size, "EndSize": 0.04, "StartColor": [1.0, 0.62, 0.18, 0.9], "EndColor": [0.9, 0.12, 0.02, 0], "Blend": "Additive"}


def text(name, parent, anchor, position, size, font, align="Left", color=(0.94, 0.9, 0.82, 1), content="", face="AlegreyaSans-Medium"):
	entity(name, parent, UIRect={"AnchorMin": anchor, "AnchorMax": anchor, "Pivot": anchor, "Position": position, "Size": size},
		UIText={"Text": content, "Font": f"Assets/Fonts/{face}.ttf", "FontSize": font, "HorizontalAlign": align, "VerticalAlign": "Middle", "Color": list(color), "Shadow": True, "Wrap": True})


def write_hud():
	entity("HUD", UIRect={"AnchorMin": [0, 0], "AnchorMax": [1, 1], "Size": [0, 0]})
	for name, y, height, color in (("Health", 40, 22, [0.75, 0.13, 0.1, 1]), ("Stamina", 70, 12, [0.36, 0.62, 0.25, 1])):
		corner = {"AnchorMin": [0, 0], "AnchorMax": [0, 0], "Pivot": [0, 0]}
		entity(f"{name}Back", "HUD", UIRect={**corner, "Position": [40, y], "Size": [420, height]}, UIImage={"Color": [0.05, 0.04, 0.05, 0.75]})
		entity(f"{name}Fill", "HUD", UIRect={**corner, "Position": [40, y], "Size": [420, height]}, UIImage={"Color": color})
	text("FlaskText", "HUD", [0, 0], [40, 92], [200, 40], 32)
	text("KeyText", "HUD", [0, 0], [200, 92], [260, 40], 32, color=(1, 0.84, 0.4, 1))
	text("ObjectiveText", "HUD", [1, 0], [-40, 40], [760, 40], 32, "Right")
	text("HintText", "HUD", [0.5, 1], [0, -70], [1300, 90], 36, "Center")
	text("PromptText", "HUD", [0.5, 1], [0, -190], [800, 50], 38, "Center", (1, 0.86, 0.6, 1))
	text("BannerText", "HUD", [0.5, 0.5], [0, -140], [1500, 130], 92, "Center", (1, 0.86, 0.6, 1), face="Cinzel")
	entity("Fade", "HUD", UIRect={"AnchorMin": [0, 0], "AnchorMax": [1, 1], "Size": [0, 0]}, UIImage={"Color": [0, 0, 0, 1]})


def write_knight(x, z):
	entity("Knight", Transform=place(x, 0, z),
		Animator={"Mesh": "Assets/Models/Characters/Knight.glb", "StateMachine": "Assets/Animations/Knight.banimgraph", "MatchVelocity": True,
			"BlendSpaces": [locomotion("Walking_A", "Walking_Backwards", "Running_Strafe_Left", "Running_Strafe_Right", "Running_A", "Idle")],
			"HiddenNodes": [{"Node": node} for node in ("1H_Sword_Offhand", "Rectangle_Shield", "Round_Shield", "Spike_Shield", "2H_Sword")],
			"Layers": [{"Name": "Shield", "Clip": "Blocking", "Weight": 0, "Mask": [{"Joint": "spine"}]}],
			"Events": steps(("Running_A", (0.05, 0.45)), ("Walking_A", (0.05, 0.58)), ("Running_Strafe_Left", (0.05, 0.45)), ("Running_Strafe_Right", (0.05, 0.45)))},
		CapsuleCollider={"Radius": 0.45, "HalfHeight": 0.6, "Offset": [0, 1.07, 0]},
		CharacterController={"StepHeight": 0.35, "JumpGrace": 0.1, "Layer": "Player"},
		Script={"Script": "Assets/Scripts/Knight.lua"})
	entity("Camera", Transform=place(x, 3, z - 6), Camera={"FOV": 55, "Near": 0.1, "Far": 150, "Primary": True}, AudioListener={}, Script={"Script": "Assets/Scripts/OrbitCamera.lua"})
	entity("LockMarker", Transform=place(0, -50, 0, 0, [0.16, 0.16, 0.16]), Mesh={"Mesh": "builtin://Sphere", "CastShadows": False},
		Material={"AlbedoColor": [1, 0.5, 0.15, 1], "EmissiveColor": [1, 0.45, 0.1], "EmissiveIntensity": 6})


def write_light():
	entity("Moon", Transform={"Rotation": [-58, 32, 0]}, DirectionalLight={"Color": [0.55, 0.66, 1.0], "Intensity": 1.5, "CastShadows": True, "ShadowSoftness": 1.5})
	entity("Sky", SkyLight={"Intensity": 0.12, "ShowBackground": True})
	entity("PostProcessing", PostProcess={"Tonemapper": "ACES", "Exposure": 1.25, "SSAOEnabled": True, "BloomEnabled": True, "BloomThreshold": 1.2, "BloomIntensity": 0.12, "FXAAEnabled": True})


def write_brazier(level, x, z, guards):
	name = "Brazier"
	entity(name, Transform=place(x, 0, z), Mesh={"Mesh": f"{DUNGEON}column.glb"}, RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [0.4, 0.7, 0.4], "Offset": [0, 0.7, 0]},
		Script={"Script": "Assets/Scripts/Brazier.lua", "Properties": {"Guards": guards}})
	entity("Fire", name, Transform=place(0, 1.5, 0), ParticleEmitter=flame(0.3, 70, 0.7, False))
	entity("Glow", name, Transform=place(0, 2.4, 0), PointLight={"Color": [1.0, 0.55, 0.2], "Intensity": 0, "Radius": 18, "CastShadows": True})


def gatehouse():
	command("scene.new", name="Gatehouse", empty=True)
	entity("Game", Script={"Script": "Assets/Scripts/Game.lua", "Properties": {"Title": "The Gatehouse", "Objective": "Find a way through the gatehouse"}})
	write_light()
	level = Level([
		"    .    ",  # 17
		"    .    ",  # 16  the way down to the crypt
		"  .....  ",  # 15
		"  .....  ",
		"  .....  ",  # 13  the ember hall
		"  .....  ",
		"  .....  ",  # 11
		"    .    ",
		"    .    ",  # 9
		"  .....  ",  # 8   the guard hall
		".......  ",
		".......  ",  # 6   and its store room
		"  .....  ",  # 5
		"    .    ",
		"    .    ",  # 3
		"   ...   ",  # 2
		"   ...   ",
		"   ...   ",  # 0   the court
	], 4)
	level.door(0, 2, "N")
	level.door(0, 4, "N")
	level.door(-3, 6, "E")
	level.door(-3, 7, "E", None)
	level.door(0, 8, "N", "Key", "Locked. One of the dead must hold the key.")
	level.door(0, 10, "N")
	level.door(0, 15, "N", "BrazierLit")
	# The hall's west wall between the two doorways' rows is made of them, so the store room is closed.
	level.build()

	for column, row, side, shadows in ((-1, 2, "W", False), (1, 2, "E", True), (0, 4, "E", False), (-2, 8, "N", False), (2, 8, "N", True), (2, 6, "E", False), (-4, 6, "S", True),
			(0, 9, "W", False), (-2, 15, "N", False), (2, 15, "N", False), (-2, 12, "W", False), (2, 12, "E", False), (0, 16, "E", False)):
		level.torch(column, row, side, shadows)

	solid = [
		# The court.
		("barrel_large", -4.9, -0.8, 0), ("barrel_small_stack", -4.8, 1.4, 90), ("crates_stacked", 4.4, -0.4, 20), ("rubble_half", 3.2, -1.2, 180),
		# The guard hall.
		("table_long_decorated_A", -4.5, 25.0, 0), ("stool", -6.2, 24.2, 0), ("stool", -6.3, 25.9, 40), ("table_medium_broken", 5.2, 21.4, 30), ("pillar_decorated", -4, 30, 0), ("pillar_decorated", 4, 30, 0),
		("box_stacked", 7.7, 20.8, 0), ("keg", -8.3, 32.0, 90), ("trunk_large_A", 8.6, 32.2, 200),
		# The store room.
		("shelves", -16.2, 29.3, 180), ("barrel_large", -16.6, 23.4, 0), ("barrel_small", -15.6, 24.4, 0), ("box_large", -14.0, 22.9, 15), ("bed_floor", -17.0, 27.4, 0),
		# The ember hall.
		("pillar_decorated", -4, 48, 0), ("pillar_decorated", 4, 48, 0), ("pillar_decorated", -4, 56, 0), ("pillar_decorated", 4, 56, 0), ("rubble_half", 9.2, 45.2, 270), ("crates_stacked", -8.0, 45.4, 0),
	]
	for piece, x, z, yaw in solid:
		level.piece(piece, x, z, yaw, solid=True)
	for piece, x, y, z, yaw in (("banner_red", -4, 0, 9.45, 180), ("banner_red", 4, 0, 9.45, 180), ("banner_patternA_red", 0, 0, 57, 0), ("sword_shield", 9.4, 2.4, 28, 270), ("keyring_hanging", -9.4, 2.2, 22.6, 90),
			("banner_shield_red", -9.4, 0, 52, 90), ("banner_shield_red", 9.4, 0, 52, 270), ("candle_triple", -1.4, 0, 52.4, 0), ("candle_triple", 1.5, 0, 52.2, 90), ("candle_lit", -1.0, 0, 54.0, 0), ("coin_stack_small", 8.4, 1.0, 32.2, 0)):
		if piece not in ("banner_patternA_red",):
			level.piece(piece, x, z, yaw, y)

	write_knight(0, 4.6)
	# The first one lies in the passage, alone, where there is room for one fight.
	level.enemy("Minion", 0, 15.6, 180, "First", "Floor")
	level.enemy("Minion", 1.5, 27.0, 180, "Hall")
	level.enemy("Minion", -5.5, 29.0, 150, "Hall", "Floor")
	level.enemy("Minion", 6.4, 27.6, 210, "Hall", "Floor")
	level.enemy("Minion", -15.4, 27.0, 120, "Store", "Standing")
	level.enemy("Minion", -5.8, 52.4, 150, "Ember", "Floor")
	level.enemy("Minion", 5.8, 52.4, 210, "Ember", "Floor")
	level.enemy("Warrior", 0, 50.2, 180, "Ember", "Standing")
	write_brazier(level, 0, 53.4, "Ember")

	level.trigger("KeyPickup", "Pickup", -16.2, 25.2, [0.7, 1.0, 0.7], {"Kind": "Key"}, {"Mesh": {"Mesh": f"{DUNGEON}key.glb"}, "PointLight": {"Color": [1, 0.8, 0.35], "Intensity": 6, "Radius": 5}})
	heart = {"Mesh": {"Mesh": "builtin://Sphere"}, "Material": {"AlbedoColor": [0.8, 0.08, 0.06, 1], "EmissiveColor": [1, 0.1, 0.06], "EmissiveIntensity": 2.5}}
	level.trigger("Heart", "Pickup", 0.9, 38.0, [0.5, 0.9, 0.5], {"Kind": "Heart"}, None)
	entity("HeartOrb", "Heart", Transform=place(0, 0, 0, 0, [0.42, 0.42, 0.42]), **heart)
	level.trigger("NoticeMove", "Notice", 0, 4.6, [2, 1, 1], {"Hint": "WASD or left stick to move, mouse or right stick to look. The doorway ahead leads into the gatehouse."})
	level.trigger("NoticeFight", "Notice", 0, 10.6, [1.6, 1, 0.8], {"Hint": "Left click or RB strikes: three in a row hit hardest. Right click or LB raises the shield. Shift or B dodges."})
	level.trigger("NoticeHall", "Notice", 0, 19.2, [1.6, 1, 0.8], {"Hint": "Tab or the right stick button locks on to an enemy. R or X drinks from a flask.", "Objective": "Find the key to the ember hall"})
	level.trigger("NoticeEmber", "Notice", 0, 43.0, [1.6, 1, 0.8], {"Hint": "A dead ember, and those who guard it.", "Objective": "Defeat the guards and rekindle the ember", "Checkpoint": True})
	level.trigger("NoticeEnd", "Notice", 0, 65.5, [1.6, 1, 1], {"Event": "LevelDone", "Objective": "To be continued below"})
	write_hud()
	command("scene.save", path="Assets/Scenes/Gatehouse.bscene")


def main():
	for script in sorted((ROOT / "Assets/Scripts").rglob("*.lua")):
		command("script.check", path=script.relative_to(ROOT).as_posix())
	button = lambda name, *bindings: {"Name": name, "Type": "Button", "Bindings": list(bindings)}
	axis = lambda name, *bindings: {"Name": name, "Type": "Axis", "Bindings": list(bindings)}
	command("project.set", inputActions={"Actions": [
		axis("MoveX", {"Key": "D"}, {"Key": "A", "Scale": -1}, {"GamepadAxis": "LeftX"}),
		axis("MoveY", {"Key": "W"}, {"Key": "S", "Scale": -1}, {"GamepadAxis": "LeftY", "Scale": -1}),
		axis("LookX", {"GamepadAxis": "RightX"}, {"Key": "Right"}, {"Key": "Left", "Scale": -1}),
		axis("LookY", {"GamepadAxis": "RightY"}, {"Key": "Up", "Scale": -1}, {"Key": "Down"}),
		button("Attack", {"MouseButton": "Left"}, {"GamepadButton": "RightBumper"}),
		button("Guard", {"MouseButton": "Right"}, {"GamepadButton": "LeftBumper"}),
		button("Dodge", {"Key": "LeftShift"}, {"GamepadButton": "B"}),
		button("Jump", {"Key": "Space"}, {"GamepadButton": "A"}),
		button("Drink", {"Key": "R"}, {"GamepadButton": "X"}),
		button("Interact", {"Key": "E"}, {"GamepadButton": "Y"}),
		button("LockOn", {"Key": "Tab"}, {"MouseButton": "Middle"}, {"GamepadButton": "RightThumb"}),
	]})
	command("project.set", physicsLayers={"Names": ["Default", "Player", "Enemy"], "IgnoredPairs": []})
	command("scene.new", name="Workshop", empty=True)
	write_graphs()
	write_prefabs()
	gatehouse()
	# A fine step: nothing smooths motion between physics steps, so at 60 the knight stutters on a 120 Hz display.
	command("project.set", fixedTimestep=1 / 240)
	command("project.set", startScene="Assets/Scenes/Gatehouse.bscene")
	lines = ",\n".join("\t" + json.dumps(request) for request in requests)
	(ROOT / "build_scene.json").write_text(f"[\n{lines}\n]\n", encoding="utf-8")
	print(f"{len(requests)} requests")


if __name__ == "__main__":
	main()

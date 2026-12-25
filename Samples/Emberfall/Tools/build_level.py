#!/usr/bin/env python3
"""Writes ../build_scene.json, the automation batch that builds the game: input, layers, animation graphs, prefabs and
the levels. Levels are drawn as plans of 4 m cells, and walls, their colliders and the pillars at the corners follow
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


def asleep():
	"""The skeletons' Booleans, states and transitions for lying or standing dormant, and for getting up."""
	sleep = [("Floor", "Skeletons_Inactive_Floor_Pose", "Skeletons_Awaken_Floor"), ("Standing", "Skeleton_Inactive_Standing_Pose", "Skeletons_Awaken_Standing")]
	return (["SleepFloor", "SleepStanding"],
		[state for place, pose, rise in sleep for state in ({"Name": f"Asleep{place}", "Clip": pose}, {"Name": f"Rise{place}", "Clip": rise, "Looping": False})],
		[transition for place, _, _ in sleep for transition in (
			{"From": "Locomotion", "To": f"Asleep{place}", "Duration": 0, "Conditions": [{"Parameter": f"Sleep{place}"}]},
			{"From": f"Asleep{place}", "To": f"Rise{place}", "Duration": 0.1, "Conditions": [{"Parameter": f"Sleep{place}", "Value": False}]},
			{"From": f"Rise{place}", "To": f"Asleep{place}", "Duration": 0, "Conditions": [{"Parameter": f"Sleep{place}"}]},
			{"From": f"Rise{place}", "To": "Locomotion", "Duration": 0.2, "ExitTime": 0.95})])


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
	command("asset.write", path="Assets/Animations/Skeleton.banimgraph", content=action_graph(
		{
			"Death": "Death_C_Skeletons",
			"Chop": ("1H_Melee_Attack_Chop", 0.12),
			"Slice": ("1H_Melee_Attack_Slice_Horizontal", 0.12),
			"HeavyChop": ("2H_Melee_Attack_Chop", 0.15),
			"HeavySlice": ("2H_Melee_Attack_Slice", 0.15),
			"Hit1": ("Hit_A", 0.05),
			"Hit2": ("Hit_B", 0.05),
		}, *asleep()))
	poses = {"Seated": "Sit_Chair_Idle", "Channel": "Spellcasting", "Slumped": "Skeleton_Inactive_Standing_Pose"}
	command("asset.write", path="Assets/Animations/Necromancer.banimgraph", content=action_graph(
		{"Death": "Death_C_Skeletons", "Stand": ("Sit_Chair_StandUp", 0.1), "Shoot": ("Spellcast_Shoot", 0.1), "Raise": ("Spellcast_Raise", 0.12), "Swipe": ("2H_Melee_Attack_Slice", 0.12)},
		list(poses), [{"Name": name, "Clip": clip} for name, clip in poses.items()],
		[transition for name in poses for transition in (
			{"From": "Locomotion", "To": name, "Duration": 0.2, "Conditions": [{"Parameter": name}]},
			{"From": name, "To": "Locomotion", "Duration": 0.25, "Conditions": [{"Parameter": name, "Value": False}]})]))
	# Archers carry no blade, and every clip that a graph names must be in the model.
	command("asset.write", path="Assets/Animations/Archer.banimgraph", content=action_graph(
		{"Death": "Death_C_Skeletons", "Shoot": ("2H_Ranged_Shoot", 0.12), "Hit1": ("Hit_A", 0.05), "Hit2": ("Hit_B", 0.05)}, *asleep()))


# --- Prefabs -----------------------------------------------------------------------------------------------------------

def steps(*clips):
	return [{"Name": "Step", "Clip": clip, "Time": time} for clip, times in clips for time in times]


def write_prefabs():
	dust = {"Transform": place(0, 1.1, 0), "ParticleEmitter": {
		"PlayOnStart": False, "Looping": False, "Rate": 0, "MaxParticles": 60, "Shape": "Sphere", "ShapeRadius": 0.25, "LifetimeMin": 0.25, "LifetimeMax": 0.6,
		"SpeedMin": 1.5, "SpeedMax": 4.5, "GravityScale": 0.8, "Drag": 1.5, "StartSize": 0.16, "EndSize": 0.02, "StartColor": [0.95, 0.9, 0.78, 1], "EndColor": [0.7, 0.62, 0.5, 0]}}
	for kind, model, weapon, scale, run in (("Minion", "Skeleton_Minion", "Skeleton_Blade", 1.0, "Running_C"), ("Warrior", "Skeleton_Warrior", "Skeleton_Axe", 1.15, "Running_A"),
			("Sentinel", "Skeleton_Warrior", "Skeleton_Blade", 1.0, "Running_A"), ("Archer", "Skeleton_Rogue", "Skeleton_Crossbow", 1.0, "Running_A")):
		layers = {"Layers": [{"Name": "Shield", "Clip": "Blocking", "Weight": 0, "Mask": [{"Joint": "spine"}]}]} if kind == "Sentinel" else {}
		entity(kind, Transform=place(0, 0, 0, 0, [scale] * 3),
			Animator={"Mesh": f"Assets/Models/Characters/{model}.glb", "StateMachine": f"Assets/Animations/{'Archer' if kind == 'Archer' else 'Skeleton'}.banimgraph", "MatchVelocity": True, **layers,
				"BlendSpaces": [locomotion("Walking_D_Skeletons", "Walking_Backwards", "Running_Strafe_Left", "Running_Strafe_Right", run, "Idle_Combat")],
				"LODDistance": 30, "LODInterval": 3},
			CapsuleCollider={"Radius": 0.45, "HalfHeight": 0.6, "Offset": [0, 1.07, 0]},
			CharacterController={"StepHeight": 0.35, "SlopeLimit": 50, "Layer": "Enemy"},
			Script={"Script": "Assets/Scripts/Skeleton.lua", "Properties": {"Kind": kind}})
		entity("Weapon", kind, Mesh={"Mesh": f"Assets/Models/Weapons/{weapon}.glb"}, BoneAttachment={"Joint": "handslot.r"})
		if kind == "Sentinel":
			entity("Shield", kind, Mesh={"Mesh": "Assets/Models/Weapons/Skeleton_Shield_Large_A.glb"}, BoneAttachment={"Joint": "handslot.l"})
		entity("Dust", kind, **dust)
		command("prefab.create", entity=kind, path=f"Assets/Prefabs/{kind}.bprefab")
		command("entity.destroy", entity=kind)
	# The model stands upright; an entity that looks along its way has -Z ahead.
	entity("Arrow", Transform=place(0, 0, 0), Script={"Script": "Assets/Scripts/Arrow.lua"}, PointLight={"Color": [1, 0.7, 0.4], "Intensity": 2, "Radius": 3})
	entity("Bolt", "Arrow", Transform={"Translation": [0, 0, 0], "Rotation": [-90, 0, 0], "Scale": [1.3, 1.3, 1.3]}, Mesh={"Mesh": "Assets/Models/Weapons/Skeleton_Arrow.glb"})
	command("prefab.create", entity="Arrow", path="Assets/Prefabs/Arrow.bprefab")
	command("entity.destroy", entity="Arrow")
	# The Necromancer's spells.
	entity("Soulbolt", Transform=place(0, 0, 0), Script={"Script": "Assets/Scripts/Arrow.lua", "Properties": {"Thud": "glass_01"}}, PointLight={"Color": list(SOUL[0]), "Intensity": 6, "Radius": 5},
		ParticleEmitter=flame(0.12, 40, 0.3, colors=SOUL))
	entity("Core", "Soulbolt", Transform=place(0, 0, 0, 0, [0.3] * 3), Mesh={"Mesh": "builtin://Sphere", "CastShadows": False}, Material=SOULFIRE)
	entity("Eruption", Transform=place(0, 0, 0), Script={"Script": "Assets/Scripts/Eruption.lua"}, PointLight={"Color": list(SOUL[0]), "Intensity": 5, "Radius": 5})
	entity("Disc", "Eruption", Transform=place(0, 0.1, 0, 0, [0.01, 0.03, 0.01]), Mesh={"Mesh": "builtin://Cylinder", "CastShadows": False}, Material={**SOULFIRE, "AlbedoColor": [0.5, 0.2, 0.9, 0.55], "EmissiveIntensity": 1.6})
	entity("Burst", "Eruption", Transform=place(0, 0.2, 0), ParticleEmitter={**burst(1.4), "Velocity": [0, 6, 0]})
	for name in ("Soulbolt", "Eruption"):
		command("prefab.create", entity=name, path=f"Assets/Prefabs/{name}.bprefab")
		command("entity.destroy", entity=name)


# --- Levels ------------------------------------------------------------------------------------------------------------

class Level:
	"""A plan: rows of characters from north (+Z) to south. A space is nothing, "o" a floor one storey down, "^v<>" stairs
	from there up to the cell they point at, "x" a plate of spikes and any other character plain floor."""

	STAIRS = {"^": (0, 1), "v": (0, -1), ">": (1, 0), "<": (-1, 0)}

	def __init__(self, rows, origin_column, flame=((1.0, 0.56, 0.22), (1.0, 0.62, 0.18), (0.9, 0.12, 0.02)), light=(26, 11)):
		self.cells = {(column - origin_column, len(rows) - 1 - i): mark for i, row in enumerate(rows) for column, mark in enumerate(row) if mark != " "}
		self.doors = {}
		self.walls = set()
		self.count = 0
		# The colors of a torch's light, and of its fire at first and at last.
		self.flame = flame
		# How strong a torch is, and how far it reaches.
		self.light = light

	def name(self, piece):
		self.count += 1
		return f"{piece}_{self.count}"

	def low(self, cell):
		return self.cells[cell] in "o^v<>"

	def base(self, column, row):
		"""The height of a cell's floor (of the lower end of stairs)."""
		return -WALL_HEIGHT if self.low((column, row)) else 0.0

	def door(self, column, row, side, opens_on=None, locked="", shuts_on=""):
		"""A doorway in the wall north ("N") or east ("E") of a cell; opens_on hangs a door in it (Gate.lua)."""
		self.doors[(column, row, side)] = (opens_on, locked, shuts_on)

	def wall(self, column, row, side):
		"""A wall between two cells, north or east of the first."""
		self.walls.add((column, row, side))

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
		for (column, row), mark in sorted(self.cells.items()):
			x, z = column * CELL, row * CELL
			if mark in self.STAIRS:
				self.stairs(x, z, *self.STAIRS[mark])
			elif mark != "x":
				# A fixed scatter: the same plan always gives the same floor.
				roll = (column * 7 + row * 13) % 11
				self.piece("floor_dirt_large_rocky" if roll == 4 else "floor_dirt_large" if roll == 7 else "floor_tile_large", x, z, 90 * (roll % 4), self.base(column, row), parent="Floor")
		self.ground()

		# Walls stand on the edges between a cell and nothing, where one is asked for between two cells, and below a
		# ledge. Each is as many storeys high as it takes: (column, row, side) -> the heights its pieces start at.
		edges = {}
		for (column, row), mark in self.cells.items():
			for side, dx, dz in (("N", 0, 1), ("E", 1, 0), ("S", 0, -1), ("W", -1, 0)):
				other = (column + dx, row + dz)
				edge = (column, row, side) if side in "NE" else (*other, "N" if side == "S" else "E")
				down = self.low((column, row))
				if other not in self.cells or edge in self.walls or edge in self.doors:
					edges.setdefault(edge, set()).update((-WALL_HEIGHT, 0.0) if down else (0.0,))
				elif down and not self.low(other) and self.STAIRS.get(mark) != (dx, dz):
					edges.setdefault(edge, set()).add(-WALL_HEIGHT)
		corners = {}
		solid = []
		for (column, row, side), storeys in sorted(edges.items()):
			along_x = side == "N"
			x, z = (column * CELL, (row + 0.5) * CELL) if along_x else ((column + 0.5) * CELL, row * CELL)
			yaw = 0 if along_x else 90
			# A door is at the height of the cell it belongs to.
			door = self.base(column, row) if (column, row, side) in self.doors else None
			for y in sorted(storeys):
				for end in ([(x - 2, z), (x + 2, z)] if along_x else [(x, z - 2), (x, z + 2)]):
					corners.setdefault((*end, y), set()).add(along_x)
				if y == door:
					self.doorway(x, z, yaw, y, *self.doors[(column, row, side)])
					continue
				roll = (column * 5 + row * 3 + (0 if along_x else 2)) % 9
				self.piece("wall_cracked" if roll == 4 else "wall_arched" if roll in (1, 6) else "wall", x, z, yaw, y, parent="Walls")
				solid.append((y, along_x, z if along_x else x, x if along_x else z))
		for (x, z, y), directions in sorted(corners.items()):
			if len(directions) == 2:
				self.piece("pillar", x, z, 0, y, parent="Walls", solid=True)

		# One box per straight run of wall: a character sliding along it meets no seams.
		solid.sort()
		runs = []
		for y, along_x, line, at in solid:
			if runs and runs[-1][:3] == [y, along_x, line] and runs[-1][4] == at - CELL / 2:
				runs[-1][4] = at + CELL / 2
			else:
				runs.append([y, along_x, line, at - CELL / 2, at + CELL / 2])
		for y, along_x, line, start, end in runs:
			middle, half, height = (start + end) / 2, (end - start) / 2, y + WALL_HEIGHT / 2
			entity(self.name("Wall"), "Colliders", Transform=place(*((middle, height, line) if along_x else (line, height, middle))),
				RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [half, WALL_HEIGHT / 2, 0.5] if along_x else [0.5, WALL_HEIGHT / 2, half]})

	def ground(self):
		"""What everyone stands on: one box under each storey, the upper one in strips that leave the sunken cells open."""
		def slab(columns, rows, y):
			entity("Ground" if y == 0 else "GroundBelow", "Colliders", Transform=place((columns[0] + columns[1]) / 2 * CELL, y - 0.5, (rows[0] + rows[1]) / 2 * CELL),
				RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [(columns[1] - columns[0] + 1) * CELL / 2, 0.5, (rows[1] - rows[0] + 1) * CELL / 2]})

		def span(values):
			return min(values), max(values)

		sunken = [cell for cell in self.cells if self.low(cell)]
		if not sunken:
			slab(span([c for c, _ in self.cells]), span([r for _, r in self.cells]), 0)
			return
		slab(span([c for c, _ in sunken]), span([r for _, r in sunken]), -WALL_HEIGHT)
		strips = {}
		for row in sorted({r for _, r in self.cells}):
			columns = sorted(c for c, r in self.cells if r == row and not self.low((c, r)))
			while columns:
				start = end = columns.pop(0)
				while columns and columns[0] == end + 1:
					end = columns.pop(0)
				# Rows of the same extent make one box.
				if strips.get((start, end), (0, None))[1] == row - 1:
					strips[(start, end)] = (strips[(start, end)][0], row)
				else:
					if (start, end) in strips:
						slab((start, end), strips[(start, end)], 0)
					strips[(start, end)] = (row, row)
		for columns, rows in sorted(strips.items()):
			slab(columns, rows, 0)

	def stairs(self, x, z, dx, dz):
		# The model comes down along +Z from its origin at the top.
		yaw = {(0, 1): 180, (0, -1): 0, (1, 0): 270, (-1, 0): 90}[(dx, dz)]
		name = self.name("Stairs")
		entity(name, "Floor", Transform=place(x + dx * 2, -WALL_HEIGHT, z + dz * 2, yaw), Mesh={"Mesh": f"{DUNGEON}stairs_narrow.glb"})
		# A smooth ramp to walk on, and a side on either hand.
		entity(f"{name}_Ramp", name, Transform={"Translation": [0, 1.65, 1.65], "Rotation": [45, 0, 0]}, RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [2, 0.5, 2.83]})
		for side in (-1, 1):
			entity(f"{name}_Side", name, Transform=place(side * 1.85, 2.2, 1.3), RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [0.15, 2.2, 1.3]})

	def doorway(self, x, z, yaw, y, opens_on, locked, shuts_on):
		name = self.name("Gate" if opens_on else "Doorway")
		components = {"Transform": place(x, y, z, yaw), "Mesh": {"Mesh": f"{DUNGEON}wall_doorway.glb", "MeshIndex": 1}}
		if opens_on:
			properties = {"OpensOn": opens_on}
			if locked:
				properties["Locked"] = locked
			if shuts_on:
				properties["ShutsOn"] = shuts_on
			components["Script"] = {"Script": "Assets/Scripts/Gate.lua", "Properties": properties}
		entity(name, "Walls", **components)
		# The opening is 1.7 m wide and 2.75 m high.
		for part, offset, half in (("Left", -1.45, [0.55, 2, 0.5]), ("Right", 1.45, [0.55, 2, 0.5]), ("Lintel", 0, [0.9, 0.62, 0.5])):
			entity(f"{name}_{part}", name, Transform=place(offset, 3.38 if part == "Lintel" else 2, 0), RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": half})
		if opens_on:
			entity("Leaf", name, Transform=place(-0.82, 0, 0), Mesh={"Mesh": f"{DUNGEON}wall_doorway.glb", "MeshIndex": 0})
			entity("Blocker", name, Transform=place(0, 1.4, 0), RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [0.95, 1.4, 0.25]})

	def torch(self, column, row, side, shadows=False, y=0.0):
		"""On the inside of the cell's wall on that side."""
		dx, dz, yaw = {"N": (0, 1, 180), "S": (0, -1, 0), "E": (1, 0, 270), "W": (-1, 0, 90)}[side]
		x, z = column * CELL + dx * 1.5, row * CELL + dz * 1.5
		self.piece("torch_mounted", x, z, yaw, y + 2.2)
		entity(self.name("TorchLight"), "Decor", Transform=place(x - dx * 0.7, y + 3.0, z - dz * 0.7), PointLight={"Color": list(self.flame[0]), "Intensity": self.light[0], "Radius": self.light[1], "CastShadows": shadows},
			Script={"Script": "Assets/Scripts/Torch.lua"})
		entity(self.name("TorchFire"), "Decor", Transform=place(x - dx * 0.35, y + 2.85, z - dz * 0.35), ParticleEmitter=flame(0.12, 14, 0.3, colors=self.flame[1:]))

	def enemy(self, kind, x, z, yaw, group, sleep="", y=0.0, **properties):
		name = self.name(kind)
		command("prefab.instantiate", path=f"Assets/Prefabs/{kind}.bprefab", position=[x, y, z])
		# The new instance is the last entity of that name.
		command("entity.rename", entity=kind, name=name)
		command("component.set", entity=name, component="Transform", data={"Rotation": [0, yaw, 0]})
		command("component.set", entity=name, component="Script", data={"Properties": {"Kind": kind, "Group": group, "Sleep": sleep, **properties}})

	def trigger(self, name, script, x, z, half, properties, extra=None, y=0.0, yaw=0.0):
		entity(name, Transform=place(x, y + half[1], z, yaw), RigidBody={"Type": "Static", "IsTrigger": True}, BoxCollider={"HalfExtents": half},
			Script={"Script": f"Assets/Scripts/{script}.lua", "Properties": properties}, **(extra or {}))


	def fire(self, parent, y, radius, rate, size, intensity, reach, color, colors, shadows=False):
		"""The children Fire and Glow that Lamp.lua and Seal.lua light."""
		entity("Fire", parent, Transform=place(0, y, 0), ParticleEmitter=flame(radius, rate, size, False, colors))
		entity("Glow", parent, Transform=place(0, y + 0.8, 0), PointLight={"Color": list(color), "Intensity": intensity, "Radius": reach, "CastShadows": shadows})

	def lamp(self, name, script, x, z, properties, y=0.0):
		entity(name, Transform=place(x, y, z), Mesh={"Mesh": f"{DUNGEON}column.glb"}, RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [0.4, 0.7, 0.4], "Offset": [0, 0.7, 0]},
			Script={"Script": f"Assets/Scripts/{script}.lua", "Properties": properties})
		self.fire(name, 1.5, 0.16, 30, 0.42, 16, 8, (1.0, 0.55, 0.2), EMBER)

	def lever(self, name, x, z, yaw, properties, y=0.0):
		iron = {"AlbedoColor": [0.32, 0.33, 0.38, 1], "Metallic": 0.8, "Roughness": 0.45}
		entity(name, Transform=place(x, y, z, yaw), Mesh={"Mesh": f"{DUNGEON}column.glb"}, RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [0.4, 0.7, 0.4], "Offset": [0, 0.7, 0]},
			Script={"Script": "Assets/Scripts/Lever.lua", "Properties": properties}, PointLight={"Color": [1, 0.8, 0.45], "Intensity": 5, "Radius": 5})
		handle = f"{name}Handle"
		entity(handle, name, Transform=place(0, 1.4, 0))
		entity("Rod", handle, Transform=place(0, 0.45, 0, 0, [0.09, 0.9, 0.09]), Mesh={"Mesh": "builtin://Cube"}, Material=iron)
		entity("Knob", handle, Transform=place(0, 0.95, 0, 0, [0.24, 0.24, 0.24]), Mesh={"Mesh": "builtin://Sphere"}, Material={"AlbedoColor": [0.75, 0.12, 0.08, 1], "Roughness": 0.4})
		command("entity.rename", entity=handle, name="Handle")

	def spikes(self, offsets):
		"""The plates of the plan's "x" cells, west to east and south to north, each with its Offset."""
		plates = sorted(cell for cell, mark in self.cells.items() if mark == "x")
		for (column, row), offset in zip(plates, offsets, strict=True):
			name = self.name("Spikes")
			entity(name, "Floor", Transform=place(column * CELL, 0, row * CELL), Mesh={"Mesh": f"{DUNGEON}floor_tile_big_spikes.glb", "MeshIndex": 1},
				Script={"Script": "Assets/Scripts/Spikes.lua", "Properties": {"Offset": offset}})
			entity("Points", name, Transform=place(0, -1.5, 0, 0, [1.3, 0.7, 1.3]), Mesh={"Mesh": f"{DUNGEON}floor_tile_big_spikes.glb", "MeshIndex": 0})

	def chest(self, x, z, yaw):
		name = self.name("Chest")
		entity(name, Transform=place(x, 0, z, yaw), Mesh={"Mesh": f"{DUNGEON}chest.glb", "MeshIndex": 1}, RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [0.8, 0.6, 0.62], "Offset": [0, 0.6, 0]},
			Script={"Script": "Assets/Scripts/Chest.lua"})
		entity("Lid", name, Transform=place(0, 0.5, -0.565), Mesh={"Mesh": f"{DUNGEON}chest.glb", "MeshIndex": 0})

	def heart(self, x, z, y=0.0):
		name = self.name("Heart")
		self.trigger(name, "Pickup", x, z, [0.5, 0.9, 0.5], {"Kind": "Heart"}, y=y)
		entity("HeartOrb", name, Transform=place(0, 0, 0, 0, [0.42, 0.42, 0.42]), Mesh={"Mesh": "builtin://Sphere"},
			Material={"AlbedoColor": [0.8, 0.08, 0.06, 1], "EmissiveColor": [1, 0.1, 0.06], "EmissiveIntensity": 2.5})

	def key(self, x, z):
		self.trigger("KeyPickup", "Pickup", x, z, [0.7, 1.0, 0.7], {"Kind": "Key"}, {"Mesh": {"Mesh": f"{DUNGEON}key.glb"}, "PointLight": {"Color": [1, 0.8, 0.35], "Intensity": 6, "Radius": 5}})


# The two colors of a warm fire: young, and as it dies.
EMBER = ((1.0, 0.62, 0.18), (0.9, 0.12, 0.02))
# Those of the Necromancer's.
SOUL = ((0.7, 0.4, 1.0), (0.25, 0.05, 0.6))
SOULFIRE = {"AlbedoColor": [0.5, 0.2, 0.9, 1], "EmissiveColor": [0.62, 0.25, 1.0], "EmissiveIntensity": 5}


def flame(radius, rate, size, play=True, colors=EMBER):
	return {"PlayOnStart": play, "Looping": True, "Rate": rate, "MaxParticles": 80, "Shape": "Sphere", "ShapeRadius": radius, "LifetimeMin": 0.35, "LifetimeMax": 0.8,
		"SpeedMin": 0.1, "SpeedMax": 0.4, "Velocity": [0, 1.3, 0], "GravityScale": 0, "StartSize": size, "EndSize": 0.04, "StartColor": [*colors[0], 0.9], "EndColor": [*colors[1], 0], "Blend": "Additive"}


def burst(radius):
	"""Soulfire that waits for EmitParticles."""
	return {"PlayOnStart": False, "Looping": False, "Rate": 0, "MaxParticles": 160, "Shape": "Sphere", "ShapeRadius": radius, "LifetimeMin": 0.3, "LifetimeMax": 0.8, "SpeedMin": 0.5, "SpeedMax": 3.0,
		"GravityScale": 0, "Drag": 2, "StartSize": 0.34, "EndSize": 0.03, "StartColor": [*SOUL[0], 0.9], "EndColor": [*SOUL[1], 0], "Blend": "Additive"}


def text(name, parent, anchor, position, size, font, align="Left", color=(0.94, 0.9, 0.82, 1), content="", face="AlegreyaSans-Medium"):
	entity(name, parent, UIRect={"AnchorMin": anchor, "AnchorMax": anchor, "Pivot": anchor, "Position": position, "Size": size},
		UIText={"Text": content, "Font": f"Assets/Fonts/{face}.ttf", "FontSize": font, "HorizontalAlign": align, "VerticalAlign": "Middle", "Color": list(color), "Shadow": True, "Wrap": True})


def button(name, parent, label, y, target, method, anchor=(0.5, 1), x=0, height=80):
	entity(name, parent, UIRect={"AnchorMin": list(anchor), "AnchorMax": list(anchor), "Pivot": list(anchor), "Position": [x, y], "Size": [420, height]}, UIImage={"Color": [0.5, 0.2, 0.08, 0.9]},
		UIButton={"NormalTint": [0.2, 0.3, 0.6, 0.9], "HighlightTint": [1, 1, 1, 1], "PressedTint": [0.7, 0.7, 0.7, 1], "Target": target, "OnClick": method},
		UIText={"Text": label, "Font": "Assets/Fonts/AlegreyaSans-Medium.ttf", "FontSize": 44, "HorizontalAlign": "Center", "VerticalAlign": "Middle", "Color": [0.96, 0.9, 0.8, 1]})


def write_menus(root, first, pauses):
	"""The settings panel and the script of all menus (Menu.lua); in a level the pause menu too."""
	screen = {"AnchorMin": [0, 0], "AnchorMax": [1, 1], "Size": [0, 0]}
	dark = {"UIImage": {"Color": [0.02, 0.02, 0.04, 0.82]}, "UIPanel": {"BlockInput": True}}
	entity("Menus", UIRect=screen, Script={"Script": "Assets/Scripts/Menu.lua", "Properties": {"Root": root, "First": first, "Pauses": pauses}})
	if pauses:
		entity("PausePanel", "Menus", UIRect={**screen, "Visible": False}, **dark)
		text("PauseTitle", "PausePanel", [0.5, 0.5], [0, -270], [900, 120], 92, "Center", (1, 0.86, 0.6, 1), "PAUSED", "Cinzel")
		for name, label, y, method in (("ResumeButton", "Resume", -110, "OnResume"), ("SettingsButton", "Settings", -10, "OnSettings"), ("LeaveButton", "Quit to Title", 90, "OnLeave")):
			button(name, "PausePanel", label, y, "Menus", method, (0.5, 0.5))
		text("PauseNote", "PausePanel", [0.5, 0.5], [0, 200], [900, 50], 30, "Center", (0.7, 0.68, 0.64, 1), "The game is saved at checkpoints and embers.")
	entity("SettingsPanel", "Menus", UIRect={**screen, "Visible": False}, **dark)
	text("SettingsTitle", "SettingsPanel", [0.5, 0.5], [0, -290], [900, 120], 80, "Center", (1, 0.86, 0.6, 1), "SETTINGS", "Cinzel")
	text("DifficultyLabel", "SettingsPanel", [0.5, 0.5], [-250, -180], [340, 50], 38, "Right", content="Difficulty")
	button("DifficultyButton", "SettingsPanel", "Normal", -180, "Menus", "OnDifficulty", (0.5, 0.5), 180, 56)
	for name, label, y, low, high, method in (("MusicSlider", "Music", -100, 0, 1, "OnMusic"), ("SoundSlider", "Sound", -20, 0, 1, "OnSound"), ("LookSlider", "Camera speed", 60, 0.2, 2, "OnLook")):
		text(f"{name}Label", "SettingsPanel", [0.5, 0.5], [-250, y], [340, 50], 38, "Right", content=label)
		entity(name, "SettingsPanel", UIRect={"AnchorMin": [0.5, 0.5], "AnchorMax": [0.5, 0.5], "Pivot": [0.5, 0.5], "Position": [180, y], "Size": [420, 36]},
			UISlider={"Min": low, "Max": high, "Value": 1, "Step": 0.05, "TrackColor": [0.12, 0.11, 0.14, 1], "FillColor": [0.75, 0.36, 0.12, 1], "HandleColor": [1, 0.86, 0.6, 1], "HandleWidth": 16, "Target": "Menus", "OnValueChanged": method})
	text("InvertBoxLabel", "SettingsPanel", [0.5, 0.5], [-250, 140], [340, 50], 38, "Right", content="Invert camera")
	entity("InvertBox", "SettingsPanel", UIRect={"AnchorMin": [0.5, 0.5], "AnchorMax": [0.5, 0.5], "Pivot": [0.5, 0.5], "Position": [-8, 140], "Size": [44, 44]},
		UICheckbox={"BoxColor": [0.12, 0.11, 0.14, 1], "CheckColor": [1, 0.7, 0.3, 1], "Target": "Menus", "OnValueChanged": "OnInvert"})
	button("BackButton", "SettingsPanel", "Back", 250, "Menus", "OnBack", (0.5, 0.5))


def write_music(track, fight=None, volume=0.6):
	source = {"Loop": True, "PlayOnStart": True, "Spatial": False, "Bus": "Music", "Stream": True, "Volume": 0, "Priority": 255}
	entity("Music", AudioSource={**source, "Clip": f"Assets/Music/{track}.opus"}, Script={"Script": "Assets/Scripts/Music.lua", "Properties": {"Volume": volume}})
	if fight:
		entity("Fight", "Music", AudioSource={**source, "Clip": f"Assets/Music/{fight}.opus", "PlayOnStart": False})


def write_hud(track, fight=None):
	write_music(track, fight)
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
	entity("BossPanel", "HUD", UIRect={"Visible": False, "AnchorMin": [0.5, 0], "AnchorMax": [0.5, 0], "Pivot": [0.5, 0], "Position": [0, 34], "Size": [900, 70]})
	text("BossName", "BossPanel", [0.5, 0], [0, 0], [900, 44], 34, "Center", (0.86, 0.74, 1, 1), face="Cinzel")
	for name, color in (("BossBack", [0.05, 0.04, 0.05, 0.75]), ("BossFill", [0.55, 0.22, 0.85, 1])):
		entity(name, "BossPanel", UIRect={"AnchorMin": [0, 1], "AnchorMax": [0, 1], "Pivot": [0, 1], "Position": [0, 0], "Size": [900, 18]}, UIImage={"Color": color})
	entity("Fade", "HUD", UIRect={"AnchorMin": [0, 0], "AnchorMax": [1, 1], "Size": [0, 0]}, UIImage={"Color": [0, 0, 0, 1]})
	write_menus("PausePanel", "ResumeButton", True)


def write_knight(x, z):
	entity("Knight", Transform=place(x, 0, z),
		Animator={"Mesh": "Assets/Models/Characters/Knight.glb", "StateMachine": "Assets/Animations/Knight.banimgraph", "MatchVelocity": True,
			"BlendSpaces": [locomotion("Walking_A", "Walking_Backwards", "Running_Strafe_Left", "Running_Strafe_Right", "Running_A", "Idle")],
			"HiddenNodes": [{"Node": node} for node in ("1H_Sword_Offhand", "Rectangle_Shield", "Round_Shield", "Spike_Shield", "2H_Sword")],
			"Layers": [{"Name": "Shield", "Clip": "Blocking", "Weight": 0, "Mask": [{"Joint": "spine"}]}],
			"Events": steps(("Running_A", (0.05, 0.45)), ("Walking_A", (0.05, 0.58)), ("Running_Strafe_Left", (0.05, 0.45)), ("Running_Strafe_Right", (0.05, 0.45)))},
		CapsuleCollider={"Radius": 0.45, "HalfHeight": 0.6, "Offset": [0, 1.07, 0]},
		CharacterController={"StepHeight": 0.35, "SlopeLimit": 50, "JumpGrace": 0.1, "Layer": "Player"},
		Script={"Script": "Assets/Scripts/Knight.lua"})
	entity("Camera", Transform=place(x, 3, z - 6), Camera={"FOV": 55, "Near": 0.1, "Far": 150, "Primary": True}, AudioListener={}, Script={"Script": "Assets/Scripts/OrbitCamera.lua"})
	entity("LockMarker", Transform=place(0, -50, 0, 0, [0.16, 0.16, 0.16]), Mesh={"Mesh": "builtin://Sphere", "CastShadows": False},
		Material={"AlbedoColor": [1, 0.5, 0.15, 1], "EmissiveColor": [1, 0.45, 0.1], "EmissiveIntensity": 6})


def write_light(moon=1.5, sky=0.12):
	entity("Moon", Transform={"Rotation": [-58, 32, 0]}, DirectionalLight={"Color": [0.55, 0.66, 1.0], "Intensity": moon, "CastShadows": True, "ShadowSoftness": 1.5})
	entity("Sky", SkyLight={"Intensity": sky, "ShowBackground": True})
	entity("PostProcessing", PostProcess={"Tonemapper": "ACES", "Exposure": 1.25, "SSAOEnabled": True, "BloomEnabled": True, "BloomThreshold": 1.2, "BloomIntensity": 0.12, "FXAAEnabled": True})


def write_brazier(x, z, guards, y=0.0):
	name = "Brazier"
	entity(name, Transform=place(x, y, z), Mesh={"Mesh": f"{DUNGEON}column.glb"}, RigidBody={"Type": "Static"}, BoxCollider={"HalfExtents": [0.4, 0.7, 0.4], "Offset": [0, 0.7, 0]},
		Script={"Script": "Assets/Scripts/Brazier.lua", "Properties": {"Guards": guards}})
	entity("Fire", name, Transform=place(0, 1.5, 0), ParticleEmitter=flame(0.3, 70, 0.7, False))
	entity("Glow", name, Transform=place(0, 2.4, 0), PointLight={"Color": [1.0, 0.55, 0.2], "Intensity": 0, "Radius": 18, "CastShadows": True})


def gatehouse():
	command("scene.new", name="Gatehouse", empty=True)
	entity("Game", Script={"Script": "Assets/Scripts/Game.lua", "Properties": {"Title": "The Gatehouse", "Objective": "Find a way through the gatehouse",
		"Next": "Assets/Scenes/Crypt.bscene", "Farewell": "THE CRYPT LIES BELOW"}})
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
	write_brazier(0, 53.4, "Ember")

	level.key(-16.2, 25.2)
	level.heart(0.9, 38.0)
	level.trigger("NoticeMove", "Notice", 0, 4.6, [2, 1, 1], {"Hint": "WASD or left stick to move, mouse or right stick to look. The doorway ahead leads into the gatehouse."})
	level.trigger("NoticeFight", "Notice", 0, 10.6, [1.6, 1, 0.8], {"Hint": "Left click or RB strikes: three in a row hit hardest. Right click or LB raises the shield. Shift or B dodges."})
	level.trigger("NoticeHall", "Notice", 0, 19.2, [1.6, 1, 0.8], {"Hint": "Tab or the right stick button locks on to an enemy. R or X drinks from a flask.", "Objective": "Find the key to the ember hall"})
	level.trigger("NoticeEmber", "Notice", 0, 43.0, [1.6, 1, 0.8], {"Hint": "A dead ember, and those who guard it.", "Objective": "Defeat the guards and rekindle the ember", "Checkpoint": True})
	level.trigger("NoticeEnd", "Notice", 0, 65.5, [1.6, 1, 1], {"Event": "LevelDone", "Objective": "Go down into the crypt"})
	write_hud("Dungeon")
	command("scene.save", path="Assets/Scenes/Gatehouse.bscene")


def crypt():
	command("scene.new", name="Crypt", empty=True)
	entity("Game", Script={"Script": "Assets/Scripts/Game.lua", "Properties": {"Title": "The Crypt", "Objective": "Find a way through the crypt",
		"Next": "Assets/Scenes/FloodedHalls.bscene", "Farewell": "THE WATER WAITS"}})
	write_light(0.8, 0.11)
	level = Level([
		"         .          ",  # 21
		"         .          ",  # 20  the way to the flooded halls
		"        ...         ",  # 19
		"        ...         ",  # 18  the second ember
		"        ...         ",  # 17
		"         .          ",  # 16
		"      .......       ",  # 15
		"      .......       ",
		"      .......       ",  # 13  the ossuary, where the dead lie in wait
		"      .......       ",
		"      .......       ",  # 11
		"         .          ",
		"         .          ",  # 9
		" ....  .....    ....",  # 8
		" ....  .....    ....",  # 7   the lamp room, the sealed hall, the gallery of bolts
		" ...........xxxx....",  # 6
		" ....  .....    ....",  # 5
		"       .....     ...",  # 4   a nook behind the gallery
		"         .          ",
		"         .          ",  # 2
		"        ...         ",
		"        ...         ",  # 0   the landing
	], 9, ((0.42, 0.85, 0.72), (0.35, 0.95, 0.7), (0.05, 0.3, 0.45)), (34, 13))
	level.door(0, 1, "N")
	level.door(0, 3, "N")
	level.door(-3, 6, "E")
	level.door(2, 6, "E")
	level.door(0, 8, "N", "LampsLit,GallerySeal", "Sealed. Two flames are missing: one to the west, one to the east.")
	level.door(0, 10, "N", "OssuaryDead", "", "Sprung")
	level.door(0, 15, "N", "OssuaryDead", "It will not move while the dead walk.")
	level.door(0, 19, "N", "BrazierLit", "The ember is dark. The door stays shut.")
	level.door(8, 4, "N")
	level.wall(9, 4, "N")
	level.wall(10, 4, "N")
	level.build()
	level.spikes([0.0, 2.4, 1.6, 0.8])

	for column, row, side, shadows in ((-1, 1, "W", True), (1, 0, "E", False), (0, 3, "W", False), (-2, 8, "N", False), (2, 8, "N", False), (-1, 4, "S", True), (1, 4, "S", False),
			(-8, 7, "W", False), (-5, 5, "S", True), (3, 6, "N", False), (6, 6, "S", False), (10, 8, "N", False), (7, 8, "N", True), (10, 4, "E", False),
			(0, 9, "E", False), (-3, 13, "W", True), (3, 13, "E", True), (-2, 11, "S", False), (2, 11, "S", False), (-2, 15, "N", False), (2, 15, "N", False), (-1, 19, "N", False), (1, 19, "N", False), (0, 20, "E", False)):
		level.torch(column, row, side, shadows)

	for piece, x, z, yaw in (
		# The landing and the sealed hall.
		("barrel_small", -4.9, 4.8, 0), ("pillar_decorated", -4, 20, 0), ("pillar_decorated", 4, 20, 0), ("pillar_decorated", -4, 28, 0), ("pillar_decorated", 4, 28, 0),
		("rubble_half", 8.8, 16.2, 180), ("shelves", -8.7, 31.0, 90),
		# The lamp room.
		("shelves", -21.0, 33.2, 180), ("shelves", -27.0, 33.2, 180), ("table_medium_broken", -20.4, 20.4, 20),
		# The gallery: things to hide behind.
		("crates_stacked", 30.6, 26.6, 10), ("box_stacked", 36.6, 20.0, 0), ("pillar_decorated", 34, 30, 0), ("barrel_large", 40.6, 19.4, 0), ("barrel_small_stack", 40.8, 14.8, 0),
		# The ossuary.
		("pillar_decorated", -6, 48, 0), ("pillar_decorated", 6, 48, 0), ("pillar_decorated", -6, 56, 0), ("pillar_decorated", 6, 56, 0),
	):
		level.piece(piece, x, z, yaw, solid=True)
	for piece, x, y, z, yaw in (("banner_shield_red", -2.6, 0, 33.4, 180), ("banner_shield_red", 2.6, 0, 33.4, 180), ("sword_shield_broken", 13.4, 2.4, 52, 270), ("sword_shield_broken", -13.4, 2.4, 52, 90),
			("banner_thin_red", -4, 0, 77.4, 180), ("banner_thin_red", 4, 0, 77.4, 180), ("candle_triple", -1.6, 0, 71.0, 0), ("candle_lit", 1.5, 0, 71.2, 0), ("candle_triple", 1.2, 0, 73.4, 40)):
		level.piece(piece, x, z, yaw, y)

	write_knight(0, 0.4)
	# The sealed hall, and the two flames of its door.
	level.enemy("Minion", -5.4, 25.0, 150, "Hall", "Floor")
	level.enemy("Minion", 5.2, 27.0, 210, "Hall", "Floor")
	level.enemy("Minion", 0.8, 30.0, 180, "Hall", "Standing")
	for x, flag in ((-2.4, "LampsLit"), (2.4, "GallerySeal")):
		level.lamp(f"Seal{flag}", "Seal", x, 32.4, {"Flag": flag})

	# The lamps burn in the order of the mourners (the candles) before them.
	level.trigger("LampPlaque", "Plaque", -19.6, 27.0, [0.4, 0.9, 0.4], {"Text": "\"Light our lamps as we were laid to rest: the least mourned first.\""})
	level.piece("column", -19.6, 27.0, solid=True)
	for place_in_order, x, z in ((3, -30.4, 20.8), (1, -30.4, 30.4), (4, -24.6, 31.4), (2, -24.6, 19.8)):
		level.lamp(f"Lamp{place_in_order}", "Lamp", x, z, {"Place": place_in_order})
		for i in range(place_in_order):
			level.piece("candle_lit", x + 0.95, z + (i - (place_in_order - 1) / 2) * 0.5)
	level.enemy("Minion", -32.0, 26.0, 90, "Mourners", "Floor", WakesOn="LampsWrong")
	level.enemy("Minion", -27.6, 25.6, 90, "Mourners", "Floor", WakesOn="LampsWrong")
	level.enemy("Sentinel", -21.4, 23.0, 60, "Keepers", "Standing")

	# The gallery: spikes on the way in, then bolts.
	level.enemy("Archer", 40.0, 24.0, 270, "Gallery")
	level.enemy("Archer", 39.0, 31.6, 240, "Gallery")
	level.enemy("Minion", 33.6, 22.6, 270, "Gallery", "Floor")
	level.lever("GalleryLever", 41.2, 28.0, 270, {"Flag": "GallerySeal", "Action": "Break the seal", "Hint": "A flame wakes at the sealed door."})
	level.chest(36.0, 14.9, 0)
	level.enemy("Minion", 38.6, 17.0, 300, "Nook", "Floor")
	level.heart(32.4, 32.4)

	# The ossuary: the first wave wakes when the gate falls, the second when the first is beaten.
	level.enemy("Minion", -7.4, 53.0, 150, "Wave1", "Floor", WakesOn="OssuaryEntered")
	level.enemy("Minion", 7.4, 53.0, 210, "Wave1", "Floor", WakesOn="OssuaryEntered")
	level.enemy("Sentinel", 0, 57.0, 180, "Wave1", "Standing", WakesOn="OssuaryEntered")
	level.enemy("Archer", -10.6, 59.0, 150, "Ossuary", "Floor", WakesOn="Wave1Dead")
	level.enemy("Archer", 10.6, 59.0, 210, "Ossuary", "Floor", WakesOn="Wave1Dead")
	level.enemy("Warrior", 0, 60.6, 180, "Ossuary", "Standing", WakesOn="Wave1Dead")
	write_brazier(0, 72.4, "Ossuary")
	level.heart(-1.0, 36.6)
	level.heart(1.0, 64.0)

	level.trigger("NoticeHall", "Notice", 0, 13.0, [1.6, 1, 0.8], {"Objective": "Break the two seals of the great door", "Checkpoint": True, "Rest": True})
	level.trigger("NoticeSpikes", "Notice", 9.6, 24.0, [0.8, 1, 1.6], {"Hint": "The floor has teeth. Watch them, then run with the wave."})
	level.trigger("NoticeGallery", "Notice", 29.6, 24.0, [1.6, 1, 1.0], {"Hint": "A raised shield stops bolts too.", "Checkpoint": True, "Rest": True}, yaw=90)
	level.trigger("NoticeOssuary", "Notice", 0, 37.4, [1.6, 1, 0.8], {"Hint": "Beyond this door, bones lie too neatly.", "Objective": "Cross the ossuary", "Checkpoint": True, "Rest": True})
	level.trigger("OssuaryTrap", "Notice", 0, 46.0, [6, 1, 1.0], {"Event": "Sprung", "Flag": "OssuaryEntered", "Again": True})
	level.trigger("NoticeEmber", "Notice", 0, 67.0, [1.6, 1, 0.8], {"Objective": "Rekindle the second ember"})
	level.trigger("NoticeEnd", "Notice", 0, 82.0, [1.6, 1, 1], {"Event": "LevelDone", "Objective": "Follow the sound of water"})
	write_hud("Shrine")
	command("scene.save", path="Assets/Scenes/Crypt.bscene")


def flooded_halls():
	command("scene.new", name="FloodedHalls", empty=True)
	entity("Game", Script={"Script": "Assets/Scripts/Game.lua", "Properties": {"Title": "The Flooded Halls", "Objective": "Find the drowned ember",
		"Next": "Assets/Scenes/Keep.bscene", "Farewell": "THE KEEP AWAITS"}})
	write_light(1.0, 0.11)
	level = Level([
		"     .......          ",  # 14
		"  .......... ...      ",  # 13  the winch room, the north hall and the key room
		"  ..........x...      ",  # 12
		"     .......          ",  # 11
		"        .             ",  # 10
		" oooo.......ooooo     ",  # 9   the cistern, the north bank and the drowned chapel
		" ooooooooooooooooo>.. ",  # 8   the canal between the banks, and the way out
		" oooooooooovooooo     ",  # 7
		" v..........ooooo     ",  # 6   the gallery and the south bank
		" ....   .             ",  # 5
		"        .             ",  # 4
		"      .....           ",  # 3
		"      .....           ",  # 2   the ankle-deep hall
		"      .....           ",  # 1
		"        .             ",  # 0
	], 8, ((0.55, 0.72, 1.0), (0.45, 0.65, 1.0), (0.08, 0.14, 0.5)), (44, 15))
	level.door(0, 0, "N")
	level.door(0, 3, "N")
	level.door(0, 5, "N")
	# The cistern and the chapel are cut off from the canal but for a door each, and from the banks above.
	level.door(-4, 8, "E")
	level.wall(-4, 7, "E")
	level.wall(-4, 9, "E")
	level.door(-4, 6, "E", "Sluice1", "It is barred from the other side.")
	level.door(3, 8, "E", "Sluice2", "A drowned chapel lies behind this door. A winch must hold it shut.")
	for row in (6, 7, 9):
		level.wall(3, row, "E")
	level.door(0, 9, "N")
	level.door(0, 10, "N")
	level.door(-4, 12, "E", "Key", "Locked. Someone in these halls keeps the key to the winch.")
	level.wall(-4, 13, "E")
	level.door(3, 12, "E")
	level.door(8, 8, "E", "BrazierLit", "The ember is dark. The door stays shut.")
	level.build()
	level.spikes([0.0])

	for column, row, side, shadows in ((0, 0, "E", False), (-2, 2, "W", True), (2, 2, "E", False), (0, 4, "W", False), (-3, 6, "S", False), (3, 6, "S", True), (-7, 9, "N", False), (-5, 9, "N", True), (-5, 5, "S", False),
			(-2, 9, "N", False), (2, 9, "N", True), (-2, 14, "N", False), (2, 14, "N", True), (-2, 11, "S", False), (2, 11, "S", False), (-5, 13, "N", False), (6, 13, "N", False), (4, 9, "N", False), (8, 9, "N", True), (4, 6, "S", True), (8, 6, "S", False), (9, 8, "S", False), (11, 8, "N", False)):
		level.torch(column, row, side, shadows)

	for piece, x, y, z, yaw in (
		("rubble_half", 8.8, 0, 5.0, 90), ("barrel_large", -8.8, 0, 12.6, 0), ("barrel_small_stack", 8.6, 0, 12.4, 0), ("pillar_decorated", -4, 0, 8, 0), ("pillar_decorated", 4, 0, 8, 0),
		("rubble_large", -28.2, -4, 36.2, 0), ("pillar_decorated", -22, -4, 32, 0), ("keg", -16.6, 0, 19.6, 0),
		("crates_stacked", -12.0, 0, 45.0, 0), ("pillar_decorated", -6, 0, 48, 0), ("pillar_decorated", 6, 0, 48, 0), ("pillar_decorated", -6, 0, 54, 0), ("pillar_decorated", 6, 0, 54, 0), ("box_stacked", 12.0, 0, 56.4, 0),
		("shelves", 24.0, 0, 53.2, 180), ("barrel_small", 28.8, 0, 47.4, 0), ("shelves", -24.0, 0, 53.2, 180),
		("pillar_decorated", 20, -4, 26, 0), ("pillar_decorated", 28, -4, 26, 0), ("pillar_decorated", 20, -4, 34, 0), ("pillar_decorated", 28, -4, 34, 0), ("rubble_half", 32.6, -4, 25.0, 0),
	):
		level.piece(piece, x, z, yaw, y, solid=True)
	for piece, x, y, z, yaw in (("banner_thin_red", -4, 0, 57.4, 180), ("banner_thin_red", 4, 0, 57.4, 180), ("sword_shield_broken", 33.4, -1.6, 30, 270), ("candle_triple", 22.6, -4, 31.2, 0), ("candle_lit", 25.4, -4, 29.0, 0)):
		level.piece(piece, x, z, yaw, y)

	# The water over the sunken part, a puddle in the first hall, and the raft.
	def water(name, x, y, z, width, depth, script=None):
		entity(name, Transform=place(x, y, z, 0, [width, 0.02, depth]), Mesh={"Mesh": "builtin://Cube", "CastShadows": False},
			Material={"AlbedoColor": [0.05, 0.2, 0.24, 0.72], "Roughness": 0.08, "NormalMap": "Assets/Textures/Ripples.png", "UVScale": [width / 9, depth / 9]}, **(script or {}))

	water("Water", 4, -3.88, 30, 68, 16, {"Script": {"Script": "Assets/Scripts/Water.lua", "Properties": {"RaisedBy": "Sluice1", "LoweredBy": "Sluice2"}}})
	water("Puddle", 0, 0.13, 8, 19.4, 11.4)
	entity("Raft", Transform=place(0, -3.72, 30), RigidBody={"Type": "Kinematic"}, BoxCollider={"HalfExtents": [2, 0.14, 3.88], "Offset": [0, -0.14, 0]})
	for i, z in enumerate((-1.94, 1.94)):
		entity(f"RaftDeck{i + 1}", "Raft", Transform=place(0, -0.05, z, 0, [1, 1.4, 0.97]), Mesh={"Mesh": f"{DUNGEON}floor_wood_large_dark.glb"})

	write_knight(0, 0)
	level.enemy("Sentinel", 0.5, 10.0, 180, "Entry")
	level.enemy("Minion", -6.0, 9.6, 150, "Entry", "Floor")
	level.enemy("Minion", 6.4, 8.6, 210, "Entry", "Floor")
	# The dry canal and the cistern.
	level.enemy("Minion", 4.6, 31.4, 200, "Canal", "Floor", -4)
	level.enemy("Minion", -7.6, 28.4, 90, "Canal", "Floor", -4)
	level.enemy("Sentinel", -21.4, 28.4, 90, "Cistern", "", -4)
	level.enemy("Minion", -25.0, 34.4, 120, "Cistern", "Floor", -4)
	level.enemy("Archer", -20.0, 23.0, 0, "Gallery")
	level.lever("SluiceLever", -21.6, 25.0, 180, {"Flag": "Sluice1", "Action": "Open the sluice", "Hint": "Water roars into the canal, and something wooden groans."})
	level.heart(-27.4, 20.4)
	# Across the water.
	level.enemy("Sentinel", -2.6, 50.0, 180, "North")
	level.enemy("Minion", 2.6, 50.0, 180, "North")
	level.enemy("Archer", 0, 56.6, 180, "North")
	level.heart(-10.4, 57.0)
	level.enemy("Minion", 25.0, 48.4, 270, "Keep", "Standing")
	level.enemy("Minion", 27.8, 51.8, 240, "Keep", "Floor")
	level.key(28.4, 49.6)
	level.enemy("Warrior", -21.0, 50.0, 90, "Winch", "Standing")
	level.lever("WinchLever", -24.8, 50.0, 90, {"Flag": "Sluice2", "Action": "Turn the winch", "Hint": "The water drains. Below, a chapel door swings open."})
	# The drowned chapel.
	level.enemy("Sentinel", 21.6, 28.0, 270, "Drowned", "Standing", -4)
	level.enemy("Sentinel", 21.6, 32.0, 270, "Drowned", "Standing", -4)
	level.enemy("Archer", 31.0, 25.6, 270, "Chapel", "Floor", -4, WakesOn="DrownedDead")
	level.enemy("Archer", 31.0, 34.6, 270, "Chapel", "Floor", -4, WakesOn="DrownedDead")
	level.enemy("Warrior", 28.6, 30.0, 270, "Chapel", "Standing", -4, WakesOn="DrownedDead")
	write_brazier(24.4, 30, "Chapel", -4)

	level.trigger("NoticeEntry", "Notice", 0, 3.6, [1.6, 1, 0.8], {"Hint": "A sentinel's shield turns light blows. The third of a combo breaks through, and so does striking as it strikes."})
	level.trigger("NoticeBank", "Notice", 0, 23.0, [1.6, 1, 0.8], {"Hint": "The canal lies dry. Stairs lead down on the left.", "Objective": "Find a way across the canal", "Checkpoint": True, "Rest": True})
	level.trigger("NoticeCross", "Notice", 0, 36.6, [2.0, 1, 0.8], {"Objective": "Find what drowned the ember", "Checkpoint": True, "Rest": True})
	level.trigger("NoticeNorth", "Notice", 0, 41.0, [1.6, 1, 0.8], {"Objective": "Find the winch, and the key to it"})
	level.trigger("NoticeChapel", "Notice", 11.4, 32.0, [1.6, 1, 0.8], {"After": "Sluice2", "Objective": "Free the drowned ember", "Checkpoint": True, "Rest": True}, y=-4, yaw=90)
	level.trigger("NoticeEnd", "Notice", 47.6, 32.0, [1, 1, 1.6], {"Event": "LevelDone", "Objective": "The keep lies above"})
	write_hud("Cavern")
	command("scene.save", path="Assets/Scenes/FloodedHalls.bscene")


def keep():
	command("scene.new", name="Keep", empty=True)
	entity("Game", Script={"Script": "Assets/Scripts/Game.lua", "Properties": {"Title": "The Keep", "Objective": "Find the throne room",
		"Next": "Assets/Scenes/Ending.bscene", "Farewell": "THE KEEP IS WARM AGAIN", "EndsAtEmber": True}})
	write_light(1.0, 0.12)
	level = Level([
		"      .......        ",  # 19  the throne room
		"      .......        ",
		"      .......        ",
		"      .......        ",  # 16
		"      .......        ",
		"      .......        ",
		"      .......        ",  # 13
		"         .           ",
		"        ...          ",  # 11  the last rest
		"        ...          ",
		"         .           ",  # 9
		"      .......    ....",  # 8
		"..... .......    ....",  # 7
		"..... .......xxxx....",  # 6   the barracks, the great hall, the gallery
		".............    ....",  # 5
		"..... .......    ....",  # 4
		"      .......        ",  # 3
		"         .           ",
		"        ...          ",
		"        ...          ",  # 0   the stairs' head
	], 9, ((0.72, 0.42, 1.0), SOUL[0], SOUL[1]), (38, 13))
	level.door(0, 1, "N")
	level.door(0, 2, "N")
	level.door(-4, 5, "E", "GuardDead", "Barred, while the guard still stands.")
	level.door(-5, 5, "E")
	level.door(3, 6, "E", "Key", "Locked. The captain keeps the key, in the barracks.")
	level.door(7, 6, "E")
	level.door(0, 8, "N", "ThroneUnbarred", "A bar holds it from within. Its chain runs off to the east.")
	level.door(0, 9, "N")
	level.door(0, 12, "N", "ThroneDead", "", "Sprung")
	level.build()
	level.spikes([0.0, 1.6, 0.0, 1.6])

	for column, row, side, shadows in ((-1, 0, "W", False), (1, 1, "E", False), (0, 2, "E", False), (-3, 3, "W", True), (3, 4, "E", True), (-3, 7, "W", False), (3, 8, "E", False), (-2, 8, "N", False), (2, 8, "N", False),
			(-9, 6, "W", True), (-7, 7, "N", False), (-6, 4, "S", False), (5, 6, "N", False), (7, 6, "S", False), (9, 8, "N", False), (11, 6, "E", True), (9, 4, "S", False),
			(-1, 10, "W", False), (1, 11, "E", True), (0, 12, "W", False),
			(-3, 14, "W", False), (3, 14, "E", False), (-3, 17, "W", True), (3, 17, "E", True), (-2, 13, "S", False), (2, 13, "S", False), (-1, 19, "N", False), (1, 19, "N", False)):
		level.torch(column, row, side, shadows)

	for piece, x, z, yaw in (
		# The great hall and its tables.
		("pillar_decorated", -6, 16, 0), ("pillar_decorated", 6, 16, 0), ("pillar_decorated", -6, 28, 0), ("pillar_decorated", 6, 28, 0),
		("table_long_decorated_A", -10, 16, 0), ("table_long_broken", 10.4, 16, 10), ("stool", -8.4, 15.2, 0), ("stool", -11.7, 17.0, 0), ("rubble_half", 12.6, 32.6, 180),
		# The barracks.
		("bed_floor", -36.6, 16.4, 0), ("bed_floor", -33.6, 16.4, 0), ("bed_floor", -30.6, 16.4, 0), ("trunk_large_A", -36.4, 28.8, 180), ("shelves", -28, 29.2, 180), ("table_medium_broken", -22, 27.0, 20),
		# The gallery.
		("crates_stacked", 34, 20.4, 10), ("box_stacked", 38.4, 29.6, 0), ("barrel_large", 44.4, 15.6, 0), ("barrel_small_stack", 44.6, 32.4, 0),
		# The throne room: something to stand behind when the bolts fly.
		("pillar_decorated", -6, 57, 0), ("pillar_decorated", 6, 57, 0), ("pillar_decorated", -6, 68, 0), ("pillar_decorated", 6, 68, 0),
	):
		level.piece(piece, x, z, yaw, solid=True)
	for piece, x, y, z, yaw in (("banner_red", -4, 0, 33.4, 180), ("banner_red", 4, 0, 33.4, 180), ("banner_shield_red", -13.4, 0, 28, 90), ("banner_shield_red", 13.4, 0, 28, 270), ("sword_shield", -38.0, 2.2, 20, 90),
			("banner_patternA_red", -2.6, 0, 77.4, 180), ("banner_patternA_red", 2.6, 0, 77.4, 180), ("banner_thin_red", -8, 0, 77.4, 180), ("banner_thin_red", 8, 0, 77.4, 180),
			("candle_triple", -3.4, 0, 74.6, 0), ("candle_triple", 3.4, 0, 74.6, 60), ("candle_lit", -4.2, 0, 73.6, 0), ("candle_lit", 4.1, 0, 73.8, 0), ("candle_triple", -2.6, 0, 44.6, 0), ("candle_lit", 2.8, 0, 44.4, 0)):
		level.piece(piece, x, z, yaw, y)

	write_knight(0, 0)
	# The great hall: the guard, and those who lie under its tables.
	level.enemy("Sentinel", -3.0, 23.0, 180, "Watch")
	level.enemy("Sentinel", 3.0, 23.0, 180, "Watch")
	level.enemy("Archer", 0, 31.6, 180, "Watch")
	level.enemy("Warrior", 0, 29.0, 180, "Guard", "Standing", WakesOn="WatchDead")
	level.enemy("Minion", -10.6, 24.0, 90, "Guard", "Floor", WakesOn="WatchDead")
	level.enemy("Minion", 10.6, 24.0, 270, "Guard", "Floor", WakesOn="WatchDead")
	level.heart(-12.4, 32.4)
	# The barracks.
	level.enemy("Warrior", -31.0, 22.4, 90, "Barracks", "Standing")
	level.enemy("Minion", -25.0, 26.0, 120, "Barracks", "Floor")
	level.enemy("Minion", -27.0, 17.0, 60, "Barracks", "Floor")
	level.key(-35.4, 22.4)
	level.chest(-22.0, 15.0, 0)
	# The gallery.
	level.enemy("Archer", 42.4, 20.0, 270, "Gallery")
	level.enemy("Archer", 42.4, 28.0, 270, "Gallery")
	level.enemy("Sentinel", 36.6, 24.6, 270, "Gallery")
	level.lever("ThroneLever", 44.4, 24.0, 270, {"Flag": "ThroneUnbarred", "Action": "Draw the bar", "Hint": "A chain rattles through the walls. The throne room's door gives way."})
	level.heart(32.0, 32.4)
	level.heart(-3.0, 38.4)

	# The throne, and who sits on it.
	entity("Throne", Transform=place(0, 0, 75.2, 180, [1.9, 1.5, 1.5]), Mesh={"Mesh": f"{DUNGEON}chair.glb"})
	entity("Necromancer", Transform=place(0, 0, 74.4, 180, [1.3] * 3),
		Animator={"Mesh": "Assets/Models/Characters/Skeleton_Mage.glb", "StateMachine": "Assets/Animations/Necromancer.banimgraph", "MatchVelocity": True,
			"BlendSpaces": [locomotion("Walking_D_Skeletons", "Walking_Backwards", "Running_Strafe_Left", "Running_Strafe_Right", "Running_A", "Idle_Combat")]},
		CapsuleCollider={"Radius": 0.45, "HalfHeight": 0.6, "Offset": [0, 1.07, 0]}, CharacterController={"StepHeight": 0.35, "SlopeLimit": 50, "Layer": "Enemy"},
		PointLight={"Color": list(SOUL[0]), "Intensity": 9, "Radius": 7}, Script={"Script": "Assets/Scripts/Necromancer.lua"})
	entity("Staff", "Necromancer", Mesh={"Mesh": "Assets/Models/Weapons/Skeleton_Staff.glb"}, BoneAttachment={"Joint": "handslot.r"})
	entity("Ward", "Necromancer", Transform=place(0, 1.1, 0, 0, [3.0, 3.0, 3.0]), Mesh={"Mesh": "builtin://Sphere", "CastShadows": False}, Material={**SOULFIRE, "AlbedoColor": [0.5, 0.25, 0.95, 0.28], "EmissiveIntensity": 0.7, "Roughness": 0.2})
	entity("Burst", "Necromancer", Transform=place(0, 1.0, 0), ParticleEmitter=burst(0.5))
	write_brazier(0, 64, "Throne")

	level.trigger("NoticeHall", "Notice", 0, 8.0, [1.6, 1, 0.8], {"Hint": "The great hall. They are awake, and they are waiting.", "Checkpoint": True, "Rest": True})
	level.trigger("NoticeBarracks", "Notice", -16, 20, [0.8, 1, 1.6], {"After": "GuardDead", "Objective": "Find the captain's key", "Checkpoint": True, "Rest": True}, yaw=270)
	level.trigger("NoticeSpikes", "Notice", 13.0, 24, [0.6, 1, 1.4], {"After": "BarracksDead", "Objective": "Unbar the throne room", "Checkpoint": True, "Rest": True}, yaw=90)
	level.trigger("NoticeThrone", "Notice", 0, 42.0, [3, 1, 0.8], {"Hint": "It is cold here. Something waits beyond that door.", "Objective": "Face the Necromancer", "Checkpoint": True, "Rest": True})
	level.trigger("ThroneTrap", "Notice", 0, 53.5, [6, 1, 1.0], {"Event": "Sprung", "Again": True})
	write_hud("Dungeon", "Boss")
	command("scene.save", path="Assets/Scenes/Keep.bscene")


def ending():
	command("scene.new", name="Ending", empty=True)
	entity("Ending", Script={"Script": "Assets/Scripts/Ending.lua"})
	entity("Sun", Transform={"Rotation": [-24, 40, 0]}, DirectionalLight={"Color": [1.0, 0.78, 0.52], "Intensity": 3.2, "CastShadows": True, "ShadowSoftness": 1.5})
	entity("Sky", SkyLight={"Intensity": 0.45, "ShowBackground": True})
	entity("PostProcessing", PostProcess={"Tonemapper": "ACES", "Exposure": 1.2, "SSAOEnabled": True, "BloomEnabled": True, "BloomThreshold": 1.2, "BloomIntensity": 0.12, "FXAAEnabled": True})
	level = Level([".....", ".....", "....."], 2)
	level.build()
	for piece, x, z, yaw in (("pillar_decorated", -5.4, 8.4, 0), ("pillar_decorated", 5.4, 8.4, 0), ("banner_red", -3, 9.4, 180), ("banner_red", 3, 9.4, 180), ("rubble_half", 8.4, 8.6, 180), ("sword_shield", 0, 9.4, 180)):
		level.piece(piece, x, z, yaw, 2.2 if piece == "sword_shield" else 0)
	entity("Hero", Transform=place(-1.5, 0, 5.4, 160), Animator={"Mesh": "Assets/Models/Characters/Knight.glb", "Clip": "Cheer",
		"HiddenNodes": [{"Node": node} for node in ("1H_Sword_Offhand", "Rectangle_Shield", "Round_Shield", "Spike_Shield", "2H_Sword")]})
	entity("Ember", Transform=place(1.2, 0, 6.4), Mesh={"Mesh": f"{DUNGEON}column.glb"})
	entity("Fire", "Ember", Transform=place(0, 1.5, 0), ParticleEmitter=flame(0.3, 70, 0.7))
	entity("Glow", "Ember", Transform=place(0, 2.4, 0), PointLight={"Color": [1.0, 0.55, 0.2], "Intensity": 40, "Radius": 14, "CastShadows": True}, Script={"Script": "Assets/Scripts/Torch.lua"})
	entity("Camera", Transform={"Translation": [0, 2.3, -1.2], "Rotation": [-4, 180, 0]}, Camera={"FOV": 52, "Near": 0.1, "Far": 60, "Primary": True}, AudioListener={})
	entity("Credits", UIRect={"AnchorMin": [0, 0], "AnchorMax": [1, 1], "Size": [0, 0]})
	text("EndTitle", "Credits", [0.5, 0], [0, 60], [1500, 120], 92, "Center", (1, 0.86, 0.6, 1), "THE EMBERS BURN", "Cinzel")
	text("FiguresText", "Credits", [0.5, 0], [0, 180], [1500, 50], 38, "Center")
	text("ThanksText", "Credits", [0.5, 1], [0, -150], [1800, 130], 32, "Center", (1, 0.97, 0.9, 1),
		"Models: Kay Lousberg     Sounds: Kenney, rubberduck     Music: Juhani Junkala, yd, qubodup, Paul Wortmann, Joth\nMade with Suevite. Thank you for playing.")
	button("LeaveButton", "Credits", "To the Title", -40, "Ending", "OnLeave")
	write_music("Title", volume=0.7)
	command("scene.save", path="Assets/Scenes/Ending.bscene")


def title():
	command("scene.new", name="Title", empty=True)
	entity("Title", Script={"Script": "Assets/Scripts/Title.lua"})
	write_light(0.6, 0.06)
	level = Level(["...", "...", "..."], 1)
	level.build()
	for piece, x, z, yaw in (("pillar_decorated", -3.4, 8.6, 0), ("pillar_decorated", 3.4, 8.6, 0), ("candle_triple", -1.3, 6.2, 0), ("candle_lit", 1.4, 6.0, 0), ("sword_shield_broken", 0, 9.4, 180)):
		level.piece(piece, x, z, yaw, 2.4 if piece == "sword_shield_broken" else 0)
	entity("Ember", Transform=place(0, 0, 7.0), Mesh={"Mesh": f"{DUNGEON}column.glb"})
	entity("Fire", "Ember", Transform=place(0, 1.5, 0), ParticleEmitter=flame(0.3, 70, 0.7))
	entity("Glow", "Ember", Transform=place(0, 2.4, 0), PointLight={"Color": [1.0, 0.55, 0.2], "Intensity": 55, "Radius": 16, "CastShadows": True}, Script={"Script": "Assets/Scripts/Torch.lua"})
	entity("Camera", Transform={"Translation": [0, 2.3, -1.6], "Rotation": [-2, 180, 0]}, Camera={"FOV": 50, "Near": 0.1, "Far": 60, "Primary": True}, AudioListener={})
	write_menus("Menu", "NewButton", False)
	entity("Menu", UIRect={"AnchorMin": [0, 0], "AnchorMax": [1, 1], "Size": [0, 0]})
	text("TitleText", "Menu", [0.5, 0], [0, 110], [1500, 180], 150, "Center", (1, 0.86, 0.6, 1), "EMBERFALL", "Cinzel")
	for name, label, y, target, method in (("ContinueButton", "Continue", -390, "Title", "OnContinue"), ("NewButton", "New Game", -290, "Title", "OnNew"), ("SettingsButton", "Settings", -190, "Menus", "OnSettings"),
			("QuitButton", "Quit", -90, "Title", "OnQuit")):
		button(name, "Menu", label, y, target, method)
	write_music("Title", volume=0.7)
	command("scene.save", path="Assets/Scenes/Title.bscene")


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
	crypt()
	flooded_halls()
	keep()
	ending()
	title()
	# A fine step: nothing smooths motion between physics steps, so at 60 the knight stutters on a 120 Hz display.
	command("project.set", fixedTimestep=1 / 240)
	command("project.set", startScene="Assets/Scenes/Title.bscene", icon="Assets/Textures/Icon.png")
	lines = ",\n".join("\t" + json.dumps(request) for request in requests)
	(ROOT / "build_scene.json").write_text(f"[\n{lines}\n]\n", encoding="utf-8")
	print(f"{len(requests)} requests")


if __name__ == "__main__":
	main()

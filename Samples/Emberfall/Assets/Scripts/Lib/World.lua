-- What the scripts of a level share: who fights whom, what can be used, and how a blow finds its targets.
-- Scripts reach it with require("Assets.Scripts.Lib.World"). The module outlives a scene: whoever enters a table in
-- OnCreate leaves it in OnDestroy.
local World = {}

-- How much may be striking at the same time: two minions, or one warrior alone, so that a heavy blow can be read. The
-- others circle and wait.
World.MaxAttackers = 2

-- Script instances by entity ID. OnCreate order is not fixed, so nobody looks the others up before the first OnUpdate.
World.Interactables = {}
World.Enemies = {}
World.Attackers = {}
World.Arrows = {}
World.Hazards = {}
-- The boss, while it fights.
World.Boss = nil
-- The height of the water's surface, in a level that has any (Water.lua).
World.Water = nil

function World.Flat(v)
	return Vec3(v.x, 0, v.z)
end

-- The heading (radians about +Y, 0 = +Z, the way the models face) of a direction, and back.
function World.YawOf(direction)
	return math.atan(direction.x, direction.z)
end

function World.Facing(yaw)
	return Vec3(math.sin(yaw), 0, math.cos(yaw))
end

-- The signed turn from one heading to another, the short way round.
function World.Turn(from, to)
	return (to - from + math.pi) % (2 * math.pi) - math.pi
end

-- The fraction of the way to a target that exponential smoothing at `rate` (1/s) covers in `dt`.
function World.Ease(rate, dt)
	return 1 - math.exp(-rate * dt)
end

-- Whether level geometry stands between two points.
function World.Blocked(from, to)
	local way = to - from
	local distance = way:Length()
	return distance > 1e-3 and Physics.Raycast(from, way / distance, distance, { Layers = { "Default" } }) ~= nil
end

-- Hits every fighter on `layer` within Range and Arc (degrees, across) in front of `attacker`, unless a wall is between
-- them. Targets are entities whose script has TakeHit(blow); it says what became of the blow: "Hit", "Blocked" or nil
-- (dodged, or already dead). Returns those answers.
function World.Strike(attacker, yaw, layer, blow)
	local origin = attacker.WorldPosition
	local chest = Vec3(0, 1, 0)
	local facing = World.Facing(yaw)
	local results = {}
	for _, entity in ipairs(Physics.OverlapSphere(origin + chest, blow.Range, { Layers = { layer } })) do
		local target = entity:GetScript()
		if target and target.TakeHit then
			local way = World.Flat(entity.WorldPosition - origin)
			local distance = way:Length()
			-- Someone standing inside the attacker is hit whatever the direction.
			local inArc = distance < 0.6 or (way / distance):Dot(facing) >= math.cos(math.rad(blow.Arc / 2))
			if inArc and not World.Blocked(origin + chest, entity.WorldPosition + chest) then
				local result = target:TakeHit({ Damage = blow.Damage, Poise = blow.Poise or blow.Damage, From = origin, Attacker = attacker })
				if result then results[#results + 1] = result end
			end
		end
	end
	return results
end

-- Attack tokens. An enemy takes one before it winds up and gives it back when the swing is over, or when it is hit.
function World.TakeToken(id, weight)
	if World.Attackers[id] then return true end
	local count = 0
	for _, taken in pairs(World.Attackers) do count = count + taken end
	if count + weight > World.MaxAttackers then return false end
	World.Attackers[id] = weight
	return true
end

function World.DropToken(id)
	World.Attackers[id] = nil
end

-- The living enemies of a group ("" = all of them).
function World.CountAlive(group)
	local count = 0
	for _, enemy in pairs(World.Enemies) do
		if not enemy.Dead and (group == "" or enemy.Group == group) then count = count + 1 end
	end
	return count
end

-- A sound at a place, its pitch left alone and its volume slightly varied so repeated blows do not sound stamped.
function World.Sound(name, position, volume)
	Audio.PlayOneShot("Assets/Audio/" .. name .. ".ogg", position, (volume or 1) * (0.85 + 0.15 * Math.Random()), "SFX", { ReverbSend = 0.25 })
end

return World

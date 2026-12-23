-- What the reference games share: colored shapes at (x, height, north), the camera and the text of the state.
local Stage = {}

function Stage.Place(entity, x, height, north)
	entity.Translation = Vec3(x, height, -north)
end

function Stage.Shape(name, mesh, color, x, height, north, width, tall, deep)
	local entity = Scene.CreateEntity(name)
	entity:AddComponent("Mesh", { Mesh = "builtin://" .. mesh })
	entity:AddComponent("Material", { AlbedoColor = { color[1], color[2], color[3], 1 }, Roughness = 0.7 })
	entity.Scale = Vec3(width, tall, deep)
	Stage.Place(entity, x, height, north)
	return entity
end

function Stage.Box(...)
	return Stage.Shape(select(1, ...), "Cube", select(2, ...))
end

function Stage.Ball(name, color, x, height, north, size)
	return Stage.Shape(name, "Sphere", color, x, height, north, size, size, size)
end

-- Looks down at a place on the ground from the south.
function Stage.Look(x, north, distance)
	local camera = Scene.GetPrimaryCamera()
	local pitch = math.rad(-65)
	camera.Rotation = Quat.AngleAxis(pitch, Vec3(1, 0, 0))
	camera.Translation = Vec3(x, -math.sin(pitch) * distance, -north + math.cos(pitch) * distance)
end

function Stage.Publish(state)
	GameState = state
	local names = {}
	for name in pairs(state) do names[#names + 1] = name end
	table.sort(names)
	for index, name in ipairs(names) do
		UI.Text(name .. ": " .. tostring(state[name]), 24, 24 + (index - 1) * 40)
	end
end

function Stage.Clear(entities)
	for key, entity in pairs(entities) do
		entity:Destroy()
		entities[key] = nil
	end
end

function Stage.Distance(x, north, toX, toNorth)
	return math.sqrt((toX - x) ^ 2 + (toNorth - north) ^ 2)
end

return Stage

local Stage = require("Assets.Scripts.Stage")
local Game = {}

-- West, east, south, north.
local Walls = {
	{ -12.3, 12.3, 4, 4.3 }, { -12.3, 12.3, -4.3, -4 }, { -12.3, -12, -4, 4 }, { 12, 12.3, -4, 4 },
	{ -4.15, -3.85, 1, 4 }, { -4.15, -3.85, -4, -1 }, { 3.85, 4.15, 1, 4 }, { 3.85, 4.15, -4, -1 },
}
local Doors = { { X = -4, Key = "RedKey" }, { X = 4, Key = "BlueKey" } }
local Keys = { RedKey = { -8, 3 }, BlueKey = { 2, 3 } }
local Treasure = { 10, -3 }
local Half = 0.4

function Game:OnCreate()
	Stage.Box("Floor", { 0.55, 0.5, 0.45 }, 0, -0.05, 0, 24, 0.1, 8)
	for _, wall in ipairs(Walls) do
		Stage.Box("Wall", { 0.3, 0.32, 0.4 }, (wall[1] + wall[2]) / 2, 0.5, (wall[3] + wall[4]) / 2, wall[2] - wall[1], 1, wall[4] - wall[3])
	end
	self.Player = Stage.Box("Player", { 0.1, 0.35, 0.95 }, 0, 0.5, 0, 0.8, 1, 0.8)
	self.Guard = Stage.Box("Guard", { 0.9, 0.15, 0.1 }, 0, 0.6, 0, 0.8, 1.2, 0.8)
	Stage.Box("Treasure", { 1, 0.8, 0.1 }, Treasure[1], 0.3, Treasure[2], 0.8, 0.6, 0.6)
	Stage.Look(0, 0, 25)
	self.Things = {}
	self:Continue()
end

function Game:Continue()
	local saved = Storage.Get("Progress", { X = -10, North = 0, Health = 3 })
	self.X, self.North, self.Health = saved.X, saved.North, saved.Health
	self.RedKey, self.BlueKey = saved.RedKey == true, saved.BlueKey == true
	self.Open = { saved.Door1 == true, saved.Door2 == true }
	self.Phase, self.GuardNorth, self.GuardWay = "playing", -3, 1
	self:ShowThings()
end

-- Makes the keys and doors in the scene match the progress.
function Game:ShowThings()
	Stage.Clear(self.Things)
	if not self.RedKey then self.Things.RedKey = Stage.Ball("RedKey", { 0.95, 0.2, 0.3 }, -8, 0.4, 3, 0.5) end
	if not self.BlueKey then self.Things.BlueKey = Stage.Ball("BlueKey", { 0.2, 0.7, 1 }, 2, 0.4, 3, 0.5) end
	for index, door in ipairs(Doors) do
		if not self.Open[index] then
			local color = index == 1 and { 0.6, 0.1, 0.15 } or { 0.1, 0.35, 0.6 }
			self.Things[index] = Stage.Box("Door" .. index, color, door.X, 0.5, 0, 0.3, 1, 2)
		end
	end
end

function Game:Save()
	Storage.Set("Progress", { X = self.X, North = self.North, Health = self.Health, RedKey = self.RedKey, BlueKey = self.BlueKey,
		Door1 = self.Open[1], Door2 = self.Open[2] })
	self:WriteSaves()
end

function Game:WriteSaves()
	local saved, reason = Storage.Save()
	if not saved then Log.Error("could not save: " .. reason) end
end

function Game:Blocked(x, north)
	local function Touches(wall)
		return x + Half > wall[1] and x - Half < wall[2] and north + Half > wall[3] and north - Half < wall[4]
	end
	for _, wall in ipairs(Walls) do
		if Touches(wall) then return true end
	end
	for index, door in ipairs(Doors) do
		if not self.Open[index] and Touches({ door.X - 0.15, door.X + 0.15, -1, 1 }) then return true end
	end
	return false
end

function Game:Walk(dt)
	local east = (Input.IsKeyDown("Right") and 1 or 0) - (Input.IsKeyDown("Left") and 1 or 0)
	local up = (Input.IsKeyDown("Up") and 1 or 0) - (Input.IsKeyDown("Down") and 1 or 0)
	local length = math.max(math.sqrt(east * east + up * up), 1)
	local x, north = self.X + east / length * 5 * dt, self.North + up / length * 5 * dt
	if not self:Blocked(x, self.North) then self.X = x end
	if not self:Blocked(self.X, north) then self.North = north end
end

function Game:Play(dt)
	self:Walk(dt)
	self.GuardNorth = self.GuardNorth + self.GuardWay * 3 * dt
	if math.abs(self.GuardNorth) > 3 then
		self.GuardNorth, self.GuardWay = Math.Clamp(self.GuardNorth, -3, 3), -self.GuardWay
	end

	local changed = false
	for name, place in pairs(Keys) do
		if not self[name] and Stage.Distance(self.X, self.North, place[1], place[2]) <= 0.8 then self[name], changed = true, true end
	end
	for index, door in ipairs(Doors) do
		if self[door.Key] and not self.Open[index] and Stage.Distance(self.X, self.North, door.X, 0) <= 1.5 then self.Open[index], changed = true, true end
	end
	if changed then
		self:Save()
		self:ShowThings()
	end

	if Stage.Distance(self.X, self.North, 0, self.GuardNorth) <= 0.8 then
		self.Health = self.Health - 1
		self.X, self.North = -3, 0
		if self.Health == 0 then self.Phase = "lost" end
	elseif Stage.Distance(self.X, self.North, Treasure[1], Treasure[2]) <= 0.8 then
		self.Phase = "won"
		self:Forget()
	end
end

function Game:Forget()
	Storage.Delete("Progress")
	self:WriteSaves()
end

function Game:OnUpdate(dt)
	if Input.IsKeyPressed("N") then
		self:Forget()
		self:Continue()
	elseif self.Phase == "playing" then
		self:Play(dt)
	elseif self.Phase == "lost" and Input.IsKeyPressed("R") then
		self:Continue()
		self.Health = 3
	end
	Stage.Place(self.Player, self.X, 0.5, self.North)
	Stage.Place(self.Guard, 0, 0.6, self.GuardNorth)
	Stage.Publish({ phase = self.Phase, health = self.Health, redKey = self.RedKey, blueKey = self.BlueKey, door1 = self.Open[1], door2 = self.Open[2] })
end

return Game

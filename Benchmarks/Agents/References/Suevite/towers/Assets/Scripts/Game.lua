local Stage = require("Assets.Scripts.Stage")
local Game = {}

local Road = { { -12, 0 }, { -12, 6 }, { -4, 6 }, { -4, -6 }, { 4, -6 }, { 4, 6 }, { 12, 6 } }
local Spots = { { -7, 3 }, { -7, -3 }, { 0, 3 }, { 0, -3 }, { 7, -3 }, { 7, 3 } }
local Waves = { { Count = 5, Hits = 3 }, { Count = 8, Hits = 5 }, { Count = 12, Hits = 8 } }

-- The point `way` units along the road, or nil past its end.
local function OnRoad(way)
	for index = 1, #Road - 1 do
		local from, to = Road[index], Road[index + 1]
		local length = Stage.Distance(from[1], from[2], to[1], to[2])
		if way <= length then
			return from[1] + (to[1] - from[1]) * way / length, from[2] + (to[2] - from[2]) * way / length
		end
		way = way - length
	end
end

function Game:OnCreate()
	Stage.Box("Grass", { 0.25, 0.45, 0.25 }, 0, -0.1, 0, 28, 0.2, 16)
	for index = 1, #Road - 1 do
		local from, to = Road[index], Road[index + 1]
		Stage.Box("Road", { 0.6, 0.5, 0.35 }, (from[1] + to[1]) / 2, 0, (from[2] + to[2]) / 2,
			math.abs(to[1] - from[1]) + 1, 0.05, math.abs(to[2] - from[2]) + 1)
	end
	for _, spot in ipairs(Spots) do Stage.Box("Spot", { 0.5, 0.5, 0.55 }, spot[1], 0.05, spot[2], 1.6, 0.1, 1.6) end
	self.Cursor = Stage.Box("Cursor", { 1, 0.9, 0.1 }, 0, 0.12, 0, 2, 0.1, 2)
	Stage.Look(0, 0, 25)
	self.Enemies, self.Towers = {}, {}
	self:Start()
end

function Game:Start()
	for _, enemy in ipairs(self.Enemies) do enemy.Entity:Destroy() end
	for _, tower in pairs(self.Towers) do tower.Entity:Destroy() end
	self.Enemies, self.Towers = {}, {}
	self.Phase, self.Wave, self.Running, self.Gold, self.Lives, self.Spot = "playing", 0, false, 100, 5, 1
end

function Game:ReadKeys()
	if Input.IsKeyPressed("Left") then self.Spot = math.max(self.Spot - 1, 1) end
	if Input.IsKeyPressed("Right") then self.Spot = math.min(self.Spot + 1, #Spots) end
	if Input.IsKeyPressed("Space") and not self.Towers[self.Spot] and self.Gold >= 50 then
		self.Gold = self.Gold - 50
		local place = Spots[self.Spot]
		self.Towers[self.Spot] = { X = place[1], North = place[2], Cooldown = 0,
			Entity = Stage.Box("Tower" .. self.Spot, { 0.2, 0.3, 0.9 }, place[1], 1, place[2], 1, 2, 1) }
	end
	if Input.IsKeyPressed("Enter") and not self.Running then
		self.Wave, self.Running, self.Sent, self.Clock = self.Wave + 1, true, 0, 0
	end
end

function Game:RunWave(dt)
	local wave = Waves[self.Wave]
	for index = #self.Enemies, 1, -1 do
		local enemy = self.Enemies[index]
		enemy.Way = enemy.Way + 3 * dt
		enemy.X, enemy.North = OnRoad(enemy.Way)
		if enemy.X then
			Stage.Place(enemy.Entity, enemy.X, 0.5, enemy.North)
		else
			enemy.Entity:Destroy()
			table.remove(self.Enemies, index)
			self.Lives = self.Lives - 1
			if self.Lives == 0 then
				self.Phase = "lost"
				return
			end
		end
	end
	if self.Sent < wave.Count and self.Clock >= self.Sent then
		self.Sent = self.Sent + 1
		self.Enemies[#self.Enemies + 1] = { Way = 0, X = Road[1][1], North = Road[1][2], Hits = wave.Hits,
			Entity = Stage.Ball("Enemy", { 0.9, 0.15, 0.1 }, Road[1][1], 0.5, Road[1][2], 0.9) }
	end
	self.Clock = self.Clock + dt
	for spot = 1, #Spots do
		local tower = self.Towers[spot]
		if tower then self:Shoot(tower, dt) end
	end
	if self.Sent == wave.Count and #self.Enemies == 0 then
		self.Running = false
		if self.Wave == #Waves then self.Phase = "won" end
	end
end

function Game:Shoot(tower, dt)
	tower.Cooldown = tower.Cooldown - dt
	if tower.Cooldown > 0.0001 then return end
	local target
	for index, enemy in ipairs(self.Enemies) do
		if Stage.Distance(tower.X, tower.North, enemy.X, enemy.North) <= 5 and (not target or enemy.Way > self.Enemies[target].Way) then target = index end
	end
	if not target then return end
	tower.Cooldown = 0.5
	local enemy = self.Enemies[target]
	enemy.Hits = enemy.Hits - 1
	if enemy.Hits == 0 then
		enemy.Entity:Destroy()
		table.remove(self.Enemies, target)
		self.Gold = self.Gold + 10
	end
end

function Game:OnUpdate(dt)
	if self.Phase == "playing" then
		self:ReadKeys()
		if self.Running then self:RunWave(dt) end
	elseif Input.IsKeyPressed("R") then
		self:Start()
	end
	Stage.Place(self.Cursor, Spots[self.Spot][1], 0.12, Spots[self.Spot][2])
	Stage.Publish({ phase = self.Phase, wave = self.Wave, running = self.Running, gold = self.Gold, lives = self.Lives, spot = self.Spot })
end

return Game

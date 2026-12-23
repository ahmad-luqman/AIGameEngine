local Stage = require("Assets.Scripts.Stage")
local Game = {}

local Counts = { 4, 6, 8 }

function Game:OnCreate()
	Stage.Box("Arena", { 0.3, 0.45, 0.35 }, 0, -0.1, 0, 21, 0.2, 21)
	self.Player = Stage.Box("Player", { 0.1, 0.35, 0.95 }, 0, 0.5, 0, 0.8, 1, 0.8)
	Stage.Look(0, 0, 25)
	self.Enemies, self.Bullets = {}, {}
	self:Start()
end

function Game:Start()
	for _, list in ipairs({ self.Enemies, self.Bullets }) do
		for _, thing in ipairs(list) do thing.Entity:Destroy() end
	end
	self.Enemies, self.Bullets = {}, {}
	self.X, self.North, self.FaceX, self.FaceNorth = 0, 0, 0, 1
	self.Phase, self.Wave, self.Health, self.Score = "playing", 0, 3, 0
	self.Pause, self.Cooldown = 0.5, 0
end

function Game:StartWave()
	self.Wave = self.Wave + 1
	local count = Counts[self.Wave]
	-- Around the edge, a step at a time, leaving out what is too near the player.
	local place, step = Math.Random(0, 80), 80 / count
	for number = 1, count do
		local x, north
		repeat
			local side, along = math.floor(place / 20) % 4, place % 20 - 10
			if side == 0 then x, north = along, 10 elseif side == 1 then x, north = 10, -along
			elseif side == 2 then x, north = -along, -10 else x, north = -10, along end
			place = place + 1
		until Stage.Distance(x, north, self.X, self.North) >= 7.5
		place = place - 1 + step
		self.Enemies[number] = { X = x, North = north, Entity = Stage.Box("Enemy", { 0.9, 0.15, 0.1 }, x, 0.5, north, 0.8, 1, 0.8) }
	end
end

function Game:Walk(dt)
	local east = (Input.IsKeyDown("Right") and 1 or 0) - (Input.IsKeyDown("Left") and 1 or 0)
	local up = (Input.IsKeyDown("Up") and 1 or 0) - (Input.IsKeyDown("Down") and 1 or 0)
	if east == 0 and up == 0 then return end
	local length = math.sqrt(east * east + up * up)
	self.FaceX, self.FaceNorth = east / length, up / length
	self.X = Math.Clamp(self.X + self.FaceX * 6 * dt, -10, 10)
	self.North = Math.Clamp(self.North + self.FaceNorth * 6 * dt, -10, 10)
end

function Game:MoveBullets(dt)
	for index = #self.Bullets, 1, -1 do
		local bullet = self.Bullets[index]
		bullet.X, bullet.North = bullet.X + bullet.East * 16 * dt, bullet.North + bullet.Up * 16 * dt
		local gone = math.abs(bullet.X) > 10 or math.abs(bullet.North) > 10
		for number, enemy in ipairs(self.Enemies) do
			if not gone and Stage.Distance(bullet.X, bullet.North, enemy.X, enemy.North) <= 0.7 then
				enemy.Entity:Destroy()
				table.remove(self.Enemies, number)
				self.Score = self.Score + 10
				gone = true
				break
			end
		end
		if gone then
			bullet.Entity:Destroy()
			table.remove(self.Bullets, index)
		else
			Stage.Place(bullet.Entity, bullet.X, 0.5, bullet.North)
		end
	end
end

function Game:MoveEnemies(dt)
	for index = #self.Enemies, 1, -1 do
		local enemy = self.Enemies[index]
		local distance = Stage.Distance(enemy.X, enemy.North, self.X, self.North)
		if distance <= 0.9 then
			enemy.Entity:Destroy()
			table.remove(self.Enemies, index)
			self.Health = math.max(self.Health - 1, 0)
		else
			enemy.X = enemy.X + (self.X - enemy.X) / distance * 2.5 * dt
			enemy.North = enemy.North + (self.North - enemy.North) / distance * 2.5 * dt
			Stage.Place(enemy.Entity, enemy.X, 0.5, enemy.North)
		end
	end
end

function Game:Fire(dt)
	self.Cooldown = self.Cooldown - dt
	if not Input.IsKeyDown("Space") or self.Cooldown > 0.0001 then return end
	self.Cooldown = 0.25
	self.Bullets[#self.Bullets + 1] = { X = self.X, North = self.North, East = self.FaceX, Up = self.FaceNorth,
		Entity = Stage.Ball("Bullet", { 1, 0.85, 0.1 }, self.X, 0.5, self.North, 0.3) }
end

function Game:OnUpdate(dt)
	if self.Phase == "playing" then
		self:Walk(dt)
		self:MoveBullets(dt)
		self:MoveEnemies(dt)
		self:Fire(dt)
		if self.Health == 0 then
			self.Phase = "lost"
		elseif #self.Enemies == 0 then
			if self.Wave == #Counts then self.Phase = "won" end
			self.Pause = (self.Pause or 2) - dt
			if self.Phase == "playing" and self.Pause <= 0 then
				self.Pause = nil
				self:StartWave()
			end
		end
	elseif Input.IsKeyPressed("R") then
		self:Start()
	end
	Stage.Place(self.Player, self.X, 0.5, self.North)
	Stage.Publish({ phase = self.Phase, wave = math.max(self.Wave, 1), health = self.Health, score = self.Score, enemies = #self.Enemies })
end

return Game

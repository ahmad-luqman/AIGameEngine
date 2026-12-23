local Stage = require("Assets.Scripts.Stage")
local Game = {}

-- Where, lanes with a wall, lanes with a bar.
local Course = {
	{ 20, { 2 }, {} }, { 35, {}, { 1, 2, 3 } }, { 50, { 1, 2 }, {} }, { 65, { 3 }, { 2 } }, { 80, { 2, 3 }, {} }, { 95, {}, { 1, 2, 3 } },
	{ 110, { 1 }, { 2 } }, { 125, { 1, 2 }, {} }, { 140, { 1, 3 }, { 2 } }, { 155, { 2 }, {} }, { 170, { 2, 3 }, { 1 } }, { 185, {}, { 1, 2, 3 } },
}
local Coins = { { 12, 2 }, { 28, 1 }, { 43, 2 }, { 57, 3 }, { 73, 1 }, { 88, 1 }, { 102, 3 }, { 118, 3 }, { 148, 2 }, { 178, 1 } }
-- A jump of 1.5 units that takes 0.7 seconds.
local Gravity = 8 * 1.5 / 0.7 ^ 2
local JumpSpeed = Gravity * 0.35

local function LaneX(lane) return (lane - 2) * 2 end

function Game:OnCreate()
	Stage.Box("Ground", { 0.35, 0.4, 0.45 }, 0, -0.1, 100, 6.4, 0.2, 220)
	for _, row in ipairs(Course) do
		for _, lane in ipairs(row[2]) do Stage.Box("Wall", { 0.8, 0.15, 0.1 }, LaneX(lane), 1.5, row[1], 1.9, 3, 0.4) end
		for _, lane in ipairs(row[3]) do Stage.Box("Bar", { 0.95, 0.5, 0.1 }, LaneX(lane), 0.3, row[1], 1.9, 0.6, 0.4) end
	end
	self.Player = Stage.Box("Player", { 0.1, 0.35, 0.95 }, 0, 0.6, 0, 0.8, 1.2, 0.8)
	self.CoinEntities = {}
	self:Start()
end

function Game:Start()
	Stage.Clear(self.CoinEntities)
	for index, coin in ipairs(Coins) do
		self.CoinEntities[index] = Stage.Ball("Coin" .. index, { 1, 0.85, 0.1 }, LaneX(coin[2]), 0.8, coin[1], 0.6)
	end
	self.Phase, self.Way, self.Lane, self.X, self.Height, self.Speed, self.Taken = "playing", 0, 2, 0, 0, 0, 0
end

function Game:Run(dt)
	if Input.IsKeyPressed("Left") then self.Lane = math.max(self.Lane - 1, 1) end
	if Input.IsKeyPressed("Right") then self.Lane = math.min(self.Lane + 1, 3) end
	if Input.IsKeyPressed("Space") and self.Height == 0 then self.Speed = JumpSpeed end
	local aside = LaneX(self.Lane) - self.X
	self.X = self.X + Math.Clamp(aside, -14 * dt, 14 * dt)
	if self.Speed ~= 0 or self.Height > 0 then
		self.Height = self.Height + self.Speed * dt - Gravity * dt * dt / 2
		self.Speed = self.Speed - Gravity * dt
		if self.Height <= 0 then self.Height, self.Speed = 0, 0 end
	end

	local before = self.Way
	self.Way = self.Way + 10 * dt
	for index, coin in ipairs(Coins) do
		if self.CoinEntities[index] and before < coin[1] and self.Way >= coin[1] and self.Lane == coin[2] and self.Height <= 1 then
			self.CoinEntities[index]:Destroy()
			self.CoinEntities[index] = nil
			self.Taken = self.Taken + 1
		end
	end
	for _, row in ipairs(Course) do
		-- Half the depth of the obstacle and of the player.
		if math.abs(self.Way - row[1]) <= 0.6 then
			for _, lane in ipairs(row[2]) do if lane == self.Lane then self.Phase = "lost" end end
			for _, lane in ipairs(row[3]) do if lane == self.Lane and self.Height < 0.6 then self.Phase = "lost" end end
		end
	end
	if self.Way >= 200 then self.Way, self.Phase = 200, "won" end
end

function Game:OnUpdate(dt)
	if self.Phase == "playing" then
		self:Run(dt)
	elseif Input.IsKeyPressed("R") then
		self:Start()
	end
	Stage.Place(self.Player, self.X, self.Height + 0.6, self.Way)
	Stage.Look(0, self.Way + 4, 14)
	Stage.Publish({ phase = self.Phase, distance = self.Way, lane = self.Lane, coins = self.Taken })
end

return Game

local Stage = require("Assets.Scripts.Stage")
local Game = {}

-- Edges are west, east, south, north.
local Holes = {
	{ Green = { -2, 2, 0, 12 }, Cup = { 0, 10 } },
	{ Green = { -2, 8, 0, 10 }, Cup = { 6, 2 }, Block = { 1.5, 2.5, 0, 5 } },
	{ Green = { -4, 4, 0, 14 }, Cup = { 0, 12 }, Block = { -2, 2, 6, 7 } },
}
local Radius = 0.2

local function Slab(name, color, west, east, south, north, tall)
	return Stage.Box(name, color, (west + east) / 2, tall / 2, (south + north) / 2, east - west, tall, north - south)
end

function Game:OnCreate()
	self.Scenery = {}
	self.Ball = Stage.Ball("Ball", { 0.95, 0.95, 0.95 }, 0, Radius, 1, 2 * Radius)
	self.Cup = Stage.Shape("Cup", "Cylinder", { 0.05, 0.05, 0.05 }, 0, 0.01, 0, 0.8, 0.02, 0.8)
	self.Arrow = Stage.Box("Arrow", { 1, 0.8, 0.1 }, 0, 0.1, 0, 0.1, 0.05, 1)
	self:Start()
end

function Game:Start()
	self.Phase, self.Total = "playing", 0
	self:Load(1)
end

function Game:Load(number)
	local hole = Holes[number]
	self.Hole, self.Strokes, self.Aim, self.Power, self.Wait = number, 0, 0, 0, nil
	self.X, self.North, self.East, self.Up, self.Moving = 0, 1, 0, 0, false
	Stage.Clear(self.Scenery)
	local west, east, south, north = table.unpack(hole.Green)
	local wood = { 0.5, 0.3, 0.15 }
	self.Scenery = {
		Stage.Box("Green", { 0.1, 0.5, 0.2 }, (west + east) / 2, -0.05, (south + north) / 2, east - west, 0.1, north - south),
		Slab("Wall", wood, west - 0.3, west, south - 0.3, north + 0.3, 0.5), Slab("Wall", wood, east, east + 0.3, south - 0.3, north + 0.3, 0.5),
		Slab("Wall", wood, west, east, south - 0.3, south, 0.5), Slab("Wall", wood, west, east, north, north + 0.3, 0.5),
	}
	if hole.Block then
		local block = hole.Block
		self.Scenery[#self.Scenery + 1] = Slab("Block", { 0.7, 0.2, 0.15 }, block[1], block[2], block[3], block[4], 0.5)
	end
	Stage.Place(self.Cup, hole.Cup[1], 0.01, hole.Cup[2])
	Stage.Look((west + east) / 2, (south + north) / 2, 17)
end

-- Turns one part of the velocity around and takes 30% of the whole speed.
function Game:Bounce(part)
	self[part] = -self[part]
	self.East, self.Up = self.East * 0.7, self.Up * 0.7
end

function Game:Roll(dt)
	local speed = math.sqrt(self.East ^ 2 + self.Up ^ 2)
	local slower = speed - 3 * dt
	if slower <= 0 then
		self.Moving, self.East, self.Up = false, 0, 0
		return
	end
	-- The middle of the step's speed, so the way does not depend on the frame rate.
	local share = (speed + slower) / 2 / speed * dt
	self.East, self.Up = self.East * slower / speed, self.Up * slower / speed

	local hole = Holes[self.Hole]
	local west, east, south, north = table.unpack(hole.Green)
	local block = hole.Block
	local function Blocked(x, up)
		return block and x > block[1] - Radius and x < block[2] + Radius and up > block[3] - Radius and up < block[4] + Radius
	end
	local steps = 4
	for _ = 1, steps do
		local x = self.X + self.East * share * speed / slower / steps
		if x < west + Radius and self.East < 0 or x > east - Radius and self.East > 0 or Blocked(x, self.North) then self:Bounce("East") else self.X = x end
		local up = self.North + self.Up * share * speed / slower / steps
		if up < south + Radius and self.Up < 0 or up > north - Radius and self.Up > 0 or Blocked(self.X, up) then self:Bounce("Up") else self.North = up end
		if Stage.Distance(self.X, self.North, hole.Cup[1], hole.Cup[2]) <= 0.4 and math.sqrt(self.East ^ 2 + self.Up ^ 2) < 7 then
			self.X, self.North, self.East, self.Up, self.Moving = hole.Cup[1], hole.Cup[2], 0, 0, false
			if self.Hole == #Holes then self.Phase = "won" else self.Wait = 1 end
			return
		end
	end
end

function Game:TakeAim(dt)
	local turn = (Input.IsKeyDown("Right") and 1 or 0) - (Input.IsKeyDown("Left") and 1 or 0)
	self.Aim = (self.Aim + turn * 90 * dt) % 360
	if Input.IsKeyDown("Space") then
		self.Power, self.Holding = math.min(self.Power + dt, 1), true
	elseif self.Holding then
		local speed, angle = 2 + 10 * self.Power, math.rad(self.Aim)
		self.East, self.Up, self.Moving = math.sin(angle) * speed, math.cos(angle) * speed, true
		self.Power, self.Holding = 0, false
		self.Strokes, self.Total = self.Strokes + 1, self.Total + 1
	end
end

function Game:OnUpdate(dt)
	if Input.IsKeyPressed("R") then
		self.Holding = false
		if self.Phase == "won" then
			self:Start()
		else
			self.Total = self.Total - self.Strokes
			self:Load(self.Hole)
		end
	elseif self.Wait then
		self.Wait = self.Wait - dt
		if self.Wait <= 0 then self:Load(self.Hole + 1) end
	elseif self.Moving then
		self:Roll(dt)
	elseif self.Phase == "playing" then
		self:TakeAim(dt)
	end

	local angle = math.rad(self.Aim)
	Stage.Place(self.Ball, self.X, Radius, self.North)
	Stage.Place(self.Arrow, self.X + math.sin(angle) * 0.8, 0.1, self.North + math.cos(angle) * 0.8)
	self.Arrow.Rotation = Quat.AngleAxis(-angle, Vec3(0, 1, 0))
	Stage.Publish({ phase = self.Phase, hole = self.Hole, strokes = self.Strokes, total = self.Total, aim = self.Aim, power = self.Power, moving = self.Moving })
end

return Game

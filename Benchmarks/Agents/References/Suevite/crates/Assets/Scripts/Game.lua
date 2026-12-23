local Stage = require("Assets.Scripts.Stage")
local Game = {}

local Levels = {
	{ "#######", "#@ $ .#", "#######" },
	{ "######", "#@   #", "# $$ #", "# .. #", "######" },
	{ "#######", "#  .  #", "# #$# #", "#@ $ .#", "#  #  #", "#######" },
}
local Steps = { Up = { 0, 1 }, Down = { 0, -1 }, Left = { -1, 0 }, Right = { 1, 0 } }
local Order = { "Up", "Down", "Left", "Right" }

local function Key(x, north) return x .. "," .. north end

function Game:OnCreate()
	self.Scenery, self.CrateEntities = {}, {}
	self:Load(1)
end

function Game:Load(level)
	Stage.Clear(self.Scenery)
	Stage.Clear(self.CrateEntities)
	self.Level, self.Phase, self.Moves, self.History, self.Wait = level, "playing", 0, {}, nil
	self.Walls, self.Goals, self.Crates = {}, {}, {}
	for row, line in ipairs(Levels[level]) do
		for column = 1, #line do
			local letter, x, north = line:sub(column, column), column - 1, 1 - row
			if letter == "#" then
				self.Walls[Key(x, north)] = true
				self.Scenery[#self.Scenery + 1] = Stage.Box("Wall", { 0.25, 0.3, 0.4 }, x, 0.4, north, 1, 0.8, 1)
			else
				self.Scenery[#self.Scenery + 1] = Stage.Box("Floor", { 0.6, 0.58, 0.5 }, x, -0.05, north, 0.96, 0.1, 0.96)
			end
			if letter == "@" then self.X, self.North = x, north end
			if letter == "$" then self.Crates[#self.Crates + 1] = { x, north } end
			if letter == "." then
				self.Goals[Key(x, north)] = true
				self.Scenery[#self.Scenery + 1] = Stage.Box("Goal", { 0.1, 0.8, 0.3 }, x, 0.02, north, 0.6, 0.06, 0.6)
			end
		end
	end
	for index in ipairs(self.Crates) do
		self.CrateEntities[index] = Stage.Box("Crate" .. index, { 0.75, 0.4, 0.1 }, 0, 0.35, 0, 0.7, 0.7, 0.7)
	end
	if not self.Player then self.Player = Stage.Ball("Player", { 0.1, 0.35, 0.95 }, 0, 0.4, 0, 0.7) end
	Stage.Look(#Levels[level][1] / 2 - 0.5, 0.5 - #Levels[level] / 2, 10)
end

function Game:CrateAt(x, north)
	for index, crate in ipairs(self.Crates) do
		if crate[1] == x and crate[2] == north then return index end
	end
end

function Game:Move(east, up)
	local x, north = self.X + east, self.North + up
	if self.Walls[Key(x, north)] then return end
	local index = self:CrateAt(x, north)
	if index then
		if self.Walls[Key(x + east, north + up)] or self:CrateAt(x + east, north + up) then return end
		self.Crates[index] = { x + east, north + up }
	end
	self.History[#self.History + 1] = { self.X, self.North, index, x, north }
	self.X, self.North, self.Moves = x, north, self.Moves + 1
end

function Game:TakeBack()
	local last = table.remove(self.History)
	if not last then return end
	self.X, self.North, self.Moves = last[1], last[2], self.Moves - 1
	if last[3] then self.Crates[last[3]] = { last[4], last[5] } end
end

function Game:OnUpdate(dt)
	if Input.IsKeyPressed("R") then
		self:Load(self.Phase == "won" and 1 or self.Level)
	elseif self.Wait then
		self.Wait = self.Wait - dt
		if self.Wait <= 0 then self:Load(self.Level + 1) end
	elseif self.Phase == "playing" then
		for _, key in ipairs(Order) do
			if Input.IsKeyPressed(key) then self:Move(Steps[key][1], Steps[key][2]) end
		end
		if Input.IsKeyPressed("Z") then self:TakeBack() end
	end

	local placed = 0
	for index, crate in ipairs(self.Crates) do
		Stage.Place(self.CrateEntities[index], crate[1], 0.35, crate[2])
		if self.Goals[Key(crate[1], crate[2])] then placed = placed + 1 end
	end
	Stage.Place(self.Player, self.X, 0.4, self.North)
	if placed == #self.Crates and not self.Wait and self.Phase == "playing" then
		if self.Level == #Levels then self.Phase = "won" else self.Wait = 1 end
	end
	Stage.Publish({ phase = self.Phase, level = self.Level, moves = self.Moves, placed = placed })
end

return Game

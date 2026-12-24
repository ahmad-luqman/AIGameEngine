-- The water of the sunken halls: low at first, high once RaisedBy is raised, low again after LoweredBy. The raft floats on
-- it, or lies on the ground. Whoever is out of their depth is swept back to where they last stood; the dead just drown.
local World = require("Assets.Scripts.Lib.World")
local Save = require("Assets.Scripts.Lib.Save")
local Water = {}

Water.Properties = {
	Low = -3.88,
	High = -0.45,
	RaisedBy = "",
	LoweredBy = "",
	-- Seconds from low to high.
	Duration = 6.0,
	-- Where the raft's deck is, at low and at high water.
	DeckLow = -3.72,
	DeckHigh = 0.0
}

local Depth = 1.5

function Water:OnCreate()
	self.Raft = Scene.FindEntityByName("Raft")
	if not self.Raft then error("Water: the scene has no entity named 'Raft'") end
	self.Knight = Scene.FindEntityByName("Knight")
	self.Share = self:Goal()
	self:Pose(0)
	Events.On("Flag", function(flag)
		if flag == self.RaisedBy or flag == self.LoweredBy then
			World.Sound("splash_01", self.Knight.WorldPosition, 1)
			Events.Emit("Shake", 0.5)
		end
	end)
end

function Water:OnDestroy()
	World.Water = nil
end

function Water:Goal()
	return Save.Get(self.RaisedBy) and not Save.Get(self.LoweredBy) and 1 or 0
end

function Water:Pose(time)
	local eased = self.Share * self.Share * (3 - 2 * self.Share)
	local place = self.Entity.WorldPosition
	World.Water = self.Low + (self.High - self.Low) * eased
	self.Entity.WorldPosition = Vec3(place.x, World.Water, place.z)
	local deck = self.Raft.WorldPosition
	self.Raft.WorldPosition = Vec3(deck.x, self.DeckLow + (self.DeckHigh - self.DeckLow) * eased, deck.z)
	self.Entity:SetComponent("Material", { UVOffset = Vec2(time * 0.012, time * 0.02) })
end

function Water:OnUpdate(dt)
	local step = dt / self.Duration
	self.Share = self.Share + Math.Clamp(self:Goal() - self.Share, -step, step)
	self:Pose(Time.GetElapsed())
	local knight = self.Knight:GetScript()
	if knight and not knight.Dead and self.Knight.WorldPosition.y < World.Water - Depth then knight:Sweep() end
	for _, enemy in pairs(World.Enemies) do
		-- Those who still sleep lie at the bottom unharmed.
		if not enemy.Dead and enemy.State ~= "Dormant" and enemy.Entity.WorldPosition.y < World.Water - Depth then enemy:Die() end
	end
end

return Water

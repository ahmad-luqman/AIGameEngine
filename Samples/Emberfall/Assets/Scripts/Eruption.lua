-- Soulfire breaking out of the floor: a disc grows for Delay seconds, then whoever still stands on it is burnt, shield or
-- no shield.
local World = require("Assets.Scripts.Lib.World")
local Settings = require("Assets.Scripts.Lib.Settings")
local Eruption = {}

Eruption.Properties = {
	Radius = 2.0,
	Delay = 1.15,
	Damage = 22.0
}

function Eruption:OnCreate()
	self.Disc, self.Burst = self.Entity:FindChild("Disc"), self.Entity:FindChild("Burst")
	if not self.Disc or not self.Burst then error("Eruption: needs the children Disc and Burst") end
	self.Age = 0
	self.Delay = self.Delay * Settings.Challenge().Warning
	World.Hazards[self.Entity.ID] = self
end

function Eruption:OnDestroy()
	World.Hazards[self.Entity.ID] = nil
end

function Eruption:OnUpdate(dt)
	self.Age = self.Age + dt
	local size = self.Radius * 2 * math.min(1, self.Age / self.Delay)
	if self.Spent then size = self.Radius * 2 * math.max(0.001, 1 - (self.Age - self.Delay) / 0.25) end
	self.Disc.Scale = Vec3(size, 0.03, size)
	if not self.Spent and self.Age >= self.Delay then
		self.Spent = true
		self.Burst:EmitParticles(60)
		World.Sound("explosion", self.Entity.WorldPosition, 0.55)
		local knight = Scene.FindEntityByName("Knight")
		local way = knight.WorldPosition - self.Entity.WorldPosition
		if World.Flat(way):Length() < self.Radius and way.y < 1.2 then
			knight:GetScript():TakeHit({ Damage = self.Damage, From = self.Entity.WorldPosition, Unblockable = true })
		end
	elseif self.Age >= self.Delay + 1 then
		self.Entity:Destroy()
	end
end

return Eruption

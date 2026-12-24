-- One of a set of funeral lamps that must be lit in the order of their Place. A wrong one puts them all out and wakes
-- the dead who sleep there (the flag Set .. "Wrong"); the last right one raises Set .. "Lit".
local World = require("Assets.Scripts.Lib.World")
local Save = require("Assets.Scripts.Lib.Save")
local Lamp = {}

Lamp.Properties = {
	Set = "Lamps",
	Place = 1.0,
	Count = 4.0,
	Wrong = "The flames gutter out. The dead stir."
}

function Lamp:OnCreate()
	self.Fire, self.Glow = self.Entity:FindChild("Fire"), self.Entity:FindChild("Glow")
	if not self.Fire or not self.Glow then error("Lamp: '" .. self.Entity.Name .. "' needs the children Fire and Glow") end
	self.Bright = self.Glow:GetComponent("PointLight").Intensity
	self.Reach = 2.4
	-- How many burn, which every lamp of the set counts for itself.
	self.Burning = Save.Get(self.Set .. "Lit") and self.Count or 0
	self:Show()
	World.Interactables[self.Entity.ID] = self
	Events.On("Lamp", function(set, burning)
		if set ~= self.Set then return end
		self.Burning = burning
		self:Show()
	end)
end

function Lamp:OnDestroy()
	World.Interactables[self.Entity.ID] = nil
end

function Lamp:Show()
	local lit = self.Burning >= self.Place
	if lit == self.Lit then return end
	self.Lit = lit
	self.Glow:SetComponent("PointLight", { Intensity = lit and self.Bright or 0 })
	if lit then self.Fire:PlayParticles() else self.Fire:StopParticles() end
end

function Lamp:Prompt()
	return not self.Lit and "Light the lamp" or nil
end

function Lamp:Interact()
	if self.Lit then return end
	if self.Place == self.Burning + 1 then
		World.Sound("bell_01", self.Entity.WorldPosition, 0.6)
		Events.Emit("Lamp", self.Set, self.Place)
		if self.Place == self.Count then Save.Raise(self.Set .. "Lit") end
	else
		World.Sound("slam_03", self.Entity.WorldPosition, 0.9)
		Events.Emit("Lamp", self.Set, 0)
		Events.Emit("Hint", self.Wrong)
		Save.Raise(self.Set .. "Wrong")
	end
end

return Lamp

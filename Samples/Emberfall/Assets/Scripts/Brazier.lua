-- A dead brazier. Once the Guards group is beaten the knight can rekindle it: it burns, heals, becomes the place to come
-- back to, and tells the level (the flag BrazierLit and the event Rekindled). A burning one can be rested at again.
local World = require("Assets.Scripts.Lib.World")
local Save = require("Assets.Scripts.Lib.Save")
local Brazier = {}

Brazier.Properties = {
	Guards = "",
	Brightness = 60.0
}

function Brazier:OnCreate()
	self.Fire, self.Glow = self.Entity:FindChild("Fire"), self.Entity:FindChild("Glow")
	if not self.Fire or not self.Glow then error("Brazier: needs the children Fire and Glow") end
	self.Lit = Save.Get("BrazierLit") == true
	self.Heat = self.Lit and 1 or 0
	if self.Lit then self.Fire:PlayParticles() end
	self.Reach = 2.8
	self.Glow:SetComponent("PointLight", { Intensity = 0 })
	World.Interactables[self.Entity.ID] = self
end

function Brazier:OnDestroy()
	World.Interactables[self.Entity.ID] = nil
end

function Brazier:Prompt()
	if self.Lit then return "Rest" end
	return World.CountAlive(self.Guards) == 0 and "Rekindle the ember" or nil
end

function Brazier:Interact(knight)
	-- Come back standing where the knight stands now, looking at the fire.
	local place, yaw = knight.Entity.WorldPosition, knight.Yaw
	if self.Lit then
		Events.Emit("Rested", place, yaw)
		return
	end
	self.Lit = true
	self.Fire:PlayParticles()
	World.Sound("gong_01", self.Entity.WorldPosition, 0.8)
	Save.Raise("BrazierLit")
	Events.Emit("Rekindled", place, yaw)
end

function Brazier:OnUpdate(dt)
	if not self.Lit then return end
	self.Heat = math.min(1, self.Heat + dt * 0.8)
	local flicker = 0.9 + 0.1 * math.sin(Time.GetElapsed() * 11) * math.sin(Time.GetElapsed() * 7.3)
	self.Glow:SetComponent("PointLight", { Intensity = self.Brightness * self.Heat * flicker })
end

return Brazier

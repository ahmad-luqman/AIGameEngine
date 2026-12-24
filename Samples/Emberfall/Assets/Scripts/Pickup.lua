-- Something lying around that the knight takes by walking into it: a "Key", or a "Heart" that heals (and waits while the
-- knight is unhurt).
local World = require("Assets.Scripts.Lib.World")
local Save = require("Assets.Scripts.Lib.Save")
local Pickup = {}

Pickup.Properties = {
	Kind = "Key",
	Heals = 35.0
}

function Pickup:OnCreate()
	if self.Kind ~= "Key" and self.Kind ~= "Heart" then error("Pickup: unknown Kind '" .. tostring(self.Kind) .. "'") end
	self.Base = self.Entity.Translation
	if Save.Get(self.Entity.Name) then self.Entity:Destroy() end
end

function Pickup:OnUpdate()
	local time = Time.GetElapsed()
	self.Entity.Translation = self.Base + Vec3(0, 0.12 * math.sin(time * 2.2), 0)
	self.Entity.Rotation = Quat.AngleAxis(time * 1.6, Vec3(0, 1, 0))
	local toucher = self.Touching
	if not toucher or toucher.Dead then return end
	if self.Kind == "Key" then
		Events.Emit("KeyTaken")
		World.Sound("metalClick", self.Entity.WorldPosition, 1)
	elseif toucher.Health < toucher.MaxHealth then
		toucher.Health = math.min(toucher.MaxHealth, toucher.Health + self.Heals)
		World.Sound("handleSmallLeather", self.Entity.WorldPosition, 1)
	else
		return
	end
	self.Touching = nil
	Save.Mark(self.Entity.Name)
	self.Entity:Destroy()
end

function Pickup:OnTriggerEnter(other)
	if other.Name == "Knight" then self.Touching = other:GetScript() end
end

function Pickup:OnTriggerExit(other)
	if other.Name == "Knight" then self.Touching = nil end
end

return Pickup

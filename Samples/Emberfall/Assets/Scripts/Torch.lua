-- Flickers the light of a torch around its authored intensity, each torch in its own time.
local Torch = {}

function Torch:OnCreate()
	self.Base = self.Entity:GetComponent("PointLight").Intensity
	self.Phase = Math.Random() * 100
end

function Torch:OnUpdate()
	local time = Time.GetElapsed() + self.Phase
	self.Entity:SetComponent("PointLight", { Intensity = self.Base * (0.88 + 0.12 * math.sin(time * 9.1) * math.sin(time * 5.3 + 1.7)) })
end

return Torch

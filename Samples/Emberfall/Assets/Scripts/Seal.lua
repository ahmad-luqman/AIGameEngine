-- A flame that burns once its Flag is raised: it shows at a sealed door how much of the seal is broken.
local Save = require("Assets.Scripts.Lib.Save")
local Seal = {}

Seal.Properties = { Flag = "" }

function Seal:OnCreate()
	self.Fire, self.Glow = self.Entity:FindChild("Fire"), self.Entity:FindChild("Glow")
	if not self.Fire or not self.Glow then error("Seal: '" .. self.Entity.Name .. "' needs the children Fire and Glow") end
	self.Bright = self.Glow:GetComponent("PointLight").Intensity
	self.Glow:SetComponent("PointLight", { Intensity = 0 })
	if Save.Get(self.Flag) then self:Light() end
	Events.On("Flag", function(flag) if flag == self.Flag then self:Light() end end)
end

function Seal:Light()
	self.Glow:SetComponent("PointLight", { Intensity = self.Bright })
	self.Fire:PlayParticles()
end

return Seal

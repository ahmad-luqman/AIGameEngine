-- The level's music, in its AudioSource, and that of the boss, in the child "Fight", which takes over while World.Boss
-- stands. Fades run in real time: neither the pause menu nor slow motion holds them.
local World = require("Assets.Scripts.Lib.World")
local Music = {}

Music.Properties = { Volume = 0.6, FightVolume = 0.75 }

function Music:OnCreate()
	self.Fight = self.Entity:FindChild("Fight")
	-- The share of the boss' music, and how far the level's has come in.
	self.Share, self.Opening = 0, 0
end

function Music:OnUpdate()
	local step = Time.GetUnscaledDelta()
	local fighting = self.Fight ~= nil and World.Boss ~= nil
	if fighting and self.Share == 0 then self.Fight:PlayAudio() end
	local before = self.Share
	self.Opening = math.min(1, self.Opening + step / 3)
	self.Share = Math.Clamp(self.Share + (fighting and step / 1.0 or -step / 3.5), 0, 1)
	if before > 0 and self.Share == 0 then self.Fight:StopAudio() end
	if self.Opening < 1 or self.Share ~= before then
		self.Entity:SetComponent("AudioSource", { Volume = self.Volume * self.Opening * (1 - self.Share) })
		if self.Fight then self.Fight:SetComponent("AudioSource", { Volume = self.FightVolume * self.Share }) end
	end
end

return Music

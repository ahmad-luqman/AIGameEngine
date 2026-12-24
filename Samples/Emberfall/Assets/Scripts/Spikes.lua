-- A floor plate whose spikes come up every Period seconds: the tips show for Warning seconds, then they strike whoever
-- stands on the plate, the dead too. Offset shifts the plate's beat against its neighbours'.
local World = require("Assets.Scripts.Lib.World")
local Spikes = {}

Spikes.Properties = {
	Period = 3.2,
	Offset = 0.0,
	Warning = 0.55,
	Up = 0.8,
	Damage = 24.0
}

-- Feet nearer to the plate's middle than this are hit, which leaves a strip between two plates to wait on.
local Half = 1.45
local Hidden, Tips = -1.5, -1.12

function Spikes:OnCreate()
	self.Points = self.Entity:FindChild("Points")
	if not self.Points then error("Spikes: '" .. self.Entity.Name .. "' needs a Points child") end
	self.Clock = self.Offset % self.Period
	self.Height = Hidden
	self.Struck = {}
end

-- Seconds until the plate is safe to be on for at least `seconds`; 0 when it is now. For the test's bot.
function Spikes:SafeIn(seconds)
	local quiet = self.Period - self.Up
	if self.Clock + seconds <= quiet then return 0 end
	return self.Period - self.Clock
end

function Spikes:OnUpdate(dt)
	-- The beat: hidden, the warning, up; the clock starts anew when they go down.
	self.Clock = self.Clock + dt
	if self.Clock >= self.Period then self.Clock = self.Clock - self.Period end
	local quiet = self.Period - self.Up
	local up = self.Clock >= quiet
	local goal = up and 0 or self.Clock >= quiet - self.Warning and Tips or Hidden
	self.Height = self.Height + (goal - self.Height) * World.Ease(up and 30 or 9, dt)
	self.Points.Translation = Vec3(0, self.Height, 0)
	if up ~= self.WasUp then
		self.WasUp = up
		self.Struck = {}
		if up then World.Sound("metalPot3", self.Entity.WorldPosition, 0.45) end
	end
	if not up then return end
	local middle = self.Entity.WorldPosition
	for _, entity in ipairs(Physics.OverlapSphere(middle, Half * 1.5, { Layers = { "Player", "Enemy" } })) do
		local way = entity.WorldPosition - middle
		local script = entity:GetScript()
		if not self.Struck[entity.ID] and script and script.TakeHit and math.abs(way.x) < Half and math.abs(way.z) < Half and way.y < 0.8 then
			self.Struck[entity.ID] = true
			script:TakeHit({ Damage = self.Damage, Poise = 100, From = middle, Unblockable = true })
		end
	end
end

return Spikes

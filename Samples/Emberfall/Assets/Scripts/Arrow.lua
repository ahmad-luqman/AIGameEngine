-- A bolt in flight. Whoever shoots calls Fly right after Scene.Instantiate; it strikes the first thing in its way.
local World = require("Assets.Scripts.Lib.World")
local Arrow = {}

Arrow.Properties = {
	Speed = 15.0,
	Damage = 14.0,
	Range = 30.0,
	-- What it sounds like against a wall.
	Thud = "chop"
}

function Arrow:OnCreate()
	self.Flown = 0
	World.Arrows[self.Entity.ID] = self
end

function Arrow:OnDestroy()
	World.Arrows[self.Entity.ID] = nil
end

function Arrow:Fly(direction, damage)
	self.Direction = direction:Normalized()
	self.Damage = damage
	self.Entity:LookAt(self.Entity.WorldPosition + self.Direction)
end

function Arrow:OnUpdate(dt)
	if not self.Direction then return end
	local from, step = self.Entity.WorldPosition, self.Speed * dt
	local hit = Physics.SphereCast(from, 0.12, self.Direction, step, { Layers = { "Default", "Player" } })
	if hit then
		local target = hit.Entity:GetScript()
		local result = hit.Entity.Name == "Knight" and target and target:TakeHit({ Damage = self.Damage, Poise = self.Damage, From = from - self.Direction * 2 })
		-- One that was dodged flies on.
		if hit.Entity.Name ~= "Knight" or result then
			if not result then World.Sound(self.Thud, from, 0.35) end
			self.Entity:Destroy()
			return
		end
	end
	self.Entity.WorldPosition = from + self.Direction * step
	self.Flown = self.Flown + step
	if self.Flown > self.Range then self.Entity:Destroy() end
end

return Arrow

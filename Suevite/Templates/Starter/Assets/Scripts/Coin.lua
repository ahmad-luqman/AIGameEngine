-- Spins until the player touches it, then tells the game (the CoinCollected event) and disappears. Copy a coin in the
-- scene to add another, and keep its name: the game counts the entities named Coin when it starts.
local Coin = {}

Coin.Properties = {
	-- Degrees per second.
	SpinSpeed = 180
}

function Coin:OnCreate()
	self.Angle = 0
end

function Coin:OnUpdate(dt)
	self.Angle = (self.Angle + self.SpinSpeed * dt) % 360
	self.Entity.Rotation = Quat.AngleAxis(math.rad(self.Angle), Vec3(0, 1, 0))
end

function Coin:OnTriggerEnter(other)
	-- A destroyed entity stays until the frame ends, so make sure a coin counts once.
	if other.Name ~= "Player" or self.Taken then return end
	self.Taken = true
	Events.Emit("CoinCollected")
	self.Entity:Destroy()
end

return Coin

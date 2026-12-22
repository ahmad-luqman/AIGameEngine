-- Follows the player from behind and above, a little late so that movement feels smooth. It only moves the
-- camera: the angle is the Camera entity's own rotation, to adjust along with Height and Distance.
local FollowCamera = {}

FollowCamera.Properties = {
	Height = 6.0,
	Distance = 9.0,
	-- Higher catches up faster.
	Sharpness = 5.0
}

function FollowCamera:OnCreate()
	self.Player = Scene.FindEntityByName("Player")
end

-- Runs after every OnUpdate and the physics, so the player is where this frame draws it.
function FollowCamera:OnLateUpdate(dt)
	local wanted = self.Player.WorldPosition + Vec3(0, self.Height, self.Distance)
	-- The share of the way to go this frame: the same speed at any frame rate.
	local share = 1 - math.exp(-self.Sharpness * dt)
	self.Entity.WorldPosition = self.Entity.WorldPosition:Lerp(wanted, share)
end

return FollowCamera

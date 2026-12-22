-- Moves the player with the project's input actions (MoveX, MoveY and Jump, in Input.binput) and puts it back at the
-- start after a fall. The CharacterController component does the colliding; this script only says where to go.
local Player = {}

-- Properties show in the editor's inspector, where each entity can have its own values.
Player.Properties = {
	Speed = 6.0,
	JumpSpeed = 7.0,
	-- Falling below this height counts as a fall.
	FallHeight = -8.0
}

function Player:OnCreate()
	self.Start = self.Entity.WorldPosition
end

function Player:OnUpdate(dt)
	-- The camera looks along -Z, so "up" on the stick moves that way.
	local move = Vec3(Input.GetAction("MoveX"), 0, -Input.GetAction("MoveY"))
	if move:Length() > 1 then move = move:Normalized() end
	local velocity = move * self.Speed
	-- An upward velocity makes a grounded character jump; gravity does the rest. Down rather than Pressed: physics has a
	-- rate of its own, so on a fast display the next frame's Move could replace a one-frame jump before physics saw it.
	if Input.IsActionDown("Jump") and self.Entity:IsGrounded() then velocity.y = self.JumpSpeed end
	self.Entity:Move(velocity)

	if self.Entity.WorldPosition.y < self.FallHeight then
		self.Entity.WorldPosition = self.Start
	end
end

return Player

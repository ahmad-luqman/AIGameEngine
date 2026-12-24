-- The camera behind the knight. The mouse or the right stick turns it; left alone it swings round behind a running
-- knight; a locked enemy holds it; and walls push it in.
local World = require("Assets.Scripts.Lib.World")
local Settings = require("Assets.Scripts.Lib.Settings")
local OrbitCamera = {}

OrbitCamera.Properties = {
	Distance = 6.8,
	-- Where it looks, above the knight's feet: just over the head, so the knight stands below the middle of the picture.
	Height = 2.5,
	-- Degrees per game-view unit of mouse movement, and per second at full stick.
	MouseSensitivity = 0.12,
	StickSpeed = 170.0,
	MinPitch = -12.0,
	MaxPitch = 62.0,
	-- The pitch it starts at and returns to.
	RestPitch = 18.0,
	-- Seconds without a look input before it follows a running knight round; how fast it then does (1/s).
	FollowDelay = 1.2,
	FollowRate = 1.3
}

local Radius = 0.3
-- Something thin passing between (a pillar) is ignored for this long, and the way must be clear for as long again
-- before the camera backs out: otherwise it pumps in and out along a row of pillars.
local Patience = 0.2
local MinReach = 1.0

function OrbitCamera:OnCreate()
	local knight = Scene.FindEntityByName("Knight")
	if not knight then error("OrbitCamera: the scene has no entity named 'Knight'") end
	self.Target = knight
	self.Shake = 0
	self.Clock = 0
	Events.On("Shake", function(amount) self.Shake = math.min(1, self.Shake + amount) end)
	Events.On("PlayerRevived", function() self:Snap() end)
	Events.On("PlayerPlaced", function() self:Snap() end)
	Events.On("PlayerSwept", function() self:Snap() end)
	Input.SetCursorMode("Locked")
	self:Snap()
end

-- Straight behind the knight, without gliding there.
function OrbitCamera:Snap()
	self.Yaw = World.YawOf(self.Target.Rotation * Vec3(0, 0, 1))
	self.Pitch = math.rad(self.RestPitch)
	self.Focus = self.Target.WorldPosition + Vec3(0, self.Height, 0)
	self.Lead = Vec3(0, 0, 0)
	self.Reach = self.Distance
	self.Covered, self.Clear = Patience, 0
	self.LookIdle = 0
	self:Place(0)
end

function OrbitCamera:Place(dt)
	local focus = self.Focus + self.Lead
	local ahead = World.Facing(self.Yaw) * math.cos(self.Pitch) - Vec3(0, math.sin(self.Pitch), 0)
	local level = { Layers = { "Default" } }
	local hit = Physics.SphereCast(focus, Radius, ahead * -1, self.Distance, level)
	local free = hit and math.max(MinReach, hit.Distance) or self.Distance
	if free < self.Reach then
		self.Covered, self.Clear = self.Covered + dt, 0
		if #Physics.OverlapSphere(focus - ahead * self.Reach, Radius, level) > 0 then
			-- Never inside a wall, not for a frame.
			self.Reach = free
		elseif self.Covered >= Patience then
			self.Reach = self.Reach + (free - self.Reach) * World.Ease(16, dt)
		end
	else
		self.Covered, self.Clear = 0, self.Clear + dt
		if self.Clear >= Patience then self.Reach = self.Reach + (free - self.Reach) * World.Ease(3.5, dt) end
	end
	-- A shake is a short sway that fades, not a new random place every frame, which would only blur.
	local sway = self.Shake * self.Shake * 0.35
	local right = Vec3(-math.cos(self.Yaw), 0, math.sin(self.Yaw))
	local offset = right * (math.sin(self.Clock * 61) * sway) + Vec3(0, math.sin(self.Clock * 47 + 1) * sway, 0)
	self.Entity.WorldPosition = focus - ahead * self.Reach + offset
	self.Entity:LookAt(self.Entity.WorldPosition + ahead)
end

function OrbitCamera:OnUpdate(dt)
	-- A click takes the mouse again, unless it is for the pause menu (Menu.lua).
	if dt > 0 and Input.IsMouseButtonPressed("Left") and Input.GetCursorMode() ~= "Locked" then Input.SetCursorMode("Locked") end
end

-- Keeps knight and enemy in the picture: looks along the line between them, from higher up the closer they are.
function OrbitCamera:HoldEnemy(enemy, dt)
	local way = World.Flat(enemy.Entity.WorldPosition - self.Target.WorldPosition)
	local distance = way:Length()
	-- Face to face, a step aside turns that line a long way: follow it more slowly.
	local rate = 6 * Math.Clamp(distance / 4, 0.25, 1)
	if distance > 0.5 then self.Yaw = self.Yaw + World.Turn(self.Yaw, World.YawOf(way)) * World.Ease(rate, dt) end
	local pitch = math.rad(self.RestPitch + 7 * (1 - Math.Clamp(distance / 6, 0, 1)))
	self.Pitch = self.Pitch + (pitch - self.Pitch) * World.Ease(3, dt)
	local lead = way * 0.25
	if World.Blocked(self.Focus, self.Focus + lead) then return Vec3(0, 0, 0) end
	return lead
end

-- Swings round behind the knight's run. Running at the camera leaves it alone: that is backing away, not turning.
function OrbitCamera:Follow(knight, dt)
	local run = World.Flat(knight.Velocity)
	if run:Length() < 2 or knight.Action then return end
	local turn = World.Turn(self.Yaw, World.YawOf(run))
	self.Yaw = self.Yaw + math.sin(turn) * World.Ease(self.FollowRate, dt)
	self.Pitch = self.Pitch + (math.rad(self.RestPitch) - self.Pitch) * World.Ease(self.FollowRate * 0.6, dt)
end

function OrbitCamera:OnLateUpdate(dt)
	if dt == 0 then return end
	self.Clock = self.Clock + dt
	local turn, tilt = Input.GetAction("LookX") * self.StickSpeed * dt, Input.GetAction("LookY") * self.StickSpeed * 0.7 * dt
	if Input.GetCursorMode() == "Locked" then
		local mouse = Input.GetMouseDelta()
		turn, tilt = turn + mouse.x * self.MouseSensitivity, tilt + mouse.y * self.MouseSensitivity
	end
	turn, tilt = turn * Settings.Look, tilt * Settings.Look * (Settings.Invert and -1 or 1)
	self.LookIdle = (turn ~= 0 or tilt ~= 0) and 0 or self.LookIdle + dt

	local wanted = self.Target.WorldPosition + Vec3(0, self.Height, 0)
	-- Close behind over the ground; softer up and down, so stairs and landings do not jerk the picture.
	local glide = (wanted - self.Focus) * World.Ease(16, dt)
	glide.y = (wanted.y - self.Focus.y) * World.Ease(7, dt)
	self.Focus = self.Focus + glide

	local knight = self.Target:GetScript()
	local lead = Vec3(0, 0, 0)
	if knight and knight.Target then
		lead = self:HoldEnemy(knight.Target, dt)
	else
		self.Yaw = self.Yaw - math.rad(turn)
		self.Pitch = self.Pitch + math.rad(tilt)
		if knight and not knight.Dead and self.LookIdle >= self.FollowDelay then self:Follow(knight, dt) end
	end
	self.Pitch = Math.Clamp(self.Pitch, math.rad(self.MinPitch), math.rad(self.MaxPitch))
	self.Lead = self.Lead + (lead - self.Lead) * World.Ease(4, dt)
	self.Shake = self.Shake * (1 - World.Ease(7, dt))
	self:Place(dt)
end

return OrbitCamera

-- The camera behind the knight: the mouse or the right stick turns it, a locked enemy holds it, and walls push it in.
local World = require("Assets.Scripts.Lib.World")
local OrbitCamera = {}

OrbitCamera.Properties = {
	Distance = 6.2,
	-- Where it looks, above the knight's feet.
	Height = 2.45,
	-- Degrees per game-view unit of mouse movement, and per second at full stick.
	MouseSensitivity = 0.12,
	StickSpeed = 170.0,
	MinPitch = -12.0,
	MaxPitch = 62.0
}

local Radius = 0.3

function OrbitCamera:OnCreate()
	local knight = Scene.FindEntityByName("Knight")
	if not knight then error("OrbitCamera: the scene has no entity named 'Knight'") end
	self.Target = knight
	self.Shake = 0
	Events.On("Shake", function(amount) self.Shake = math.min(0.5, self.Shake + amount) end)
	Events.On("PlayerRevived", function() self:Snap() end)
	Input.SetCursorMode("Locked")
	self:Snap()
end

-- Straight behind the knight, without gliding there.
function OrbitCamera:Snap()
	local facing = self.Target.Rotation * Vec3(0, 0, 1)
	self.Yaw = World.YawOf(facing)
	self.Pitch = math.rad(14)
	self.Focus = self.Target.WorldPosition + Vec3(0, self.Height, 0)
	self.Reach = self.Distance
	self:Place()
end

function OrbitCamera:Place()
	local ahead = World.Facing(self.Yaw) * math.cos(self.Pitch) - Vec3(0, math.sin(self.Pitch), 0)
	-- In at once when a wall comes between, out again slowly (OnLateUpdate eases Reach).
	local hit = Physics.SphereCast(self.Focus, Radius, ahead * -1, self.Distance, { Layers = { "Default" } })
	if hit then self.Reach = math.min(self.Reach, math.max(0.8, hit.Distance)) end
	local jolt = Vec3(Math.Random() - 0.5, Math.Random() - 0.5, Math.Random() - 0.5) * self.Shake
	self.Entity.WorldPosition = self.Focus - ahead * self.Reach + jolt
	self.Entity:LookAt(self.Focus + ahead)
end

function OrbitCamera:OnUpdate()
	-- Escape gives the mouse back, a click takes it again.
	if Input.IsKeyPressed("Escape") then Input.SetCursorMode("Normal") end
	if Input.IsMouseButtonPressed("Left") and Input.GetCursorMode() ~= "Locked" then Input.SetCursorMode("Locked") end
end

function OrbitCamera:OnLateUpdate(dt)
	if Input.GetCursorMode() == "Locked" then
		local mouse = Input.GetMouseDelta()
		self.Yaw = self.Yaw - math.rad(mouse.x * self.MouseSensitivity)
		self.Pitch = self.Pitch + math.rad(mouse.y * self.MouseSensitivity)
	end
	self.Yaw = self.Yaw - math.rad(Input.GetAction("LookX") * self.StickSpeed * dt)
	self.Pitch = self.Pitch + math.rad(Input.GetAction("LookY") * self.StickSpeed * 0.7 * dt)
	local knight = self.Target:GetScript()
	if knight and knight.Target then
		local way = knight.Target.Entity.WorldPosition - self.Target.WorldPosition
		self.Yaw = self.Yaw + World.Turn(self.Yaw, World.YawOf(way)) * World.Ease(5, dt)
	end
	self.Pitch = Math.Clamp(self.Pitch, math.rad(self.MinPitch), math.rad(self.MaxPitch))
	local wanted = self.Target.WorldPosition + Vec3(0, self.Height, 0)
	self.Focus = self.Focus + (wanted - self.Focus) * World.Ease(14, dt)
	self.Reach = self.Reach + (self.Distance - self.Reach) * World.Ease(4, dt)
	self.Shake = self.Shake * (1 - World.Ease(12, dt))
	self:Place()
end

return OrbitCamera

-- A door in a wall. OpensOn names what opens it: "Key" waits for the knight to use a key on it, anything else is a list
-- of flags (Lib/Save.lua) that must all be raised. With ShutsOn it stands open until that event falls it shut behind the
-- knight. The Leaf child turns on its hinge; the Blocker child stops everyone while it is shut.
local World = require("Assets.Scripts.Lib.World")
local Save = require("Assets.Scripts.Lib.Save")
local Gate = {}

Gate.Properties = {
	OpensOn = "Key",
	ShutsOn = "",
	Locked = "Locked. Somebody here must hold the key.",
	Angle = 105.0
}

function Gate:OnCreate()
	self.Leaf, self.Blocker = self.Entity:FindChild("Leaf"), self.Entity:FindChild("Blocker")
	if not self.Leaf or not self.Blocker then error("Gate: '" .. self.Entity.Name .. "' needs the children Leaf and Blocker") end
	self.Closed = self.Leaf.Rotation
	self.Bar = self.Blocker.Translation
	self.Reach = 3
	self.Open = Save.Get(self.Entity.Name) or self:Released() or self.ShutsOn ~= ""
	self.Share = self.Open and 1 or 0
	self:Pose()
	World.Interactables[self.Entity.ID] = self
	Events.On("Flag", function() if self:Released() then self:Set(true) end end)
	if self.ShutsOn ~= "" then
		Events.On(self.ShutsOn, function() if not self:Released() then self:Set(false) end end)
		-- Whoever fell inside comes back outside.
		Events.On("PlayerRevived", function() self:Set(true) end)
	end
end

function Gate:OnDestroy()
	World.Interactables[self.Entity.ID] = nil
end

function Gate:Released()
	return self.OpensOn ~= "Key" and Save.Has(self.OpensOn)
end

function Gate:Prompt()
	return not self.Open and "Open" or nil
end

function Gate:Interact()
	if self.Open then return end
	if self.OpensOn == "Key" and Scene.FindEntityByName("Game"):GetScript():TakeKey() then
		World.Sound("key_open_01", self.Entity.WorldPosition, 1)
		Save.Mark(self.Entity.Name)
		self:Set(true)
	else
		World.Sound("metalLatch", self.Entity.WorldPosition, 0.9)
		Events.Emit("Hint", self.Locked)
	end
end

function Gate:Set(open)
	if self.Open == open then return end
	self.Open = open
	World.Sound(open and "doorOpen_1" or "slam_01", self.Entity.WorldPosition, 1)
	-- An opening door lets through at once, a falling one stops at once.
	self:Pose()
end

function Gate:Pose()
	local eased = self.Share * self.Share * (3 - 2 * self.Share)
	self.Leaf.Rotation = self.Closed * Quat.AngleAxis(math.rad(self.Angle * eased), Vec3(0, 1, 0))
	self.Blocker.Translation = self.Bar - Vec3(0, self.Open and 60 or 0, 0)
end

function Gate:OnUpdate(dt)
	local goal = self.Open and 1 or 0
	if self.Share == goal then return end
	local step = dt / (self.Open and 1.1 or 0.25)
	self.Share = self.Open and math.min(1, self.Share + step) or math.max(0, self.Share - step)
	self:Pose()
end

return Gate

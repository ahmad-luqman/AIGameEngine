-- A door in a wall: OpensOn names what opens it. "Key" waits for the knight to use a key on it, any other name for the
-- event of that name. The Leaf child turns on its hinge, and the Blocker child, which stops everyone, goes away.
local World = require("Assets.Scripts.Lib.World")
local Gate = {}

Gate.Properties = {
	OpensOn = "Key",
	Locked = "Locked. Somebody here must hold the key.",
	Angle = 105.0
}

function Gate:OnCreate()
	self.Leaf, self.Blocker = self.Entity:FindChild("Leaf"), self.Entity:FindChild("Blocker")
	if not self.Leaf or not self.Blocker then error("Gate: '" .. self.Entity.Name .. "' needs the children Leaf and Blocker") end
	self.Closed = self.Leaf.Rotation
	self.Share = 0
	self.Open = false
	self.Reach = 3
	if self.OpensOn == "Key" then
		World.Interactables[self.Entity.ID] = self
	else
		Events.On(self.OpensOn, function() self:Unlock() end)
	end
end

function Gate:OnDestroy()
	World.Interactables[self.Entity.ID] = nil
end

function Gate:Prompt()
	return not self.Open and "Open" or nil
end

function Gate:Interact()
	if self.Open then return end
	local game = Scene.FindEntityByName("Game"):GetScript()
	if game:TakeKey() then
		World.Sound("key_open_01", self.Entity.WorldPosition, 1)
		self:Unlock()
	else
		World.Sound("metalLatch", self.Entity.WorldPosition, 0.9)
		Events.Emit("Hint", self.Locked)
	end
end

function Gate:Unlock()
	if self.Open then return end
	self.Open = true
	self.Blocker:Destroy()
	World.Sound("doorOpen_1", self.Entity.WorldPosition, 1)
end

function Gate:OnUpdate(dt)
	if not self.Open or self.Share >= 1 then return end
	self.Share = math.min(1, self.Share + dt / 1.1)
	local eased = self.Share * self.Share * (3 - 2 * self.Share)
	self.Leaf.Rotation = self.Closed * Quat.AngleAxis(math.rad(self.Angle * eased), Vec3(0, 1, 0))
end

return Gate

-- A lever that is pulled once and raises a flag. Its Handle child tips over.
local World = require("Assets.Scripts.Lib.World")
local Save = require("Assets.Scripts.Lib.Save")
local Lever = {}

Lever.Properties = {
	Flag = "",
	Action = "Pull the lever",
	Hint = ""
}

function Lever:OnCreate()
	self.Handle = self.Entity:FindChild("Handle")
	if not self.Handle or self.Flag == "" then error("Lever: '" .. self.Entity.Name .. "' needs a Handle child and a Flag") end
	self.Pulled = Save.Get(self.Flag) == true
	self.Share = self.Pulled and 1 or 0
	self.Reach = 2.4
	self:Pose()
	World.Interactables[self.Entity.ID] = self
end

function Lever:OnDestroy()
	World.Interactables[self.Entity.ID] = nil
end

function Lever:Prompt()
	return not self.Pulled and self.Action or nil
end

function Lever:Interact()
	if self.Pulled then return end
	self.Pulled = true
	World.Sound("switch_01", self.Entity.WorldPosition, 1)
	World.Sound("creak1", self.Entity.WorldPosition, 0.8)
	if self.Hint ~= "" then Events.Emit("Hint", self.Hint) end
	Save.Raise(self.Flag)
end

function Lever:Pose()
	self.Handle.Rotation = Quat.AngleAxis(math.rad(-40 + 80 * self.Share), Vec3(1, 0, 0))
end

function Lever:OnUpdate(dt)
	if not self.Pulled or self.Share >= 1 then return end
	self.Share = math.min(1, self.Share + dt / 0.35)
	self:Pose()
end

return Lever

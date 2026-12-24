-- A chest with one more flask in it, which the knight keeps for the rest of the game.
local World = require("Assets.Scripts.Lib.World")
local Save = require("Assets.Scripts.Lib.Save")
local Chest = {}

function Chest:OnCreate()
	self.Lid = self.Entity:FindChild("Lid")
	if not self.Lid then error("Chest: '" .. self.Entity.Name .. "' needs a Lid child") end
	self.Open = Save.Get(self.Entity.Name) == true
	self.Share = self.Open and 1 or 0
	self.Reach = 2.2
	self:Pose()
	World.Interactables[self.Entity.ID] = self
end

function Chest:OnDestroy()
	World.Interactables[self.Entity.ID] = nil
end

function Chest:Prompt()
	return not self.Open and "Open the chest" or nil
end

function Chest:Interact(knight)
	if self.Open then return end
	self.Open = true
	Save.Mark(self.Entity.Name)
	local run = Save.Current()
	run.ExtraFlasks = run.ExtraFlasks + 1
	knight.MaxFlasks, knight.Flasks = knight.MaxFlasks + 1, knight.Flasks + 1
	World.Sound("creak1", self.Entity.WorldPosition, 1)
	Events.Emit("Hint", "Another flask. You carry " .. math.floor(knight.MaxFlasks) .. " now.")
end

function Chest:Pose()
	self.Lid.Rotation = Quat.AngleAxis(math.rad(-105 * self.Share), Vec3(1, 0, 0))
end

function Chest:OnUpdate(dt)
	if not self.Open or self.Share >= 1 then return end
	self.Share = math.min(1, self.Share + dt / 0.7)
	self:Pose()
end

return Chest

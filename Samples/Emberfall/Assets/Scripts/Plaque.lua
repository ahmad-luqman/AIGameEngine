-- Something to read.
local World = require("Assets.Scripts.Lib.World")
local Plaque = {}

Plaque.Properties = { Text = "" }

function Plaque:OnCreate()
	self.Reach = 2.2
	World.Interactables[self.Entity.ID] = self
end

function Plaque:OnDestroy()
	World.Interactables[self.Entity.ID] = nil
end

function Plaque:Prompt() return "Read" end

function Plaque:Interact()
	World.Sound("bookFlip1", self.Entity.WorldPosition, 0.8)
	Events.Emit("Hint", self.Text, 8)
end

return Plaque

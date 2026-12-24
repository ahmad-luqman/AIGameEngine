-- A place that says something the first time the knight walks in: a hint, a new objective, the end of the
-- level, or a place to come back to.
local World = require("Assets.Scripts.Lib.World")
local Notice = {}

Notice.Properties = {
	Hint = "",
	Objective = "",
	-- An event to send, without arguments ("LevelDone").
	Event = "",
	-- Whoever falls after this comes back here, facing the way the notice does.
	Checkpoint = false
}

function Notice:OnTriggerEnter(other)
	if self.Done or other.Name ~= "Knight" then return end
	self.Done = true
	if self.Hint ~= "" then Events.Emit("Hint", self.Hint) end
	if self.Objective ~= "" then Events.Emit("Objective", self.Objective) end
	if self.Checkpoint then
		local place = self.Entity.WorldPosition
		Events.Emit("Checkpoint", Vec3(place.x, other.WorldPosition.y, place.z), World.YawOf(self.Entity.Rotation * Vec3(0, 0, 1)))
	end
	if self.Event ~= "" then Events.Emit(self.Event) end
end

return Notice

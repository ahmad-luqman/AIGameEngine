-- A place that says something the first time the knight walks in: a hint, a new objective, a place to
-- come back to, or an event for the level.
local World = require("Assets.Scripts.Lib.World")
local Save = require("Assets.Scripts.Lib.Save")
local Notice = {}

Notice.Properties = {
	Hint = "",
	Objective = "",
	-- An event to send, without arguments ("LevelDone"); with Again, every time the knight walks in.
	Event = "",
	-- Whoever falls after this comes back here, facing the way the notice does.
	Checkpoint = false,
	-- Whether a checkpoint also restores health and flasks.
	Rest = false,
	-- A flag to raise (Lib/Save.lua).
	Flag = "",
	Again = false,
	-- Flags without which nothing happens yet.
	After = ""
}

function Notice:OnTriggerEnter(other)
	if other.Name ~= "Knight" or Save.Get(self.Entity.Name) or (self.After ~= "" and not Save.Has(self.After)) then return end
	if not self.Again then Save.Mark(self.Entity.Name) end
	if self.Hint ~= "" then Events.Emit("Hint", self.Hint) end
	if self.Objective ~= "" then Events.Emit("Objective", self.Objective) end
	if self.Checkpoint then
		local place = self.Entity.WorldPosition
		Events.Emit(self.Rest and "Rested" or "Checkpoint", Vec3(place.x, other.WorldPosition.y, place.z), World.YawOf(self.Entity.Rotation * Vec3(0, 0, 1)))
	end
	if self.Event ~= "" then Events.Emit(self.Event) end
	if self.Flag ~= "" then Save.Raise(self.Flag) end
end

return Notice

-- A place that says something the first time the knight walks in: a hint, a new objective, or the end of the level.
local Notice = {}

Notice.Properties = {
	Hint = "",
	Objective = "",
	-- An event to send, without arguments ("LevelDone").
	Event = ""
}

function Notice:OnTriggerEnter(other)
	if self.Done or other.Name ~= "Knight" then return end
	self.Done = true
	if self.Hint ~= "" then Events.Emit("Hint", self.Hint) end
	if self.Objective ~= "" then Events.Emit("Objective", self.Objective) end
	if self.Event ~= "" then Events.Emit(self.Event) end
end

return Notice

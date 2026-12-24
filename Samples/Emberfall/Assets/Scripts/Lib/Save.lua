-- The run: which level, where to come back to, what the knight carries, and what has happened in the level ("marks":
-- the fallen, opened doors, pulled levers). Everything that must not happen twice asks Get in OnCreate and calls Mark.
-- Write puts it on disk, at checkpoints only, so a continued game is always one whole moment of the past.
local Save = { Run = nil }

Save.First = "Assets/Scenes/Gatehouse.bscene"
-- Marks are kept by entity name, so a change to the levels that renames entities must count this up.
local Version = 1

local function Fresh(level)
	return { Version = Version, Level = level, Keys = 0, Embers = 0, Deaths = 0, ExtraFlasks = 0, Marks = {} }
end

-- The run of the scene that plays. A level started on its own (from the editor, or by a test) begins a fresh one.
local function Current()
	local path = Scene.GetPath()
	if not Save.Run or Save.Run.Level ~= path then Save.Run = Fresh(path) end
	return Save.Run
end
Save.Current = Current

function Save.Get(name)
	return Current().Marks[name]
end

function Save.Mark(name)
	Current().Marks[name] = true
end

-- A mark that others wait for: tells them, once.
function Save.Raise(flag)
	if Save.Get(flag) then return end
	Save.Mark(flag)
	Events.Emit("Flag", flag)
end

-- Whether every flag of a list ("LampsLit,SpikesPassed") is raised; never for an empty one.
function Save.Has(flags)
	local any = false
	for flag in string.gmatch(flags, "[^,%s]+") do
		if not Save.Get(flag) then return false end
		any = true
	end
	return any
end

function Save.Write()
	Storage.Set("Run", Current())
	local ok, reason = Storage.Save()
	if not ok then Log.Warn("Emberfall: progress was not saved: " .. tostring(reason)) end
	return ok
end

-- The run on disk, or nil: none yet, or one of another version of the game.
function Save.Stored()
	local run = Storage.Get("Run")
	if type(run) ~= "table" or run.Version ~= Version or type(run.Level) ~= "string" or type(run.Marks) ~= "table" then return nil end
	return run
end

function Save.New()
	Save.Run = Fresh(Save.First)
	Scene.Load(Save.First)
end

function Save.Continue()
	local run = Save.Stored()
	if not run then return false end
	Save.Run = run
	Scene.Load(run.Level)
	return true
end

-- The game is won: there is nothing left to continue.
function Save.Finish()
	Storage.Delete("Run")
	local ok, reason = Storage.Save()
	if not ok then Log.Warn("Emberfall: the finished game was not put away: " .. tostring(reason)) end
end

-- On to the next level: embers, falls and flasks go along, keys and marks stay behind.
function Save.Enter(level)
	local run = Current()
	run.Level, run.Place, run.Keys, run.Marks = level, nil, 0, {}
	Scene.Load(level)
end

return Save

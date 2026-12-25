-- What the player set in the settings menu, kept in Storage apart from the saved game.
local Settings = { Music = 0.8, Sound = 1.0, Look = 1.0, Invert = false, Difficulty = "Normal" }

local Names = { "Music", "Sound", "Look", "Invert", "Difficulty" }

-- Damage scales what the knight takes, Rest how long enemies wait between their blows. Their health stays the same, so
-- that no fight only gets longer. Against the Necromancer Warning scales the time to leave its soulfire, Slump how long it
-- lies open once its ward breaks, Flasks is how many that fills again, and with Scars it keeps the wounds of the phases it
-- has lost when the knight falls. Hard is what the numbers in the other scripts say.
local Order = { "Easy", "Normal", "Hard" }
local Difficulties = {
	Easy = { Damage = 0.55, Rest = 1.6, Warning = 1.5, Slump = 1.8, Flasks = 2, Scars = true },
	Normal = { Damage = 0.8, Rest = 1.2, Warning = 1.25, Slump = 1.4, Flasks = 1, Scars = true },
	Hard = { Damage = 1.0, Rest = 1.0, Warning = 1.0, Slump = 1.0, Flasks = 0, Scars = false }
}

-- Reads them from disk, if they are there, and makes them count. Every scene does so once: volumes belong to the session.
function Settings.Load()
	local stored = Storage.Get("Settings")
	for _, name in ipairs(Names) do
		if type(stored) == "table" and type(stored[name]) == type(Settings[name]) then Settings[name] = stored[name] end
	end
	if not Difficulties[Settings.Difficulty] then Settings.Difficulty = "Normal" end
	Settings.Apply()
end

-- What the difficulty scales. Asked for at every use, so a change counts in the middle of a fight.
function Settings.Challenge()
	return Difficulties[Settings.Difficulty]
end

function Settings.NextDifficulty()
	for i, name in ipairs(Order) do
		if name == Settings.Difficulty then
			Settings.Difficulty = Order[i % #Order + 1]
			return
		end
	end
end

function Settings.Apply()
	Audio.SetBusVolume("Music", Math.Clamp(Settings.Music, 0, 1))
	Audio.SetBusVolume("SFX", Math.Clamp(Settings.Sound, 0, 1))
end

function Settings.Write()
	local stored = {}
	for _, name in ipairs(Names) do stored[name] = Settings[name] end
	Storage.Set("Settings", stored)
	local ok, reason = Storage.Save()
	if not ok then Log.Warn("Emberfall: the settings were not saved: " .. tostring(reason)) end
end

return Settings

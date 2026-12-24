-- What the player set in the settings menu, kept in Storage apart from the saved game.
local Settings = { Music = 0.8, Sound = 1.0, Look = 1.0, Invert = false }

local Names = { "Music", "Sound", "Look", "Invert" }

-- Reads them from disk, if they are there, and makes them count. Every scene does so once: volumes belong to the session.
function Settings.Load()
	local stored = Storage.Get("Settings")
	for _, name in ipairs(Names) do
		if type(stored) == "table" and type(stored[name]) == type(Settings[name]) then Settings[name] = stored[name] end
	end
	Settings.Apply()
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

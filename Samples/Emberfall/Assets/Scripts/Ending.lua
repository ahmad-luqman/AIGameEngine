-- After the last ember: the run's figures, the credits, and the way back to the title. The run is over, so its saved game goes.
local Save = require("Assets.Scripts.Lib.Save")
local Settings = require("Assets.Scripts.Lib.Settings")
local Ending = {}

local function Count(number, thing)
	number = math.floor(number)
	return number .. " " .. thing .. (number == 1 and "" or "s")
end

function Ending:OnCreate()
	Settings.Load()
	Input.SetCursorMode("Normal")
	local run = Save.Current()
	local falls = run.Deaths == 0 and "Never fell" or "Fell " .. Count(run.Deaths, "time")
	local figures = Count(run.Embers, "ember") .. " rekindled      " .. falls .. "      " .. Count((run.Seconds or 0) / 60, "minute")
	local text = Scene.FindEntityByName("FiguresText")
	if not text then error("Ending: the scene has no entity named 'FiguresText'") end
	text:SetComponent("UIText", { Text = figures })
	Save.Finish()
	UI.SetFocus(Scene.FindEntityByName("LeaveButton"))
end

function Ending:OnLeave()
	Scene.Load("Assets/Scenes/Title.bscene")
end

return Ending

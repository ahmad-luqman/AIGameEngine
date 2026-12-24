-- The title screen: a new game, the saved one, or out.
local Save = require("Assets.Scripts.Lib.Save")
local Title = {}

function Title:OnCreate()
	Input.SetCursorMode("Normal")
	local stored = Save.Stored() ~= nil
	local continue, new = Scene.FindEntityByName("ContinueButton"), Scene.FindEntityByName("NewButton")
	if not continue or not new then error("Title: the scene needs ContinueButton and NewButton") end
	continue:SetComponent("UIRect", { Visible = stored })
	UI.SetFocus(stored and continue or new)
	Audio.SetReverb({ RoomSize = 0.75, Damping = 0.45, Width = 1.0 })
end

function Title:OnContinue()
	Audio.PlayOneShot("Assets/Audio/gong_01.ogg", nil, 0.6)
	Save.Continue()
end

function Title:OnNew()
	Audio.PlayOneShot("Assets/Audio/gong_01.ogg", nil, 0.6)
	Save.New()
end

function Title:OnQuit()
	Game.Quit()
end

return Title

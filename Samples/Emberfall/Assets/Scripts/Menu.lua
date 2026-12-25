-- The settings, and over a level the pause menu: Escape or Start freezes the game and shows the Root panel, whose buttons
-- lead on, to the settings or back to the title. On the title screen Root is the title's own menu, always there.
local Settings = require("Assets.Scripts.Lib.Settings")
local Menu = {}

Menu.Properties = {
	Root = "PausePanel",
	-- What has the focus when Root shows.
	First = "ResumeButton",
	Pauses = true
}

local function Need(name)
	local entity = Scene.FindEntityByName(name)
	if not entity then error("Menu: the scene has no entity named '" .. name .. "'", 2) end
	return entity
end

local function Show(entity, visible)
	entity:SetComponent("UIRect", { Visible = visible })
end

function Menu:OnCreate()
	self.RootPanel, self.SettingsPanel, self.FirstButton = Need(self.Root), Need("SettingsPanel"), Need(self.First)
	Settings.Load()
	Need("MusicSlider"):SetComponent("UISlider", { Value = Settings.Music })
	Need("SoundSlider"):SetComponent("UISlider", { Value = Settings.Sound })
	Need("LookSlider"):SetComponent("UISlider", { Value = Settings.Look })
	Need("InvertBox"):SetComponent("UICheckbox", { Checked = Settings.Invert })
	self:ShowDifficulty()
	Show(self.SettingsPanel, false)
	if self.Pauses then Show(self.RootPanel, false) end
end

function Menu:OnUpdate()
	local back = Input.IsKeyPressed("Escape") or Input.IsGamepadButtonPressed(0, "B")
	if self.InSettings then
		if back then self:OnBack() end
	elseif self.Pauses then
		local toggle = Input.IsKeyPressed("Escape") or Input.IsGamepadButtonPressed(0, "Start")
		if self.Paused and (toggle or back) then
			self:OnResume()
		elseif toggle and not self.Paused then
			self:Pause()
		end
	end
end

function Menu:Pause()
	self.Paused = true
	-- The end of the boss is in slow motion, and goes on so.
	self.Scale = Time.GetScale()
	Time.SetScale(0)
	Input.SetCursorMode("Normal")
	Show(self.RootPanel, true)
	UI.SetFocus(self.FirstButton)
end

function Menu:OnResume()
	self.Paused = false
	Time.SetScale(self.Scale)
	Input.SetCursorMode("Locked")
	Show(self.RootPanel, false)
	UI.SetFocus(nil)
end

function Menu:OnSettings()
	self.InSettings = true
	Show(self.RootPanel, false)
	Show(self.SettingsPanel, true)
	UI.SetFocus(Need("DifficultyButton"))
end

function Menu:OnBack()
	self.InSettings = false
	Settings.Write()
	Show(self.SettingsPanel, false)
	Show(self.RootPanel, true)
	UI.SetFocus(self.FirstButton)
end

function Menu:OnLeave()
	Scene.Load("Assets/Scenes/Title.bscene")
end

function Menu:OnMusic(_, value)
	Settings.Music = value
	Settings.Apply()
end

function Menu:OnSound(_, value)
	Settings.Sound = value
	Settings.Apply()
	Audio.PlayOneShot("Assets/Audio/metalClick.ogg", nil, 0.5)
end

function Menu:OnLook(_, value) Settings.Look = value end

function Menu:OnInvert(_, checked) Settings.Invert = checked end

function Menu:ShowDifficulty()
	Need("DifficultyButton"):SetComponent("UIText", { Text = Settings.Difficulty })
end

function Menu:OnDifficulty()
	Settings.NextDifficulty()
	self:ShowDifficulty()
end

return Menu

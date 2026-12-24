-- Runs a level: the HUD, what the knight carries, the checkpoint, dying and coming back, and the way to the Next level.
local Save = require("Assets.Scripts.Lib.Save")
local World = require("Assets.Scripts.Lib.World")
local Game = {}

Game.Properties = {
	Title = "The Gatehouse",
	Objective = "Find a way through the gatehouse",
	Next = "",
	Farewell = "TO BE CONTINUED",
	-- Whether the level is done once its ember burns, not at its exit.
	EndsAtEmber = false
}

local BarWidth, BossWidth = 420, 900

local function Need(name)
	local entity = Scene.FindEntityByName(name)
	if not entity then error("Game: the scene has no entity named '" .. name .. "'", 2) end
	return entity
end

function Game:OnCreate()
	self.Knight = Need("Knight")
	self.HealthFill, self.StaminaFill, self.FlaskText = Need("HealthFill"), Need("StaminaFill"), Need("FlaskText")
	self.ObjectiveText, self.PromptText, self.HintText = Need("ObjectiveText"), Need("PromptText"), Need("HintText")
	self.BannerText, self.KeyIcon, self.Fade, self.Marker = Need("BannerText"), Need("KeyText"), Need("Fade"), Need("LockMarker")
	self.BossPanel, self.BossFill, self.BossName = Need("BossPanel"), Need("BossFill"), Need("BossName")
	self.Checkpoint = { Position = self.Knight.WorldPosition, Yaw = 0 }
	Events.On("Checkpoint", function(position, yaw) self:Reach(position, yaw) end)
	-- Keys, Deaths and Embers are kept in it.
	self.Run = Save.Current()
	self.Finished = false
	self.HintTime, self.BannerTime, self.FadeAlpha = 0, 0, 1
	self.Shown = {}
	Events.On("KeyTaken", function()
		self.Run.Keys = self.Run.Keys + 1
		self:Hint("You found a key.")
	end)
	Events.On("Hint", function(text, seconds) self:Hint(text, seconds) end)
	Events.On("Objective", function(text)
		self.Objective = text
		self.Run.Objective = text
	end)
	Events.On("Rekindled", function(position, yaw)
		self.Run.Embers = self.Run.Embers + 1
		self:Banner("EMBER REKINDLED")
		self:Rest(position, yaw)
		self:EndAtEmber()
	end)
	Events.On("Rested", function(position, yaw) self:Rest(position, yaw) end)
	Events.On("PlayerDied", function() self:StartCoroutine(self.ComeBack, self) end)
	Events.On("LevelDone", function()
		if self.Finished then return end
		self.Finished = true
		self:Banner(self.Farewell)
		if self.Next ~= "" then self:StartCoroutine(self.GoOn, self) end
	end)
	self:Banner(string.upper(self.Title))
	Audio.SetReverb({ RoomSize = 0.75, Damping = 0.45, Width = 1.0 })
end

-- Uses up a key if there is one.
function Game:TakeKey()
	if self.Run.Keys <= 0 then return false end
	self.Run.Keys = self.Run.Keys - 1
	return true
end

function Game:Hint(text, seconds)
	self.HintTime = seconds or 5
	self:Show(self.HintText, text)
end

function Game:Banner(text)
	self.BannerTime = 3.2
	self:Show(self.BannerText, text)
end

-- Where to come back to, now and in a continued game.
function Game:Reach(position, yaw)
	self.Checkpoint = { Position = position, Yaw = yaw }
	self.Run.Place = { position.x, position.y, position.z, yaw }
	Save.Write()
end

function Game:Rest(position, yaw)
	local knight = self.Knight:GetScript()
	knight.Health, knight.Stamina, knight.Flasks = knight.MaxHealth, knight.MaxStamina, knight.MaxFlasks
	self:Reach(position, yaw)
end

-- Where the ember is the end, on to it a little later. Also in a game continued from there: the ember has been saved, and
-- it is rekindled only once.
function Game:EndAtEmber()
	if self.EndsAtEmber and Save.Get("BrazierLit") then Timer.After(4, function() Events.Emit("LevelDone") end) end
end

-- The first frame, when every script is there: puts the knight where the run left it.
function Game:Begin(knight)
	self.Begun = true
	knight.MaxFlasks = knight.MaxFlasks + self.Run.ExtraFlasks
	knight.Flasks = knight.MaxFlasks
	self.Objective = self.Run.Objective or self.Objective
	local place = self.Run.Place
	if place then
		self.Checkpoint = { Position = Vec3(place[1], place[2], place[3]), Yaw = place[4] }
		knight:Revive(self.Checkpoint.Position, self.Checkpoint.Yaw)
		Events.Emit("PlayerPlaced")
		self:EndAtEmber()
	else
		self:Reach(self.Checkpoint.Position, self.Checkpoint.Yaw)
	end
end

function Game:GoOn()
	Wait(1.6)
	self.Fading = 1
	Wait(0.9)
	self.Run.Objective = nil
	Save.Enter(self.Next)
end

function Game:ComeBack()
	self.Run.Deaths = self.Run.Deaths + 1
	self:Banner("YOU FELL")
	Wait(1.8)
	self.Fading = 1
	Wait(0.9)
	self.Knight:GetScript():Revive(self.Checkpoint.Position, self.Checkpoint.Yaw)
	Events.Emit("PlayerRevived")
	self.Fading = nil
end

-- Sets a text only when it changes.
function Game:Show(entity, text)
	if self.Shown[entity.ID] == text then return end
	self.Shown[entity.ID] = text
	entity:SetComponent("UIText", { Text = text })
end

local function Bar(entity, share, height, width)
	entity:SetComponent("UIRect", { Size = Vec2(math.max(0.001, (width or BarWidth) * Math.Clamp(share, 0, 1)), height) })
end

function Game:OnUpdate(dt)
	local knight = self.Knight:GetScript()
	if not knight then return end
	if not self.Begun then self:Begin(knight) end
	Bar(self.HealthFill, knight.Health / knight.MaxHealth, 22)
	Bar(self.StaminaFill, knight.Stamina / knight.MaxStamina, 12)
	self.Run.Seconds = (self.Run.Seconds or 0) + dt
	local boss = World.Boss
	if (boss ~= nil) ~= self.BossShown then
		self.BossShown = boss ~= nil
		self.BossPanel:SetComponent("UIRect", { Visible = self.BossShown })
	end
	if boss then
		Bar(self.BossFill, boss.Health / boss.MaxHealth, 18, BossWidth)
		self:Show(self.BossName, boss.Title)
	end
	self:Show(self.FlaskText, "Flasks " .. math.floor(knight.Flasks))
	self:Show(self.KeyIcon, self.Run.Keys > 0 and "Key x" .. math.floor(self.Run.Keys) or "")
	self:Show(self.ObjectiveText, self.Objective)
	self:Show(self.PromptText, knight.Near and not knight.Action and "[E]  " .. knight.Near:Prompt() or "")
	if self.HintTime > 0 then
		self.HintTime = self.HintTime - dt
		if self.HintTime <= 0 then self:Show(self.HintText, "") end
	end
	if self.BannerTime > 0 then
		self.BannerTime = self.BannerTime - dt
		self.BannerText:SetComponent("UIText", { Color = Vec4(1, 0.86, 0.6, Math.Clamp(self.BannerTime, 0, 1)) })
	end
	self.FadeAlpha = Math.Clamp(self.FadeAlpha + (self.Fading and dt or -dt) * 1.4, 0, 1)
	self.Fade:SetComponent("UIImage", { Color = Vec4(0, 0, 0, self.FadeAlpha) })
	-- The mark over the locked enemy.
	local target = knight.Target
	self.Marker.WorldPosition = target and target.Entity.WorldPosition + Vec3(0, 2.9 + 0.08 * math.sin(Time.GetElapsed() * 5), 0) or Vec3(0, -50, 0)
end

return Game

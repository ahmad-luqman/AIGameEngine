-- Runs a level: the HUD, what the knight carries, the checkpoint, and dying and coming back.
local Game = {}

Game.Properties = {
	Title = "The Gatehouse",
	Objective = "Find a way through the gatehouse"
}

local BarWidth = 420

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
	self.Checkpoint = { Position = self.Knight.WorldPosition, Yaw = 0 }
	Events.On("Checkpoint", function(position, yaw) self.Checkpoint = { Position = position, Yaw = yaw } end)
	-- Read by the gameplay test.
	self.Keys, self.Deaths, self.Embers = 0, 0, 0
	self.Finished = false
	self.HintTime, self.BannerTime, self.FadeAlpha = 0, 0, 1
	self.Shown = {}
	Events.On("KeyTaken", function()
		self.Keys = self.Keys + 1
		self:Hint("You found a key.")
	end)
	Events.On("Hint", function(text) self:Hint(text) end)
	Events.On("Objective", function(text) self.Objective = text end)
	Events.On("BrazierLit", function(position, yaw)
		self.Embers = self.Embers + 1
		self:Banner("EMBER REKINDLED")
		self:Rest(position, yaw)
	end)
	Events.On("Rested", function(position, yaw) self:Rest(position, yaw) end)
	Events.On("PlayerDied", function() self:StartCoroutine(self.ComeBack, self) end)
	Events.On("LevelDone", function()
		if self.Finished then return end
		self.Finished = true
		self:Banner("THE CRYPT LIES BELOW")
	end)
	self:Banner(string.upper(self.Title))
	Audio.SetReverb({ RoomSize = 0.75, Damping = 0.45, Width = 1.0 })
end

-- Uses up a key if there is one.
function Game:TakeKey()
	if self.Keys <= 0 then return false end
	self.Keys = self.Keys - 1
	return true
end

function Game:Hint(text)
	self.HintTime = 5
	self:Show(self.HintText, text)
end

function Game:Banner(text)
	self.BannerTime = 3.2
	self:Show(self.BannerText, text)
end

function Game:Rest(position, yaw)
	self.Checkpoint = { Position = position, Yaw = yaw }
	local knight = self.Knight:GetScript()
	knight.Health, knight.Stamina, knight.Flasks = knight.MaxHealth, knight.MaxStamina, knight.MaxFlasks
end

function Game:ComeBack()
	self.Deaths = self.Deaths + 1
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

local function Bar(entity, share, height)
	entity:SetComponent("UIRect", { Size = Vec2(math.max(0.001, BarWidth * Math.Clamp(share, 0, 1)), height) })
end

function Game:OnUpdate(dt)
	local knight = self.Knight:GetScript()
	if not knight then return end
	Bar(self.HealthFill, knight.Health / knight.MaxHealth, 22)
	Bar(self.StaminaFill, knight.Stamina / knight.MaxStamina, 12)
	self:Show(self.FlaskText, "Flasks " .. math.floor(knight.Flasks))
	self:Show(self.KeyIcon, self.Keys > 0 and "Key x" .. self.Keys or "")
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

-- The Necromancer: sits on the throne until the event "Sprung", then fights in three phases. It keeps away and casts, swings
-- its staff at whoever is close, and blinks to another corner once hit hard enough. The second and the third phase begin
-- with a ritual: behind a ward that nothing breaks it raises the dead, and when they have fallen it stands slumped for a
-- while. World.Enemies holds it like any skeleton, so the lock, the blows and the test's bot find it.
local World = require("Assets.Scripts.Lib.World")
local Settings = require("Assets.Scripts.Lib.Settings")
local Save = require("Assets.Scripts.Lib.Save")
local Necromancer = {}

Necromancer.Properties = {
	Title = "THE NECROMANCER",
	Group = "Throne",
	Health = 460.0
}

-- From is the share of health a phase begins at, Rest the seconds between two spells, Risen who the ritual raises.
local Phases = {
	{ From = 1.0, Rest = 1.3, Spells = { "Bolt", "Bolt", "Fan" } },
	{ From = 0.66, Rest = 1.2, Spells = { "Erupt", "Bolt", "Fan" }, Risen = { "Minion", "Minion", "Minion" }, Hint = "The dead feed its ward. Put them back to rest." },
	{ From = 0.33, Rest = 0.85, Spells = { "Erupt", "Fan", "Nova" }, Risen = { "Sentinel", "Minion", "Archer" }, Hint = "It calls the last of them." }
}
-- Cast is when the spell leaves, End when the next thing may begin (seconds into the clip).
local Spells = {
	Bolt = { State = "Shoot", Cast = 0.45, End = 0.93, Turns = { 0 }, Speed = 13 },
	Fan = { State = "Shoot", Cast = 0.45, End = 0.93, Turns = { -0.3, 0, 0.3 }, Speed = 11, Rate = 0.8 },
	Nova = { State = "Raise", Cast = 1.1, End = 1.9, Speed = 7.5, Turns = { 0, 0.628, 1.257, 1.885, 2.513, 3.142, 3.77, 4.398, 5.027, 5.655 } },
	Erupt = { State = "Raise", Cast = 0.8, End = 1.5, Eruptions = 3 }
}
local Swipe = { State = "Swipe", Aim = 0.22, Windup = 0.50, End = 1.10, Damage = 22, Arc = 160, Range = 3.2, Rate = 0.8 }
-- Where it blinks to: the nearest that is at least BlinkRange from the player, and where the dead rise, from the throne's foot.
local Corners = { Vec3(0, 0, -2), Vec3(-9, 0, -4), Vec3(9, 0, -4), Vec3(-9, 0, -15), Vec3(9, 0, -15) }
local BlinkRange = 8
local Graves = { Vec3(-6, 0, -8), Vec3(6, 0, -8), Vec3(0, 0, -13) }
local Speed = 2.3
-- The damage after which it blinks away, and how long someone may stay close.
local Patience, Nearness = 84, 4.5
-- Seconds between two swings of the staff, and before the first at someone who has just come close.
local SwipeRest, SwipeWait = 1.9, 0.8
local SlumpTime = 5.0
local Up = Vec3(0, 1, 0)

function Necromancer:OnCreate()
	self.Ward, self.Burst = self.Entity:FindChild("Ward"), self.Entity:FindChild("Burst")
	if not self.Ward or not self.Burst then error("Necromancer: needs the children Ward and Burst") end
	if Save.Get(self.Entity.Name) then
		self.Dead = true
		self.Entity:Destroy()
		return
	end
	self.Home = self.Entity.WorldPosition
	self.HomeYaw = World.YawOf(self.Entity.Rotation * Vec3(0, 0, 1))
	self.MaxHealth = self.Health
	self.WardSize = self.Ward.Scale
	-- What Skeleton.lua's fighters have too.
	self.Stats = {}
	self.Boss = true
	self.Risen = {}
	World.Enemies[self.Entity.ID] = self
	Events.On("Sprung", function() if self.State == "Dormant" then self:Wake() end end)
	Events.On("PlayerRevived", function() self:Reset() end)
	self:Reset()
end

function Necromancer:OnDestroy()
	World.Enemies[self.Entity.ID] = nil
	if World.Boss == self then World.Boss = nil end
end

-- Back on the throne: whole, or as far as it had been brought, where the difficulty leaves it its scars. Those it raised see to themselves (Skeleton.lua).
function Necromancer:Reset()
	if self.Dead then return end
	self.Entity.WorldPosition = self.Home
	self.Yaw = self.HomeYaw
	self.Phase, self.Health = 1, self.MaxHealth
	if Settings.Challenge().Scars and self.Lost then
		self.Health = Phases[self.Lost].From * self.MaxHealth
		if self.WardBroken then
			self.Phase = self.Lost
		else
			-- It fell back on a ritual that nobody has ended: the next blow makes it begin again.
			self.Phase, self.Health = self.Lost - 1, self.Health + 1
		end
	end
	self.Hurt, self.Rest, self.Near, self.Unseen = 0, 0, 0, 0
	self.Velocity = Vec3(0, 0, 0)
	self.Side = 1
	self.SwipeIn = SwipeWait
	self.Risen = {}
	self:SetWard(false)
	self:SetState("Dormant")
	World.Boss = nil
end

-- Seated, Channel and Slumped are poses that hold until the next state; a trigger plays a clip once.
function Necromancer:SetState(state, trigger, rate)
	self.State = state
	self.Time = 0
	local entity = self.Entity
	entity:SetAnimationParameter("Seated", state == "Dormant")
	entity:SetAnimationParameter("Channel", state == "Ritual")
	entity:SetAnimationParameter("Slumped", state == "Slumped")
	entity:SetAnimationParameter("Busy", trigger ~= nil)
	entity:SetComponent("Animator", { Speed = rate or 1.0 })
	if trigger then entity:SetAnimationTrigger(trigger) end
end

function Necromancer:SetWard(up)
	self.Warded = up
	self.Ward.Scale = up and self.WardSize or Vec3(0.001, 0.001, 0.001)
end

function Necromancer:Wake()
	self:SetState("Rise", "Stand")
	self.Rest = 0.6
	World.Boss = self
	if self.Health < self.MaxHealth then Events.Emit("Hint", "It still bears the wounds you gave it.") end
	World.Sound("gong_02", self.Entity.WorldPosition, 1)
end

-- Called by World.Strike.
function Necromancer:TakeHit(blow)
	if self.Dead or self.State == "Dormant" then return nil end
	if self.Warded then
		World.Sound("bell_03", self.Entity.WorldPosition, 0.6)
		return "Blocked"
	end
	self.Burst:EmitParticles(14)
	self.Health = self.Health - blow.Damage * (self.State == "Slumped" and 1.4 or 1)
	self.Hurt = self.Hurt + blow.Damage
	local coming = Phases[self.Phase + 1]
	if coming and self.Health <= coming.From * self.MaxHealth then
		-- No blow, however hard, skips a phase.
		self.Health = coming.From * self.MaxHealth
		self.Phase = self.Phase + 1
		self.Lost, self.WardBroken = self.Phase, false
		self:BeginRitual(coming)
	elseif self.Health <= 0 then
		self:Die()
	elseif self.Hurt >= Patience and self.State ~= "Slumped" then
		self:Blink()
	end
	return "Hit"
end

function Necromancer:Die()
	self.Dead = true
	self.Health = 0
	Save.Mark(self.Entity.Name)
	self:SetState("Dead")
	self.Entity:SetAnimationParameter("Dead", true)
	self.Entity:Move(Vec3(0, 0, 0))
	self.Entity:RemoveComponent("CharacterController")
	self.Entity:RemoveComponent("CapsuleCollider")
	World.Boss = nil
	World.Sound("gong_01", self.Entity.WorldPosition, 1)
	World.Sound("slam_01", self.Entity.WorldPosition, 1)
	Events.Emit("Shake", 0.8)
	-- The last blow in slow motion. The timer runs in game time: this is a second and a half.
	Time.SetScale(0.3)
	Timer.After(0.45, function() Time.SetScale(1) end)
	Save.Raise(self.Group .. "Dead")
end

-- To `place`, or to another corner, out of reach but not out of sight.
function Necromancer:Blink(place)
	if not place then
		local best
		for _, corner in ipairs(Corners) do
			local distance = World.Flat(self.Home + corner - self.Player.Entity.WorldPosition):Length()
			if distance >= BlinkRange and (not best or distance < best) then place, best = self.Home + corner, distance end
		end
		place = place or self.Home + Corners[1]
	end
	self.Burst:EmitParticles(40)
	World.Sound("cloth2", self.Entity.WorldPosition, 0.9)
	self.Entity.WorldPosition = place
	self.Yaw = World.YawOf(self.Player.Entity.WorldPosition - place)
	self.Velocity = Vec3(0, 0, 0)
	self.Hurt, self.Near, self.Unseen, self.SwipeIn = 0, 0, 0, SwipeWait
	self.Rest = math.max(self.Rest, 0.5)
	self.Arriving = true
	self:SetState("Walk")
end

function Necromancer:BeginRitual(phase)
	self:Blink(self.Home + Corners[1])
	self:SetState("Ritual")
	self:SetWard(true)
	self.NextEruption = 2.5
	self.Risen = {}
	for i, kind in ipairs(phase.Risen) do
		local place = self.Home + Graves[i]
		local entity = Scene.Instantiate("Assets/Prefabs/" .. kind .. ".bprefab", place)
		local risen = entity:GetScript()
		risen:RiseFrom(place, World.YawOf(self.Player.Entity.WorldPosition - place))
		self.Risen[i] = risen
	end
	World.Sound("gong_02", self.Entity.WorldPosition, 0.9)
	Events.Emit("Shake", 0.5)
	Events.Emit("Hint", phase.Hint)
end

function Necromancer:BreakWard()
	self.WardBroken = true
	self:SetWard(false)
	self.Hurt = 0
	self:SetState("Slumped")
	self.Burst:EmitParticles(40)
	World.Sound("glass_01", self.Entity.WorldPosition, 1)
	local knight = self.Player
	local flasks = math.min(knight.MaxFlasks, knight.Flasks + Settings.Challenge().Flasks)
	Events.Emit("Hint", flasks > knight.Flasks and "The ward is broken, and its fire fills a flask. Strike!" or "The ward is broken. Strike!")
	knight.Flasks = flasks
end

function Necromancer:Erupt(place)
	Scene.Instantiate("Assets/Prefabs/Eruption.bprefab", Vec3(place.x, self.Home.y, place.z))
end

function Necromancer:Cast(spell)
	local target = self.Player.Entity.WorldPosition
	if spell.Eruptions then
		-- One under the player, the others where a run would lead.
		local run = World.Flat(self.Player.Velocity) * 0.8
		self:Erupt(target)
		for i = 2, spell.Eruptions do
			local yaw = Math.Random() * 2 * math.pi
			self:Erupt(target + run + World.Facing(yaw) * 2.6 * (i - 1))
		end
		return
	end
	local from = self.Entity.WorldPosition + Up * 1.2
	for _, turn in ipairs(spell.Turns) do
		local way = World.Facing(self.Yaw + turn)
		local bolt = Scene.Instantiate("Assets/Prefabs/Soulbolt.bprefab", from + way * 1.1):GetScript()
		bolt.Speed = spell.Speed
		bolt:Fly(way, 14)
	end
	World.Sound("shot_01", from, 0.7)
end

function Necromancer:UpdateWalk(way, distance, dt)
	local player = self.Player
	self.Rest = self.Rest - dt
	self.Near = distance < 3.4 and self.Near + dt or 0
	if self.Near > 0 then self.SwipeIn = self.SwipeIn - dt end
	local eye = self.Entity.WorldPosition + Up * 1.4
	local sees = not World.Blocked(eye, player.Entity.WorldPosition + Up)
	self.Unseen = sees and 0 or self.Unseen + dt
	if player.Dead then
		self.Velocity = Vec3(0, 0, 0)
	elseif self.Near > Nearness or self.Unseen > 1.8 then
		self:Blink()
	elseif distance < 3.0 and self.SwipeIn <= 0 then
		self.Blow, self.Struck = Swipe, false
		self:SetState("Attack", Swipe.State, Swipe.Rate)
	elseif self.Rest <= 0 and sees and distance >= 3.0 then
		local spells = Phases[self.Phase].Spells
		self.Spell, self.Struck = Spells[spells[Math.RandomInt(1, #spells)]], false
		self:SetState("Cast", self.Spell.State, self.Spell.Rate)
	else
		local wish = distance < 6 and way * -1 or distance > 13 and way or Vec3(way.z, 0, -way.x) * self.Side
		if Physics.SphereCast(self.Entity.WorldPosition + Up, 0.5, wish, 1.2, { Layers = { "Default" } }) then
			self.Side = -self.Side
			wish = Vec3(0, 0, 0)
		end
		self.Velocity = self.Velocity + (wish * Speed - self.Velocity) * World.Ease(6, dt)
	end
end

function Necromancer:OnUpdate(dt)
	if self.Dead then return end
	if not self.Player then
		local entity = Scene.FindEntityByName("Knight")
		if not entity then error("Necromancer: the scene has no entity named 'Knight'") end
		self.Player = entity:GetScript()
	end
	if self.Arriving then
		self.Arriving = false
		self.Burst:EmitParticles(40)
	end
	self.Time = self.Time + dt
	local way = World.Flat(self.Player.Entity.WorldPosition - self.Entity.WorldPosition)
	local distance = way:Length()
	way = distance > 1e-3 and way / distance or World.Facing(self.Yaw)
	local turning = 5

	if self.State == "Walk" then
		self:UpdateWalk(way, distance, dt)
	else
		self.Velocity = Vec3(0, 0, 0)
	end
	if self.State == "Dormant" or self.State == "Slumped" then
		turning = 0
		if self.State == "Slumped" and self.Time >= SlumpTime * Settings.Challenge().Slump then self:Blink() end
	elseif self.State == "Rise" then
		if self.Time >= 1.2 then self:SetState("Walk") end
	elseif self.State == "Cast" then
		local time = self.Time * (self.Spell.Rate or 1)
		if not self.Struck and time >= self.Spell.Cast then
			self.Struck = true
			self:Cast(self.Spell)
		end
		if time >= self.Spell.End then
			self.Rest = Phases[self.Phase].Rest * Settings.Challenge().Rest * (0.8 + 0.4 * Math.Random())
			self:SetState("Walk")
		end
	elseif self.State == "Attack" then
		local time = self.Time * Swipe.Rate
		if time >= Swipe.Aim then turning = 0 end
		if not self.Struck and time >= Swipe.Windup then
			self.Struck = true
			World.Sound("knifeSlice2", self.Entity.WorldPosition, 0.7)
			World.Strike(self.Entity, self.Yaw, "Player", Swipe)
		end
		if time >= Swipe.End then
			self.SwipeIn = SwipeRest * Settings.Challenge().Rest
			self:SetState("Walk")
		end
	elseif self.State == "Ritual" then
		local left = false
		for _, risen in ipairs(self.Risen) do left = left or not risen.Dead end
		if not left then
			self:BreakWard()
		elseif self.Time >= self.NextEruption and not self.Player.Dead then
			self.NextEruption = self.Time + 3.2 * Settings.Challenge().Rest
			self:Erupt(self.Player.Entity.WorldPosition)
		end
	end

	self.Yaw = self.Yaw + World.Turn(self.Yaw, World.YawOf(way)) * World.Ease(turning, dt)
	self.Entity.Rotation = Quat.AngleAxis(self.Yaw, Up)
	self.Entity:Move(self.Velocity)
	local facing = World.Facing(self.Yaw)
	self.Entity:SetAnimationParameter("MoveY", self.Velocity:Dot(facing) / Speed * 0.4)
	self.Entity:SetAnimationParameter("MoveX", self.Velocity:Dot(Vec3(facing.z, 0, -facing.x)) / Speed * 0.6)
end

return Necromancer

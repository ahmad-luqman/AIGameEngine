-- A skeleton: sleeps until someone comes near, then hunts, circles and strikes. What sets the kinds apart
-- is in Kinds: sentinels hold a shield before them, archers keep away and shoot. There is no pathfinding: it
-- steers around what its feelers touch, and gives up beyond
-- its Leash, so a room should not hide the player behind a dead end.
local World = require("Assets.Scripts.Lib.World")
local Settings = require("Assets.Scripts.Lib.Settings")
local Save = require("Assets.Scripts.Lib.Save")
local Skeleton = {}

Skeleton.Properties = {
	Kind = "Minion",
	-- "Floor" and "Standing" sleep until the player is near; "" stands guard awake.
	Sleep = "",
	-- Members of a group wake together, and Brazier.lua and Gate.lua ask whether any is left.
	Group = "",
	Sight = 11.0,
	WakeRadius = 6.0,
	-- A flag that wakes it, for those who lie in wait: until then nobody who walks past does.
	WakesOn = "",
	Leash = 22.0
}

-- Windup is until the blow lands, End until the skeleton moves again (seconds into the clip); it can still turn toward
-- the player until Aim. Poise is the damage it takes before a hit interrupts it; from Aim until the blow lands it is
-- committed and takes Committed more, so whoever only swings trades blows instead of cutting it short.
local Kinds = {
	Minion = {
		Health = 56, Poise = 10, Speed = 3.5, Range = 2.1, Rest = 0.6, Weight = 1,
		Blows = {
			{ State = "Chop", Aim = 0.35, Windup = 0.59, End = 1.05, Damage = 14, Arc = 80 },
			{ State = "Slice", Aim = 0.15, Windup = 0.40, End = 1.05, Damage = 11, Arc = 120, Rate = 0.7 }
		}
	},
	Warrior = {
		Health = 130, Poise = 30, Speed = 2.8, Range = 2.6, Rest = 1.2, Weight = 2,
		Blows = {
			{ State = "HeavyChop", Aim = 0.50, Windup = 0.76, End = 1.60, Damage = 28, Arc = 80 },
			{ State = "HeavySlice", Aim = 0.22, Windup = 0.50, End = 1.10, Damage = 20, Arc = 150, Rate = 0.8 }
		}
	},
	-- Its shield stops light blows from ahead, except while it strikes; a combo's last blow (Break) gets through.
	Sentinel = {
		Health = 84, Poise = 20, Speed = 2.7, Range = 2.3, Rest = 1.0, Weight = 1, Shield = true, Break = 28,
		Blows = {
			{ State = "Chop", Aim = 0.35, Windup = 0.59, End = 1.20, Damage = 18, Arc = 80, Rate = 0.9 },
			{ State = "Slice", Aim = 0.15, Windup = 0.40, End = 1.10, Damage = 14, Arc = 120, Rate = 0.7 }
		}
	},
	-- Steps back when the player is nearer than Near, comes closer when farther than Far, and shoots in between.
	Archer = {
		Health = 42, Poise = 0, Speed = 2.8, Range = 13, Rest = 1.7, Weight = 0, Near = 4.5, Far = 11,
		Shot = { State = "Shoot", Aim = 0.75, Windup = 0.9, End = 1.7, Damage = 14 }
	}
}
local Committed = 20
local RiseTime = { Floor = 2.3, Standing = 1.0 }
local Up = Vec3(0, 1, 0)

function Skeleton:OnCreate()
	self.Stats = Kinds[self.Kind]
	if not self.Stats then error("Skeleton: unknown Kind '" .. tostring(self.Kind) .. "'") end
	if self.Sleep ~= "" and not RiseTime[self.Sleep] then error("Skeleton: unknown Sleep '" .. self.Sleep .. "'") end
	self.Home = self.Entity.WorldPosition
	self.HomeYaw = World.YawOf(self.Entity.Rotation * Vec3(0, 0, 1))
	self.HitIndex = 1
	if Save.Get(self.Entity.Name) then
		self.Dead = true
		self.Entity:Destroy()
		return
	end
	World.Enemies[self.Entity.ID] = self
	Events.On("Flag", function(flag) if flag == self.WakesOn then self:Wake() end end)
	Events.On("Alert", function(group, except)
		if group == self.Group and group ~= "" and except ~= self.Entity.ID then self:Wake() end
	end)
	Events.On("PlayerRevived", function() if self.Summoned then self.Entity:Destroy() else self:ReturnHome() end end)
	self:ReturnHome()
end

function Skeleton:OnDestroy()
	World.Enemies[self.Entity.ID] = nil
	World.DropToken(self.Entity.ID)
end

-- Raised by the Necromancer: gets up at once, and is gone for good after a fall, its own or the player's.
function Skeleton:RiseFrom(place, yaw)
	self.Summoned = true
	self.Home, self.HomeYaw = place, yaw
	self.Group, self.Sleep, self.WakesOn, self.Leash = "", "Floor", "", 60
	self:ReturnHome()
end

-- As placed in the level. The dead stay dead.
function Skeleton:ReturnHome()
	if self.Dead then return end
	World.DropToken(self.Entity.ID)
	self.Entity.WorldPosition = self.Home
	self.Yaw = self.HomeYaw
	self.Health = self.Stats.Health
	self.Hurt = 0
	self.Velocity = Vec3(0, 0, 0)
	self.Rest = 0
	self:Shield(false)
	self.Side = Math.Random() < 0.5 and -1 or 1
	self:SetState(self.Sleep ~= "" and "Dormant" or "Guard")
	self.Entity:SetAnimationParameter("SleepFloor", self.Sleep == "Floor")
	self.Entity:SetAnimationParameter("SleepStanding", self.Sleep == "Standing")
end

-- Raises or lowers the shield of those who have one.
function Skeleton:Shield(up)
	if not self.Stats.Shield or self.Shielded == up then return end
	self.Shielded = up
	self.Entity:SetAnimationLayerWeight("Shield", up and 1 or 0, 0.15)
end

function Skeleton:SetState(state, trigger, rate)
	self.State = state
	self:Shield(state == "Hunt")
	self.Time = 0
	self.Entity:SetAnimationParameter("Busy", state == "Attack" or state == "Stagger")
	self.Entity:SetComponent("Animator", { Speed = rate or 1.0 })
	if trigger then self.Entity:SetAnimationTrigger(trigger) end
end

function Skeleton:Wake()
	if self.State == "Dormant" then
		self:SetState("Rise")
		self.Entity:SetAnimationParameter("SleepFloor", false)
		self.Entity:SetAnimationParameter("SleepStanding", false)
		World.Sound("wooden_01", self.Entity.WorldPosition, 0.7)
	elseif self.State == "Guard" then
		self:SetState("Hunt")
	else
		return
	end
	Events.Emit("Alert", self.Group, self.Entity.ID)
end

function Skeleton:IsCommitted()
	return self.State == "Attack" and not self.Struck and self.Time * (self.Blow.Rate or 1) >= self.Blow.Aim
end

-- Called by World.Strike.
function Skeleton:TakeHit(blow)
	if self.Dead then return nil end
	if self.State == "Dormant" or self.State == "Guard" then self:Wake() end
	local from = World.Flat(blow.From - self.Entity.WorldPosition)
	local ahead = from:Length() > 1e-3 and from:Normalized():Dot(World.Facing(self.Yaw)) > 0.3
	if self.Shielded and ahead and not blow.Unblockable and blow.Poise < self.Stats.Break then
		World.Sound("metalPot1", self.Entity.WorldPosition, 0.6)
		return "Blocked"
	end
	self.Health = self.Health - blow.Damage
	self.Hurt = self.Hurt + blow.Poise
	local away = World.Flat(self.Entity.WorldPosition - blow.From)
	away = away:Length() > 1e-3 and away:Normalized() or World.Facing(self.Yaw) * -1
	local dust = self.Entity:FindChild("Dust")
	if dust then dust:EmitParticles(14) end
	if self.Health <= 0 then
		self:Die()
	elseif self.Hurt > self.Stats.Poise + (self:IsCommitted() and Committed or 0) and self.State ~= "Rise" then
		self.Hurt = 0
		World.DropToken(self.Entity.ID)
		self.Push = away * 3
		-- Two states take turns: a trigger for the state already playing would wait and fire after it.
		self.HitIndex = 3 - self.HitIndex
		self:SetState("Stagger", "Hit" .. self.HitIndex, 1.2)
	end
	return "Hit"
end

function Skeleton:Die()
	self.Dead = true
	if self.Summoned then Timer.After(5, function() self.Entity:Destroy() end) else Save.Mark(self.Entity.Name) end
	World.DropToken(self.Entity.ID)
	self:SetState("Dead")
	self.Entity:SetAnimationParameter("Dead", true)
	self.Entity:Move(Vec3(0, 0, 0))
	-- Nobody should trip over the bones.
	self.Entity:RemoveComponent("CharacterController")
	self.Entity:RemoveComponent("CapsuleCollider")
	World.Sound("slam_03", self.Entity.WorldPosition, 0.7)
	if self.Group ~= "" and World.CountAlive(self.Group) == 0 then Save.Raise(self.Group .. "Dead") end
end

-- The way to go when `wish` is where the skeleton wants to: the first of the feelers nearest to it that is free
-- and has ground, or nil when it would walk off a ledge.
function Skeleton:Steer(wish)
	local origin = self.Entity.WorldPosition + Up
	local heading = World.YawOf(wish)
	for _, turn in ipairs({ 0, 0.5, -0.5, 1.0, -1.0, 1.6, -1.6 }) do
		local way = World.Facing(heading + turn * self.Side)
		if not Physics.SphereCast(origin, 0.45, way, 1.4, { Layers = { "Default" } }) and self:HasGround(origin, way) then return way end
	end
	return self:HasGround(origin, wish) and wish or nil
end

function Skeleton:HasGround(origin, way)
	return Physics.Raycast(origin + way * 1.1, Up * -1, 2.6, { Layers = { "Default" } }) ~= nil
end

-- Skeletons in the way push this one aside, so a pack spreads out.
function Skeleton:Spread()
	local push = Vec3(0, 0, 0)
	local position = self.Entity.WorldPosition
	for id, other in pairs(World.Enemies) do
		if id ~= self.Entity.ID and not other.Dead then
			local way = World.Flat(position - other.Entity.WorldPosition)
			local distance = way:Length()
			if distance > 1e-3 and distance < 1.8 then push = push + way / distance * (1.8 - distance) end
		end
	end
	return push
end

function Skeleton:GoTo(direction, speed, face, dt)
	local way = self:Steer(direction)
	if not way then
		-- At a ledge: stand and watch.
		self.Velocity = Vec3(0, 0, 0)
		self.Yaw = self.Yaw + World.Turn(self.Yaw, World.YawOf(face or direction)) * World.Ease(8, dt)
		return
	end
	way = way + self:Spread()
	way = way:Length() > 1e-3 and way:Normalized() or direction
	self.Velocity = self.Velocity + (way * speed - self.Velocity) * World.Ease(8, dt)
	self.Yaw = self.Yaw + World.Turn(self.Yaw, World.YawOf(face or way)) * World.Ease(8, dt)
end

function Skeleton:UpdateHunt(player, way, distance, dt)
	local stats = self.Stats
	self.Rest = self.Rest - dt
	if player.Dead or World.Flat(self.Entity.WorldPosition - self.Home):Length() > self.Leash then
		self:SetState("Return")
		return
	end
	if stats.Shot then
		self:UpdateArcher(way, distance, dt)
		return
	end
	local ready = self.Rest <= 0
	if distance <= stats.Range and ready and World.TakeToken(self.Entity.ID, stats.Weight) then
		self.Blow = stats.Blows[Math.RandomInt(1, #stats.Blows)]
		self.Struck = false
		self:SetState("Attack", self.Blow.State, self.Blow.Rate)
	elseif distance > (ready and stats.Range * 0.85 or 4.2) then
		self:GoTo(way, stats.Speed, nil, dt)
	else
		-- Waiting for a turn: walk around the player, and back off when too close.
		local around = Vec3(way.z, 0, -way.x) * self.Side
		if distance < 2.8 then around = (around - way * 1.2):Normalized() end
		self:GoTo(around, stats.Speed * 0.45, way, dt)
	end
end

function Skeleton:UpdateArcher(way, distance, dt)
	local stats = self.Stats
	local eye = self.Entity.WorldPosition + Up * 1.3
	local sees = distance <= stats.Range and not World.Blocked(eye, self.Player.Entity.WorldPosition + Up)
	if sees and self.Rest <= 0 then
		self.Blow, self.Struck = stats.Shot, false
		self:SetState("Attack", stats.Shot.State)
	elseif not sees or distance > stats.Far then
		self:GoTo(way, stats.Speed, nil, dt)
	elseif distance < stats.Near then
		self:GoTo(way * -1, stats.Speed, way, dt)
	else
		self:GoTo(Vec3(way.z, 0, -way.x) * self.Side, stats.Speed * 0.4, way, dt)
	end
end

function Skeleton:Shoot()
	local from = self.Entity.WorldPosition + Up * 1.2 + World.Facing(self.Yaw) * 0.8
	-- Straight at where the player is now: whoever keeps moving sideways is missed.
	local way = self.Player.Entity.WorldPosition + Up * 1.0 - from
	local flat = World.Flat(way):Length()
	local aim = World.Facing(self.Yaw) * math.max(flat, 0.1) + Vec3(0, way.y, 0)
	local arrow = Scene.Instantiate("Assets/Prefabs/Arrow.bprefab", from)
	arrow:GetScript():Fly(aim, self.Blow.Damage)
	World.Sound("shot_01", from, 0.5)
end

function Skeleton:UpdateAttack(player, way, dt)
	local blow = self.Blow
	local time = self.Time * (blow.Rate or 1)
	self.Velocity = Vec3(0, 0, 0)
	if time < blow.Aim then
		self.Yaw = self.Yaw + World.Turn(self.Yaw, World.YawOf(way)) * World.Ease(10, dt)
	elseif time < blow.Windup then
		self.Velocity = World.Facing(self.Yaw) * (self.Stats.Shot and 0 or 1.8)
	elseif not self.Struck and self.Stats.Shot then
		self.Struck = true
		self:Shoot()
	elseif not self.Struck then
		self.Struck = true
		World.Sound("knifeSlice2", self.Entity.WorldPosition, 0.5)
		World.Strike(self.Entity, self.Yaw, "Player", { Range = self.Stats.Range + 0.3, Arc = blow.Arc, Damage = blow.Damage })
	end
	if time >= blow.End then
		World.DropToken(self.Entity.ID)
		self.Rest = self.Stats.Rest * Settings.Challenge().Rest * (0.7 + 0.8 * Math.Random())
		self.Side = -self.Side
		self:SetState("Hunt")
	end
end

function Skeleton:OnUpdate(dt)
	if self.Dead then return end
	if not self.Player then
		local entity = Scene.FindEntityByName("Knight")
		if not entity then error("Skeleton: the scene has no entity named 'Knight'") end
		self.Player = entity:GetScript()
	end
	self.Time = self.Time + dt
	local position = self.Entity.WorldPosition
	local way = World.Flat(self.Player.Entity.WorldPosition - position)
	local distance = way:Length()
	way = distance > 1e-3 and way / distance or World.Facing(self.Yaw)

	if self.Summoned and self.State == "Dormant" then
		-- Not in the first frame: the graph has to lie down before it can get up.
		self.Velocity = Vec3(0, 0, 0)
		if self.Time > 0.1 then self:Wake() end
	elseif self.State == "Dormant" or self.State == "Guard" then
		self.Velocity = Vec3(0, 0, 0)
		local range = self.State == "Dormant" and self.WakeRadius or self.Sight
		-- After a fall those who lay in wait are up again as soon as the player is back.
		if self.WakesOn ~= "" then range = Save.Get(self.WakesOn) and 14 or 0 end
		if not self.Player.Dead and distance <= range and not World.Blocked(position + Up, self.Player.Entity.WorldPosition + Up) then self:Wake() end
	elseif self.State == "Rise" then
		self.Velocity = Vec3(0, 0, 0)
		if self.Time >= RiseTime[self.Sleep] then self:SetState("Hunt") end
	elseif self.State == "Hunt" then
		self:UpdateHunt(self.Player, way, distance, dt)
	elseif self.State == "Attack" then
		self:UpdateAttack(self.Player, way, dt)
	elseif self.State == "Stagger" then
		self.Velocity = self.Push * math.max(0, 1 - self.Time / 0.45)
		if self.Time >= 0.5 then
			self.Rest = math.max(self.Rest, 0.25)
			self:SetState("Hunt")
		end
	elseif self.State == "Return" then
		local home = World.Flat(self.Home - position)
		if home:Length() < 0.5 then
			self.Velocity = Vec3(0, 0, 0)
			self:SetState("Guard")
		else
			self:GoTo(home:Normalized(), self.Stats.Speed, nil, dt)
		end
	end

	self.Entity.Rotation = Quat.AngleAxis(self.Yaw, Up)
	self.Entity:Move(self.Velocity)
	local facing = World.Facing(self.Yaw)
	self.Entity:SetAnimationParameter("MoveY", self.Velocity:Dot(facing) / self.Stats.Speed)
	self.Entity:SetAnimationParameter("MoveX", self.Velocity:Dot(Vec3(facing.z, 0, -facing.x)) / self.Stats.Speed)
end

return Skeleton

-- The player: moves relative to the camera, swings a three-hit combo, blocks, dodges, drinks and uses things.
-- What to do comes from ReadIntent (the project's input actions), so a test can put a bot in its place; how it looks is
-- Assets/Animations/Knight.banimgraph, whose action states last as long as this script keeps "Busy" set.
local World = require("Assets.Scripts.Lib.World")
local Settings = require("Assets.Scripts.Lib.Settings")
local Knight = {}

Knight.Properties = {
	MaxHealth = 100.0,
	MaxStamina = 100.0,
	Flasks = 3.0,
	RunSpeed = 5.2,
	-- While the shield is up, and while walking backwards or sideways round a locked enemy.
	GuardSpeed = 2.2,
	StrafeSpeed = 3.6,
	Acceleration = 30.0,
	TurnSpeed = 14.0,
	JumpSpeed = 5.6,
	-- Stamina per second once StaminaDelay seconds have passed without spending any.
	StaminaRegen = 32.0,
	StaminaDelay = 0.6,
	LockRange = 13.0
}

-- The combo. Times are seconds into the clip (measured: when the blade is fastest); Animator.Speed plays it Rate times
-- as fast. A press after Hit queues the next swing, which starts at Chain.
local Rate = 1.35
local Swings = {
	{ State = "Attack1", Hit = 0.36, Chain = 0.52, End = 0.80, Damage = 14, Arc = 130, Sound = "knifeSlice" },
	{ State = "Attack2", Hit = 0.26, Chain = 0.46, End = 0.78, Damage = 14, Arc = 150, Sound = "knifeSlice2" },
	{ State = "Attack3", Hit = 0.60, Chain = 0.80, End = 1.00, Damage = 28, Arc = 100, Sound = "knifeSlice" }
}
local SwingRange = 2.5
local SwingCost = 16
local Dodge = { Duration = 0.42, Safe = 0.30, Speed = 9.0, Cost = 24 }
local Drink = { Duration = 1.1, Heals = 0.6, Amount = 45 }
-- A blow from within this many degrees of straight ahead meets the shield.
local GuardArc = 140

function Knight:OnCreate()
	self.Camera = Scene.FindEntityByName("Camera")
	if not self.Camera then error("Knight: the scene has no entity named 'Camera'") end
	self.MaxFlasks = self.Flasks
	self.HitIndex = 1
	self:Revive(self.Entity.WorldPosition, 0)
end

-- Stands the knight up at a place, whole again.
function Knight:Revive(position, yaw)
	local entity = self.Entity
	entity.WorldPosition = position
	self.Yaw = yaw
	entity.Rotation = Quat.AngleAxis(yaw, Vec3(0, 1, 0))
	self.Velocity = Vec3(0, 0, 0)
	self.Health, self.Stamina, self.Flasks = self.MaxHealth, self.MaxStamina, self.MaxFlasks
	self.StaminaWait = 0
	self.LastStand = position
	self.Dead = false
	self.Guarding = false
	self.Target = nil
	self.AirTime, self.JumpHold = 0, 0
	self:SetAction(nil)
	entity:SetAnimationParameter("Dead", false)
	entity:SetAnimationLayerWeight("Shield", 0, 0)
	entity:Move(Vec3(0, 0, 0))
end

-- Starts an action (a table with a Name), or goes back to moving with nil. Time counts from its start.
function Knight:SetAction(action, trigger)
	self.Action = action
	self.Time = 0
	self.Entity:SetAnimationParameter("Busy", action ~= nil)
	self.Entity:SetComponent("Animator", { Speed = action and action.Rate or 1.0 })
	if trigger then self.Entity:SetAnimationTrigger(trigger) end
end

-- What the player asks for: Move (world space, length up to 1) and the buttons of this frame.
function Knight:ReadIntent()
	local forward = World.Flat(self.Camera:GetForward())
	forward = forward:Length() > 1e-3 and forward:Normalized() or Vec3(0, 0, 1)
	local right = Vec3(-forward.z, 0, forward.x)
	local move = right * Input.GetAction("MoveX") + forward * Input.GetAction("MoveY")
	if move:Length() > 1 then move = move:Normalized() end
	return {
		Move = move,
		Attack = Input.IsActionPressed("Attack"),
		Guard = Input.IsActionDown("Guard"),
		Dodge = Input.IsActionPressed("Dodge"),
		Jump = Input.IsActionPressed("Jump"),
		Drink = Input.IsActionPressed("Drink"),
		Interact = Input.IsActionPressed("Interact"),
		Lock = Input.IsActionPressed("LockOn")
	}
end

function Knight:Spend(stamina)
	-- As long as any is left an action works, and takes what there is: running dry is punished by the wait, not by a
	-- button that does nothing.
	if self.Stamina <= 0 then return false end
	self.Stamina = math.max(0, self.Stamina - stamina)
	self.StaminaWait = self.StaminaDelay
	return true
end

-- The enemy nearest to where the knight looks (or the camera, when it should pick what the player sees).
function Knight:FindTarget(range, facing)
	local best, bestScore
	local position = self.Entity.WorldPosition
	for _, enemy in pairs(World.Enemies) do
		if not enemy.Dead and not enemy.Warded and enemy.State ~= "Dormant" then
			local way = World.Flat(enemy.Entity.WorldPosition - position)
			local distance = way:Length()
			if distance > 1e-3 and distance <= range then
				local score = distance * (1.6 - (way / distance):Dot(facing))
				if (not best or score < bestScore) and not World.Blocked(position + Vec3(0, 1.2, 0), enemy.Entity.WorldPosition + Vec3(0, 1.2, 0)) then
					best, bestScore = enemy, score
				end
			end
		end
	end
	return best
end

function Knight:UpdateLock(intent)
	local target = self.Target
	if target and (target.Dead or not target.Entity:IsValid() or target.Entity.WorldPosition:Distance(self.Entity.WorldPosition) > self.LockRange * 1.3) then
		self.Target = nil
		-- A fight goes on with the next enemy instead of dropping the camera.
		if target.Dead then self.Target = self:FindTarget(self.LockRange, World.Facing(self.Yaw)) end
	end
	if intent.Lock then
		local view = World.Flat(self.Camera:GetForward())
		self.Target = not self.Target and self:FindTarget(self.LockRange, view:Length() > 1e-3 and view:Normalized() or World.Facing(self.Yaw)) or nil
	end
end

function Knight:StartSwing(index, intent)
	if not self:Spend(SwingCost) then return end
	local swing = Swings[index]
	-- Turn to the locked enemy, else where the stick points, else to an enemy right in front.
	local near = self.Target or self:FindTarget(3.2, intent.Move:Length() > 0.1 and intent.Move:Normalized() or World.Facing(self.Yaw))
	if near then
		self.Yaw = World.YawOf(near.Entity.WorldPosition - self.Entity.WorldPosition)
	elseif intent.Move:Length() > 0.1 then
		self.Yaw = World.YawOf(intent.Move)
	end
	self:SetAction({ Name = "Attack", Index = index, Swing = swing, Rate = Rate, Struck = false, Queued = false }, swing.State)
	World.Sound(swing.Sound, self.Entity.WorldPosition, 0.5)
end

function Knight:UpdateSwing(intent)
	local action, swing = self.Action, self.Action.Swing
	local time = self.Time * Rate
	if intent.Attack and time > 0.12 then action.Queued = true end
	-- Step into the blow, then stand.
	self.Velocity = World.Facing(self.Yaw) * (time < swing.Hit and 2.4 or 0)
	if not action.Struck and time >= swing.Hit then
		action.Struck = true
		local results = World.Strike(self.Entity, self.Yaw, "Enemy", { Range = SwingRange, Arc = swing.Arc, Damage = swing.Damage })
		if #results > 0 then
			World.Sound(results[1] == "Blocked" and "metalPot2" or "hit_01", self.Entity.WorldPosition, 0.8)
			Events.Emit("Shake", swing.Damage / 100)
		end
	end
	if action.Queued and time >= swing.Chain then
		self:StartSwing(action.Index % #Swings + 1, intent)
		-- Out of stamina: the combo ends here.
		if self.Action == action then self:SetAction(nil) end
	elseif intent.Dodge and time >= swing.Hit + 0.08 then
		self:StartDodge(intent)
	elseif time >= swing.End then
		self:SetAction(nil)
	end
end

function Knight:StartDodge(intent)
	if not self:Spend(Dodge.Cost) then return end
	-- Without a direction, step back from what the knight faces.
	local moving = intent.Move:Length() > 0.1
	local direction = moving and intent.Move:Normalized() or World.Facing(self.Yaw) * -1
	if moving then self.Yaw = World.YawOf(direction) end
	self:SetAction({ Name = "Dodge", Direction = direction, Rate = 1.0 }, moving and "Dodge" or "Backstep")
	World.Sound("cloth1", self.Entity.WorldPosition, 0.6)
end

-- Called by World.Strike. The answer tells the attacker what happened.
function Knight:TakeHit(blow)
	if self.Dead then return nil end
	if self.Action and self.Action.Name == "Dodge" and self.Time < Dodge.Safe then return nil end
	local way = World.Flat(blow.From - self.Entity.WorldPosition)
	local ahead = way:Length() < 1e-3 or way:Normalized():Dot(World.Facing(self.Yaw)) >= math.cos(math.rad(GuardArc / 2))
	local away = way:Length() > 1e-3 and way:Normalized() * -1 or World.Facing(self.Yaw) * -1
	local damage = blow.Damage * Settings.Challenge().Damage
	if self.Guarding and ahead and not blow.Unblockable then
		local held = self.Stamina > 0
		self:Spend(damage * 1.4)
		if held then
			World.Sound("metalPot1", self.Entity.WorldPosition, 0.8)
			Events.Emit("Shake", 0.1)
			self:SetAction({ Name = "Guarded", Push = away * 2.5, Duration = 0.28 }, "Guarded")
			return "Blocked"
		end
	end
	self.Health = math.max(0, self.Health - damage)
	World.Sound("hit_02", self.Entity.WorldPosition, 0.9)
	Events.Emit("Shake", 0.3)
	Events.Emit("PlayerHurt", damage)
	if self.Health <= 0 then
		self.Dead = true
		self.Guarding = false
		self.Target = nil
		self:SetAction({ Name = "Dead" })
		self.Entity:SetAnimationLayerWeight("Shield", 0, 0.1)
		self.Entity:SetAnimationParameter("Dead", true)
		Events.Emit("PlayerDied")
	else
		-- Two states take turns: a trigger for the state already playing would wait and fire after it.
		self.HitIndex = 3 - self.HitIndex
		self:SetAction({ Name = "Hurt", Push = away * 3.5, Duration = 0.38, Rate = 1.4 }, "Hit" .. self.HitIndex)
	end
	return "Hit"
end

-- Out of its depth: the water throws the knight back to where it last stood, not without a price.
function Knight:Sweep()
	World.Sound("splash_02", self.Entity.WorldPosition, 1)
	self.Entity.WorldPosition = self.LastStand
	self.Velocity = Vec3(0, 0, 0)
	self:TakeHit({ Damage = 15, From = self.LastStand, Unblockable = true })
	Events.Emit("PlayerSwept")
end

-- The closest thing that offers to be used, for the prompt and the button.
function Knight:FindInteractable()
	local best, bestDistance
	for _, thing in pairs(World.Interactables) do
		local way = thing.Entity.WorldPosition - self.Entity.WorldPosition
		local distance = World.Flat(way):Length()
		if math.abs(way.y) < 2.5 and distance <= (thing.Reach or 2.4) and (not best or distance < bestDistance) and thing:Prompt() then
			best, bestDistance = thing, distance
		end
	end
	return best
end

function Knight:UpdateMoving(intent, dt)
	local guarding = intent.Guard and self.Grounded
	if guarding ~= self.Guarding then
		self.Guarding = guarding
		self.Entity:SetAnimationLayerWeight("Shield", guarding and 1 or 0, 0.12)
	end
	local amount = intent.Move:Length()
	local top = self.RunSpeed
	if self.Target then
		self.Yaw = self.Yaw + World.Turn(self.Yaw, World.YawOf(self.Target.Entity.WorldPosition - self.Entity.WorldPosition)) * World.Ease(self.TurnSpeed, dt)
		if amount > 0.1 and intent.Move:Dot(World.Facing(self.Yaw)) < 0.7 then top = self.StrafeSpeed end
	elseif amount > 0.1 then
		self.Yaw = self.Yaw + World.Turn(self.Yaw, World.YawOf(intent.Move)) * World.Ease(self.TurnSpeed, dt)
	end
	if guarding then top = self.GuardSpeed end
	local change = intent.Move * top - self.Velocity
	local step = self.Acceleration * (self.Grounded and 1 or 0.3) * dt
	self.Velocity = change:Length() <= step and intent.Move * top or self.Velocity + change:Normalized() * step

	self.Near = self:FindInteractable()
	if not self.Grounded then return end
	if intent.Dodge then
		self:StartDodge(intent)
	elseif intent.Attack then
		self:StartSwing(1, intent)
	elseif intent.Interact and self.Near then
		local thing = self.Near
		self.Yaw = World.YawOf(thing.Entity.WorldPosition - self.Entity.WorldPosition)
		self:SetAction({ Name = "Use", Thing = thing, Duration = 0.75, Rate = 1.3 }, "Use")
	elseif intent.Drink and self.Flasks > 0 and self.Health < self.MaxHealth then
		self:SetAction({ Name = "Drink", Rate = 1.4 }, "Drink")
	elseif intent.Jump then
		self.JumpHold = 0.1
	end
end

function Knight:UpdateAction(intent, dt)
	local action = self.Action
	if action.Name ~= "Guarded" and self.Guarding then
		self.Guarding = false
		self.Entity:SetAnimationLayerWeight("Shield", 0, 0.08)
	end
	if action.Name == "Attack" then
		self:UpdateSwing(intent)
	elseif action.Name == "Dodge" then
		self.Velocity = action.Direction * Dodge.Speed * (1 - 0.6 * self.Time / Dodge.Duration)
		if self.Time >= Dodge.Duration then self:SetAction(nil) end
	elseif action.Name == "Hurt" or action.Name == "Guarded" then
		self.Velocity = action.Push * math.max(0, 1 - self.Time / action.Duration)
		if self.Time >= action.Duration then self:SetAction(nil) end
	elseif action.Name == "Use" then
		self.Velocity = Vec3(0, 0, 0)
		if not action.Done and self.Time >= 0.4 then
			action.Done = true
			if action.Thing.Entity:IsValid() then action.Thing:Interact(self) end
		end
		if self.Time >= action.Duration and self.Action == action then self:SetAction(nil) end
	elseif action.Name == "Drink" then
		self.Velocity = intent.Move * 1.2
		if not action.Done and self.Time >= Drink.Heals then
			action.Done = true
			self.Flasks = self.Flasks - 1
			self.Health = math.min(self.MaxHealth, self.Health + Drink.Amount)
			World.Sound("handleSmallLeather", self.Entity.WorldPosition, 0.8)
		end
		if self.Time >= Drink.Duration then self:SetAction(nil) end
	else
		self.Velocity = Vec3(0, 0, 0)
	end
end

-- Whether there is ground all around the feet.
function Knight:StandsWell()
	if not World.Water then return true end
	local position = self.Entity.WorldPosition + Vec3(0, 0.5, 0)
	for _, way in ipairs({ Vec3(1, 0, 0), Vec3(-1, 0, 0), Vec3(0, 0, 1), Vec3(0, 0, -1) }) do
		if not Physics.Raycast(position + way * 0.8, Vec3(0, -1, 0), 1.2, { Layers = { "Default" } }) then return false end
	end
	return true
end

function Knight:OnUpdate(dt)
	-- Paused: what is pressed now is for the menu.
	if dt == 0 then return end
	local entity = self.Entity
	self.Grounded = entity:IsGrounded()
	self.AirTime = self.Grounded and 0 or self.AirTime + dt
	self.Time = self.Time + dt
	-- Well on solid ground above the water: a ledge is left with some way still behind.
	if self.Grounded and not self.Action and entity.WorldPosition.y > (World.Water or -100) - 0.2 and self:StandsWell() then self.LastStand = entity.WorldPosition end
	self.StaminaWait = self.StaminaWait - dt
	if self.StaminaWait <= 0 then
		self.Stamina = math.min(self.MaxStamina, self.Stamina + self.StaminaRegen * (self.Guarding and 0.4 or 1) * dt)
	end
	local intent = self:ReadIntent()
	if not self.Dead then self:UpdateLock(intent) end
	self.Near = nil
	if self.Action then self:UpdateAction(intent, dt) else self:UpdateMoving(intent, dt) end

	local vertical = 0
	if self.JumpHold > 0 then
		vertical = self.JumpSpeed
		-- Held until the controller takes off: a short frame may run no physics step.
		self.JumpHold = (not self.Grounded and entity:GetLinearVelocity().y > 1) and 0 or self.JumpHold - dt
	end
	entity.Rotation = Quat.AngleAxis(self.Yaw, Vec3(0, 1, 0))
	entity:Move(self.Velocity + Vec3(0, vertical, 0))
	-- The blend space works in shares of the running speed: ahead on Y, to the model's left on X.
	local facing = World.Facing(self.Yaw)
	entity:SetAnimationParameter("MoveY", self.Velocity:Dot(facing) / self.RunSpeed)
	entity:SetAnimationParameter("MoveX", self.Velocity:Dot(Vec3(facing.z, 0, -facing.x)) / self.StrafeSpeed)
	-- A step down a stair is no fall.
	entity:SetAnimationParameter("Airborne", self.AirTime > 0.12)
end

function Knight:OnAnimationEvent(name)
	if name == "Step" and self.Grounded and self.Velocity:Length() > 1 then
		World.Sound("footstep0" .. Math.RandomInt(0, 3), self.Entity.WorldPosition, 0.35)
	end
end

return Knight

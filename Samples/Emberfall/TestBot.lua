-- Plays the game for the gameplay test (test_game.json): it stands in for the player's input by answering the knight's
-- ReadIntent, so every step, swing and blow goes through the game's own rules. It sees no more than a player would.
local World = require("Assets.Scripts.Lib.World")
local Save = require("Assets.Scripts.Lib.Save")
local Bot = { Route = {}, Next = 1, Log = {} }

function Bot.Knight() return Scene.FindEntityByName("Knight"):GetScript() end
function Bot.Game() return Scene.FindEntityByName("Game"):GetScript() end

local function Idle()
	return { Move = Vec3(0, 0, 0), Attack = false, Guard = false, Dodge = false, Jump = false, Drink = false, Interact = false, Lock = false }
end

-- The nearest enemy that is awake (or about to be).
local function Threat(knight)
	local best, bestDistance
	for _, enemy in pairs(World.Enemies) do
		if not enemy.Dead and not enemy.Warded and enemy.State ~= "Dormant" and enemy.State ~= "Guard" then
			local distance = World.Flat(enemy.Entity.WorldPosition - knight.Entity.WorldPosition):Length()
			if distance < (World.Boss and 40 or 9) and math.abs(enemy.Entity.WorldPosition.y - knight.Entity.WorldPosition.y) < 0.6 and (not best or distance < bestDistance) and (World.Boss or not World.Blocked(knight.Entity.WorldPosition + Vec3(0, 1, 0), enemy.Entity.WorldPosition + Vec3(0, 1, 0))) then
				best, bestDistance = enemy, distance
			end
		end
	end
	return best, bestDistance
end

function Bot.Fight(knight, enemy, distance)
	local intent = Idle()
	local way = World.Flat(enemy.Entity.WorldPosition - knight.Entity.WorldPosition):Normalized()
	-- Out of the way of a bolt.
	for _, arrow in pairs(World.Arrows) do
		local path = World.Flat(knight.Entity.WorldPosition - arrow.Entity.WorldPosition)
		if arrow.Direction and path:Length() < 4 and path:Dot(arrow.Direction) > 0 then
			intent.Move = Vec3(arrow.Direction.z, 0, -arrow.Direction.x):Normalized()
			intent.Dodge = knight.Stamina > 40
			return intent
		end
	end
	-- Raise the shield, or step aside, when a blow is about to land; a warrior's is dodged.
	for _, other in pairs(World.Enemies) do
		if other.State == "Attack" and not other.Struck and not other.Stats.Shot then
			local time = other.Time * (other.Blow.Rate or 1)
			local near = World.Flat(other.Entity.WorldPosition - knight.Entity.WorldPosition):Length() < 3.6
			if near and time > other.Blow.Windup - 0.24 then
				local side = World.Flat(other.Entity.WorldPosition - knight.Entity.WorldPosition):Normalized()
				intent.Move = Vec3(side.z, 0, -side.x)
				intent.Dodge = knight.Stamina > 25
				return intent
			end
		end
	end
	if knight.Health < 45 and knight.Flasks > 0 and distance > 3.4 then
		intent.Drink = true
		return intent
	end
	if knight.Stamina < 22 or (knight.Health < 45 and knight.Flasks > 0) then
		intent.Move = way * -1
		return intent
	end
	if distance > 2.0 then
		intent.Move = way
		Bot.Avoid(knight, intent)
	else
		intent.Move = way * 0.2
		-- A press every few frames, as a thumb would.
		Bot.Beat = (Bot.Beat or 0) + 1
		intent.Attack = Bot.Beat % 6 == 0
	end
	return intent
end

-- A fight may end with something between the bot and its next place: after half a second against it, steps aside.
function Bot.Avoid(knight, intent)
	local p = knight.Entity.WorldPosition
	if Bot.Aside and Bot.Aside > 0 then
		Bot.Aside = Bot.Aside - 1
		intent.Move = Vec3(intent.Move.z, 0, -intent.Move.x):Normalized()
	elseif not Bot.Last or Bot.Last:Distance(p) > 0.5 or knight.Action then
		Bot.Last, Bot.Waited = p, 0
	else
		Bot.Waited = Bot.Waited + 1
		if Bot.Waited > 30 then Bot.Aside, Bot.Waited = 25, 0 end
	end
end

-- Out of the circles from which soulfire is about to break.
local function Flee(knight)
	for _, hazard in pairs(World.Hazards) do
		local way = World.Flat(knight.Entity.WorldPosition - hazard.Entity.WorldPosition)
		if not hazard.Spent and way:Length() < hazard.Radius + 0.3 and hazard.Age > 0.3 then
			local intent = Idle()
			intent.Move = way:Length() > 0.05 and way:Normalized() or Vec3(1, 0, 0)
			intent.Dodge = hazard.Age > hazard.Delay - 0.25 and knight.Stamina > 0
			return intent
		end
	end
end

-- Walks the route: { x, z } places, { Use = true } to use what is near, and { Until = function } to stand until it is true.
function Bot.Intent(knight)
	if knight.Dead then return Idle() end
	local flight = Flee(knight)
	if flight then return flight end
	local enemy, distance = Threat(knight)
	if enemy then return Bot.Fight(knight, enemy, distance) end
	local intent = Idle()
	local step = Bot.Route[Bot.Next]
	if not step then return intent end
	if step.Use then
		if knight.Action and knight.Action.Name == "Use" then
			Bot.Next = Bot.Next + 1
		else
			intent.Interact = knight.Near ~= nil
		end
		return intent
	end
	if step.Until then
		if step.Until() then Bot.Next = Bot.Next + 1 end
		return intent
	end
	local way = Vec3(step[1], 0, step[2]) - World.Flat(knight.Entity.WorldPosition)
	if way:Length() < 0.35 then
		Bot.Next = Bot.Next + 1
	else
		intent.Move = way:Length() > 1 and way:Normalized() or way
		Bot.Avoid(knight, intent)
	end
	return intent
end

-- The Gatehouse from the court to the stairs: the store room for the key, the gate, the ember, the exit.
Bot.Gatehouse = { { 0, 10.5 }, { 0, 13 }, { 0, 19 }, { 0, 23 }, { -1.5, 23 }, { -1.5, 28 }, { -12, 28 }, { -15.6, 25.2 }, { -12, 28 }, { -1.5, 28 }, { 0, 32 },
	{ Use = true }, { 0, 36 }, { 0, 42 }, { 0, 46 }, { 0, 51.2 }, { Use = true }, { 2.5, 53 }, { 0, 57 }, { 0, 60 }, { 0, 66 } }

-- Before a plate of spikes: until it stays down for as long as crossing takes.
local function Plate(x, z)
	return { Until = function()
		for _, entity in ipairs(Scene.GetEntitiesWith("Script")) do
			local script = entity:GetScript()
			if script and script.SafeIn and World.Flat(entity.WorldPosition - Vec3(x, 0, z)):Length() < 1 then return script:SafeIn(1.1) == 0 end
		end
		error("no spikes at " .. x .. ", " .. z)
	end }
end

local function Water(share)
	return { Until = function() return Scene.FindEntityByName("Water"):GetScript().Share == share end }
end

-- The crypt: the lamps (a wrong one first), the gallery with its chest, the ossuary, the ember.
Bot.Crypt = { { 0, 8 }, { 0, 13 }, { 0, 18 }, { 0, 24 }, { -10, 24 }, { -19, 24.5 }, { -26, 24.5 }, { -29, 22.2 }, { Use = true }, { -27, 26 }, { -29.2, 29.2 }, { Use = true },
	{ -26, 25 }, { -25, 21.2 }, { Use = true }, { -27.5, 23 }, { -29.2, 22 }, { Use = true }, { -27, 26 }, { -25.6, 30.2 }, { Use = true }, { -20, 24.5 }, { -10, 24 }, { 0, 24 },
	{ 10, 24 }, Plate(12, 24), { 14, 24 }, Plate(16, 24), { 18, 24 }, Plate(20, 24), { 22, 24 }, Plate(24, 24), { 26, 24 }, { 29.6, 24 }, { 36, 26 }, { 39.7, 28 }, { Use = true },
	{ 34, 24 }, { 32, 22 }, { 32, 16.4 }, { 36, 16.6 }, { Use = true }, { 32, 16.4 }, { 32, 22 }, { 30, 24 }, { 26, 24 }, Plate(24, 24), { 22, 24 }, Plate(20, 24), { 18, 24 }, Plate(16, 24), { 14, 24 }, Plate(12, 24),
	{ 10, 24 }, { 0, 24 }, { 0, 30 }, { 0, 37.4 }, { 0, 43 }, { 0, 47 }, { 0, 54 }, { 0, 60 }, { 0, 66 }, { 0, 70.6 }, { Use = true }, { 2.4, 72.4 }, { 0, 75.6 }, { 0, 80 }, { 0, 83 } }

-- The flooded halls: down through the dry canal to the sluice, over on the raft, the key, the winch, the chapel.
Bot.FloodedHalls = { { 0, 4 }, { 0, 8 }, { 0, 14 }, { 0, 22 }, { 0, 24 }, { 12, 23.5 }, { 12, 31.6 }, { 4, 32 }, { -6, 32 }, { -12, 32 }, { -16, 32 }, { -19, 30 }, { -25, 29.5 }, { -28, 28.5 }, { -28, 20.5 },
	{ -23, 21.4 }, { -21.6, 23.6 }, { Use = true }, Water(1), { -17, 23.4 }, { -12, 24 }, { 0, 24 }, { 0, 30 }, { 0, 36.6 }, { 0, 42 }, { 0, 46 }, { 0, 52 }, { 9, 49 }, { 13.4, 48 }, Plate(16, 48), { 18.2, 48 },
	{ 24, 49 }, { 28.4, 49.6 }, { 24, 49 }, { 18.2, 48 }, Plate(16, 48), { 13.4, 48 }, { 0, 48.5 }, { -10, 48.5 }, { -12, 48 }, { Use = true }, { -16, 48 }, { -23.2, 50 }, { Use = true }, Water(0), { -16, 48 }, { -12, 48 },
	{ 0, 47 }, { 0, 42 }, { 0, 36.6 }, { 6, 36 }, { 6, 31.6 }, { 11.4, 32 }, { 16, 32 }, { 21, 30 }, { 22.8, 30 }, { Use = true }, { 24.4, 32.6 }, { 31, 32 }, { 36, 32 }, { 42, 32 }, { 48, 32 } }

-- The keep: the great hall, the barracks for the key, the gallery's lever, a rest, and the Necromancer.
Bot.Keep = { { 0, 5 }, { 0, 8 }, { 0, 14 }, { 0, 20 }, { Until = function() return World.CountAlive("Watch") + World.CountAlive("Guard") == 0 end }, { -8, 20 }, { -14, 20 }, { -20, 20 }, { -27, 20 }, { -30, 22.4 }, { -35.4, 22.4 },
	{ -30, 20 }, { -22, 20 }, { -22, 16.8 }, { Use = true }, { -20, 20 }, { -8, 20 }, { 0, 22 }, { 10, 24 }, { 12.4, 24 }, { Use = true }, { 13.4, 24 }, Plate(16, 24), { 18, 24 }, Plate(20, 24), { 22, 24 }, Plate(24, 24), { 26, 24 }, Plate(28, 24), { 31.4, 24 },
	{ 42.8, 24 }, { Use = true }, { 31.4, 24 }, { 29.9, 24 }, Plate(28, 24), { 26, 24 }, Plate(24, 24), { 22, 24 }, Plate(20, 24), { 18, 24 }, Plate(16, 24), { 13.2, 24 }, { 6, 24 }, { 0, 30 }, { 0, 36 }, { 0, 42 }, { 0, 48 }, { 0, 55 },
	{ Until = function() return Save.Get("ThroneDead") end }, { 0, 58 }, { 0, 62.2 }, { Use = true } }

function Bot.Start(route)
	Bot.Route, Bot.Next = route, 1
	Bot.Knight().ReadIntent = function(knight) return Bot.Intent(knight) end
end

function Bot.Stop()
	Bot.Knight().ReadIntent = nil
end

-- Fails when the bot has come no further since the last call: no step, no blow landed, and no water moving.
function Bot.Progress()
	local health = 0
	for _, enemy in pairs(World.Enemies) do health = health + math.max(enemy.Health, 0) end
	local p = Bot.Knight().Entity.WorldPosition
	local mark = string.format("%d %.0f %.0f %.0f %.1f", Bot.Next, health, p.x, p.z, World.Water or 0)
	if mark == Bot.Mark and not Bot.Done() then error("the bot is stuck: " .. Bot.Report()) end
	Bot.Mark = mark
	return Bot.Report()
end

function Bot.Done() return Bot.Next > #Bot.Route end

function Bot.Report()
	local knight, game = Bot.Knight(), Bot.Game()
	local p = knight.Entity.WorldPosition
	local foes = {}
	for _, e in pairs(World.Enemies) do if e.State ~= "Dormant" and not e.Dead then foes[#foes + 1] = string.format("%s:%s:%.0f", e.Entity.Name, e.State, e.Health) end end
	table.sort(foes)
	return string.format("t%.0f %.1f %.1f %.1f step %d/%d hp %.0f st %.0f fl %.0f %s keys %d deaths %d embers %d done %s | %s", Time.GetElapsed(), p.x, p.y, p.z, Bot.Next, #Bot.Route, knight.Health, knight.Stamina,
		knight.Flasks, knight.Action and knight.Action.Name or "-", game.Run.Keys, game.Run.Deaths, game.Run.Embers, tostring(game.Finished), table.concat(foes, " "))
end

return Bot

-- Plays the game for the gameplay test (test_game.json): it stands in for the player's input by answering the knight's
-- ReadIntent, so every step, swing and blow goes through the game's own rules. It sees no more than a player would.
local World = require("Assets.Scripts.Lib.World")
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
		if not enemy.Dead and enemy.State ~= "Dormant" and enemy.State ~= "Guard" then
			local distance = World.Flat(enemy.Entity.WorldPosition - knight.Entity.WorldPosition):Length()
			if distance < 9 and (not best or distance < bestDistance) and not World.Blocked(knight.Entity.WorldPosition + Vec3(0, 1, 0), enemy.Entity.WorldPosition + Vec3(0, 1, 0)) then
				best, bestDistance = enemy, distance
			end
		end
	end
	return best, bestDistance
end

function Bot.Fight(knight, enemy, distance)
	local intent = Idle()
	local way = World.Flat(enemy.Entity.WorldPosition - knight.Entity.WorldPosition):Normalized()
	-- Raise the shield, or step aside, when a blow is about to land; a warrior's is dodged.
	for _, other in pairs(World.Enemies) do
		if other.State == "Attack" and not other.Struck then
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

-- Walks the route: { x, z } places, and { Use = true } to use what is near.
function Bot.Intent(knight)
	if knight.Dead then return Idle() end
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

function Bot.Start(route)
	Bot.Route, Bot.Next = route, 1
	Bot.Knight().ReadIntent = function(knight) return Bot.Intent(knight) end
end

function Bot.Stop()
	Bot.Knight().ReadIntent = nil
end

-- Fails when the bot has come no further since the last call: no step, no blow landed.
function Bot.Progress()
	local health = 0
	for _, enemy in pairs(World.Enemies) do health = health + math.max(enemy.Health, 0) end
	local p = Bot.Knight().Entity.WorldPosition
	local mark = string.format("%d %.0f %.0f %.0f", Bot.Next, health, p.x, p.z)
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
		knight.Flasks, knight.Action and knight.Action.Name or "-", game.Keys, game.Deaths, game.Embers, tostring(game.Finished), table.concat(foes, " "))
end

return Bot

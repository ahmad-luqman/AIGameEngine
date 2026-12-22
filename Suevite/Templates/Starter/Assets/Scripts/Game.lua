-- The rules: collect every coin to win, then press Restart to play again. Also keeps the text on the screen current.
local Game = {}

function Game:OnCreate()
	self.Coins = 0
	-- Every entity of the scene exists before any OnCreate runs, so all the coins are there to count.
	self.Total = #Scene.FindEntitiesByName("Coin")
	self.Won = false
	self.CoinText = Scene.FindEntityByName("CoinText")
	self.MessageText = Scene.FindEntityByName("MessageText")
	Events.On("CoinCollected", function() self:OnCoinCollected() end)
	self:ShowCoins()
end

function Game:OnCoinCollected()
	self.Coins = self.Coins + 1
	self:ShowCoins()
	if self.Coins == self.Total then
		self.Won = true
		self.MessageText:SetComponent("UIText", { Text = "You win! Press R to play again" })
	end
end

function Game:ShowCoins()
	self.CoinText:SetComponent("UIText", { Text = "Coins " .. self.Coins .. " / " .. self.Total })
end

function Game:OnUpdate(dt)
	if self.Won and Input.IsActionPressed("Restart") then Scene.Load("Assets/Scenes/Main.bscene") end
end

return Game

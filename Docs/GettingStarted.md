# Getting started

From the download to a game you can send to a friend: first by hand in the editor, then the same from the command line,
which is also how an AI agent works. Each half takes a few minutes.

## Get Suevite

Download `Suevite-<version>-<platform>` for your computer from the
[releases page](https://github.com/ahmad-luqman/AIGameEngine/releases) and unpack it. The tools are in its `bin` folder:
`SueviteEditor`, `suevite` (the command line) and `SueviteRuntime` (plays a project). To build them yourself instead, see
the [README](../README.md#build): `scripts/build.sh Dist` puts them in `build-dist/bin`. Do that too while the releases
page is still empty.

These downloads are not signed with a paid certificate yet, so your system warns about them the first time:

- **Windows:** SmartScreen says it protected your PC. Choose **More info**, then **Run anyway**. You need a graphics driver
  with Vulkan 1.3, which current NVIDIA, AMD and Intel drivers have.
- **macOS** (13.3 or later) blocks the tools and the libraries beside them. If you trust the download, clear the mark that
  macOS put on it, with the path you unpacked it to:

  ```sh
  xattr -dr com.apple.quarantine path/to/Suevite-<version>-macos-universal
  ```

- **Linux** (x86-64) gives no warning. You need a graphics driver with Vulkan 1.3; current Mesa and NVIDIA drivers have it.

## Make a game in the editor

### 1. Start from the starter game

1. Start `SueviteEditor`. It asks which project to open: press **New Project...** there. (Later it is **File > New
   Project...**.)
2. Enter the path of a new folder and a name for the game, leave **Starter game** selected and press **OK**.
3. Press **Play** above the view. Click into the **Game** tab, walk with WASD, jump with Space and collect the five coins.
4. Press **Stop**. The scene is as it was before you played: playing always uses a copy.

### 2. Change a value

1. Click **Player** in the **Hierarchy** panel. The **Inspector** shows its components.
2. Under **Script**, set `Speed` to 9. Play again to feel the difference, then stop.

### 3. Add a coin

1. The **Content Browser** shows the project's `Assets` folder. Double-click `Prefabs` there, then drag `Coin.bprefab` into
   the **Viewport** tab.
2. The new coin appears to the left of the player, wherever you dropped it, and is selected. With the mouse over the
   Viewport, press **W** for the move arrows and drag the coin to a place the player can reach, a little above the ground.
3. Save with **File > Save Scene** and play. The game now counts six coins, because it counts them when it starts.

### 4. Change the rules

Open `Assets/Scripts/Game.lua`, in the project's folder, in any text editor. Replace the function `Game:OnCoinCollected` with
this one, which says "Nice!" for a second after each coin:

```lua
function Game:OnCoinCollected()
	self.Coins = self.Coins + 1
	self:ShowCoins()
	if self.Coins == self.Total then
		self.Won = true
		self.MessageText:SetComponent("UIText", { Text = "You win! Press R to play again" })
	else
		self.MessageText:SetComponent("UIText", { Text = "Nice!" })
		Timer.After(1, function()
			-- The last coin may have been collected meanwhile.
			if not self.Won then self.MessageText:SetComponent("UIText", { Text = "" }) end
		end)
	end
end
```

Save the file and play. You can also save it while the game runs: the editor loads the new script into the running game. If
a script has a mistake, the **Console** panel names the file and the line.

### 5. Export it

1. Choose **File > Export Game...** and give it a folder outside the project.
2. Tick the **Package** option. Leave **Smoke test** ticked: it starts the exported game once, without a window, to check
   that it runs.
3. Press **OK** and wait for the smoke test. The folder now holds your game, and it runs without Suevite: a `.app` on macOS,
   a folder with an `.exe` on Windows, and on Linux an AppImage, or an AppDir folder when `appimagetool` is not installed.

A warning says that the project has no icon. That is fine for now.

An export is for the system it was made on. Other people see the same warnings as above until you sign the game;
[Shipping](Shipping.md) explains signing, icons and versions.

## Make it from the command line

Everything the editor does is a command. The commands below make another copy of the game, in a folder `MyGame` where you
run them; write the path to `bin/suevite` in place of `suevite`, or add the `bin` folder to your `PATH`. They are for
macOS, Linux, Git Bash and PowerShell 7.3 or later (Windows PowerShell 5 drops the double quotes).

Create the starter game, then play its test. The test presses keys and checks what happens, without opening a window:

```bash
suevite project.create '{"path": "MyGame", "name": "My Game", "template": "starter"}'
suevite --project MyGame batch MyGame/play_test.json
```

Add a sixth coin. `--scene` opens a scene and saves it afterwards:

```bash
suevite --project MyGame --scene Assets/Scenes/Main.bscene prefab.instantiate '{"path": "Assets/Prefabs/Coin.bprefab", "position": [-2, 1, 1]}'
```

`play_test.json` still expects five coins, so it would fail now: a test changes along with its game. Check the project for
mistakes, then export it:

```bash
suevite --project MyGame project.validate
suevite --project MyGame project.export '{"output": "Dist/MyGame", "package": true, "smokeTestFrames": 120}'
```

`suevite help` lists every command; [AutomationCommands.md](AutomationCommands.md) describes them.

## Make it with an AI agent

An agent uses the same commands. There are two ways to give it them:

- **It can run programs** (Claude Code, for example): tell it where `suevite` is, and let it read
  [Docs/AutomationCommands.md](AutomationCommands.md) and [Docs/ScriptingAPI.md](ScriptingAPI.md). In a clone of the
  repository, the `suevite-make-game` skill describes the whole way of working.
- **It speaks MCP:** register `bin/suevite` as a server, as [MCP.md](MCP.md) shows. The agent then has every command as a tool.
  Another server there connects it to the open editor, so you can watch it work.

Then say what you want, and how it should check it:

> Create a Suevite project from the starter template in `MyGame`. Add a red block that sends the player back to the start
> when touched. Extend `play_test.json` to walk into the block and check that this happens, run it, and export the game.

Ask for the test every time. It is how an agent that sees no window knows that the game works, and it keeps working when
the next change is made.

## Where to go next

- [Scripting API](ScriptingAPI.md): everything Lua can do.
- [Components](Components.md): what entities can have.
- [Samples](../Samples): complete games to open and take apart: a platformer, a first-person shooter, Breakout, Tetris and
  a multiplayer arena.
- [Shipping](Shipping.md): icons, versions, packages and signing.

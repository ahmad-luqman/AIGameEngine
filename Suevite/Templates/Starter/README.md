# Starter game

Walk around, jump onto the blocks and collect all five coins. Move with WASD or the arrow keys, jump with Space, and press
R to play again after winning. On a gamepad: the left stick, A and Start.

| File | What it does |
|------|--------------|
| `Assets/Scenes/Main.bscene` | The scene the game starts with |
| `Assets/Prefabs/Coin.bprefab` | One coin; the scene places it five times, and editing it changes them all |
| `Assets/Scripts/Player.lua` | Moves the player and brings it back after a fall |
| `Assets/Scripts/Coin.lua` | Spins, and tells the game when the player touches it |
| `Assets/Scripts/Game.lua` | Counts the coins, shows the text on the screen, restarts |
| `Assets/Scripts/FollowCamera.lua` | Keeps the camera behind the player |
| `Input.binput` | Which keys and buttons mean MoveX, MoveY, Jump and Restart |
| `play_test.json` | Plays the game without a window and checks it; exports leave it out |

Things to try: change `Speed` or `JumpSpeed` on the Player in the inspector, place another coin, or change the rules in
`Game.lua` while the game plays in the editor (it reloads scripts when you save them).

`play_test.json` plays the game with key presses, without a window. Run it with the `suevite` command-line tool, in the
engine's `bin` folder:

```bash
path/to/bin/suevite --project path/to/this/project batch path/to/this/project/play_test.json
```

It expects the game as it comes (five coins in these places, these speeds and texts), so change it along with the game.

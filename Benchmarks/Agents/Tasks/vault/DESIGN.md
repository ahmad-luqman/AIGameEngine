# Vault

Find two keys, get past a guard and take the treasure. Progress is saved.

## The map

A building from x = -12 to 12 and from north = -4 to 4, with walls around it. Two walls across it, at x = -4 and x = 4, make three
rooms. Each has a doorway from north = -1 to 1, closed by a door at `(-4, 0)` and `(4, 0)`.

| Object | Place |
|---|---|
| Player | starts at `(-10, 0)` |
| `RedKey` | `(-8, 3)` |
| `BlueKey` | `(2, 3)` |
| `Treasure` | `(10, -3)` |
| `Guard` | walks between `(0, -3)` and `(0, 3)` at 3 units per second, turning at once; starts at `(0, -3)` going north |

## Playing

- `Up`, `Down`, `Left`, `Right`, held: the player walks north, south, west or east at 5 units per second, and diagonally with
  two keys at the same speed. It is 0.8 units wide. Walls and closed doors stop it, and it slides along them.
- The player starts with 3 health.
- Within 0.8 units of a key, the player takes it, and it is removed.
- Within 1.5 units of the first door with the red key, or of the second door with the blue key, the door opens: it is removed.
- Within 0.8 units of the guard, the player loses 1 health and is put at `(-3, 0)`, in the middle room beside the first door.
- At 0 health the game is lost and everything stands still.
- Within 0.8 units of the treasure the game is won and everything stands still.

## Saving

- Taking a key and opening a door save the game: where the player is, its health, the keys and the doors.
- When the game is started and there is a saved game, it goes on from there: the player at the saved place, with the saved
  health, keys and doors. The guard starts from its start. Without a saved game it starts new.
- Winning deletes the saved game.
- `R`, when the game is lost: goes on from the saved game, but with 3 health.
- `N`, at any time: deletes the saved game and starts new.
- The saved game is kept in the engine's usual folder for the player's data, not in the project.

## State

| Name | Value |
|---|---|
| `phase` | `"playing"`, `"won"` or `"lost"` |
| `health` | 3 to 0 |
| `redKey`, `blueKey` | `true` once taken |
| `door1`, `door2` | `true` once open |

## Objects

`Player`, `Guard`, `RedKey`, `BlueKey`, `Treasure`; `Door1` and `Door2`, removed once open.

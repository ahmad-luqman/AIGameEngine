# Waves

Survive three waves of enemies in a square arena.

## Playing

- The arena reaches from -10 to 10 in both directions. The player starts at `(0, 0)` with 3 health and cannot leave it.
- `Up`, `Down`, `Left`, `Right`, held: the player moves north, south, west or east at 6 units per second. Two keys together
  move diagonally, at the same 6 units per second. The player faces the last direction it moved in, north at the start.
- `Space`, held: fires a bullet the way the player faces, at once and then every 0.25 seconds. Bullets fly at 16 units per
  second, start at the player, and are removed when they leave the arena.
- A wave begins with all of its enemies: 4 in the first, 6 in the second and 8 in the third. They appear at the edge of the
  arena, spread around it, each at least 7 units from the player. The first wave begins within 1 second of the start.
- Enemies move straight at the player at 2.5 units per second.
- A bullet within 0.7 units of an enemy removes both, and the score grows by 10.
- An enemy within 0.9 units of the player is removed and costs 1 health, without score.
- When no enemy is left, the next wave begins 2 seconds later. After the third wave the game is won.
- At 0 health the game is lost, whatever else happens in that frame. When the game is won or lost, everything stands still.
- `R`, when the game is won or lost: starts the game again.

## State

| Name | Value |
|---|---|
| `phase` | `"playing"`, `"won"` or `"lost"` |
| `wave` | 1, 2 or 3 (1 before the first wave; it changes when a wave begins) |
| `health` | 3 to 0 |
| `score` | Points |
| `enemies` | Enemies in the arena |

## Objects

`Player`; `Enemy*`, one for each enemy; `Bullet*`, one for each bullet.

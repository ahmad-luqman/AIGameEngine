# Runner

Run a course of 200 units: change lanes, jump and collect coins.

## The course

Three lanes lead north: lane 1 at x = -2, lane 2 at x = 0 and lane 3 at x = 2. The course is always the same. "At" is how far
north of the start something stands.

| At | Lanes with a wall | Lanes with a bar |
|---|---|---|
| 20 | 2 | |
| 35 | | 1, 2, 3 |
| 50 | 1, 2 | |
| 65 | 3 | 2 |
| 80 | 2, 3 | |
| 95 | | 1, 2, 3 |
| 110 | 1 | 2 |
| 125 | 1, 2 | |
| 140 | 1, 3 | 2 |
| 155 | 2 | |
| 170 | 2, 3 | 1 |
| 185 | | 1, 2, 3 |

There is one coin at each of these places, 0.8 units above the ground: 12 (lane 2), 28 (lane 1), 43 (lane 2), 57 (lane 3),
73 (lane 1), 88 (lane 1), 102 (lane 3), 118 (lane 3), 148 (lane 2) and 178 (lane 1).

## Playing

- The player starts at `(0, 0)`, on the ground in lane 2, and always runs north at 10 units per second.
- `Left`, `Right`: one press moves the player one lane west or east, within 0.2 seconds, also in the air. There is nothing
  beyond lanes 1 and 3.
- `Space`: a press on the ground jumps. The player rises 1.5 units and is back on the ground 0.7 seconds after the press.
- A wall is 3 units high and cannot be jumped. A bar is 0.6 units high. Both are 0.4 units deep and fill their lane.
- Touching a wall, or a bar with the player's feet below 0.6, crashes: the game is lost and the player stands still. The
  player is 0.8 units wide and deep. In the middle of changing lanes it may count as being in either lane.
- A player in the coin's lane whose feet are at most 1 unit above the ground collects the coin when it passes it. The coin is
  removed. Coins that were passed stay.
- At 200 units the game is won, and the player stands still.
- `R`, when the game is won or lost: starts the course again with every coin.

## State

| Name | Value |
|---|---|
| `phase` | `"playing"`, `"won"` or `"lost"` |
| `distance` | How far north of the start the player is |
| `lane` | 1, 2 or 3: the lane the player is in or changing to |
| `coins` | Coins collected |

## Objects

`Player`, whose height above its height at the start is the height of the jump; `Coin*`, one for each coin that is left.

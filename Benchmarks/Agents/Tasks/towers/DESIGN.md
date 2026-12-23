# Towers

Build towers beside a road and stop three waves of enemies.

## The map

Enemies walk along straight lines from `(-12, 0)` through `(-12, 6)`, `(-4, 6)`, `(-4, -6)`, `(4, -6)` and `(4, 6)` to
`(12, 6)`, where they leave. Towers stand only on these six spots:

| Spot | Place | Spot | Place |
|---|---|---|---|
| 1 | `(-7, 3)` | 4 | `(0, -3)` |
| 2 | `(-7, -3)` | 5 | `(7, -3)` |
| 3 | `(0, 3)` | 6 | `(7, 3)` |

## Playing

- The player starts with 100 gold and 5 lives. The cursor starts at spot 1.
- `Left`, `Right`: one press moves the cursor to the spot with the number one lower or higher. It stops at 1 and at 6.
- `Space`: builds a tower on the cursor's spot for 50 gold. Nothing happens if a tower stands there or the gold is short.
- `Enter`: starts the next wave. Nothing happens while a wave runs. Building is possible at any time while playing.
- A wave sends its enemies one by one, the first at once and then one every second. They walk at 3 units per second.

| Wave | Enemies | Hits each takes |
|---|---|---|
| 1 | 5 | 3 |
| 2 | 8 | 5 |
| 3 | 12 | 8 |

- A tower reaches 5 units, measured on the ground. Every 0.5 seconds it hits one enemy in reach, the one furthest along the
  road, at once. A tower that had no enemy in reach hits the first one that comes in reach at once.
- An enemy that has taken all its hits is removed and gives 10 gold. One that reaches the end of the road is removed and
  costs 1 life.
- A wave runs until all its enemies have come and are gone. After the third wave the game is won.
- At 0 lives the game is lost at once and everything stands still.
- `R`, when the game is won or lost: starts the game again, without towers.

## State

| Name | Value |
|---|---|
| `phase` | `"playing"`, `"won"` or `"lost"` |
| `wave` | The last wave started; 0 before the first |
| `running` | `true` while a wave runs |
| `gold` | Gold |
| `lives` | 5 to 0 |
| `spot` | The cursor's spot, 1 to 6 |

## Objects

`Cursor`; `Tower*`, one for each tower; `Enemy*`, one for each enemy on the road.

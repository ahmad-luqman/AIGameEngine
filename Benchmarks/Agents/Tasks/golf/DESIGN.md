# Golf

Three holes of mini golf.

## The holes

Each hole is a flat green, a rectangle with a wall around it. The numbers are the inner edges of the walls.

| Hole | Green, x | Green, north | Tee | Cup | Block: a wall in the green |
|---|---|---|---|---|---|
| 1 | -2 to 2 | 0 to 12 | `(0, 1)` | `(0, 10)` | |
| 2 | -2 to 8 | 0 to 10 | `(0, 1)` | `(6, 2)` | x 1.5 to 2.5, north 0 to 5 |
| 3 | -4 to 4 | 0 to 14 | `(0, 1)` | `(0, 12)` | x -2 to 2, north 6 to 7 |

Only the current hole is in the scene, at these coordinates.

## Playing

- The ball has a radius of 0.2 units and starts resting on the tee. The aim starts north.
- `Left`, `Right`, held while the ball rests: turn the aim counterclockwise or clockwise, as seen from above, at 90 degrees
  per second.
- `Space`, held while the ball rests: the power grows steadily from 0 to 1 in 1 second and stays at 1. Releasing `Space`
  hits the ball the way it aims, at 2 + 10 x power units per second, and counts a stroke. The power is then 0.
- The ball slows down steadily, by 3 units per second every second, until it rests. So a hit at full power rolls 24 units.
- It bounces off walls and blocks as light does off a mirror, and keeps 70% of its speed.
- A ball within 0.4 units of the middle of the cup at less than 7 units per second is in the cup. A faster ball rolls on.
- 1 second after the ball is in the cup, the next hole begins with 0 strokes and the aim north. After hole 3 the game is won
  at once.
- `R`: starts the hole again: ball on the tee, 0 strokes, aim north. After the game is won, it starts the game again at
  hole 1. The strokes of a hole started again do not count in the total.
- Speeds and distances may be off by a tenth.

## State

| Name | Value |
|---|---|
| `phase` | `"playing"`, or `"won"` after hole 3 |
| `hole` | 1, 2 or 3 |
| `strokes` | Strokes on this hole |
| `total` | Strokes on all holes so far, this one included |
| `aim` | Degrees from 0 up to 360: 0 is north, 90 is east |
| `power` | 0 to 1 |
| `moving` | `true` while the ball rolls |

## Objects

`Ball`; `Cup`.

# Crates

Push every crate onto a goal. Three levels, on a grid of square cells one unit wide.

## Levels

`#` wall, `@` player, `$` crate, `.` goal. The first character of the first row is the cell `(0, 0)`; columns go east, and
each row is one unit further south, so the third character of the second row is at `(2, -1)`.

Level 1

```
#######
#@ $ .#
#######
```

Level 2

```
######
#@   #
# $$ #
# .. #
######
```

Level 3

```
#######
#  .  #
# #$# #
#@ $ .#
#  #  #
#######
```

## Playing

- `Up`, `Down`, `Left`, `Right`: one press moves the player one cell north, south, west or east. It has arrived within
  0.25 seconds.
- Walking into a crate pushes it one cell if the cell behind it holds no wall and no crate. Otherwise nothing moves. A move
  into a wall does nothing either. A press that moves nothing is not counted as a move.
- `Z`: takes back the last move, with the crate it pushed, and counts one move less. It can be pressed again and again, back
  to the start of the level. At the start of the level it does nothing.
- `R`: starts the level again. After the game is won, it starts the game again at level 1.
- When every crate is on a goal, the level is solved: keys except `R` do nothing, and 1 second later the next level starts.
  After level 3 is solved the game is won at once.

## State

| Name | Value |
|---|---|
| `phase` | `"playing"`, or `"won"` after level 3 |
| `level` | 1, 2 or 3 |
| `moves` | Moves made in this level, less those taken back |
| `placed` | Crates on goals |

## Objects

`Player`; `Crate*`, one for each crate of the current level.

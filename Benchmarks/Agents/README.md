# Agent benchmark

How well does an agent build a game with Suevite, compared with other engines? An agent gets a written design, an empty
project and the engine, and works alone. Then a program plays the game with real key presses and checks what the design says.
The method follows [CEGame-Bench](https://arxiv.org/abs/2610.26098), with one difference: here every engine gets the same games, so
their scores can be compared.

**State:** the harness, six tasks and the Suevite and Godot tracks work. Unity and the measured runs are still to come, so
there are no results yet. A pilot in December 2026 (one run of `vault` for each engine, with Claude Opus 5.6) solved the game
in both engines within 6 minutes: these tasks are too easy to tell engines apart with such a model, and need harder ones
beside them before runs are measured.

## The pieces

| Path | Contents |
|---|---|
| `Tasks/RULES.md`, `Tasks/<task>/DESIGN.md` | What the agent reads, the same for every engine |
| `Engines/<Engine>/ENGINE.md` | What the agent reads about the engine: its tools, its axes, how a game publishes its state |
| `Engines/Godot/Starter`, `driver.gd` | Godot's empty project, and the script that steps a Godot game for the evaluator |
| `PROMPT.md` | The prompt |
| `References/<Engine>/<task>` | A complete game for every task and engine, which proves that the task can be solved there |
| `Harness/checks/<task>.py` | The checks of a task. The agent never sees them |
| `Harness/engines.py` | One adapter per engine: start, press keys, step frames, read the state and the objects |

| Task | A game about |
|---|---|
| `crates` | Pushing crates on a grid, with undo and three levels |
| `waves` | Surviving waves of enemies |
| `towers` | Building towers beside a road |
| `runner` | Running a course with three lanes, jumps and coins |
| `golf` | Three holes of mini golf |
| `vault` | Keys, doors, a guard, and progress that is saved |

## Scoring

A game gets up to 100 points: it starts as designed (10), its rules hold (40), losing, restarting, levels and saving work (20), it can
be played to its end (20), and it can be seen in a rendered frame (10). The checks of a group share its points. A game is **solved** when every
check passes.

Every check runs in a new process with a new copy of the project, at exactly 60 frames per second. The game publishes a few
values such as its score, but the places of objects come from the engine's scene, so a game cannot only claim to work.
The picture check asks only whether there is something to see that changes; nobody judges beauty.

## Running it

Python 3.11 or later, nothing to install. Suevite is the unpacked tools archive of `scripts/package_release.py`; Godot is a folder with
the official `Godot.app` 4.8.

```bash
cd Benchmarks/Agents
python3 Harness/calibrate.py --engine suevite --engine-path <Suevite>         # test the evaluator (ctest AgentBenchmark)
python3 Harness/evaluate.py --engine godot --engine-path <Godot> --task golf --project <folder>
python3 Harness/check_sandbox.py                                             # macOS: what a session can reach
python3 Harness/run_agent.py --engine suevite --engine-path <Suevite> --task golf --results <folder>
```

`run_agent.py` starts a Claude Code session with the account signed in on this computer, and uses its allowance or
credit. It needs macOS: the session runs in a sandbox that closes the rest of the home folder, this repository and the web. While it scores
a Godot game, a window opens for a moment. Transcripts name the account; read them before publishing.

`calibrate.py` plays every reference game, which must get every point, every untouched starter, which must get none, and
about 25 broken copies of the references for each engine, each of which must fail the check that is there to catch it. Copies that
remove objects as late as the rules allow must still get every point. Run it after changing a design, a check or an adapter.

## Reading results

- The model knows Godot from its training, and Suevite only from the documents it reads during the run. That is part of what is measured.
- Each engine comes with what its makers ship: Suevite with documents, samples and an MCP server, Godot with its class reference and
  no MCP server.
- Suevite's authors wrote the tasks and the checks. The designs name no engine, and the references show that each can be
  solved in all of them, but the choice of tasks is ours.
- Runs vary. With a few runs for each task, close scores say nothing.

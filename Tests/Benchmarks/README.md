# Frame-time benchmarks

Two fixed workloads. The **crowd** (sessions 3–4, `BenchmarkScene.h`) is small and uniform: it watches batching and
animation. The **world** (session 34, `WorldScene.h`) is a level: it watches what grows with the size of a scene. The
crowd is described first; [the world](#the-world-session-34) has its own section.

## The crowd (sessions 3–4)

`BenchmarkScene.h` builds a fixed scene: 2,048 cube instances, 128 animated mannequins sharing
one 17-joint model and looping Walk clip, 64 overlapping point lights, one shadowed sun and one camera.
256 cubes have dynamic box bodies with sleeping and gravity disabled, zero velocity and no contacts.
They measure integration, broadphase and transform synchronization, not contact/constraint solving. IDs, placements and the 1/60-second timestep are fixed. The camera sees the field
at 320x180; default High SSAO and cascaded shadows stay enabled. The workload is unchanged from the pre-throughput baseline. Compatible cubes and mannequins now
submit as two color draws; each mannequin still evaluates its independent pose every frame (LOD is
disabled by default). No assets are streamed during measurement.

Build and run (idle machine, plugged in, no concurrent builds):

```sh
scripts/build.sh Release
python3 -B Tests/Benchmarks/Run.py --binary build-release/bin/SueviteBenchmark --mode cpu --output build-release/Tests/Benchmark-cpu.json
python3 -B Tests/Benchmarks/Run.py --binary build-release/bin/SueviteBenchmark --mode gpu --output build-release/Tests/Benchmark-gpu.json
```

Both modes discard 60 warmup frames and measure 180 frames with a monotonic clock. CPU mode measures
`Scene::OnUpdate` including physics, animation and Lua services, without a window or GPU. GPU mode adds
scene rendering, blit, presentation bookkeeping and a GPU idle wait per frame. It measures complete-frame
latency, rather than asynchronous throughput; it has no window, VSync or ImGui. Vulkan/nvrhi validation
is required in GPU mode, and its overhead is included. GPU timing averages in `renderStats` describe the
last 30 resolved scene samples and are supplementary to wall-clock measurements.

Reports preserve every measured frame, live workload counts, compiler/build type, worker count, platform, adapter, mean,
nearest-rank p95, maximum, thresholds and pass/fail status. The runner refuses missing/invalid timings,
changed workload counts or failed processes. The executable also checks for script/engine errors, incomplete component workloads,
validation errors, missing GPU timings and exact rendered instance/draw/triangle/skin/light counts. The native headless unit tests
check that the workload survives warmup and measurement and that dropping a light component fails the guard. `RunTests.py` verifies failure paths and
independent mean/tail gates, including under Python `-O`.

`Thresholds.json` contains absolute CI budgets (milliseconds): CPU mean 20 / p95 40; GPU mean 250 /
p95 350. CPU runs in the Release Windows, Ubuntu and macOS jobs; the GPU run uses Ubuntu lavapipe.
The CPU limits allow the first hosted macOS run's 4.87 ms mean / 10.30 ms p95 and scheduling noise.
The GPU limits were tightened after the initial lavapipe run measured 114.74 ms mean / 117.81 ms p95
(CI run 39242777070), leaving about 2–3x headroom for software rendering and shared-runner variation.
These gates catch large regressions; they do not assert a hardware-independent 60 FPS target. A
threshold change needs measured evidence and review.
The GPU run saves a final scene PNG beside its report, outside the measured interval.
Native stage failures preserve a JSON failure report, including any partial samples. The runner also
preserves process failures, timeouts, malformed reports and threshold failures with `passed: false`
and a reason. Unwritable output paths are reported as I/O errors; CI still keeps the ctest failure log.

To register gates locally, configure Release with `-DSUEVITE_BENCHMARK_TESTS=ON` (and
`-DSUEVITE_GPU_TESTS=ON` for GPU), build, then `ctest --test-dir build-release -L benchmark --output-on-failure`.
Other configurations reject this option; sanitizer/coverage runs exercise correctness, not performance.

`Baselines/` stores measured session-3 reports. Their `sourceRevision`, `recordedAtUTC`, `hardware`
and `conditions` fields were added by hand after recording; the executable writes compiler/build type,
adapter, worker count and samples. The Python runner adds platform, summary, thresholds and pass/fail.
A baseline preserves the budgets in force when recorded (1000/1500 ms for the original GPU report),
even when current CI budgets are tightened.
Compare a new run on the same machine/configuration before attributing gains to session 4. CI artifacts
provide the corresponding runner baselines. Do not regenerate the committed baseline when optimizing:
keep it as the before measurement. A moving or larger workload needs a new version and baseline. Session 4 updates the guard to require 2,176 color mesh instances and two batched color draws,
while preserving exact triangle, skin and light counts. Any change to these instance/draw counts
fails even if the frame time improves. The source workload and baseline files remain unchanged.

## Recorded baseline

Recorded on Apple M4 Max (16 CPU cores, 128 GiB), macOS 26.6.2, AppleClang 21, Release,
with no concurrent builds/tests, from implementation revision `36d7b3c`:

| Mode | Mean frame (ms) | p95 frame (ms) | Raw report |
|---|---:|---:|---|
| CPU update | 2.347 | 2.649 | [macos-arm64-cpu.json](Baselines/macos-arm64-cpu.json) |
| Complete GPU frame, validation on | 31.031 | 33.309 | [macos-arm64-gpu.json](Baselines/macos-arm64-gpu.json) |

[Final benchmark image](Baselines/macos-arm64-gpu.json.png). CPU and GPU modes measure different work;
their times are not additive. These local measurements are evidence, not the shared-runner CI budgets.

## Recorded throughput result

Recorded on the same M4 Max, OS, compiler and Release configuration as the session-3 baseline,
from `7f46b6d`, without concurrent builds/tests. The scene, resolution, 60-frame warmup, 180 measured
frames and timestep are unchanged. Animation LOD remains disabled, so all 128 rigs sample independent
poses every update. Original `Baselines/` files are preserved.

| Mode | Before mean / p95 (ms) | After mean / p95 (ms) | Mean reduction | Raw after report |
|---|---:|---:|---:|---|
| CPU update | 2.347 / 2.649 | 0.679 / 0.965 | 71.0% | [CPU](Throughput/macos-arm64-cpu.json) |
| Complete GPU frame, validation on | 31.031 / 33.309 | 4.642 / 5.538 | 85.0% | [GPU](Throughput/macos-arm64-gpu.json) |

The [after image](Throughput/macos-arm64-gpu.json.png) is pixel-identical to the baseline image.
Color draws fall from 2,176 to 2, while retaining 2,176 instances, 52,224 triangles, 2,176 skin
matrices and 65 lights. The runtime guard requires those counts.

These are combined results for instancing, cached influence bounds, pose jobs and shared asset
resolution within updates/frames. Profiling the first throughput patch found repeated project/path
checks dominating the no-project benchmark's main-thread animation and mesh gathering. Resolving
shared keys once removes that cost without changing refresh behaviour between calls. This is not
an isolated measurement of GPU hardware instancing or of distance LOD. Mean and p95 gates retain
their existing CI budgets; shared-runner results are uploaded with the PR's CI runs.

## The world (session 34)

256 rooms of a dungeon built from Emberfall's models, with default project settings: 19,458 entities up to five levels
deep, 17,920 meshes from 53 models and a cube, 64 tinted materials beside the models' own, 128 characters on five rigs, 5,120
bodies (3,072 static; of 2,048 crates all but about one per room fall asleep), 64 moving hierarchies, a sun and 320 point
lights (64 past the budget), 60 of them shadowed. The camera stands inside a corner room at 1920×1080: its frustum holds
about 16,000 meshes, and walls hide nearly all of them.

```sh
python3 -B Tests/Benchmarks/Run.py --workload world --binary build-release/bin/SueviteBenchmark --mode cpu --output build-release/Tests/Benchmark-cpu_world.json
python3 -B Tests/Benchmarks/Run.py --workload world --binary build-release/bin/SueviteBenchmark --mode gpu --output build-release/Tests/Benchmark-gpu_world.json
```

Both modes discard 120 frames, in which the crates settle. CPU mode measures 180 updates, then spawns 10,000 bodies, crates
on a slab that each touches, and times destroying them in one go (`debrisDestroyMs`). GPU mode draws the last 10 discarded
frames and measures 40.
Reports split a frame: `updateMs` is `Scene::OnUpdate` and `renderMs` is `SceneRenderer::Render`, the CPU's work of
culling, batching and recording, which a software GPU does not slow down. `Thresholds.json` can hold each part to a budget
of its own (`world-cpu`, `world-gpu`), so a regression there fails even while drawing dominates the frame. ctest runs them
as `Benchmark_cpu_world` and `Benchmark_gpu_world`.

The guards differ from the crowd's in one way: what is drawn is checked against a minimum, because an object at the edge of
the frustum may round either way between compilers. Entities and components are exact, and the lights drawn, hidden and
skipped must add up to all of them. Since occlusion culling the guard counts what is hidden with what is drawn, and requires
that walls hide most of it.

### Recorded baseline

On an Apple M4 Max (16 CPU cores, 128 GiB), Release, before session 34's optimizations, from `b103a060`:

| Mode | Mean frame (ms) | p95 (ms) | Update (ms) | Render on the CPU (ms) | Destroying 10,000 bodies (ms) | Raw report |
|---|---:|---:|---:|---:|---:|---|
| CPU | 3.11 | 3.77 | 3.11 | | 105 | [world-macos-arm64-cpu.json](Baselines/world-macos-arm64-cpu.json) |
| GPU, validation on | 38.4 | 40.3 | 3.53 | 25.7 | | [world-macos-arm64-gpu.json](Baselines/world-macos-arm64-gpu.json) |

A sampling profile of the GPU run (1 ms, main thread) divides its 40 ms frame, the profiler's own cost included:
world transforms 6.2 ms, frustum tests 5.4 ms (60 local shadow maps each test every mesh), recording draws about 9 ms, most
of it validation, texture lookups 2.8 ms, waiting for the GPU 7.4 ms, and physics 2.9 ms although nearly every body sleeps.

### After session 34's optimizations

Cached world transforms, physics that skips what stands still, linear destruction, one texture lookup per frame and shadow
casters ruled out by their light's volume. Measured alternately with the runs above, on the same machine:

| Mode | Mean frame (ms) | p95 (ms) | Update (ms) | Render on the CPU (ms) | Destroying 10,000 bodies (ms) |
|---|---:|---:|---:|---:|---:|
| CPU | 1.66 | 2.01 | 1.66 | | 11 |
| GPU, validation on | 28.8 | 29.9 | 2.34 | 17.3 | |

The CI budgets come from two runs of each hosted runner after these changes (PRs #108 and #109): updates took 3.2–5.3 ms
(p95 at most 7.5), the crates 16–41 ms, and on lavapipe a frame took about 4,040 ms, 47–50 of them `renderMs`. They leave
about three times that. The crates' budget would have failed the old quadratic code, which took 120–224 ms there. The whole
frame on lavapipe is almost all software drawing and repeats within 2%, so its budget only catches a much heavier picture.

The crowd's times did not change. The picture is the same but for 20 pixels off by one step of 255: a world transform is now
its parent's times its own, which rounds differently below the second level.

### After session 36's occlusion culling

What walls hide is no longer drawn ([Rendering.md](../../Docs/Rendering.md#occlusion-culling)). Five runs each of `main` before
the change (`a239862b`) and after it, alternated on the same machine, validation on:

| Workload | | Mean frame (ms) | p95 (ms) | Render on the CPU (ms) | GPU (ms) |
|---|---|---:|---:|---:|---:|
| World | before | 25.1 | 25.8 | 15.3 | 7.2 |
| World | after | 10.8 | 11.7 | 6.1 | 2.2 |
| Crowd | before | 3.99 | 4.46 | 2.12 | 0.63 |
| Crowd | after | 4.05 | 4.37 | 2.24 | 0.64 |

In the world 28 occluders with 16,378 triangles hide 15,862 of 16,117 meshes, 12,090 shadow casters and 279 of 321 lights: 145
draws instead of 982, and 717 shadow draws instead of 4,048. Nothing can hide in the crowd, which shows what the test costs an
open scene. Both pictures are the same to the pixel.

On CI's software GPU (lavapipe) a frame went from 2,866 ms (`main` at `a239862b`) to 797, and `renderMs` from 38.7 to 15.0. The
`world-gpu` budgets leave about three times the new values, so the frame without culling fails the first of them.

The technique follows from the profile: gathering and recording took most of the frame on the CPU, and most draws were shadow
draws. Culling on the GPU would have left the recording, and would know what is hidden only after lights and their shadow
maps were chosen.

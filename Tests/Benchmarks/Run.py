"""Run a fixed Release workload, preserve raw samples and failures, and enforce timing budgets."""
import argparse
import json
import math
from pathlib import Path
import platform
import statistics
import subprocess

# Keep scene counts/timestep in sync with BenchmarkScene.h (crowd) and WorldScene.h (world); version/build type describe
# this report protocol. The native executable, rather than this gate, validates rendered geometry.
EXPECTED_WORKLOADS = {
    "crowd": {"version": 1, "buildType": "Release", "workload": "crowd", "warmupFrames": 60, "entities": 2242,
              "meshes": 2048, "animators": 128, "lights": 64, "physicsBodies": 256},
    "world": {"version": 1, "buildType": "Release", "workload": "world", "warmupFrames": 120, "entities": 19458,
              "meshes": 17920, "animators": 128, "lights": 320, "physicsBodies": 5120},
}
SAMPLE_FRAMES = {"crowd": {"cpu": 180, "gpu": 180}, "world": {"cpu": 180, "gpu": 40}}
# Parts of a report with budgets of their own, next to meanMs and p95Ms of whole frames: the mean of a per-frame list, or
# one time in milliseconds.
PART_BUDGETS = {"updateMs", "renderMs", "debrisDestroyMs"}


def is_time(value):
    return type(value) in (int, float) and math.isfinite(value) and value > 0


def summarize(report, mode, workload="crowd"):
    for key, value in dict(EXPECTED_WORKLOADS[workload], mode=mode).items():
        actual = report.get(key)
        if type(actual) is not type(value) or actual != value:
            raise ValueError(f"benchmark {key}: expected {value}, got {actual}")
    step = report.get("fixedStep")
    if type(step) not in (int, float) or not math.isfinite(step) or not math.isclose(step, 1 / 60, rel_tol=1e-6):
        raise ValueError(f"benchmark fixedStep must be 1/60, got {step}")
    samples = report.get("samplesMs")
    frames = SAMPLE_FRAMES[workload][mode]
    if not isinstance(samples, list) or len(samples) != frames:
        raise ValueError(f"benchmark needs exactly {frames} measured frames")
    if not all(map(is_time, samples)):
        raise ValueError("benchmark samples must be finite and positive")
    summary = {"meanMs": statistics.mean(samples), "p95Ms": sorted(samples)[math.ceil(.95 * len(samples)) - 1],
               "maxMs": max(samples)}
    for key in sorted(PART_BUDGETS & report.keys()):
        values = report[key]
        if isinstance(values, list):
            if len(values) != frames or not all(map(is_time, values)):
                raise ValueError(f"benchmark {key} must hold one finite, positive time per measured frame")
            values = statistics.mean(values)
        if not is_time(values):
            raise ValueError(f"benchmark {key} must be finite and positive")
        summary[key] = values
    return summary


def check_thresholds(summary, thresholds):
    if not isinstance(thresholds, dict):
        raise ValueError("benchmark thresholds must be an object")
    if unknown := thresholds.keys() - PART_BUDGETS - {"meanMs", "p95Ms"}:
        raise ValueError(f"unknown thresholds: {', '.join(sorted(unknown))}")
    keys = ["meanMs", "p95Ms"] + sorted(PART_BUDGETS & thresholds.keys())
    for key in keys:
        if not is_time(limit := thresholds.get(key)):
            raise ValueError(f"invalid threshold {key}: {limit}")
        # A budget on a part the report lacks would pass whatever that part cost.
        if key not in summary:
            raise ValueError(f"benchmark reported no {key} to hold to its threshold")
    if thresholds["p95Ms"] < thresholds["meanMs"]:
        raise ValueError("p95 threshold must be at least the mean threshold")
    return [f"{key} {summary[key]:.3f} exceeds {thresholds[key]:.3f} ms"
            for key in keys if summary[key] > thresholds[key]]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True)
    parser.add_argument("--mode", choices=("cpu", "gpu"), required=True)
    parser.add_argument("--workload", choices=tuple(EXPECTED_WORKLOADS), default="crowd")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--thresholds", type=Path, default=Path(__file__).with_name("Thresholds.json"))
    args = parser.parse_args(argv)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    # A failed process must never inherit a successful report or image from an earlier run.
    args.output.unlink(missing_ok=True)
    Path(str(args.output) + ".png").unlink(missing_ok=True)
    report = {}
    try:
        subprocess.run([args.binary, args.mode, str(args.output), args.workload], check=True, timeout=270)
        report = json.loads(args.output.read_text())
        if not isinstance(report, dict):
            raise ValueError("benchmark report must be an object")
        if report.get("passed") is False:
            raise ValueError(report.get("failure", "native benchmark reported failure"))
        summary = summarize(report, args.mode, args.workload)
        limits = json.loads(args.thresholds.read_text())
        if not isinstance(limits, dict):
            raise ValueError("threshold configuration must be an object")
        budget = args.mode if args.workload == "crowd" else f"{args.workload}-{args.mode}"
        if budget not in limits:
            raise ValueError(f"threshold configuration has no {budget} mode")
        thresholds = limits[budget]
        failures = check_thresholds(summary, thresholds)
        report.update(summary=summary, thresholds=thresholds)
        if failures:
            raise ValueError("; ".join(failures))
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        # The native executable may have preserved stage diagnostics and partial samples before exiting.
        if not isinstance(report, dict) or not report:
            try:
                partial = json.loads(args.output.read_text())
                report = partial if isinstance(partial, dict) else {}
            except (ValueError, OSError):
                report = {}
        if "mode" in report and report["mode"] != args.mode:
            report["reportedMode"] = report["mode"]
        report.update(passed=False, failure=report.get("failure") or str(error), mode=args.mode,
                      platform=platform.platform(), machine=platform.machine())
        args.output.write_text(json.dumps(report, indent=2) + "\n")
        raise SystemExit(report["failure"]) from error
    report.update(passed=True, platform=platform.platform(), machine=platform.machine())
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    parts = "".join(f", {key[:-2]} {summary[key]:.3f} ms" for key in sorted(PART_BUDGETS & summary.keys()))
    print(f"{args.workload} {args.mode}: mean {summary['meanMs']:.3f} ms, p95 {summary['p95Ms']:.3f} ms{parts}; report: {args.output}", flush=True)


if __name__ == "__main__":
    main()

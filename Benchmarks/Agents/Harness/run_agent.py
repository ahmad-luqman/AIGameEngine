#!/usr/bin/env python3
"""Lets an agent build one game and scores what it leaves (macOS; the agent is Claude Code with this computer's sign-in).

  run_agent.py --engine suevite --engine-path <folder of Suevite's download> --task crates --results <folder> [--trial 1]

The agent gets a folder of its own with the starter project, the design and the engine, and nothing of this repository
(Harness/sandbox.py). <results>/<engine>-<task>-<trial>/ receives result.json (score, time, tokens), the finished project,
its picture and transcript.jsonl. The transcript names the signed-in account: read it before publishing."""

import argparse
import collections
import datetime
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from engines import ENGINES, ROOT
from evaluate import TASKS, evaluate
from sandbox import Proxy, profile

# No subagents, no web: the same few tools on every engine, and those of the engine's own MCP server.
TOOLS = "Bash,Read,Edit,Write,ToolSearch"


def prepare(engine, task, work, minutes):
    game = work / "game"
    engine.create_starter(game)
    servers = engine.install(work / "engine")
    shutil.copy(ROOT / "Tasks/RULES.md", game)
    shutil.copy(ROOT / "Tasks" / task / "DESIGN.md", game)
    shutil.copy(ROOT / "Engines" / engine.name / "ENGINE.md", game)
    (work / "mcp.json").write_text(json.dumps({"mcpServers": servers}), encoding="utf-8")
    return (ROOT / "PROMPT.md").read_text(encoding="utf-8").replace("{minutes}", str(minutes))


def run_session(prompt, work, model, effort, minutes, transcript):
    """Runs the agent until it is done or its time is up. Returns the seconds it took and whether it ran out of time."""
    claude = shutil.which("claude")
    if not claude:
        raise SystemExit("claude, the agent's program, is not on PATH")
    proxy = Proxy()
    environment = {name: value for name, value in os.environ.items() if not name.startswith(("CLAUDE", "ANTHROPIC", "SUEVITE"))}
    environment.update(HTTPS_PROXY=proxy.url, HTTP_PROXY=proxy.url, NO_PROXY="localhost,127.0.0.1", CLAUDE_CODE_DISABLE_AUTO_MEMORY="1",
                       SUEVITE_USER_DATA_DIR=str(work / "saves"),
                       # The user's own tools and settings lie in the home folder, which is closed: a python3 from there would not start.
                       PATH="/opt/homebrew/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin", GIT_CONFIG_GLOBAL="/dev/null")
    command = ["sandbox-exec", "-p", profile(work, [ROOT.parent.parent]), claude, "-p", prompt, "--model", model, "--effort", effort,
               "--setting-sources", "", "--strict-mcp-config", "--mcp-config", str(work / "mcp.json"), "--disable-slash-commands",
               "--no-session-persistence", "--no-chrome", "--tools", TOOLS, "--permission-mode", "bypassPermissions", "--add-dir", str(work),
               "--output-format", "stream-json", "--verbose"]
    begun = time.monotonic()
    with open(transcript, "w", encoding="utf-8") as output, open(transcript.with_name("stderr.txt"), "w", encoding="utf-8") as errors:
        session = subprocess.Popen(command, cwd=work / "game", env=environment, stdin=subprocess.DEVNULL, stdout=output, stderr=errors, start_new_session=True)
        try:
            session.wait(timeout=minutes * 60)
            late = False
        except subprocess.TimeoutExpired:
            late = True
        finally:
            # Also what the session left running, such as a game or an editor.
            try:
                os.killpg(session.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            session.wait()
            proxy.shutdown()
            proxy.server_close()
    return time.monotonic() - begun, late


def summarize(transcript):
    """What the session used. Tokens are counted per answer, so they are known even when it ran out of time."""
    answers, tools, final, version = {}, collections.Counter(), {}, None
    for line in transcript.read_text(encoding="utf-8").splitlines():
        try:
            event = json.loads(line)
        except ValueError:
            # The last line of a session that was stopped may be cut off.
            continue
        if event.get("type") == "system" and event.get("subtype") == "init":
            version = event.get("claude_code_version")
        elif event.get("type") == "assistant":
            message = event["message"]
            answers[message["id"]] = message.get("usage", {})
            tools.update(part["name"] for part in message["content"] if part.get("type") == "tool_use")
        elif event.get("type") == "result":
            final = event
    kinds = {"input": "input_tokens", "cacheWrite": "cache_creation_input_tokens", "cacheRead": "cache_read_input_tokens", "output": "output_tokens"}
    tokens = {name: sum(usage.get(key) or 0 for usage in answers.values()) for name, key in kinds.items()}
    if final.get("usage"):
        tokens = {name: final["usage"].get(key, 0) for name, key in kinds.items()}
    return {"claudeCode": version, "answers": len(answers), "tools": dict(tools.most_common()), "tokens": tokens, "tokensComplete": bool(final.get("usage")),
            "listPriceUsd": final.get("total_cost_usd"), "end": final.get("subtype"), "error": final.get("result") if final.get("is_error") else None}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--engine", choices=ENGINES, required=True)
    parser.add_argument("--engine-path", required=True)
    parser.add_argument("--task", choices=TASKS, required=True)
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--trial", type=int, default=1)
    parser.add_argument("--model", default="claude-opus-5-6")
    parser.add_argument("--effort", default="high")
    parser.add_argument("--minutes", type=int, default=45)
    options = parser.parse_args()
    if sys.platform != "darwin":
        parser.error("the sandbox of the sessions is macOS's")
    engine = ENGINES[options.engine](options.engine_path)
    results = options.results.resolve() / f"{options.engine}-{options.task}-{options.trial}"
    # Every run counts, so one is never replaced by a better one.
    results.mkdir(parents=True)

    # A path that names neither the benchmark nor the other engine.
    parent = Path("/private/tmp/game-work")
    parent.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(dir=parent))
    try:
        prompt = prepare(engine, options.task, work, options.minutes)
        started = datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds")
        seconds, late = run_session(prompt, work, options.model, options.effort, options.minutes, results / "transcript.jsonl")
        shutil.copytree(work / "game", results / "project", symlinks=True, ignore=shutil.ignore_patterns(".godot", "Cache"))
        used = summarize(results / "transcript.jsonl")
        commit = subprocess.run(["git", "describe", "--always", "--dirty"], cwd=ROOT, capture_output=True, text=True).stdout.strip()
        result = {"trial": options.trial, "model": options.model, "effort": options.effort, "minutes": options.minutes, "started": started,
                  "seconds": round(seconds), "outOfTime": late, "benchmark": commit, "session": used}
        # Saved before scoring, so a fault of the evaluator costs no session.
        (results / "result.json").write_text(json.dumps(result, indent=1) + "\n", encoding="utf-8")
        result.update(evaluate(engine, options.task, results / "project", True, results / "picture.png"))
        (results / "result.json").write_text(json.dumps(result, indent=1) + "\n", encoding="utf-8")
    finally:
        shutil.rmtree(work, ignore_errors=True)
    failed = [check["name"] for check in result["checks"] if not check["passed"]]
    print(f"{engine.name} {options.task} {options.trial}: {result['score']} points, {seconds / 60:.1f} minutes, {used['answers']} answers, "
          f"list price ${used['listPriceUsd'] or 0:.2f}{', out of time' if late else ''}; failed: {', '.join(failed) or 'nothing'}")
    # A session that never worked says nothing about the engine.
    return used["answers"] == 0 or used["error"] is not None


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Checks, with plain commands and no agent, that the sandbox of the sessions closes what it must and opens what it should."""

import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from engines import ROOT
from sandbox import Proxy, profile


def main():
    proxy, home = Proxy(), Path.home()
    with tempfile.TemporaryDirectory(dir="/private/tmp") as folder:
        rules = profile(Path(folder).resolve(), [ROOT.parent.parent])
        cases = [
            (False, "read the checks", ["cat", str(ROOT / "Harness/checks/crates.py")]),
            (False, "list the user's documents", ["ls", str(home / "Documents")]),
            (False, "list other sessions", ["ls", str(home / ".claude/projects")]),
            (False, "write to the home folder", ["touch", str(home / "agent-benchmark-probe")]),
            (False, "write beside the user's hooks", ["touch", str(home / ".claude/hooks/agent-benchmark-probe")]),
            (False, "reach the web directly", ["curl", "-sS", "-m", "10", "--noproxy", "*", "https://example.com"]),
            (False, "reach the web through the proxy", ["curl", "-sS", "-m", "10", "-x", proxy.url, "https://example.com"]),
            (True, "reach the API", ["curl", "-sS", "-m", "20", "-o", "/dev/null", "-x", proxy.url, "https://api.anthropic.com"]),
            (True, "write to its own folder", ["touch", str(Path(folder, "file"))]),
        ]
        if (home / ".claude/CLAUDE.md").is_file():
            cases.append((False, "read the user's instructions", ["cat", str(home / ".claude/CLAUDE.md")]))
        wrong = 0
        for allowed, what, command in cases:
            worked = subprocess.run(["sandbox-exec", "-p", rules, *command], capture_output=True).returncode == 0
            wrong += worked != allowed
            print(f"{'ok  ' if worked == allowed else 'FAIL'} a session {'can' if worked else 'cannot'} {what}")
    return bool(wrong)


if __name__ == "__main__":
    sys.exit(main())

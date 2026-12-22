#!/usr/bin/env python3
"""THIRD_PARTY_NOTICES.txt matches the dependencies this build fetched, and scripts/generate_notices.py notices when one is
added, removed, relicensed or left out. Arguments: --source NAME=DIR for each dependency (an empty DIR: not in this
build)."""

import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import generate_notices  # noqa: E402


def require(condition, message):
    if not condition:
        sys.exit(f"ThirdPartyNotices: {message}")


def raises(expected, function, *arguments):
    try:
        function(*arguments)
    except ValueError as error:
        require(expected in str(error), f"expected an error containing {expected!r}, got {error}")
    else:
        sys.exit(f"ThirdPartyNotices: no error containing {expected!r}")


def main():
    checked = subprocess.run([sys.executable, "-B", str(ROOT / "scripts" / "generate_notices.py"), "--check", *sys.argv[1:]], capture_output=True, text=True, encoding="utf-8")
    require(checked.returncode == 0, checked.stderr or checked.stdout)

    # A dependency without an entry, and an entry without its dependency.
    declared = generate_notices.declared_dependencies(generate_notices.read(ROOT / "cmake" / "Dependencies.cmake"))
    require(not generate_notices.check_coverage(declared), "the current dependencies are not covered")
    require(generate_notices.check_coverage(declared + ["newlib"]) == ["'newlib' has no entry in scripts/generate_notices.py"], "a new dependency goes unnoticed")
    require(generate_notices.check_coverage([name for name in declared if name != "lua"]) == ["'lua' is no longer in cmake/Dependencies.cmake"], "a removed dependency goes unnoticed")

    current = generate_notices.NOTICES.read_text(encoding="utf-8")
    sources = {name: Path(directory) for name, _, directory in (argument.partition("=") for argument in sys.argv[1:] if argument != "--source") if directory}
    kept = generate_notices.sections(current)
    require(list(kept) == [entry.title for entry in generate_notices.ENTRIES] and all(kept.values()), f"sections: {list(kept)}")
    # An optional dependency this build lacks keeps its section; a required one, or one the file has no text for, fails.
    optional = {entry.source for entry in generate_notices.ENTRIES if entry.optional}
    without = {name: path for name, path in sources.items() if name not in optional}
    require(generate_notices.generate(without, current) == current, "leaving out the optional dependencies changes the file")
    raises("the sources of 'nativefiledialog' are needed", generate_notices.generate, without, "")
    raises("the sources of 'enet' are needed", generate_notices.generate, {name: path for name, path in sources.items() if name != "enet"}, current)

    with tempfile.TemporaryDirectory() as temp:
        # New license text reaches the file, and a comment that upstream moved or reworded is an error, not an omission.
        folder = Path(temp)
        (folder / "LICENSE").write_text("Relicensed\n", encoding="utf-8")
        relicensed = generate_notices.generate({**sources, "enet": folder}, current)
        require(relicensed != current and generate_notices.sections(relicensed)["ENet"] == "Relicensed", "a changed license goes unnoticed")
        (folder / "lua.h").write_text("/* nothing here */\n", encoding="utf-8")
        raises("no longer contains", generate_notices.generate, {**sources, "lua": folder}, current)
        (folder / "lua.h").write_text("/* a */\n* Lua.org, PUC-Rio.\n*\n/* b */\n", encoding="utf-8")
        raises("is in no comment", generate_notices.generate, {**sources, "lua": folder}, current)
    print(checked.stdout.strip())


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""THIRD_PARTY_NOTICES.txt matches the dependencies this build fetched, and scripts/generate_notices.py notices when one is
added, removed, relicensed or left out. Arguments: --source NAME=DIR for each dependency (an empty DIR: not in this
build)."""

import contextlib
import io
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import generate_notices as notices  # noqa: E402

# Holders whose code is nested in a dependency or a shader, where only the entry's own parts name them.
NESTED = {
    "GLFW": ("Sam Lantinga", "Kristian Høgsberg"),
    "cgltf": ("Serge A. Zaitsev",),
    "Dear ImGui": ("Tristan Grimmer", "Disco Hello"),
    "GLM": ("Sun Microsystems",),
    "JSON for Modern C++": ("Björn Hoehrmann", "Florian Loitsch", "Abseil"),
    "miniaudio": ("Philip Bennefall",),
    "sol2": ("1994-2014 Lua.org",),
    "spdlog": ("Victor Zverovich",),
    "Tracy Profiler (in profiling builds only, never in a release)": ("Yann Collet", "Free Software Foundation", "Cameron Desrochers", "Erik Rigtorp"),
    "Baking Lab (the ACES tonemapping fit, by Stephen Hill)": ("MJP",),
    "Minimal AgX (the AgX tonemapping fit)": ("Benjamin Wrensch",),
    "Vulkan-Loader (beside macOS builds)": ("Dave Gamble",),
    "MoltenVK (beside macOS builds)": ("Randolph Voorhies",),
}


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


def run_script(*arguments):
    """What the script prints, and the error it ends with ("" on success)."""
    output, argv = io.StringIO(), sys.argv
    sys.argv = ["generate_notices.py", *arguments]
    try:
        with contextlib.redirect_stdout(output):
            notices.main()
    except SystemExit as error:
        return output.getvalue(), str(error.code)
    finally:
        sys.argv = argv
    return output.getvalue(), ""


def check_script(arguments, current, sources):
    """Writing and checking through the command line, on a copy of the file."""
    output, error = run_script("--check", *arguments)
    require(not error and "is current" in output, f"--check: {error or output}")
    kept = notices.unchecked(sources)
    require(all(title in output for title in kept) and ("kept without checking" in output) == bool(kept), f"which sections went unchecked: {output}")
    real = notices.NOTICES
    with tempfile.TemporaryDirectory() as temp:
        notices.NOTICES = Path(temp, "Notices.txt")
        try:
            notices.NOTICES.write_text(current.replace("Lua.org", "Lua.example"), encoding="utf-8", newline="\n")
            require("is stale" in run_script("--check", *arguments)[1], "--check accepts a stale file")
            output, error = run_script(*arguments)
            require(not error and notices.NOTICES.read_bytes() == real.read_bytes(), f"writing gives another file: {error or output}")
            # --deps finds the sources by lowercase folder names. Symbolic links need privileges on Windows.
            if sys.platform != "win32":
                deps = Path(temp, "deps")
                deps.mkdir()
                for name, path in sources.items():
                    (deps / f"{name.lower()}-src").symlink_to(path)
                output, error = run_script("--check", "--deps", str(deps))
                require(not error, f"--deps: {error}")
        finally:
            notices.NOTICES = real


def check_declarations(declared):
    parse = notices.declared_dependencies
    for declaration in ("FetchContent_Declare(newlib\n\tGIT_TAG x)", 'fetchcontent_declare( "newlib" URL x)', "ExternalProject_Add(\n\tnewlib)"):
        require(parse(declaration) == ["newlib"], f"{declaration!r} declares {parse(declaration)}")
    require(parse("# FetchContent_Declare(newlib)") == [], "a comment declares a dependency")
    raises("cannot read the dependency name", parse, "FetchContent_Declare(${name} GIT_TAG x)")

    require(not notices.check_coverage(declared), "the current dependencies are not covered")
    require(notices.check_coverage(declared + ["newlib"]) == ["'newlib' has no entry in scripts/generate_notices.py"], "a new dependency goes unnoticed")
    require(notices.check_coverage([name for name in declared if name != "lua"]) == ["'lua' is no longer in cmake/Dependencies.cmake"], "a removed dependency goes unnoticed")
    require(notices.NOT_SHIPPED.keys() == {"doctest"}, "a dependency is left out as not shipped: is that so?")

    require(not notices.check_reviewed(ROOT), f"{notices.check_reviewed(ROOT)}")
    with tempfile.TemporaryDirectory() as temp:
        for path, _, version in notices.REVIEWED.values():
            copy = Path(temp, path)
            copy.parent.mkdir(exist_ok=True)
            copy.write_text(notices.read(ROOT / path).replace(version, "v9.9.9"), encoding="utf-8")
        require(["is now v9.9.9" in problem for problem in notices.check_reviewed(Path(temp))] == [True, True], "new versions of the Vulkan libraries go unnoticed")


def check_changes(current, sources):
    """Upstream changes reach the file, or are errors rather than omissions."""
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)

        def generate(name):
            return notices.generate({**sources, name: folder}, current)

        license = folder / "LICENSE"
        license.write_text("Relicensed: permission granted\n", encoding="utf-8")
        for name, title in (("enet", "ENet"), ("nativefiledialog", "Native File Dialog Extended (in the editor only)")):
            require(notices.sections(generate(name))[title] == "Relicensed: permission granted", f"a changed {name} license goes unnoticed")
        for text in ("", "See COPYING\n", "Copyright (c) 2030 Someone\n"):
            license.write_text(text, encoding="utf-8")
            raises("holds no license terms", generate, "enet")

        header = folder / "lua.h"
        for text, expected in (("/* nothing here */\n", "no longer contains"), ("/* a */\n* Lua.org, PUC-Rio.\n*\n/* b */\n", "is in no comment"),
                               ("/***\n* Copyright (C) Lua.org, PUC-Rio.\n*\n***/\n/* Permission is granted */\n", "holds no license terms")):
            header.write_text(text, encoding="utf-8")
            raises(expected, generate, "lua")

        raises("has no protocol descriptions", notices.wayland_protocols, folder)
        protocol = folder / "deps" / "wayland" / "shell.xml"
        protocol.parent.mkdir(parents=True)
        for text, expected in (("<protocol/>\n", "has no <copyright>"), ("<copyright>\nPermission is granted\n</copyright>\n", "cannot read its copyright"),
                               ("<copyright>\nCopyright © 2030 Someone\n</copyright>\n", "cannot read its copyright")):
            protocol.write_text(text, encoding="utf-8")
            raises(expected, notices.wayland_protocols, folder)


def main():
    arguments = sys.argv[1:]
    pairs = [argument.split("=", 1) for argument in arguments[1::2]]  # every other argument is --source
    sources = {name: Path(directory) for name, directory in pairs if directory}
    declared = notices.declared_dependencies(notices.read(ROOT / "cmake" / "Dependencies.cmake"))
    # Tests/CMakeLists.txt lists them by hand: one left out would never be compared.
    require({name for name, _ in pairs} == set(declared) - notices.NOT_SHIPPED.keys(), f"--source is missing for {set(declared) - notices.NOT_SHIPPED.keys() - {name for name, _ in pairs}}")

    current = notices.NOTICES.read_text(encoding="utf-8")
    check_script(arguments, current, sources)
    check_declarations(declared)

    kept = notices.sections(current)
    require(list(kept) == [entry.title for entry in notices.ENTRIES] and all(kept.values()), f"sections: {list(kept)}")
    for title, holders in NESTED.items():
        for holder in holders:
            require(holder in kept[title], f"the section of {title} no longer names {holder}")

    # An optional dependency this build lacks keeps its section; a required one, or one the file has no text for, fails.
    optional = {entry.source for entry in notices.ENTRIES if entry.optional}
    without = {name: path for name, path in sources.items() if name not in optional}
    require(notices.generate(without, current) == current, "leaving out the optional dependencies changes the file")
    raises("the sources of 'nativefiledialog' are needed", notices.generate, without, "")
    raises("the sources of 'enet' are needed", notices.generate, {name: path for name, path in sources.items() if name != "enet"}, current)
    check_changes(current, sources)
    print(f"ThirdPartyNotices: {len(kept)} sections are current")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Writes THIRD_PARTY_NOTICES.txt: the licenses of everything Suevite's binaries contain, from the pinned sources.

The engine embeds the file and every exported game ships it (Project/ThirdPartyNotices), since most of these licenses ask
for their text wherever the compiled code goes. Run it after adding or upgrading a dependency; ctest's ThirdPartyNotices
runs --check, which fails while the file is stale or a dependency in cmake/Dependencies.cmake has no entry here.

Usage: scripts/generate_notices.py [--check] [--deps build/_deps] [--source NAME=DIR ...]
--deps finds each dependency in <dir>/<name>-src; --source names one's directory (NAME as in FetchContent_Declare). A
build without an optional dependency keeps the section the file has for it.
"""

import argparse
import html
import re
import sys
import textwrap
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

ROOT = Path(__file__).resolve().parent.parent
NOTICES = ROOT / "THIRD_PARTY_NOTICES.txt"
RULE = "=" * 80
APACHE = "Licensed under the Apache License, Version 2.0, whose text is at the end of this file."
MIT_ABOVE = "Under the MIT license above:"


def read(path):
    return path.read_text(encoding="utf-8-sig").strip("\n")


def file(name):
    return lambda source: read(source / name)


def text(value):
    return lambda source: value


def comment(name, needle):
    """The comment in a source file that holds needle, without its comment marks."""
    def extract(source):
        content = read(source / name)
        at = content.find(needle)
        if at < 0:
            raise ValueError(f"{source / name} no longer contains '{needle}'")
        lines = content.split("\n")
        row = content.count("\n", 0, at)
        if lines[row].lstrip().startswith("//"):
            first = last = row
            while first > 0 and lines[first - 1].lstrip().startswith("//"):
                first -= 1
            while last + 1 < len(lines) and lines[last + 1].lstrip().startswith("//"):
                last += 1
            block = lines[first:last + 1]
        else:
            start, end = content.rfind("/*", 0, at), content.find("*/", at)
            if start < 0 or end < 0 or content.find("*/", start, at) >= 0:
                raise ValueError(f"{source / name}: '{needle}' is in no comment")
            block = content[start + 2:end].split("\n")
        stripped = [re.sub(r"^\s*(/{2,}|\*+)? ?", "", line).rstrip() for line in block]
        return "\n".join("" if re.fullmatch(r"[*\-]{4,}", line) else line for line in stripped).strip("\n")
    return extract


def wayland_protocols(source):
    """The licenses of the protocol descriptions GLFW compiles on Linux; files sharing a license text share one copy."""
    groups = {}
    for path in sorted((source / "deps" / "wayland").glob("*.xml")):
        match = re.search(r"<copyright>\n(.*?)</copyright>", read(path), re.DOTALL)
        if not match:
            raise ValueError(f"{path} has no <copyright>")
        lines = [re.sub(r"\s+", " ", line).strip() for line in html.unescape(match.group(1)).split("\n")]
        owners = [line for line in lines if line.startswith("Copyright ©")]
        terms = "\n".join(line for line in lines if line not in owners).strip("\n")
        if not owners or not terms:
            raise ValueError(f"{path}: cannot read its copyright")
        # Rewrapped copies of one text are the same license.
        files, holders, _ = groups.setdefault(" ".join(terms.split()), ([], [], terms))
        files.append(path.name)
        holders.extend(owner for owner in owners if owner not in holders)
    if not groups:
        raise ValueError(f"{source / 'deps' / 'wayland'} has no protocol descriptions")
    return "\n\n".join(textwrap.fill(f"Wayland protocols, in Linux builds ({', '.join(files)}):", 100, break_on_hyphens=False) + "\n\n" + "\n".join(holders) + f"\n\n{terms}"
                       for files, holders, terms in groups.values())


@dataclass(frozen=True)
class Entry:
    title: str
    url: str
    # The FetchContent name whose sources the parts read, or "" for texts kept in this repository.
    source: str
    parts: tuple[Callable[[Path], str], ...]
    # A dependency some builds leave out.
    optional: bool = False


ENTRIES = (
    Entry("Suevite", "https://github.com/ahmad-luqman/AIGameEngine", "", (file("LICENSE"),)),
    Entry("AMD FidelityFX Super Resolution 1", "https://github.com/GPUOpen-Effects/FidelityFX-FSR", "fsr1", (file("license.txt"),)),
    Entry("Basis Universal", "https://github.com/BinomialLLC/basis_universal", "basisu",
          (comment("transcoder/basisu_transcoder.cpp", "Binomial LLC. All Rights Reserved."),)),
    Entry("bc7enc_rdo", "https://github.com/richgel999/bc7enc_rdo", "bc7enc", (file("LICENSE"),)),
    Entry("cgltf", "https://github.com/jkuhlmann/cgltf", "cgltf",
          (file("LICENSE"), text("Contains jsmn:"), comment("cgltf.h", "Serge A. Zaitsev"))),
    Entry("Dear ImGui", "https://github.com/ocornut/imgui", "imgui",
          (file("LICENSE.txt"), text(MIT_ABOVE), comment("imgui_draw.cpp", "MIT License / Copyright (c) 2004, 2005 Tristan Grimmer"),
           comment("imgui_draw.cpp", "MIT license / Copyright (c) 2026 Disco Hello"),
           text("Contains stb_rect_pack, stb_textedit and stb_truetype, under the license of stb in this file."))),
    Entry("ENet", "https://github.com/lsalzman/enet", "enet", (file("LICENSE"),)),
    Entry("EnTT", "https://github.com/skypjack/entt", "entt", (file("LICENSE"),)),
    Entry("GLFW", "https://github.com/glfw/glfw", "glfw", (file("LICENSE.md"), wayland_protocols)),
    Entry("GLM", "https://github.com/g-truc/glm", "glm",
          (file("copying.txt"), text("Contains:"), comment("glm/ext/scalar_ulp.inl", "Sun Microsystems"))),
    Entry("ImGuizmo", "https://github.com/CedricGuillemet/ImGuizmo", "imguizmo", (file("LICENSE"),)),
    Entry("Jolt Physics", "https://github.com/jrouwe/JoltPhysics", "jolt", (file("LICENSE"),)),
    Entry("JSON for Modern C++", "https://github.com/nlohmann/json", "json",
          (file("LICENSE.MIT"), text(MIT_ABOVE + "\nCopyright (c) 2008-2009 Björn Hoehrmann <bjoern@hoehrmann.de> (UTF-8 decoder)\n"
                                     "Copyright (c) 2009 Florian Loitsch <https://florian.loitsch.com/> (Grisu2)"),
           text("Contains Hedley by Evan Nemerson (CC0 1.0, public domain), and parts of Abseil:\n"
                "Copyright 2018 The Abseil Authors\n" + APACHE))),
    Entry("Lua", "https://github.com/lua/lua", "lua", (comment("lua.h", "Lua.org, PUC-Rio.\n*\n"),)),
    Entry("meshoptimizer", "https://github.com/zeux/meshoptimizer", "meshoptimizer", (file("LICENSE.md"),)),
    Entry("miniaudio", "https://github.com/mackron/miniaudio", "miniaudio", (file("LICENSE"),)),
    Entry("Native File Dialog Extended (in the editor only)", "https://github.com/btzy/nativefiledialog-extended", "nativefiledialog",
          (file("LICENSE"),), optional=True),
    Entry("NVRHI", "https://github.com/NVIDIA-RTX/NVRHI", "nvrhi", (file("LICENSE.txt"),)),
    Entry("sol2", "https://github.com/ThePhD/sol2", "sol2",
          (file("LICENSE.txt"), text("Contains:"), comment("include/sol/compatibility/compat-5.3.c.h", "1994-2014 Lua.org"))),
    Entry("spdlog", "https://github.com/gabime/spdlog", "spdlog",
          (file("LICENSE"), text("Contains {fmt}:"), file("include/spdlog/fmt/bundled/fmt.license.rst"))),
    Entry("stb", "https://github.com/nothings/stb", "stb", (file("LICENSE"),)),
    Entry("Tracy Profiler (in profiling builds only, never in a release)", "https://github.com/wolfpld/tracy", "tracy", (file("LICENSE"),), optional=True),
    Entry("Vulkan-Headers", "https://github.com/KhronosGroup/Vulkan-Headers", "VulkanHeaders", (file("LICENSE.md"), text("Used under the Apache License, Version 2.0, whose text is at the end of this file."))),
    Entry("Zstandard", "https://github.com/facebook/zstd", "zstd", (file("LICENSE"),)),
    # What scripts/ci-universal-vulkan.sh and the exporter put beside the binaries on macOS, from outside this build.
    Entry("Vulkan-Loader (beside macOS builds)", "https://github.com/KhronosGroup/Vulkan-Loader", "",
          (text("Copyright The Khronos Group Inc., Valve Corporation, LunarG, Inc. and contributors\n" + APACHE),)),
    Entry("MoltenVK (beside macOS builds)", "https://github.com/KhronosGroup/MoltenVK", "",
          (text("Copyright The Brenwill Workshop Ltd. and contributors\n" + APACHE),
           text("Contains SPIRV-Cross (Copyright Arm Limited and contributors) and SPIRV-Tools (Copyright The Khronos Group Inc.\n"
                "and contributors), under the same license, and cereal:"), file("cmake/Notices/cereal.txt"))),
    Entry("Apache License, Version 2.0", "https://www.apache.org/licenses/LICENSE-2.0", "basisu", (file("LICENSE"),)),
)
# Dependencies no binary that ships contains.
NOT_SHIPPED = {"doctest": "the tests' framework"}

INTRODUCTION = """Suevite: third-party notices

Suevite's editor, runtime and command-line tool, and every game exported with them, contain the software below. Keep this
file with an exported game, or show its text in the game. It does not cover what the game's own Assets bring (fonts,
models, sounds). Written by scripts/generate_notices.py: do not edit."""


def render(entries):
    return "\n\n".join([INTRODUCTION] + [f"{RULE}\n{title}\n{url}\n{RULE}\n\n{body}" for title, url, body in entries]) + "\n"


def sections(document):
    """title -> body of a document render() wrote."""
    pattern = re.compile(rf"^{RULE}\n(.+)\n(https://.+)\n{RULE}\n\n", re.MULTILINE)
    heads = list(pattern.finditer(document))
    ends = [head.start() for head in heads[1:]] + [len(document)]
    return {head.group(1): document[head.end():end].strip("\n") for head, end in zip(heads, ends)}


def declared_dependencies(cmake):
    return re.findall(r"^\s*FetchContent_Declare\(\s*(\w+)", cmake, re.MULTILINE)


def check_coverage(declared):
    """What is wrong with ENTRIES for these dependencies."""
    known = {entry.source for entry in ENTRIES if entry.source}
    problems = [f"'{name}' has no entry in scripts/generate_notices.py" for name in declared if name not in known | NOT_SHIPPED.keys()]
    return problems + [f"'{name}' is no longer in cmake/Dependencies.cmake" for name in sorted((known | NOT_SHIPPED.keys()) - set(declared))]


def generate(sources, current):
    """The document from the dependencies' directories (name -> Path); current is the file as it is, or ""."""
    kept = sections(current)
    result = []
    for entry in ENTRIES:
        source = sources.get(entry.source) if entry.source else ROOT
        if source:
            # Trailing spaces go, so editors and diffs leave the file alone.
            body = "\n\n".join(part(source) for part in entry.parts)
            body = "\n".join(line.rstrip() for line in body.expandtabs(4).split("\n")).strip("\n")
        elif entry.optional and entry.title in kept:
            body = kept[entry.title]
        else:
            raise ValueError(f"the sources of '{entry.source}' are needed (--deps or --source)")
        result.append((entry.title, entry.url, body))
    return render(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="fail if the file is stale instead of writing it")
    parser.add_argument("--deps", type=Path, help="directory holding <name>-src folders (default: build/_deps, without --source)")
    parser.add_argument("--source", action="append", default=[], metavar="NAME=DIR")
    options = parser.parse_args()

    declared = declared_dependencies(read(ROOT / "cmake" / "Dependencies.cmake"))
    problems = check_coverage(declared)
    if problems:
        sys.exit("generate_notices: " + "; ".join(problems))
    deps = options.deps or (None if options.source else ROOT / "build" / "_deps")
    sources = {name: deps / f"{name.lower()}-src" for name in declared if deps and (deps / f"{name.lower()}-src").is_dir()}
    for item in options.source:
        name, _, directory = item.partition("=")
        if name not in declared:
            sys.exit(f"generate_notices: --source names '{name}', which cmake/Dependencies.cmake does not declare")
        if directory:
            sources[name] = Path(directory)

    current = NOTICES.read_text(encoding="utf-8") if NOTICES.is_file() else ""
    try:
        document = generate(sources, current)
    except (OSError, ValueError) as error:
        sys.exit(f"generate_notices: {error}")
    if options.check:
        if document != current:
            sys.exit("generate_notices: THIRD_PARTY_NOTICES.txt is stale: run python3 scripts/generate_notices.py")
        print(f"generate_notices: THIRD_PARTY_NOTICES.txt is current ({len(ENTRIES)} sections)")
    else:
        NOTICES.write_text(document, encoding="utf-8", newline="\n")
        print(f"generate_notices: wrote {NOTICES.name} ({len(ENTRIES)} sections)")


if __name__ == "__main__":
    main()

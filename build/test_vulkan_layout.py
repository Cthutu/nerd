#!/usr/bin/env python3
"""Check std.vulkan's generated structure layouts against the C headers.

For every portable ``plex #c`` and ``union`` in mods/std/vulkan/api.n this
script compares the Nerd size and the offset of every field with ``sizeof`` and
``offsetof`` from the official Vulkan headers.  Fields inside bit-field blocks
are covered by the size check only, because they have no address.

Platform-guarded declarations (Xlib, Win32) are skipped so that the check runs
on any host.  The Vulkan headers matching the generator's pinned version are
downloaded unless --include points at an existing include directory.

Usage:

    python3 build/test_vulkan_layout.py [--compiler _bin/nerd-debug]
                                        [--include path/to/Vulkan-Headers/include]

Exit status is zero when every size and offset matches.
"""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
import tempfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
API = ROOT / "mods" / "std" / "vulkan" / "api.n"
sys.path.insert(0, str(Path(__file__).resolve().parent))
from gen_vulkan import VULKAN_TAG  # noqa: E402

HEADERS_BASE = (
    "https://raw.githubusercontent.com/KhronosGroup/Vulkan-Headers/"
    f"{VULKAN_TAG}/include/"
)

DECL_RE = re.compile(r"^pub (\w+)\s*::\s*(plex #c|union)\s*\{\s*$")
FIELD_RE = re.compile(r"^\s{4}(\w+)\s+\S")
BITS_RE = re.compile(r"^\s{4}u32\s*\{\s*$")


def parse_layouts(path: Path) -> dict[str, list[str]]:
    """Return portable aggregate names mapped to their addressable fields."""
    layouts: dict[str, list[str]] = {}
    current: str | None = None
    in_bits = False
    depth = 0  # Nesting of platform guards.
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("on "):
            depth += 1
            continue
        if depth and line == "}":
            depth -= 1
            continue
        if depth:
            continue
        if current is None:
            match = DECL_RE.match(line)
            if match:
                current = match.group(1)
                layouts[current] = []
            continue
        if line == "}":
            current = None
            continue
        if BITS_RE.match(line):
            in_bits = True
            continue
        if in_bits:
            if line.strip() == "}":
                in_bits = False
            continue
        match = FIELD_RE.match(line)
        if match:
            layouts[current].append(match.group(1))
    # Opaque handle placeholders have no C counterpart.
    return {name: fields for name, fields in layouts.items()
            if not name.endswith("_T")}


def c_field(name: str) -> str:
    """Undo the generator's keyword escaping for C field names."""
    return name[:-1] if name.endswith("_") else name


# Structures per Nerd program.  A single program covering every structure
# currently exhausts a fixed-size compiler arena, so the check is split.
CHUNK = 200


def write_programs(layouts: dict[str, list[str]], work: Path,
                   suffix: str = "") -> tuple[Path, Path]:
    """Write matching Nerd and C programs that print layout facts."""
    # One function per structure keeps each function body small.
    nerd = ["use std.vulkan", ""]
    calls: list[str] = []
    c = ["#include <stdio.h>", "#include <stddef.h>",
         "#include <vulkan/vulkan_core.h>", "", "int main(void) {"]
    for name, fields in layouts.items():
        nerd.append(f"check_{name} :: fn () {{")
        calls.append(f"    check_{name}()")
        nerd.append(f'    prn($"{name} size {{{name}.size}}")')
        c.append(f'    printf("{name} size %zu\\n", sizeof({name}));')
        if fields:
            var = f"v_{name}"
            nerd.append(f"    {var} : {name}")
            for field_name in fields:
                nerd.append(
                    f'    prn($"{name}.{field_name} '
                    f'{{(^{var}.{field_name}).as(usize) - (^{var}).as(usize)}}")'
                )
                c.append(
                    f'    printf("{name}.{field_name} %zu\\n", '
                    f"offsetof({name}, {c_field(field_name)}));"
                )
        nerd.append("}")
        nerd.append("")
    nerd += ["main :: fn () {"] + calls + ["}"]
    c += ["    return 0;", "}"]
    nerd_path = work / f"layout{suffix}.n"
    c_path = work / f"layout{suffix}.c"
    nerd_path.write_text("\n".join(nerd) + "\n", encoding="utf-8")
    c_path.write_text("\n".join(c) + "\n", encoding="utf-8")
    return nerd_path, c_path


def fetch_headers(work: Path) -> Path:
    """Download vulkan_core.h and the headers it includes."""
    include = work / "include"
    core = include / "vulkan" / "vulkan_core.h"
    names = ["vulkan/vulkan_core.h", "vulkan/vk_platform.h"]
    for name in names:
        target = include / name
        target.parent.mkdir(parents=True, exist_ok=True)
        with urllib.request.urlopen(HEADERS_BASE + name) as response:
            target.write_bytes(response.read())
    pending = set(re.findall(r'"(vk_video/[\w.]+)"', core.read_text()))
    done: set[str] = set()
    while pending:
        name = pending.pop()
        done.add(name)
        target = include / name
        target.parent.mkdir(parents=True, exist_ok=True)
        with urllib.request.urlopen(HEADERS_BASE + name) as response:
            target.write_bytes(response.read())
        for inner in re.findall(r'"(vk_video/[\w.]+)"', target.read_text()):
            if inner not in done:
                pending.add(inner)
        for inner in re.findall(r'"(vulkan_video_[\w.]+)"', target.read_text()):
            full = f"vk_video/{inner}"
            if full not in done:
                pending.add(full)
    return include


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--compiler", type=Path,
                        default=ROOT / "_bin" / "nerd-debug")
    parser.add_argument("--include", type=Path,
                        help="Vulkan-Headers include directory")
    parser.add_argument("--cc", default=os.environ.get("CC", "clang"))
    args = parser.parse_args()

    layouts = parse_layouts(API)
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        include = args.include or fetch_headers(work)
        env = dict(os.environ)
        env.setdefault("NERD_LIB_PATH", str(ROOT / "mods"))
        names = list(layouts)
        nerd_out = ""
        c_out = ""
        for start in range(0, len(names), CHUNK):
            chunk = {name: layouts[name] for name in names[start:start + CHUNK]}
            nerd_path, c_path = write_programs(chunk, work, f"-{start}")
            nerd_exe = work / f"layout-nerd-{start}"
            subprocess.run([str(args.compiler), "build", str(nerd_path), "-o",
                            str(nerd_exe)], check=True, env=env)
            c_exe = work / f"layout-c-{start}"
            subprocess.run([args.cc, f"-I{include}", str(c_path), "-o",
                            str(c_exe)], check=True)
            nerd_out += subprocess.run([str(nerd_exe)], check=True,
                                       capture_output=True, text=True).stdout
            c_out += subprocess.run([str(c_exe)], check=True,
                                    capture_output=True, text=True).stdout

    nerd_lines = nerd_out.splitlines()
    c_lines = c_out.splitlines()
    mismatches = [
        (n, c) for n, c in zip(nerd_lines, c_lines) if n != c
    ]
    if len(nerd_lines) != len(c_lines):
        print(f"Line count differs: Nerd {len(nerd_lines)}, C {len(c_lines)}")
        return 1
    for nerd_line, c_line in mismatches[:50]:
        print(f"Nerd: {nerd_line}\n   C: {c_line}")
    fields = sum(len(f) for f in layouts.values())
    if mismatches:
        print(f"{len(mismatches)} layout mismatches")
        return 1
    print(f"Checked {len(layouts)} structures and {fields} field offsets: "
          "all match the C headers.")
    return 0


if __name__ == "__main__":
    sys.exit(main())

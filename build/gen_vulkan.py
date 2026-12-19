#!/usr/bin/env python3
"""Generate the Vulkan API bindings for std.vulkan from the Khronos registry.

The generator reads the machine-readable registry (``vk.xml`` from
KhronosGroup/Vulkan-Headers) and, optionally, the specification sources from
KhronosGroup/Vulkan-Docs.  The registry supplies every type, constant and
command signature; the specification supplies the one-line descriptions that
become the doc comments required by mods/CODING-STANDARDS.md.

The output is a single module part, mods/std/vulkan/api.n, which shares its
scope with the hand-written helpers in mods/std/vulkan/mod.n.  Never edit
api.n by hand: change this script and regenerate instead.

Typical use (both inputs default to a download of the pinned version):

    python3 build/gen_vulkan.py
    python3 build/gen_vulkan.py --registry vk.xml --docs path/to/Vulkan-Docs

The generated file is formatted with ``nerd format`` when a compiler is found
in _bin/, so that it matches the rest of the library.

What is covered:

* Every core version from 1.0 to 1.4.
* Every ratified or published KHR and EXT extension that is not provisional
  and does not depend on platform headers, plus VK_KHR_xlib_surface (Linux)
  and VK_KHR_win32_surface (Windows), which match std.frame's backends.
  Video extensions are skipped because they need the separate Vulkan Video
  "std" headers.

Every command gets a ``PFN_vk*`` function-pointer type.  Commands that the
Vulkan loader exports directly (core commands and the window-system KHR
commands) are also declared in an ``ffi`` block so that they can be called by
name.  Everything else must be loaded with vkGetInstanceProcAddr or
vkGetDeviceProcAddr and cast to its PFN type.
"""

from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "mods" / "std" / "vulkan" / "api.n"

# Registry and specification versions used for the checked-in bindings.  Bump
# both together so that descriptions match the declarations.
VULKAN_TAG = "v1.4.372"
HEADERS_URL = (
    "https://raw.githubusercontent.com/KhronosGroup/Vulkan-Headers/"
    f"{VULKAN_TAG}/registry/vk.xml"
)
DOCS_REPO = "https://github.com/KhronosGroup/Vulkan-Docs.git"

# Core versions to bind, in order.  Each version is assembled from the
# registry's internal BASE/COMPUTE/GRAPHICS feature blocks plus the public one.
CORE_VERSIONS = ["1_0", "1_1", "1_2", "1_3", "1_4"]

# Extension author tags to include.  Vendor extensions (NV, AMD, ...) are left
# out to keep the module focused on cross-vendor functionality.
INCLUDED_AUTHORS = {"KHR", "EXT"}

# Platform-specific extensions to include, keyed by registry platform name.
# The value is the Nerd platform guard and the OS module that supplies the
# native handle types.
PLATFORM_EXTENSIONS = {
    "VK_KHR_xlib_surface": ("linux", "os.linux"),
    "VK_KHR_win32_surface": ("windows", "os.windows"),
}

# Extensions whose commands the Vulkan loader exports as ordinary symbols, in
# addition to every core command.  Commands from these are declared in ffi
# blocks; all other extension commands are reached through PFN types.
LOADER_EXPORTED_EXTENSIONS = {
    "VK_KHR_surface",
    "VK_KHR_swapchain",
    "VK_KHR_display",
    "VK_KHR_display_swapchain",
    "VK_KHR_get_surface_capabilities2",
    "VK_KHR_get_display_properties2",
    "VK_KHR_xlib_surface",
    "VK_KHR_win32_surface",
}

# C scalar types and the Nerd types that share their ABI on 64-bit hosts.
C_TYPES = {
    "void": "void",
    "char": "i8",
    "float": "f32",
    "double": "f64",
    "int": "i32",
    "int8_t": "i8",
    "int16_t": "i16",
    "int32_t": "i32",
    "int64_t": "i64",
    "uint8_t": "u8",
    "uint16_t": "u16",
    "uint32_t": "u32",
    "uint64_t": "u64",
    "size_t": "usize",
}

# External native types used by the included platform extensions.
PLATFORM_TYPES = {
    "Display": "XDisplay",
    "Window": "XWindow",
    "VisualID": "u64",
    "HINSTANCE": "HINSTANCE",
    "HWND": "HWND",
}

# Platform types whose Nerd declaration already includes the pointer, so
# that C's "Display*" becomes plain XDisplay.
POINTER_PLATFORM_TYPES = {"Display"}

# Nerd keywords; registry names that collide get a trailing underscore.
NERD_KEYWORDS = {
    "fn", "for", "on", "else", "defer", "undo", "assert", "break", "again",
    "return", "plex", "union", "enum", "ffi", "intrinsic", "use", "pub",
    "impl", "trait", "where", "pragma", "with", "in", "as", "yes", "no", "nil",
    "undefined",
}

# American spellings in specification prose and their British replacements.
# Only whole lower-case prose words are changed; identifiers are protected.
BRITISH_SPELLINGS = {
    "color": "colour",
    "colors": "colours",
    "behavior": "behaviour",
    "behaviors": "behaviours",
    "initialize": "initialise",
    "initialized": "initialised",
    "initializes": "initialises",
    "initializing": "initialising",
    "initialization": "initialisation",
    "uninitialized": "uninitialised",
    "normalized": "normalised",
    "unnormalized": "unnormalised",
    "optimize": "optimise",
    "optimized": "optimised",
    "optimal": "optimal",
    "optimization": "optimisation",
    "optimizations": "optimisations",
    "serialize": "serialise",
    "serialized": "serialised",
    "serialization": "serialisation",
    "synchronize": "synchronise",
    "synchronized": "synchronised",
    "synchronization": "synchronisation",
    "center": "centre",
    "centered": "centred",
    "favor": "favour",
    "gray": "grey",
    "analyze": "analyse",
    "recognized": "recognised",
    "unrecognized": "unrecognised",
    "minimize": "minimise",
    "maximize": "maximise",
    "minimized": "minimised",
    "maximized": "maximised",
    "utilization": "utilisation",
    "customize": "customise",
    "finalize": "finalise",
    "finalized": "finalised",
    "license": "licence",
    "artifacts": "artefacts",
    "artifact": "artefact",
    "honor": "honour",
    "honored": "honoured",
    "neighbor": "neighbour",
    "neighboring": "neighbouring",
    "labeled": "labelled",
    "canceled": "cancelled",
    "signaled": "signalled",
    "unsignaled": "unsignalled",
    "signaling": "signalling",
    "modeled": "modelled",
    "quantized": "quantised",
    "rasterization": "rasterisation",
    "rasterized": "rasterised",
    "linearized": "linearised",
    "specialized": "specialised",
    "specialization": "specialisation",
    "summarized": "summarised",
    "visualize": "visualise",
    "organized": "organised",
    "prioritize": "prioritise",
    "prioritized": "prioritised",
    "categorized": "categorised",
    "parameterized": "parameterised",
    "emphasize": "emphasise",
    "realize": "realise",
    "utilize": "utilise",
    "utilized": "utilised",
    "authorized": "authorised",
    "localized": "localised",
    "memorize": "memorise",
    "standardized": "standardised",
    "tessellation": "tessellation",
}

# Hand-written descriptions for constants that the specification does not
# describe in a bullet list.
CONSTANT_COMMENTS = {
    "VK_TRUE": "Boolean true value for VkBool32.",
    "VK_FALSE": "Boolean false value for VkBool32.",
}


# ---------------------------------------------------------------------------
# Input acquisition
# ---------------------------------------------------------------------------


def fetch_registry(work: Path) -> Path:
    """Download vk.xml for VULKAN_TAG into work and return its path."""
    target = work / "vk.xml"
    print(f"Downloading {HEADERS_URL}", file=sys.stderr)
    with urllib.request.urlopen(HEADERS_URL) as response:
        target.write_bytes(response.read())
    return target


def fetch_docs(work: Path) -> Path:
    """Sparse-clone the specification chapters for VULKAN_TAG into work."""
    target = work / "Vulkan-Docs"
    print(f"Cloning {DOCS_REPO} ({VULKAN_TAG}, chapters only)", file=sys.stderr)
    subprocess.run(
        ["git", "clone", "-q", "--depth", "1", "--branch", VULKAN_TAG,
         "--filter=blob:none", "--sparse", DOCS_REPO, str(target)],
        check=True,
    )
    subprocess.run(
        ["git", "-C", str(target), "sparse-checkout", "set", "chapters",
         "appendices"],
        check=True,
    )
    return target


# ---------------------------------------------------------------------------
# Specification descriptions
# ---------------------------------------------------------------------------

# Asciidoc macros used for API names in the specification.
MACRO_RE = re.compile(
    r"\b(?:pname|sname|slink|ename|elink|flink|fname|tlink|tname|dlink|dname|"
    r"basetype|code|ptext|etext|reflink|apiext|extension|attr|"
    r"ptext|stext|ftext|ntext|bname|glossary)::?([A-Za-z0-9_\.\[\]\*\-\>]+)"
)
LINK_RE = re.compile(r"<<([^,>]+)(?:,\s*([^>]+))?>>")
REFPAGE_RE = re.compile(r"^\[open,refpage='([^']+)',desc='((?:[^'\\]|\\.)*)'")
BULLET_RE = re.compile(
    r"^\s*\*\s+(?:\[\[[^\]]*\]\]\s*)?(pname|ename):([A-Za-z0-9_]+)(?:\[\d+\])?(?:\s*(.*))?$"
)
ATTRIBUTE_TEXT = {
    "{ldquo}": '"', "{rdquo}": '"', "{lsquo}": "'", "{rsquo}": "'",
    "{ldots}": "...", "{geq}": ">=", "{leq}": "<=", "{times}": "x",
    "{plus}": "+", "{minus}": "-", "{cdot}": "*", "{neq}": "!=",
    "{lt}": "<", "{gt}": ">", "{rarr}": "->", "{nbsp}": " ", "{asterisk}": "*",
    "{alpha}": "alpha", "{beta}": "beta", "{pi}": "pi", "{ne}": "!=",
}


@dataclass
class Docs:
    """Descriptions extracted from the specification."""

    pages: dict[str, str] = field(default_factory=dict)
    members: dict[str, dict[str, str]] = field(default_factory=dict)
    values: dict[str, str] = field(default_factory=dict)
    page_values: dict[tuple[str, str], str] = field(default_factory=dict)


def protect(text: str) -> str:
    """Wrap API names so that spelling conversion leaves them alone."""
    return f"\x01{text}\x02"


def clean_text(text: str) -> str:
    """Convert specification markup into plain comment text."""
    text = text.replace("\\'", "'")
    # Normative keywords are written may:, must: and so on in the source.
    text = re.sub(r"\b(may|must|can|should|cannot|might|required|optional|"
                  r"optionally|shall|not):", r"\1", text)
    text = re.sub(r"\^([^\^\s]+)\^", r"^\1", text)  # Superscripts.
    for key, value in ATTRIBUTE_TEXT.items():
        text = text.replace(key, value)
    text = LINK_RE.sub(
        lambda m: (m.group(2) or m.group(1).replace("-", " ")).strip(), text
    )
    text = MACRO_RE.sub(lambda m: protect(m.group(1)), text)
    text = text.replace("`NULL`", protect("nil")).replace("`VK_NULL_HANDLE`",
                                                          protect("nil"))
    text = re.sub(r"`([^`]+)`", lambda m: protect(m.group(1)), text)
    text = re.sub(r"\{[a-zA-Z_]+\}", "", text)  # Unknown attributes.
    text = re.sub(r"\[\[[^\]]*\]\]", "", text)  # Inline anchors.
    text = re.sub(r"\s+", " ", text).strip()

    # Convert American spellings in prose only (outside protected names).
    def british(match: re.Match[str]) -> str:
        word = match.group(0)
        lower = word.lower()
        if lower not in BRITISH_SPELLINGS or word not in (lower,
                                                          lower.capitalize()):
            return word
        replacement = BRITISH_SPELLINGS[lower]
        return replacement.capitalize() if word[0].isupper() else replacement

    parts = re.split(r"(\x01[^\x02]*\x02)", text)
    parts = [
        part if part.startswith("\x01")
        else re.sub(r"(?<![\w])[A-Za-z]+(?![\w])", british, part)
        for part in parts
    ]
    text = "".join(parts).replace("\x01", "").replace("\x02", "")
    return text


def first_sentence(text: str) -> str:
    """Return the first sentence of text, ending with a full stop."""
    match = re.search(r"(?<!e\.g)(?<!i\.e)(?<!etc)\.(\s+[A-Z(]|$)", text)
    if match:
        text = text[: match.start() + 1]
    text = text.strip()
    if text and text[-1] not in ".:!?":
        text += "."
    return text


def describe_bullet(name: str, text: str) -> str:
    """Turn 'is the size in bytes' into 'Size in bytes.' for a comment."""
    text = first_sentence(clean_text(text))
    text = re.sub(r"^(is|are)\s+(an?|the)\s+", "", text)
    text = re.sub(r"^(is|are)\s+", "", text)
    text = re.sub(r"^specifies\s+(that\s+)?", "Specifies \\1", text)
    if text and text[0].islower() and not text.startswith("nil "):
        text = text[0].upper() + text[1:]
    return text


def load_docs(docs_root: Path | None) -> Docs:
    """Read refpage descriptions and bullet lists from the specification."""
    docs = Docs()
    if docs_root is None:
        return docs
    files = sorted(docs_root.glob("chapters/**/*.adoc"))
    files += sorted(docs_root.glob("appendices/**/*.adoc"))
    for path in files:
        raw = path.read_text(encoding="utf-8", errors="replace").splitlines()
        # Join bullets whose anchor sits alone on the first line.
        lines: list[str] = []
        for line in raw:
            if lines and re.fullmatch(r"\s*\*\s+\[\[[^\]]*\]\]\s*", lines[-1]):
                lines[-1] = lines[-1].rstrip() + " " + line.strip()
            else:
                lines.append(line)
        page: str | None = None
        bullet: tuple[str, list[str], list[str]] | None = None

        def flush() -> None:
            nonlocal bullet
            if bullet is None:
                return
            kind, names, text = bullet
            for name in names:
                description = describe_bullet(name, " ".join(text))
                if kind == "ename":
                    docs.values.setdefault(name, description)
                    if page is not None:
                        docs.page_values.setdefault((page, name), description)
                elif page is not None:
                    docs.members.setdefault(page, {}).setdefault(name,
                                                                 description)
            bullet = None

        for line in lines:
            refpage = REFPAGE_RE.match(line)
            if refpage:
                flush()
                page = refpage.group(1)
                docs.pages.setdefault(page, first_sentence(clean_text(
                    refpage.group(2))))
                continue
            if line.startswith(("ifdef::", "ifndef::", "endif::", "include::")):
                continue
            match = BULLET_RE.match(line)
            if match:
                flush()
                names = [match.group(2)]
                rest = match.group(3) or ""
                # "pname:a, pname:b, and pname:c are ..." describes several.
                while True:
                    more = re.match(r",?\s*(?:and\s+|or\s+)?pname:(\w+)\s*",
                                    rest)
                    if more is None:
                        break
                    names.append(more.group(1))
                    rest = rest[more.end():]
                bullet = (match.group(1), names, [rest])
                continue
            if bullet is not None and line.startswith("    ") and line.strip():
                bullet[2].append(line.strip())
                continue
            flush()
            if line.strip() == "--" and page is not None and bullet is None:
                # Closing delimiters end the refpage block only when they
                # follow content; opening ones come straight after the header.
                pass
        flush()
    return docs


# ---------------------------------------------------------------------------
# Registry model
# ---------------------------------------------------------------------------


def declaration_text(element: ET.Element) -> str:
    """Return the C declaration text of an element, without <comment>s."""
    parts = [element.text or ""]
    for child in element:
        if child.tag != "comment":
            parts.append("".join(child.itertext()))
        parts.append(child.tail or "")
    return "".join(parts)


def api_ok(element: ET.Element) -> bool:
    """Return true when element applies to the Vulkan API (not Vulkan SC)."""
    api = element.get("api")
    return api is None or "vulkan" in api.split(",")


def nerd_name(name: str) -> str:
    """Return a registry name that is safe to use as a Nerd identifier."""
    return name + "_" if name in NERD_KEYWORDS else name


@dataclass
class Member:
    """A struct member or command parameter."""

    name: str
    type_name: str
    nerd_type: str
    bits: int | None = None
    values: str | None = None


@dataclass
class Section:
    """A core version or extension together with the items it requires."""

    name: str
    title: str
    types: list[str] = field(default_factory=list)
    enums: list[ET.Element] = field(default_factory=list)
    commands: list[str] = field(default_factory=list)
    ext_number: int | None = None
    platform: tuple[str, str] | None = None
    exported: bool = False
    extension: ET.Element | None = None


class Registry:
    """Index of the parts of vk.xml that the generator needs."""

    def __init__(self, path: Path) -> None:
        self.root = ET.parse(path).getroot()
        self.types: dict[str, ET.Element] = {}
        for element in self.root.find("types"):
            if element.tag != "type" or not api_ok(element):
                continue
            name = (element.get("name") or element.findtext("name")
                    or element.findtext("proto/name"))
            if name:
                self.types[name] = element
        self.enum_blocks: dict[str, ET.Element] = {}
        self.api_constants: dict[str, ET.Element] = {}
        for block in self.root.findall("enums"):
            if block.get("name") == "API Constants":
                for item in block.findall("enum"):
                    self.api_constants[item.get("name")] = item
            else:
                self.enum_blocks[block.get("name")] = block
        self.commands: dict[str, ET.Element] = {}
        for element in self.root.find("commands"):
            if not api_ok(element):
                continue
            if element.get("alias"):
                self.commands[element.get("name")] = element
            else:
                self.commands[element.find("proto").findtext("name")] = element
        self.extensions = {
            ext.get("name"): ext for ext in self.root.find("extensions")
        }
        self.features = {
            feature.get("name"): feature
            for feature in self.root.findall("feature")
        }

    # -- Type mapping -------------------------------------------------------

    def is_external(self, name: str) -> bool:
        """Return true for types defined by headers outside Vulkan."""
        element = self.types.get(name)
        if element is None:
            return name not in C_TYPES
        requires = element.get("requires") or ""
        return requires.endswith(".h") or requires.startswith("vk_video")

    def resolvable(self, name: str, seen: set[str] | None = None) -> bool:
        """Return true when name and the types it uses can be bound."""
        if name in C_TYPES or name in PLATFORM_TYPES:
            return True
        if seen is None:
            seen = set()
        if name in seen:
            return True
        seen.add(name)
        element = self.types.get(name)
        if element is None or self.is_external(name):
            return False
        if element.get("alias"):
            return self.resolvable(element.get("alias"), seen)
        return all(self.resolvable(dep, seen) for dep in self.type_deps(name))

    def type_deps(self, name: str) -> list[str]:
        """Return the registry type names referenced by type name."""
        element = self.types[name]
        if element.get("alias"):
            return [element.get("alias")]
        category = element.get("category")
        deps: list[str] = []
        if category in ("struct", "union"):
            for member in element.findall("member"):
                if api_ok(member):
                    deps.append(member.findtext("type"))
        elif category == "funcpointer":
            proto = element.find("proto")
            if proto is not None:
                deps.append(proto.findtext("type"))
                deps += [p.findtext("type") for p in element.findall("param")]
            else:  # Older registries describe function pointers as text.
                deps += [t.text for t in element.findall("type")]
        elif category == "bitmask":
            for attr in ("requires", "bitvalues"):
                if element.get(attr):
                    deps.append(element.get(attr))
        elif category == "basetype":
            inner = element.findtext("type")
            if inner:
                deps.append(inner)
        return [d for d in deps if d]

    def command_deps(self, name: str) -> list[str]:
        """Return the type names referenced by a command's signature."""
        element = self.commands[name]
        if element.get("alias"):
            return self.command_deps(element.get("alias"))
        deps = [element.find("proto").findtext("type")]
        deps += [
            p.findtext("type") for p in element.findall("param") if api_ok(p)
        ]
        return deps

    def map_type(self, element: ET.Element, parameter: bool = False) -> str:
        """Map a <member>, <param> or <proto> to a Nerd type expression."""
        base = element.findtext("type")
        inner = declaration_text(element)
        name = element.findtext("name") or ""
        # Text between the type and the name holds pointer and const markers.
        before_name = inner.split(name)[0] if name else inner
        stars = before_name.count("*")
        is_const = "const" in before_name.split(base)[0] if base else False
        mapped = C_TYPES.get(base) or PLATFORM_TYPES.get(base) or base
        if base == "char" and stars >= 1 and is_const:
            # const char* is a C string; const char* const* is an array of them.
            mapped = "cstr"
            stars -= 1
        if base in POINTER_PLATFORM_TYPES and stars >= 1:
            # The Nerd OS module already declares these as pointers.
            stars -= 1
        nerd = "^" * stars + mapped
        # Fixed-size arrays, possibly multi-dimensional.
        after_name = inner.split(name, 1)[1] if name else ""
        dims = re.findall(r"\[([^\]]+)\]", after_name)
        if parameter and dims:
            # C array parameters decay to a pointer to their first element.
            dims = dims[1:]
            nerd = "^" + nerd
        return "".join(f"[{d.strip()}]" for d in dims) + nerd

    def member(self, element: ET.Element) -> Member:
        """Return a Member for a struct <member> element."""
        inner = declaration_text(element)
        bits = re.search(r":\s*(\d+)\s*$", inner.strip())
        return Member(
            name=element.findtext("name"),
            type_name=element.findtext("type"),
            nerd_type=self.map_type(element),
            bits=int(bits.group(1)) if bits else None,
            values=element.get("values"),
        )

    # -- Dependency evaluation ---------------------------------------------

    @staticmethod
    def depends_ok(expression: str | None, available: set[str]) -> bool:
        """Evaluate a registry depends expression ('+' and, ',' or)."""
        if not expression:
            return True
        python = expression.replace("+", " and ").replace(",", " or ")
        # Feature-bit terms (VkStruct::member) are runtime conditions; the
        # declarations they guard are always bound, so treat them as true.
        python = re.sub(
            r"[A-Z][A-Za-z0-9_]*(?:::[A-Za-z0-9_]+)?",
            lambda m: str(
                "::" in m.group(0) or not m.group(0).startswith("VK_")
                or m.group(0) in available
            ),
            python,
        )
        return bool(eval(python, {"__builtins__": {}}))  # noqa: S307


# ---------------------------------------------------------------------------
# Section selection
# ---------------------------------------------------------------------------


def extension_wanted(ext: ET.Element) -> bool:
    """Return true when an extension falls inside the generated set."""
    name = ext.get("name")
    supported = ext.get("supported", "").split(",")
    if "vulkan" not in supported or ext.get("provisional") == "true":
        return False
    if name in PLATFORM_EXTENSIONS:
        return True
    if ext.get("platform"):
        return False
    if "_video_" in name.lower() or name.lower().endswith("_video"):
        return False
    return name.split("_")[1] in INCLUDED_AUTHORS


def collect_sections(reg: Registry) -> list[Section]:
    """Build the ordered list of core and extension sections to emit."""
    sections: list[Section] = []
    available: set[str] = set()

    for version in CORE_VERSIONS:
        section = Section(
            name=f"VK_VERSION_{version}",
            title=f"Vulkan {version.replace('_', '.')} core",
            exported=True,
        )
        for prefix in ("VK_BASE_VERSION_", "VK_COMPUTE_VERSION_",
                       "VK_GRAPHICS_VERSION_", "VK_VERSION_"):
            feature = reg.features.get(prefix + version)
            if feature is None:
                continue
            available.add(feature.get("name"))
            add_requirements(reg, section, feature, available)
        sections.append(section)

    # Extensions: keep those whose dependencies are met, to a fixed point.
    candidates = [
        ext for ext in reg.extensions.values() if extension_wanted(ext)
    ]
    chosen: dict[str, ET.Element] = {}
    changed = True
    while changed:
        changed = False
        for ext in candidates:
            name = ext.get("name")
            if name in chosen:
                continue
            if reg.depends_ok(ext.get("depends"), available | set(chosen)):
                chosen[name] = ext
                changed = True
    available |= set(chosen)

    skipped: list[str] = []
    for ext in sorted(chosen.values(), key=lambda e: int(e.get("number"))):
        name = ext.get("name")
        section = Section(
            name=name,
            title=name,
            ext_number=int(ext.get("number")),
            platform=PLATFORM_EXTENSIONS.get(name),
            exported=name in LOADER_EXPORTED_EXTENSIONS,
            extension=ext,
        )
        add_requirements(reg, section, ext, available)
        unbindable = [
            t for t in section.types if not reg.resolvable(t)
        ] + [
            c for c in section.commands
            if not all(reg.resolvable(t) for t in reg.command_deps(c))
        ]
        if unbindable and section.platform is None:
            skipped.append(f"{name} ({', '.join(unbindable[:3])})")
            continue
        sections.append(section)
    if skipped:
        print("Skipped extensions needing external headers:", file=sys.stderr)
        for line in skipped:
            print(f"  {line}", file=sys.stderr)
    return sections


def add_requirements(reg: Registry, section: Section, feature: ET.Element,
                     available: set[str]) -> None:
    """Append the types, enums and commands a feature requires."""
    for require in feature.findall("require"):
        if not api_ok(require):
            continue
        if not reg.depends_ok(require.get("depends"), available):
            continue
        for item in require:
            if not api_ok(item):
                continue
            name = item.get("name")
            if item.tag == "type" and name in reg.types:
                section.types.append(name)
            elif item.tag == "enum":
                section.enums.append(item)
            elif item.tag == "command" and name in reg.commands:
                section.commands.append(name)


# ---------------------------------------------------------------------------
# Emission
# ---------------------------------------------------------------------------


class Writer:
    """Accumulates the generated Nerd source."""

    def __init__(self, reg: Registry, docs: Docs) -> None:
        self.reg = reg
        self.docs = docs
        self.lines: list[str] = []
        self.emitted: set[str] = set()
        self.enum_types: dict[str, str] = {}  # Enum type -> Nerd storage.
        self.missing_docs = 0
        self.total_docs = 0
        # Structure type constant -> the structure that uses it.
        self.stype_owners: dict[str, str] = {}
        for type_name, element in reg.types.items():
            for member in element.findall("member"):
                if member.findtext("name") == "sType" and member.get("values"):
                    self.stype_owners.setdefault(member.get("values"),
                                                 type_name)

    # -- Helpers ------------------------------------------------------------

    def out(self, text: str = "") -> None:
        self.lines.append(text)

    def comment(self, text: str, indent: str = "") -> None:
        """Emit a leading comment, wrapped to the library's line length."""
        words = text.split()
        line = indent + "--"
        for word in words:
            if len(line) + 1 + len(word) > 80 and line != indent + "--":
                self.out(line)
                line = indent + "--"
            line += " " + word
        self.out(line)

    def page(self, name: str, fallback: str) -> str:
        """Return the specification description for name, or fallback."""
        self.total_docs += 1
        text = self.docs.pages.get(name)
        if text:
            return text
        self.missing_docs += 1
        return fallback

    def member_doc(self, owner: str, member: Member) -> str:
        """Return a same-line comment for a struct member."""
        owners = [owner]
        alias_of = self.reg.types[owner].get("alias")
        if alias_of:
            owners.append(alias_of)
        for candidate in owners:
            text = self.docs.members.get(candidate, {}).get(member.name)
            if text:
                return text
        if member.name == "sType":
            value = f" ({member.values})" if member.values else ""
            return f"Type of this structure{value}."
        if member.name == "pNext":
            return "nil or a pointer to a structure extending this structure."
        return f"The {member.name} member."

    # -- Types --------------------------------------------------------------

    def emit_type(self, name: str) -> None:
        """Emit a type and, after it, any types it depends on."""
        if name in self.emitted or name in C_TYPES or name in PLATFORM_TYPES:
            return
        element = self.reg.types.get(name)
        if element is None:
            return
        self.emitted.add(name)
        alias = element.get("alias")
        category = element.get("category")
        if alias:
            self.comment(f"Alias of {alias}.")
            self.out(f"pub {name} :: {alias}")
            self.out()
            self.emit_type(alias)
            return
        handler = {
            "basetype": self.emit_basetype,
            "bitmask": self.emit_bitmask,
            "handle": self.emit_handle,
            "enum": self.emit_enum,
            "struct": self.emit_struct,
            "union": self.emit_struct,
            "funcpointer": self.emit_funcpointer,
            "define": self.emit_define,
        }.get(category)
        if handler is not None:
            handler(name, element)
        for dep in self.reg.type_deps(name):
            self.emit_type(dep)

    def emit_define(self, name: str, element: ET.Element) -> None:
        """Emit the header version; other preprocessor macros are skipped."""
        if name == "VK_HEADER_VERSION":
            value = re.search(r"(\d+)\s*$", "".join(element.itertext()))
            self.comment("Patch version of the Vulkan headers that these "
                         "bindings were generated from.")
            self.out(f"pub VK_HEADER_VERSION : u32 : {value.group(1)}")
            self.out()

    def emit_basetype(self, name: str, element: ET.Element) -> None:
        inner = element.findtext("type")
        text = "".join(element.itertext())
        description = self.page(name, f"Vulkan base type {name}.")
        self.comment(description)
        if inner:
            stars = text.count("*")
            mapped = C_TYPES.get(inner, inner)
            self.out(f"pub {name} :: {'^' * stars}{mapped}")
        else:
            self.out(f"pub {name} :: plex #c {{\n}}")
        self.out()

    def emit_bitmask(self, name: str, element: ET.Element) -> None:
        base = element.findtext("type") or "VkFlags"
        description = self.page(name, f"Bitmask of {name.replace('Flags', 'FlagBits')} values.")
        self.comment(description)
        self.out(f"pub {name} :: {base}")
        self.out()

    def emit_handle(self, name: str, element: ET.Element) -> None:
        kind = element.findtext("type") or ""
        dispatchable = "NON_DISPATCHABLE" not in kind
        description = self.page(name, f"Opaque handle to a {name[2:]} object.")
        self.comment(f"Opaque storage behind {name}. Never dereference or "
                     "allocate this placeholder.")
        self.out(f"pub {name}_T :: plex #c {{\n}}")
        self.out()
        handle_kind = "Dispatchable" if dispatchable else "Non-dispatchable"
        self.comment(f"{description} {handle_kind} handle; nil is "
                     "VK_NULL_HANDLE.")
        self.out(f"pub {name} :: ^{name}_T")
        self.out()

    def emit_enum(self, name: str, element: ET.Element) -> None:
        block = self.reg.enum_blocks.get(name)
        bitmask = block is not None and block.get("type") == "bitmask"
        wide = block is not None and block.get("bitwidth") == "64"
        storage = "u64" if wide else ("u32" if bitmask else "i32")
        self.enum_types[name] = storage
        description = self.page(name, f"Vulkan enumeration {name}.")
        self.comment(description)
        self.out(f"pub {name} :: {storage}")
        self.out()
        if block is None:
            return
        items = [e for e in block.findall("enum") if api_ok(e)]
        if items:
            self.emit_constants(items, block_name=name)

    def emit_struct(self, name: str, element: ET.Element) -> None:
        kind = element.get("category")
        description = self.page(name, f"Vulkan {kind} {name}.")
        self.comment(description)
        layout = "plex #c" if kind == "struct" else "union"
        self.out(f"pub {name} :: {layout} {{")
        members = [self.reg.member(m) for m in element.findall("member")
                   if api_ok(m)]
        index = 0
        while index < len(members):
            member = members[index]
            if member.bits is not None:
                # Group consecutive bit fields into 32-bit storage blocks.
                self.out("    u32 {")
                used = 0
                while (index < len(members) and members[index].bits is not None
                       and used + members[index].bits <= 32):
                    bit_member = members[index]
                    doc = self.member_doc(name, bit_member)
                    self.out(f"        {nerd_name(bit_member.name)} : "
                             f"{bit_member.bits} -- {doc}")
                    used += bit_member.bits
                    index += 1
                self.out("    }")
                continue
            doc = self.member_doc(name, member)
            self.out(f"    {nerd_name(member.name)} {member.nerd_type} -- {doc}")
            index += 1
        self.out("}")
        self.out()

    def signature(self, params: list[ET.Element], proto: ET.Element) -> str:
        """Return '(a: T, b: U) -> R' for a function type or ffi command."""
        args = ", ".join(
            f"{nerd_name(p.findtext('name'))}: "
            f"{self.reg.map_type(p, parameter=True)}"
            for p in params
        )
        result = self.reg.map_type(proto)
        if result == "PFN_vkVoidFunction":
            # Nerd function values cannot be compared with nil, so the proc
            # address lookups return ^void: check it, then cast with .as(PFN_*).
            result = "^void"
        arrow = "" if result == "void" else f" -> {result}"
        return f"({args}){arrow}"

    def emit_funcpointer(self, name: str, element: ET.Element) -> None:
        description = self.page(name, f"Application callback {name}.")
        self.comment(description)
        proto = element.find("proto")
        params = [p for p in element.findall("param") if api_ok(p)]
        self.out(f"pub {name} :: fn {self.signature(params, proto)}")
        self.out()

    # -- Constants ----------------------------------------------------------

    def enum_value(self, item: ET.Element, ext_number: int | None,
                   storage: str) -> str | None:
        """Return the literal value of an <enum>, or None for aliases."""
        if item.get("alias"):
            return None
        if item.get("value") is not None:
            return convert_literal(item.get("value"), storage)
        if item.get("bitpos") is not None:
            bit = int(item.get("bitpos"))
            width = 16 if storage == "u64" else 8
            return f"0x{1 << bit:0{width}X}"
        if item.get("offset") is not None:
            number = int(item.get("extnumber") or ext_number or 0)
            value = 1000000000 + (number - 1) * 1000 + int(item.get("offset"))
            if item.get("dir") == "-":
                value = -value
            return str(value)
        return None

    def constant_type(self, item: ET.Element, block_name: str | None) -> str:
        """Return the Nerd type for a constant."""
        if block_name:
            return block_name
        value = item.get("value") or ""
        if value.startswith('"'):
            return ""
        c_type = item.get("type")
        if c_type:
            return C_TYPES[c_type]
        return "u32"

    def emit_constants(self, items: list[ET.Element], block_name: str | None,
                       ext_number: int | None = None) -> None:
        """Emit a group of constants with trailing comments."""
        for item in items:
            name = item.get("name")
            if name in self.emitted:
                continue
            self.emitted.add(name)
            type_name = block_name or item.get("extends")
            storage = self.enum_types.get(type_name or "", "u32")
            if type_name and type_name not in self.enum_types:
                block = self.reg.enum_blocks.get(type_name)
                if block is not None and block.get("bitwidth") == "64":
                    storage = "u64"
                elif block is not None and block.get("type") == "enum":
                    storage = "i32"
            if type_name is None:
                type_name = self.constant_type(item, None)
                storage = type_name
            doc = (self.docs.page_values.get((type_name or "", name))
                   or self.docs.values.get(name)
                   or CONSTANT_COMMENTS.get(name))
            if not doc and item.get("comment"):
                doc = clean_text(item.get("comment"))
            if not doc and item.get("alias"):
                doc = f"Alias of {item.get('alias')}."
            if not doc and name in self.stype_owners:
                doc = f"sType value for {self.stype_owners[name]}."
            if not doc:
                doc = constant_fallback(name)
            if doc and doc[-1] not in ".!?:":
                doc += "."
            alias = item.get("alias")
            value = self.enum_value(item, ext_number, storage)
            # Leading comments: nerd format cannot yet re-wrap long trailing
            # comments on constants idempotently.
            if alias:
                self.comment(doc)
                self.out(f"pub {name} :: {alias}")
            elif value is None:
                continue
            elif value.startswith('c"'):
                self.comment(doc)
                self.out(f"pub {name} :: {value}")
            else:
                self.comment(doc)
                self.out(f"pub {name} : {type_name} : {value}")
        self.out()

    # -- Commands -----------------------------------------------------------

    def emit_pfns(self, commands: list[str]) -> None:
        """Emit a PFN function-pointer type for each command."""
        for name in commands:
            pfn = f"PFN_{name}"
            if pfn in self.emitted:
                continue
            self.emitted.add(pfn)
            element = self.reg.commands[name]
            alias = element.get("alias")
            if alias:
                self.comment(f"Function pointer type for {name}, an alias of "
                             f"{alias}.")
                self.out(f"pub {pfn} :: PFN_{alias}")
            else:
                description = self.page(name, f"Vulkan command {name}.")
                self.comment(f"Function pointer type for {name}: "
                             f"{lower_first(description)}")
                params = [p for p in element.findall("param") if api_ok(p)]
                self.out(f"pub {pfn} :: fn "
                         f"{self.signature(params, element.find('proto'))}")
            self.out()

    def emit_ffi(self, commands: list[str]) -> None:
        """Emit an ffi block declaring loader-exported commands."""
        direct = [c for c in commands
                  if not self.reg.commands[c].get("alias")
                  and f"ffi:{c}" not in self.emitted]
        if not direct:
            return
        self.out("ffi VULKAN_LIBRARY {")
        for index, name in enumerate(direct):
            self.emitted.add(f"ffi:{name}")
            element = self.reg.commands[name]
            description = self.page(name, f"Vulkan command {name}.")
            if index:
                self.out()
            self.comment(description, indent="    ")
            params = [p for p in element.findall("param") if api_ok(p)]
            self.out(f"    pub {name} "
                     f"{self.signature(params, element.find('proto'))}")
        self.out("}")
        self.out()

    # -- Sections -----------------------------------------------------------

    def emit_section(self, section: Section) -> None:
        """Emit one core version or extension."""
        body_start = len(self.lines)
        self.out("-" * 78)
        if section.extension is not None:
            ext = section.extension
            details = [f"{ext.get('type', 'device')} extension"]
            if ext.get("promotedto"):
                details.append(f"promoted to {ext.get('promotedto')}")
            if ext.get("deprecatedby") is not None:
                replacement = ext.get("deprecatedby") or "nothing"
                details.append(f"deprecated by {replacement}")
            self.out(f"-- {section.title} ({', '.join(details)})")
        else:
            self.out(f"-- {section.title}")
        self.out("-" * 78)
        self.out()
        header_end = len(self.lines)

        for name in section.types:
            self.emit_type(name)
        for name in section.commands:
            for dep in self.reg.command_deps(name):
                self.emit_type(dep)

        # Plain constants (API constants and extension names/versions).
        plain = []
        extending: dict[str, list[ET.Element]] = {}
        for item in section.enums:
            name = item.get("name")
            if item.get("extends"):
                extending.setdefault(item.get("extends"), []).append(item)
            elif name in self.reg.api_constants:
                plain.append(self.reg.api_constants[name])
            else:
                plain.append(item)
        if plain:
            self.emit_constants(plain, None, section.ext_number)
        for type_name, items in extending.items():
            self.emit_constants(items, type_name, section.ext_number)

        self.emit_pfns(section.commands)
        if section.exported:
            self.emit_ffi(section.commands)

        if len(self.lines) == header_end:
            # Nothing new (everything was already emitted elsewhere).
            del self.lines[body_start:]
            return
        if section.platform is not None:
            guard, module = section.platform
            body = self.lines[header_end:]
            del self.lines[header_end:]
            self.out(f'on "{guard}" {{')
            self.out()
            self.out(f"    use {module}")
            self.out()
            for line in body:
                self.out(("    " + line) if line else "")
            while self.lines and self.lines[-1] == "":
                self.lines.pop()
            self.out()
            self.out("}")
            self.out()


def lower_first(text: str) -> str:
    """Lower-case the first letter of a sentence fragment."""
    if len(text) > 1 and text[0].isupper() and not text[1].isupper():
        return text[0].lower() + text[1:]
    return text


def constant_fallback(name: str) -> str:
    """Describe a constant that the specification does not list."""
    if name.endswith("_SPEC_VERSION"):
        return "Specification version of this extension."
    if name.endswith("_EXTENSION_NAME"):
        return "Extension name, for ppEnabledExtensionNames."
    if name.endswith("_MAX_ENUM"):
        return "Largest value of this enumeration."
    return f"Value {name}."


def convert_literal(value: str, storage: str) -> str:
    """Convert a C literal from the registry into Nerd syntax."""
    value = value.strip()
    if value.startswith('"'):
        return "c" + value
    match = re.fullmatch(r"\(~(\d+)U(LL)?\)", value)
    if match:
        bits = 64 if match.group(2) else 32
        return f"0x{((1 << bits) - 1) ^ int(match.group(1)):X}"
    match = re.fullmatch(r"([0-9.]+)F", value)
    if match:
        return match.group(1)
    match = re.fullmatch(r"\(?(-?(?:0x[0-9A-Fa-f]+|\d+))U?L*\)?", value)
    if match:
        return match.group(1)
    raise ValueError(f"Unsupported literal {value!r}")


HEADER = """\
-- Nerd Standard Library (NSL)
--
-- Copyright (C) 2026 Matt Davies
--
-- Generated Vulkan API bindings: types, constants, function-pointer types and
-- loader-exported commands for core Vulkan 1.0 to 1.4 and the cross-vendor
-- KHR and EXT extensions. Generated by build/gen_vulkan.py from the Khronos
-- registry ({tag}); descriptions come from the Vulkan specification. Do not
-- edit by hand: change the generator and regenerate.
--
-- Handles are pointers to distinct opaque plexes, so nil is VK_NULL_HANDLE.
-- Enumerations and flag bits are integer aliases so values combine with |.
-- Commands that the loader does not export (most extension commands) have a
-- PFN_ type only; load them with vkGetInstanceProcAddr or vkGetDeviceProcAddr,
-- which return ^void here (nil when unavailable), and cast the address with
-- .as(PFN_vkSomeCommand).

"""


def generate(registry: Path, docs_root: Path | None) -> str:
    """Return the generated api.n source text."""
    reg = Registry(registry)
    docs = load_docs(docs_root)
    sections = collect_sections(reg)
    writer = Writer(reg, docs)
    writer.out(HEADER.format(tag=VULKAN_TAG).rstrip("\n"))
    writer.out()
    for section in sections:
        writer.emit_section(section)
    while writer.lines and writer.lines[-1] == "":
        writer.lines.pop()
    if docs_root is not None:
        covered = writer.total_docs - writer.missing_docs
        print(f"Descriptions: {covered}/{writer.total_docs} from the "
              "specification", file=sys.stderr)
    print(f"Sections: {len(sections)}", file=sys.stderr)
    return "\n".join(writer.lines) + "\n"


def format_output(path: Path) -> None:
    """Format path with the debug compiler if one has been built."""
    for candidate in ("nerd-debug", "nerd", "nerd-debug.exe", "nerd.exe"):
        compiler = ROOT / "_bin" / candidate
        if compiler.exists():
            subprocess.run([str(compiler), "format", str(path)], check=True)
            return
    print("No compiler in _bin/; run `just build nerd` and format api.n.",
          file=sys.stderr)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--registry", type=Path,
                        help="path to vk.xml (downloaded when omitted)")
    parser.add_argument("--docs", type=Path,
                        help="path to a Vulkan-Docs checkout (cloned when "
                             "omitted)")
    parser.add_argument("--no-docs", action="store_true",
                        help="skip specification descriptions")
    parser.add_argument("--output", type=Path, default=OUTPUT)
    parser.add_argument("--no-format", action="store_true",
                        help="leave the output unformatted")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        registry = args.registry or fetch_registry(work)
        docs_root = None
        if not args.no_docs:
            docs_root = args.docs or fetch_docs(work)
        text = generate(registry, docs_root)
    args.output.write_text(text, encoding="utf-8")
    print(f"Wrote {args.output}", file=sys.stderr)
    if not args.no_format:
        format_output(args.output)
    return 0


if __name__ == "__main__":
    sys.exit(main())

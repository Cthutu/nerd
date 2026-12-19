# Nerd

Nerd is a small compiler toolchain and language server implemented in C.

## Repository Map

- [docs/README.md](docs/README.md)
  Learning guide, language specs and compiler documentation.
- [src/README.md](src/README.md)
  Main compiler and language-server implementation entry points.
- [tests/README.md](tests/README.md)
  Regression test families and fixture conventions.
- [syntax/README.md](syntax/README.md)
  VS Code and Neovim editor integration ownership.
- [ROADMAP.md](ROADMAP.md)
  Current project direction and active priorities.

## Catching Up

If you are new to the repository, read these in order:

1. [docs/README.md](docs/README.md)
   Documentation map for the learning guide, specs, compiler internals,
   standard library, editor support and testing.
2. [src/README.md](src/README.md)
   Compiler and language-server implementation entry points.
3. [tests/README.md](tests/README.md)
   Test harness expectations and fixture layout.
4. [ROADMAP.md](ROADMAP.md)
   Open work and deferred ideas.
5. [DEBUGGER.md](DEBUGGER.md)
   Current debugger behaviour and remaining native checks.

`just test` runs the shared checks and both compiler profiles in a live terminal
dashboard. Success exits automatically; interactive failures pause for review.
Use `--plain --no-pause` for unattended text output, `--suite` or `--filter` for
focused runs, and `--network`/`--nexus` for optional integrations. See
[testing](docs/testing.md) for keys, commands and saved results.

Current architectural contracts live in [the compiler pipeline](docs/compiler-pipeline.md).
Historical decisions, reviews and measurements remain in Git history.

Long `build`, `check` and `run` compilations show a temporary progress tree
on an interactive terminal's stderr (up to eleven lines, fitting its height).
Nerd's `[o-o]` glasses accompany UTF-8 spinners, stage colours, active files,
elapsed time and completed parse/check/HIR/LLVM work. HIR and LLVM
bars count modules once the total is known; discovery and external LLVM tools
show activity without estimating a percentage or finish time. Builds shorter
than 250 ms do not show the panel. It clears on completion and before diagnostics
or the program runs, leaving successful compilation quiet.

The tree retains queued and recently completed modules along their first import
path. Active modules take priority; crowded views rotate active rows and report
how many modules are hidden. Shared imports appear once, and `⋯` marks collapsed
ancestry. Type inference also shows the current declaration inside a module.
`W1`, `W2`, etc. identify concurrent worker lanes, and the header shows active
workers against the requested ceiling. Use `nerd build --jobs 4 source.n` or
`--jobs auto` for parallel compilation; the default remains one worker.
External LLVM tools are explicitly labelled as serial work.
Stage colours distinguish parsing (cyan), checking (magenta), lowering/tools
(yellow), LLVM generation (blue), and completed modules (green).

Set `NERD_PROGRESS=0` to disable the panel. Redirected stderr, CI, `TERM=dumb`,
verbose/profiling output and `--copts` remain free of progress output. `NO_COLOR` disables
the panel's colour. Narrow terminals below 40 columns suppress the panel.

## Repository Scope

Keep source code (`src`, `data`, `syntax`), build/development configuration
(`build`, `etc`, editor settings), standard-library modules (`mods`), tests and
validation tools (`tests`), examples and learning materials, and
maintained documentation. Benchmarks and editor integrations support development;
source provenance and API contracts are maintained documentation.

Review files outside those purposes as deletion candidates. Completed plans,
review closeouts, superseded decisions, raw validation logs and duplicated agent
instructions belong in Git history. Keep current constraints in subsystem docs
and unfinished work in the roadmap. Generated outputs and local review inputs
stay ignored rather than becoming repository content.

## Task Workflow

- Prioritise confirmed compiler bugs and make the smallest coherent change for
  the task.
- Update or add tests for changed behaviour, including regression tests for
  discovered bugs.
- Update affected documentation in the same change. For language changes, keep
  the learning guide under [docs/learn](docs/learn/README.md) and the
  implementation-derived specs under [docs/spec](docs/spec/README.md) aligned.
- Run the full Nerd test gate (`just test`) once per day, before the first
  development work. Do not repeat it for each task. Use focussed regression
  checks during iteration where needed to validate a changed behaviour.
- Do not commit unrelated local changes.
- Before committing a completed task, always run the final workflow in this
  order:
  1. Check the daily full-gate result; run `just test` only if today's gate
     has not been run. Resolve relevant failures with focussed checks.
  2. `just format`; if it changes files or fails, review/fix as needed.
  3. `just install`; if it fails, fix the failure and run it again.
  4. Commit the work, keeping commits small and describing the task slice in the
     commit message.
  5. Push the completed commit to the active branch on its configured remote
     (for example, `git push -u agent clean-up` for the cleanup branch). Do not
     push it to an unrelated branch such as `main`.
  6. Report back with the commit hash, verification run, install result, push
     result, and useful next step.

## Contribution Rules

- Use British spelling where practical and keep changes small and reviewable.
- Follow [Idiomatic Nerd](docs/idiomatic-nerd.md) when writing Nerd source.
  Extend the guide with concrete examples as project idioms emerge.
- Update [compiler internals](docs/overviews/INTERNALS.md) when changes affect
  compiler structure or behaviour.
- Land language features across parsing, sema, HIR, LLVM/C, formatting, LSP,
  tests and affected learning/spec documentation together. Record any deliberate
  deferral in [open work](ROADMAP.md) before committing.
- Prefer dense runtime tests grouped by feature with checked `prn` output.
  Exercise the real CLI when its behaviour changes. Passing tests should remove
  intermediates; failing tests should retain evidence.
- Keep compiler data arena-backed, table-based and index-based. Keep the AST
  compact and syntax-oriented, preserve its RPN-friendly structure, and store
  semantic facts/dependencies in side tables. Parser helpers should make token
  consumption explicit. Avoid AST growth without a measured reason.
- Preserve supported forward references and dependency ordering. Lower simple
  top-level constants directly and leave optimisation to LLVM unless separately
  designed. Keep parsing traits such as `Parse` at library level.
- Follow the [pipeline](docs/compiler-pipeline.md) and
  [diagnostic policy](docs/error-system.md#failure-policy). Generated Nerd symbols
  use `$`; compiler/runtime helpers remain internal unless explicitly exported.

## Generated Files

Repo-level generated directories should start with an underscore, such as
`_tmp`, `_bin`, or `_obj`. This keeps local build and debugger output easy to
identify and clean up. Avoid adding new hidden generated directories such as
`.nerd` in the repository root.

Useful commands:

```sh
just test
just install
just test-docs
just dist
python3 build/test_install.py --nerd _bin/nerd-debug
python3 build/check_editor_integrations.py --nerd _bin/nerd-debug
python3 build/build.py
./_bin/nerd --help
```

Start learning Nerd with the [learning guide](docs/learn/README.md).
`just dist` packages the compiler, learning guide, library, Scoop manifest and examples
as `_dist/nerd.zip`; `just package` packages only the VS Code extension. See
[distribution packaging](docs/distribution.md).

LLVM backend status:

- `nerd build --llvm source.n` writes the HIR-derived LLVM IR sidecar.
- `nerd build --jobs 4 source.n` schedules parsing, HIR and LLVM module work
  concurrently, plus semantic checking of independent import closures. `-j 4` is
  equivalent; the default is one job. The count includes the calling thread
  (1–256), capped by ready work. Checking of shared import closures, final
  merging, LLVM tools and C emission remain serial. Parallel jobs remain opt-in;
  see the [scheduler policy](docs/compiler-profiling.md#scheduler-adoption-policy).
  `--jobs auto` experimentally selects half the available logical CPUs (rounded
  down, minimum 1, maximum 256); explicit numeric counts remain overrides.
  Small batches and batches dominated by one task use fewer workers or run inline.
  Automatic dispatch estimates parse/HIR/LLVM work separately. Omitted `--jobs`
  stays at 1 until the scheduler adoption gates pass.
- `nerd build --cgen source.n` generates a standalone `source.c` from HIR.
  Compile it with `clang source.c $(nerd build --copts source.n) -o source`.
  `--copts` prints Clang arguments, including external libraries, without building.
  Combine it with `--cgen` to generate C and print the arguments in one invocation.
  `-o path/name` selects `path/name.c`, and `--release` selects release runtime behaviour.
- `nerd check source.n` runs lexing, parsing, and semantic analysis without
  HIR generation, LLVM generation, or linking.
- `nerd run source.n` and `nerd build source.n` compile executables with the
  LLVM backend. `nerd build --obj`, `--lib`, and `--dll` produce host object,
  static-library, and shared-library outputs.
- `nerd init [project]` creates a new Nerd project with `main.n`, a `Justfile`,
  VS Code task/launch files, `.gitignore`, and an initial git commit. When the
  project argument is omitted, it initialises the current directory.
  The generated VS Code tasks invoke Nerd directly and create `_bin` with a
  platform-specific command. The launch configuration selects `main.exe` on
  Windows and `main` on Linux, so the same JSON files work on both platforms.
- The previous IR/C backend has been removed; HIR is the compiler middle layer
  and LLVM IR is the executable backend output.
- On experimental Linux x86-64 builds, runtime-only executables are independent
  of libc with ordinary `nerd build source.n`; no opt-in is required. Only
  source FFI requirements can select foreign CRT/TLS and libc linking. See
  [Linux runtime requirements and acceptance](docs/toolchain.md#experimental-linux-libc-removal).
- `nerd doctor` checks LLVM tools and host linking dependencies with a compile/link/run probe.
  See [toolchain setup](docs/toolchain.md). Nerd uses `opt`, `llc`, and LLVM linkers;
  it does not invoke Clang to build Nerd programs.
- The executable backend targets the host 64-bit LLVM toolchain. Cross-target
  and aggregate FFI ABI support are future layout-context work.

## Building examples

`just build-example triangle` builds an example in release mode into
`_bin/examples/`. It builds this checkout's compiler first and sets
`NERD_LIB_PATH` to this checkout's `mods`, so it does not use installed modules.
The recipe accepts all directories listed by `just list-examples`, including
`text-adventure` (whose entry point is `quill.n`). `just run-example triangle`
or `just re triangle` runs from the example directory so relative assets work.
An invalid example name reports `Source file not found` with its expected `.n`
path. Use `just list-examples` to see the available names.

The default VS Code build task (F7) runs `just run-example vktriangle` on both
Linux and Windows. `just run-example vkcompute` is a headless check that needs
only a Vulkan driver (Mesa's lavapipe works) and no window. `std.vulkan` binds
core Vulkan 1.0 to 1.4 and the KHR and EXT extensions; see
[the standard library notes](docs/stdlib.md#stdvulkan). `std.vulkan` selects its FFI library with ordinary platform
conditionals and a compile-time string constant: `vulkan` on Linux and
`vulkan-1` on Windows. The function declarations are shared; no platform-specific
launcher or new FFI syntax is required.

The native development environment must provide the external libraries. On
Windows, configure the SDK/CRT environment described in [toolchain setup](docs/toolchain.md)
and install the Vulkan SDK. `std.vulkan` declares
`build { on "windows" { library_path: $VULKAN_SDK/Lib } }`, so importing it
automatically supplies the link search path. No Vulkan-specific `LIB` or command
line option is needed. See [source build settings](docs/configuration.md).

Runtime validation layers are separate from linking. For a Scoop SDK install,
run its `install-vk-layers.ps1` script once to register the layers for your user,
or set `VK_ADD_LAYER_PATH` to `$env:VULKAN_SDK/Bin` in the launch environment.
Restart VS Code if it was opened before the SDK's environment variables existed.

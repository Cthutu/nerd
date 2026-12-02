# Open work

Confirmed compiler bugs take priority. Track reproductions and fixes in
[compiler issues](docs/compiler-issues.md). Current behaviour belongs in the
[learning guide](docs/learn/README.md), [specs](docs/spec/README.md) and subsystem docs;
completed plans remain in Git history.

## Confirmed compiler follow-ups

- Repair compound assignment through nested array indices and associated calls
  through `Self` inside generic impl functions. Minimal reproductions are in
  [compiler issues](docs/compiler-issues.md).

## Requested language compatibility

- Ensure every dynamic array `[..]T` can be passed to a parameter of type `[]T`.
  Requested by Matt on 2 December 2026; queued, not yet verified. Cover argument
  conversion with regression tests, including generic and empty-array cases.

## Active Standard-Library Work

### Kerberos and integration

- Design typed ports, FIFO links, graph/node ownership and serial dataflow from
  the [source inventory](docs/stdlib-source-inventory.md). Define cycle, mutation,
  ordering and stale-handle behaviour; do not assume graphs are DAGs. Module
  names and intentional improvements over upstream remain design decisions.
- Keep graph storage independent of workers. Add a Raptor execution adapter only
  after defining readiness, completion, errors and cancellation; compare its
  results with serial evaluation. Use our own work-stealing implementation,
  retaining Raptor API semantics, without an ASIO dependency.
- Deliver the Kerberos tutorial (two generators → sum → sink checking 0,2,…,18),
  covering ports, fan-out, ownership, errors and shutdown; add loader coverage
  after implementation. Existing [Raptor and Nexus tutorials](docs/tutorials/README.md)
  cover their implemented APIs.
- Add queue/graph pipelines and a bounded task/network-service example. Keep
  blocking I/O outside CPU workers; verify backpressure and coordinated shutdown.

### Desktop integration

- Extend `std.system` with file filters, multiple selection and window ownership
  when an application needs them; consider XDG portals for sandboxed Linux.
- Complete interactive Windows/Linux checks for selection, cancellation,
  overwrite confirmation, Unicode paths and desktop launches using the
  [system example](examples/system/system.n). Automated provider tests do not
  establish the visible desktop experience.

### Networking extensions

- Add IPv6 and DNS resolution, with explicit resolver ownership, errors and
  blocking behaviour. Extend Nexus URLs with names and bracketed IPv6 addresses.
- Define remaining shutdown/socket options, address reuse, descriptor inheritance
  and cancellation. Preserve [network contracts](docs/std-network-foundation.md)
  and [Nexus parity](docs/nexus-parity.md); further messaging patterns need design.

### Image and compression

- Add `Image.load(path, desired_channels = 0)` using `std.files`, with
  source-relative fixtures and missing/corrupt-file regressions.
- Replace placeholder viewer assets with representative, suitably licensed images.
- Consider progressive JPEG, 16-bit/interlaced PNG and additional formats only
  for concrete use cases. Keep the decoder Nerd-native, allocations explicit,
  CRC checks mandatory and unsupported variants rejected cleanly.
- Add raw deflate or gzip only when callers need them; the existing compression
  API provides zlib-wrapped deflate.

### Validation and delivery gates

- Complete the upstream component disposition matrix and supported reference-suite
  runs. Record unavailable checks; resolve reuse/attribution before copying code.
- Audit queue/task/thread coverage for publication, payload/context lifetimes,
  atomic/native layouts, allocator/TLS behaviour, exactly-once completion,
  contention, wake-ups, nested waits, partial startup and shutdown. Add focused
  regressions for gaps; stress passes do not prove memory-order correctness.
- Compare serial, one-worker and multi-worker performance using reproducible
  workloads that report task granularity and allocations. Keep compiler defaults
  at one job until the [adoption gates](docs/compiler-profiling.md#scheduler-adoption-policy) pass.
- Complete sustained resource-growth checks and remaining interactive/platform
  observations. Follow the [Windows handoff](tests/windows/HANDOFF.md);
  validate native Windows, Linux and WSL independently. macOS is a separate port.
- Check runnable tutorials/examples for results, ownership, errors and shutdown
  under LLVM/C and debug/release builds, including installation and editor support.
  Keep network/Nexus execution and long stress/benchmarks opt-in, with bounded
  deadlines, process cleanup, loopback and listener-assigned ports.

## Compiler and tooling

### Experimental Linux libc removal

Runtime-only Linux x86-64 executables now own entry/TLS/canaries, formatting,
kernel threads/futex synchronisation, socket/errno/PATH wrappers and maths.
LLVM/C debug/release acceptance runs inspect complete binaries for no interpreter,
DT_NEEDED or undefined symbols; no static libc is substituted.
Ordinary builds enforce the boundary without startup switches; only source FFI
requirements permit foreign CRT/TLS and libc linking. See [toolchain setup](docs/toolchain.md#experimental-linux-libc-removal).

- Validate native AArch64 separately, including its kernel-thread entry, TLS,
  guard, maths and existing standard-library ABI/layout limitations. Test
  alternative C SDKs/libcs rather than inferring portability from x86-64.
- Keep the fixed-address ET_EXEC relocation model explicit. Static PIE/ASLR for
  the executable needs owned relocation/IFUNC handling before enabling it;
  allocated relocation tables currently require hosted startup.
- Extend independent resource-exhaustion/fault injection and sustained resource
  accounting for raw clone/TLS/stack cleanup, futex joins and condition wakeups.
  Hosted preload tests are not evidence for native clone failure paths.
- Continue numerical hard-case/error-bound work beyond the random/edge libm
  differential oracle. Native maths is not claimed correctly rounded; full fenv,
  locale/wide/long-double/positional printf compatibility is not implemented.
- Preserve the explicit foreign/shared-library boundary: arbitrary external
  libraries may retain libc, and the compiler executable itself remains hosted.

### Other compiler work

- Fix Windows C representation of nested zero-sized arrays, preserving logical
  sizes, addresses, indexing and embedded/FFI layouts. The explicit `[2][0]Mob`
  reproduction and observed Clang ABI limitation are in
  [compiler issues](docs/compiler-issues.md#open-nested-zero-sized-array-representation-in-windows-c-output).

- Improve semantic editor operations and harden incomplete/broken-import analysis;
  reproduce crashes with incremental-edit transcripts. Keep VS Code and Neovim
  integrations aligned. See [LSP](docs/lsp.md) and [editor support](docs/editor-support.md).
- Extract shared formatter spacing/comment/layout policies with partial-source and
  idempotence coverage. Keep AST/CST classification and recovery aligned; parser
  unification needs a separate design.
- Add structured diagnostic expectations where retained command tests only assert
  failure. Preserve genuine CLI/process contracts and [feature coverage](docs/test-features.md).
  Further test consolidation or shared LLVM/C baselines must demonstrate fewer
  compiler/tool launches while retaining IR, ABI, platform and cleanup assertions.
- Continue [debugger follow-up](DEBUGGER.md#remaining-work).

## Deferred ideas

These require a concrete use case or a fresh design before implementation:

- Cross-target layouts, aggregate FFI ABI and calling-convention annotations.
- In-place AST compaction for constant folding.
- Floating-point precision, alignment and custom `Display` interpolation formats;
  integer base/width/zero-padding formats are implemented.
- Arithmetic/bitwise/assignment traits.
- Tree-sitter after the semantic LSP experience is established.
- Non-fail-fast source-test assertions and synthetic hard-limit diagnostic tests.
- Parametrised modules replacing general generics remain on hold.

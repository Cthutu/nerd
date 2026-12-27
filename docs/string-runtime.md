# String Runtime

This document describes the first interpolated-string runtime. Source-level
string rules belong in the manual; this note is for lowering and runtime
implementation details.

## Scope

The current implementation is intentionally simple:

- interpolated strings with only compile-time parts lower to string literals
- runtime interpolated strings are backed by the thread-local temporary string arena
- lowering is explicit in HIR and LLVM
- the C runtime uses a thread-local append-only arena-backed builder
- conversion support includes built-in values and `Display.show` for types that
  implement the canonical `core.Display` trait

This is a first runtime model, not the final VM-oriented design.

## HIR And LLVM Model

Interpolated strings lower through explicit HIR nodes in
[src/compiler/hir/hir.h](../src/compiler/hir/hir.h) and
[src/compiler/hir/gen.c](../src/compiler/hir/gen.c), then to
runtime helper calls in
[src/compiler/llvm/llvm.c](../src/compiler/llvm/llvm.c):

- `string.reset`
- `string.start`
- `string.append`
- `string.finish`

That keeps interpolation visible in the middle layer rather than hiding it
inside backend string concatenation code.

## Runtime Helpers

The current helpers live in [data/nrt.c](../data/nrt.c).

The runtime provides:

- the thread-local global string arena
- `nrt_string_builder_reset()`
- `nrt_string_builder_mark()`
- `nrt_string_builder_append_string(...)`
- `nrt_string_builder_append_integer(value, is_signed, format)` for checked
  integer base, width and zero-padding descriptors
- `nrt_string_builder_finish(...)`
- `nrt_to_string_<type>(...)` helpers for built-in primitive types
- `nrt_arena_pr(...)` and `nrt_arena_prn(...)` for placing finished strings in
  a selected arena

Integer `nrt_to_string_<type>` helpers use runtime-owned decimal conversion,
including unsigned arithmetic for the signed minimum. Each helper has its own
thread-local scratch buffer. Linux floating-point and variadic formatting uses
`data/nfmt.h`, not libc; other platforms retain `snprintf`/`vsnprintf`. Binary64
values become exact decimal integer coefficients before ties-to-even rounding,
including subnormals, signed zero and carry across exponent boundaries. The
builder copies borrowed results before scratch storage is reused.

Linux `VaList.format` is locale-independent (decimal point `.`), with integer
`d/i/u/o/x/X`, string `s`, byte `c`, pointer `p`, count `n`, float `f/F/e/E/g/G/a/A`
and literal `%` conversions. It supports the ordinary sign/space/alternate/
left/zero flags, numeric or `*` width/precision and scalar integer lengths
`hh/h/l/ll/z/t/j`. Formatting measures and renders copies, without consuming the
original cursor. Invalid/overflowing formats return an empty result; positional,
wide-character and long-double conversions are not supported. It uses nearest/
ties-to-even rounding rather than a foreign floating-point environment. The
maths/formatting differential oracles are hosted tests, not executable dependencies.

The runtime is compiled to an object file by the build system and embedded in
the compiler binary. During executable builds the backend writes that object
beside the temporary `.link.ll` file and links the generated object and runtime
with the platform LLVM linker. Runtime helpers
use pointer/scalar parameters for Nerd strings rather than passing or returning
string structs by value, so the same generated LLVM works with both MSVC-style
and Unix-style C ABIs.

## Lifetime Model

Runtime interpolation results are allocated from a thread-local temporary string
arena. They may be returned, assigned to variables, and passed through ordinary
`string` values. The storage remains valid until the temporary arena is reset.
Nested interpolations are supported: finishing an interpolated string copies the
result into the temporary arena and restores the builder cursor to the mark that
started that interpolation.

The `arena.pr` and `arena.prn` methods place a string into a selected arena and
return a view of it. `prn` includes a trailing newline in the returned string.
The compiler passes the receiving arena into interpolation lowering, so an
interpolated argument is finished directly into that arena rather than first
being allocated in `temp_arena`. This direct finish replaces the append call.
Ordinary strings are always copied, including views into the receiving arena.
`nrt_arena_string_from` returns a fixed-length view from a saved mark to the
current cursor without allocating. A mark beyond the cursor is a fatal error.

The `core.temp_arena.reset()` method resets this storage explicitly. Programs
with request or frame loops should call it at a clear boundary after temporary
strings from the previous iteration are no longer needed. Programs that never
reset the temporary arena keep these strings for the process lifetime.

Top-level interpolated bindings are allowed when all interpolation parts are
compile-time values. Top-level interpolations that need runtime string building
are still rejected.

## Semantic Rules

Inside interpolation braces, sema currently accepts:

- `string`
- `bool`
- integer types
- `f32`
- `f64`
- built-in aggregate values whose elements can be interpolated
- values whose type implements `core.Display`

Unsupported values, such as function-typed expressions, produce a dedicated
semantic error.

LLVM selects `Display.show` implementations from their resolved function type:
the implementation must take exactly the interpolated type and return `string`.
This remains valid when the implementation spells the substituted receiver as
the concrete target type instead of the trait's `Self` alias; backend lookup
must not depend on that source-level spelling.

Top-level runtime interpolated bindings still produce a dedicated error because
there is no runtime statement context in which to build them during module
initialisation.

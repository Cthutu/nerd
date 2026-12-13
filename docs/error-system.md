# Error System

The compiler error system is structured around `ErrorInfo`, not around ad hoc
printed strings.

The core interfaces are in
[src/compiler/error/error.h](../src/compiler/error/error.h),
[src/compiler/error/error.c](../src/compiler/error/error.c), and
[src/compiler/error/render.c](../src/compiler/error/render.c).

## Core Model

Each reported diagnostic is assembled as an `ErrorInfo` value containing:

- an `ErrorKind`
- the main message
- source file data
- a primary span
- references
- notes
- help messages

Subsystem-specific helpers such as `error_0300_unknown_symbol(...)` construct
that structured payload for one diagnostic category.

Unknown-symbol and unknown-type diagnostics add a help message for each directly
used module containing a matching private declaration. The message names the
module and asks whether the declaration should be marked `pub`. Unknown-type
suggestions only consider type declarations. These hints do not change
visibility or search modules that have not been used.

All public error helpers return `bool` so callers can write:

```c
return error_0300_unknown_symbol(...);
```

## Failure Policy

### Interpolation delimiters

An unfinished interpolation expression is diagnosed at its opening `{`, rather
than at a later source string accidentally consumed after a missing `}`. The
lexer includes an unmatched `(` or `[` reference when available and suggests
the corresponding closer before `}`. A possible outer closing quote is a
secondary reference; end-of-source cases include an explanatory note.

Quoted operands, nested interpolations, match bodies and multiline strings
remain legal inside interpolation. A genuinely unterminated nested string
retains the string-literal diagnostic. `tests/errors/interpolation-delimiters.e`
checks the source spans and help, while the matching language fixture checks
valid nested delimiters in both backends.

### Classification

Every failure point while compiling user language source must be one of two
things:

- a categorised compiler diagnostic, when the source program is invalid or uses
  unsupported language features
- an ICE, when an internal compiler invariant is violated and the compiler
  itself is buggy

Use diagnostics for anything a user can reasonably fix in their source. Use
`error_ice(...)` only for states that should be impossible after earlier
compiler phases have done their job.

Failures outside the source program are runtime errors. Use
`error_runtime(...)` for OS, filesystem, shell, and toolchain failures such as
being unable to write generated files or compile the generated LLVM IR. These
are not language diagnostics, and they are not ICEs unless they expose a
compiler invariant violation.

HIR generation and LLVM generation should not invent user-facing language
errors. If those phases see an invalid AST, invalid HIR operation, invalid HIR
value, or unsupported internal type state, report an ICE. Earlier phases are
responsible for rejecting invalid source programs.

`help` and `note` messages have different roles:

- `help` is contextual fix guidance. It should point at what the user can change
  for this specific diagnostic.
- `note` is static explanatory context. It should explain a rule, limitation, or
  background fact that is not tailored to one specific fix.

## Diagnostic Shape Policy

The project treats diagnostic helpers as broad compiler-error categories, not as
one-off leaf cases.

That has a few consequences:

- the rendered main message carries the concrete details for the current source
  case
- notes explain why the diagnostic applies
- help messages explain what the user can do next

For example, a parser diagnostic helper should describe a general parser failure
class such as:

- missing value
- missing operator
- expected token
- unexpected operator

It should not name one tiny syntax corner-case in the function/API itself. The
current source-specific wording belongs in the rendered message, note, and help
text instead.

### Main Message

The primary diagnostic message should be:

- category-stable
- concrete about the current source case
- templated with specific values

Examples:

- `Expected \`]` but found \`)``
- `Unexpected \`<\` after \`..\``

The helper stays broad; the rendered message stays precise.

### Notes And Help

Keep the distinction strict:

- `note`
  - extra explanatory context
  - language rule or parser/semantic fact
  - why the compiler rejected the construct

- `help`
  - actionable fix guidance
  - what the user can change in the source
  - likely next step

Good example:

- error: `Unexpected \`<\` after \`..\``
- note: `Exclusive end ranges and slices use \`..\`; inclusive end forms use \`..=\``
- help: `Remove the \`<\` and keep \`..\` for an exclusive end range or slice`

### Primary Spans

Parser diagnostics should prefer the earliest token where the parser can tell
which source rule was broken. A later token may be where parsing finally fails,
but the primary span should move back to the syntactic fork when the parser has
a reliable recovery clue. For example, a binding value shaped like
`name :: (...) { ... }`, `name :: symbol (...) { ... }`, or
`name := (...) { ... }` is diagnosed at the apparent function introducer,
because function values after binding operators must start with `fn`.

## Render Modes

The same `ErrorInfo` can be rendered in three modes:

- `ERROR_RENDER_NORMAL`
  Human-facing terminal diagnostics with snippets and coloured markers.
- `ERROR_RENDER_TEST`
  Stable JSON used by `tests/errors/*.e`.
- `ERROR_RENDER_DIAGNOSTICS`
  JSON diagnostics consumed by the LSP path.

Normal terminal output uses bold cyan for every `note:` prefix and for `help:`
prefixes. A definition attached to an error (`ErrorDefinition`, added with
`error_add_type_definition` or `error_add_definition`) renders as its own
`note:` followed by a second code snippet with its own `-->` location, which
may be in another source file. The definition's name is marked with `~`, and
every line of its `extent` is shown, so a multi-line function signature appears
in full (very long extents keep their first and last lines around a divider):

```text
note: `create_window` is defined here
 --> src/main.n:7:5
  |
7 |     create_window (width  : i32,
  |     ~~~~~~~~~~~~~
8 |                    height : i32)
  |
```

Structured JSON and LSP diagnostics report each definition as a secondary
reference or related location with its own file, line and column.

This is the key architectural choice: the structured error is the source of
truth, and each consumer gets a different projection of it.
Diagnostics for expanded folder modules carry source-fragment information so
terminal and LSP renderers can report the original part file and line rather
than the synthetic concatenated module source.

## Coverage Policy

Every reachable public language diagnostic should have structured coverage under
`tests/errors/*.e`. Add separate tests for reused categories when the source
span, related references, notes, or help text differ in a meaningful way.

Some diagnostics describe hard implementation limits rather than ordinary source
mistakes. Those should still remain categorised and structured, but they do not
need source-file tests that require enormous inputs or fragile machine-resource
setup. Cover those through a synthetic diagnostic harness when one exists.

The current deferred hard-limit categories are:

- `0102`
- `0105`
- `0200`

## Global Error State

The current implementation uses a small global error subsystem to manage:

- the active render mode
- whether output should be emitted immediately
- an arena for building error messages
- the last rendered output string

The last-rendered buffer is especially important for tests and LSP. The LSP
path temporarily switches the system into diagnostics mode, runs analysis, then
parses the rendered JSON diagnostics back into LSP responses.

## Normal Rendering

Normal rendering builds compiler-style diagnostics with:

- `error: message`
- file, line, and column
- a source snippet
- primary `^` markers
- secondary `~` markers
- optional note and help blocks

Source locations come from lexer offset helpers, not stored spans inside AST
nodes.

## Adding Or Reusing An Error Category

The usual pattern is:

1. first check whether an existing broad diagnostic category already fits
2. if an existing category fits, reuse it and pass source-specific message,
   note, and help context
3. only add a new helper in
   [error.h](../src/compiler/error/error.h) when the category is
   broad enough to reuse across source cases
4. implement the helper in the relevant phase-specific file
5. attach the right primary and secondary references
6. add contextual help text for likely fixes
7. add notes for static rule explanations when useful
8. add or update `tests/errors/*.e`
9. verify the LSP diagnostics rendering still makes sense

New feature work is not complete until the error path is covered as well.

Generic operators missing a trait constraint use the semantic type-error family.
The primary span is the operator, and help names the required `where T: Eq`
(or `Order`) clause on the generic function or impl. This distinguishes an
absent generic contract from a concrete operand type mismatch.

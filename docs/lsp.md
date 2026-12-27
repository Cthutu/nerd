# LSP System

The language server lives in `src/lsp` and is intentionally thin over the
compiler front end.

The key files are:

- [src/lsp/lsp.h](../src/lsp/lsp.h)
- [src/lsp/lsp.c](../src/lsp/lsp.c)
- [src/lsp/document.c](../src/lsp/document.c)
- [src/lsp/hover.c](../src/lsp/hover.c)
- [src/lsp/completion.c](../src/lsp/completion.c)
- [src/lsp/signature.c](../src/lsp/signature.c)
- [src/lsp/semantic_tokens.c](../src/lsp/semantic_tokens.c)
- [src/lsp/code_action.c](../src/lsp/code_action.c)
- [src/lsp/rename.c](../src/lsp/rename.c)

## Core Design

Each open document stores:

- an arena for document-owned allocations
- the current editor buffer text
- a stable copy of the document URI/source path for module resolution
- `FrontEndState`
- `Cst`
- flags telling whether semantic analysis and CST parsing succeeded

This means LSP features do not maintain a separate semantic model. They reuse
the compiler front end directly.

## Document Lifecycle

`didOpen` and `didChange` both:

1. update the internal document contents
2. re-run front-end analysis
3. attempt CST parsing
4. publish diagnostics
5. re-run analysis for the other open documents

The server advertises incremental document sync and applies LSP range edits to
the stored buffer. Analysis is still whole-document: each accepted edit reruns
the existing front end until a real incremental lexer/parser/sema design lands.
When analysis loads an imported module, the LSP first checks whether that module
is already open in the editor and uses the open buffer text before falling back
to the file on disk. This keeps diagnostics and quick fixes responsive when one
open module starts exporting a type that another open module already imports.

If an edit fails to parse, the last syntax tree retains its own source snapshot.
Hover and definition can reuse tokens in the unchanged prefix, but not a symbol
from an older line at the same cursor position. For an unfinished call in an
interpolation, hover can try a closing parenthesis before the closing brace
without changing the buffer or its diagnostics.

`didClose` clears the stored document and publishes an empty diagnostic set.

Incremental edit positions use UTF-16 code units and are converted to UTF-8 byte
offsets in the stored document. Columns beyond a line clamp at that line's end.
`python build/test_lsp_unicode_sync.py` checks smart quotes, multibyte characters,
surrogate pairs, CRLF, and multiple edits in one notification.

## Diagnostics Flow

The diagnostics path is tightly coupled to the compiler error system:

1. LSP switches the error system to `ERROR_RENDER_DIAGNOSTICS`
2. front-end analysis runs with output emission disabled
3. if analysis fails, the last rendered diagnostics JSON is parsed
4. the parsed array is grouped by physical source URI
5. each group is sent as its own `textDocument/publishDiagnostics`

That reuse keeps compiler diagnostics and LSP diagnostics aligned.
When folder modules are expanded from `mod.n` plus part files, diagnostics are
mapped back to the physical part file before LSP ranges are emitted.
Imported module diagnostics are also published under the imported file's URI,
not the URI of whichever open document triggered analysis. The active document
is cleared separately so VS Code's Problems list and next-error navigation do
not show the same imported error under several files.

## Hover And Navigation

The current hover and definition implementation is mostly token-driven:

- map the request position to a lexer token
- map that token to an AST node when needed
- map that node to semantic declaration or type data

Hover uses semantic tables for:

- declaration kind
- inferred type text
- function signature text
- constant integer values when they can be evaluated

When the edited document cannot provide semantic data for an imported
unqualified symbol, hover resolves the parsed `use` module and analyses that
module independently. This keeps hover available for public functions and types
from healthy imported modules such as the standard library while the active file
is incomplete or has later errors.

Errors during early contextual inference preserve known bindings and types.
For example, `window := {}; system.apply(^window)` retains the inferred `Frame`
type despite the missing-fields diagnostic, so variable hovers and `Fill missing
plex fields` remain available. Method hover can also use a known receiver type
when analysis stopped before resolving that particular call; ambiguous matches
are not guessed.
Enum payload-field hover uses the same enum-expression type recovery as branch
generation. Fields such as `KeyPress { scan_code: _ }` retain their declared types
even when an earlier error prevents analysis from reaching the `on` statement.

For field access hover and definition, the server uses the bound local's type
if an unresolved call prevents its arguments from being typed. This works for
imported records even inside string interpolation. It falls back to AST type
annotations when semantic analysis stops before attaching receiver type data.
This keeps `param.field` useful while code is mid-edit, including cases where
the field access itself is part of the current diagnostic.

Definition jumps resolve through semantic declaration indices and then convert
the binding token span back into an LSP range.
For fields in folder modules, both the URI and range refer to the physical
part file containing the field, not the combined source under `mod.n`.
Go to Definition on the prefix `^` in `Handle :: ^Handle_T` or a pointer
annotation follows the named operand, just like selecting `Handle_T` itself.
When semantic binding data is not available, definition falls back to the parsed
source and can still resolve unqualified public declarations imported through
`use`, including standard-library declarations, by reading the imported module's
AST.

Definition on a module path in `use` opens the resolved module source file
(`mod.n` for a folder module). This also works when an earlier import fails:
navigation resolves the path without requiring the target module to have been
loaded or analysed. Any component of the module path selects the same file.
The `use` keyword, path separators and the end of the path are navigable too,
including module aliases and grouped imports. Grouped paths stop at the current
entry instead of including the following import or statement.

Rename supports same-document semantic renames for locals and syntax-fallback
renames. For top-level declarations, it resolves the declaration origin to a
module path plus exported name, then returns workspace edits for matching
references in currently loaded modules and open documents. Imported declarations
therefore rename both the use sites in the importing file and the declaration
and internal references in the imported module. When semantic analysis fails but
the AST is still available, rename falls back to same-file binding/reference
tokens with the same symbol so simple renames keep working while code is
mid-edit. If imported-module analysis fails before the front end preserves a
root AST, rename lexes and parses just the open buffer for that same syntax
fallback.

Plex and union fields and enum variants support prepare-rename, rename and
references. Member identity follows the owning declaration through annotations,
constructors, imported types and generic applications, rather than matching
spelling or a canonical record layout. This keeps equally named fields in other
types separate, even when their layouts are identical. Literal fields, updates
and patterns participate in the rename. Renaming a shorthand field writes an
explicit label such as `label: name`, preserving its local value or binding.
Renames that collide with another member of the same owner are rejected.

References use the same target-resolution path as rename. The handler honours
`includeDeclaration` for locals, local top-level declarations, and imported
top-level declarations, and it returns cross-module locations for loaded
modules. This is still analysis-driven rather than a persistent workspace index,
so unopened files that are not imported by any open document are outside the
search set.

## Completion And Signature Help

Completion is semantic where possible:

- normal positions offer language keywords plus visible declarations, locals,
  and parameters
- `value.` offers fields for plexes/unions, built-in fields for strings,
  slices, and dynamic arrays, and inherent methods for matching receiver types
  from semantic analysis. When later parse or semantic errors make full
  analysis unavailable, completion falls back to AST and light source-text
  recovery for declarations, function parameters, and `for item in collection`
  binders that appear before the error, including loop expressions used as
  `return for ...`. For a parameter whose type came from an unqualified `use`,
  the fallback reads the imported module source so `param.` can still complete
  public plex fields from standard modules while the edited file is incomplete.
  Member completion also recognises the receiver after a control-flow keyword,
  so an incomplete condition such as `for system.` completes `system` rather
  than treating `for system` as the receiver expression.
- `module_binding.` offers public exports for `module_binding :: use ...`
  imports, including while the edited document or imported module has parse or
  semantic errors. Folder-module fallback includes public declarations from
  sibling module-part files, while still skipping part files that `mod.n`
  explicitly imports as child modules. This fallback relies on the stored
  document URI remaining valid across requests, because relative module imports
  are resolved from the active document path.
- `payload.` inside an `on` branch can complete fields for an enum payload
  binder such as `Variant(payload) => { payload. }` even while the member
  access is syntactically incomplete. Imported enum payloads such as
  `event : module.Event` use the same module-part fallback as module completion
  so payload fields remain available from public plex types in imported files.
  The fallback repairs only the transient completion analysis buffer; it does
  not mutate the open document.
- nested `on` payload patterns use their own expected type for completion. For
  example, `KeyPress { scan_code: E }` offers `FrameScanCode` variants matching
  `E`, rather than variants of the outer `FrameEvent` scrutinee.
- plex declaration bodies suppress completion while a field name is being
  entered. Once whitespace separates the field name from its type, completion
  offers type declarations only.
- Parsed statement blocks such as `for item in items {` retain ordinary
  symbol completion, including imported functions. The name before the brace
  does not make the block a plex literal.
- `use ...` offers module path segments from the active module search roots

The dynamic-array member list is shared conceptually with semantic analysis and
should include the built-in fields `data`, `count`, `capacity`, plus methods
`append`, `clear`, `delete`, `extend`, `extend_undefined`, `free`, `pop`,
`push`, `reserve_extra`, `reserve_to`, `resize_to`, `resize_undefined_to`, and
`swap_delete`.

Collection member completion should include `bytes` for fixed arrays, slices,
and strings. Dynamic arrays should not offer `bytes`.

Completion results are filtered by the server using the exact typed prefix.
Matching is case-sensitive, matching Nerd symbol resolution.
The VS Code client marks Nerd completion lists as incomplete so the editor
re-queries the server as the user continues typing; this prevents VS Code's
cached, case-insensitive client filtering from showing stale mismatched items.

Signature help is triggered by `(` and `,`. It resolves the callable name through
the semantic declaration table, reports the active argument, includes default
parameter expressions, and reminds the editor user of named-argument syntax.
Compiler-provided dynamic-array methods, arena methods, atomic methods, and the
`arena(...)` constructor use a shared callable metadata table for hover text and
signature help. Their signatures show only arguments supplied at the call site,
so an inherent method's implicit `self` parameter is not exposed. Generic arena
calls such as `scratch.alloc_array[u8](` retain signature help after the explicit
type argument.
User-defined instance methods also hide the implicit receiver and use their
source method name, including imported methods and calls with unfinished or
unresolved argument text. The active parameter counts explicit arguments.
Type-qualified calls which supply a receiver explicitly keep that parameter.
When the active document cannot provide semantic facts, signature help uses the
parsed `use` list to resolve imported modules and analyses those modules
independently. This keeps argument help available for public standard-library
functions, including multi-line signatures such as `term_fb_box`, while the
edited call is incomplete.

## Semantic Tokens

Semantic tokens are produced from lexer tokens and enriched with AST and semantic
tables where possible. The server advertises the standard `unnecessary` token
modifier and applies it to module path symbols in `use` statements when that
import does not contribute a declaration or local binding referenced by the
current file. Editors such as VS Code usually render that modifier as dimmed
text. The diagnostics path also publishes a hint diagnostic with
`DiagnosticTag.Unnecessary` for the same range, because clients generally use
that tag for faded unused code even when a theme ignores semantic-token
modifiers.

Anonymous plex and union fields participate in member completion, hover and
go-to-definition, including through imported record types. Hover comments and
locations come from the nested field declaration. A later incomplete expression
such as `hash.` can still use the complete type declaration's CST for promoted
member completion.

## Code Actions

The server offers a quick fix for incomplete plex literals. When a literal is
missing fields, `Fill missing plex fields` inserts the remaining fields with
the same default values that `...` would use, such as `0`, `no`, `""`, and
`nil`, with field colons aligned to the plex field group. Empty literals insert
a newline after the opening brace and put the first generated field on that new
line, without an extra blank row. The action first uses semantic type information and then falls
back to the AST for local plex aliases, or imported module ASTs, so it remains
available for contextual literals such as `value: ImportedType = {}` while the
missing-field diagnostic is present and while the cursor is on either the
literal target or the literal body.

For an `on` scrutinee with an enum type, `Add missing enum variants` inserts
branches for uncovered variants and payload shapes. The action is available
with the cursor anywhere from the `on` keyword through the closing brace,
including on an imported method call such as `on system.poll(^frame) { ... }`.
For a concrete method, the action can use the known enum return type even when
the call has an argument-count error. If an earlier diagnostic prevents analysis
from reaching the call, it resolves the method from the receiver's retained type,
using the same matching as hover and completion. Existing branches are still
excluded while the earlier error is present.

`Stub missing trait members` inserts method stubs into the selected `impl`.
It reads signatures from the trait's defining module, including implicitly
imported core traits such as `Display`. The action remains available when a
missing-member error prevents retention of semantic declaration/type facts:
local syntax and public traits from loaded unqualified imports provide the
fallback. Module aliases alone do not expose bare trait names; ambiguous
fallback matches are declined. Existing members are compared by name across
module lexers so they are not generated again.

For unused locals, the server offers both a rename quick fix that toggles the
leading underscore convention and a removal quick fix for simple local
declaration lines. For mistaken function definitions written as `name : fn`,
the server offers `Change ':' to '::'` even when the syntax error prevents full
semantic analysis.

The server also offers import quick fixes for unresolved symbols. It searches
loaded modules, sibling modules beside the active/root document, roots from
the selected library roots (`NERD_LIB_PATH` when defined, otherwise the
compiler-adjacent `mods` tree) for public exports with the
missing name, then inserts `use module.path` either at the top of the file or
after the first leading group of `use` statements. Existing imports are filtered
out before actions are returned, so a stale unresolved-symbol diagnostic cannot
offer a duplicate `use`. Declarations found in an implicit sibling part of a
folder module are attributed to the folder module path, so a declaration in
`std/frame/frame.n` produces `use std.frame`, not `use std.frame.frame`.

## CST Usage

The CST is used where token-accurate source structure matters more than semantic
meaning. In the current LSP implementation that mainly affects document-symbol
style features and keeps formatting/editor tooling separate from semantic data.

## Practical Rule

If a new language feature adds compiler-visible names or types, update the LSP
horizontally:

- diagnostics
- hover text
- definition behaviour
- semantic tokens or document symbols where relevant

The LSP should not drift behind the compiler for implemented language features.
## Compound Functions

Compound declarations are presented as function symbols. Hover and signature
help expose the flattened callable signature set without exposing private
implementation names through an imported public compound. Once a call or
function-value use resolves, definition navigation follows the selected
concrete member and semantic highlighting remains function-like.

## Position encoding

The server uses the LSP default UTF-16 encoding. Incoming positions (including
incremental changes) and outgoing ranges, diagnostics and semantic-token
columns/lengths count UTF-16 code units. Non-BMP scalars occupy two units; UTF-8
byte lengths and terminal display widths do not determine protocol columns.
Compiler lexer spans and ordinary CLI diagnostic columns retain byte offsets.

The JSON transport combines escaped UTF-16 surrogate pairs into one UTF-8 scalar
before source analysis; escaped and literal non-BMP text therefore share positions.
Unpaired JSON surrogates are rejected rather than stored as invalid UTF-8.

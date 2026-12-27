# Format Rules

This document records the current formatter rules for Nerd source files.

The formatter should be deterministic and idempotent.

## General Rules

- Formatting already-formatted source should reproduce the same bytes.
- Formatted output should end with one trailing newline.
- Runs of blank lines should collapse to a single empty line.
- Existing indentation should be preserved unless a specific rule changes it.
- An accidental C-style `;` after a block statement is removed without sending
  the surrounding block through the token-stream fallback formatter.

## Comment Rules

- Source comments must never be removed. If a structured formatting path cannot
  account for every comment in its input, the formatter falls back to the
  comment-preserving token stream for that code block.
- A comment with text formats as `-- ` followed by exactly one space.
- An empty comment line formats as `--`.
- Consecutive comment-only lines are treated as comment paragraphs.
- Empty comment lines separate comment paragraphs.
- Comment paragraphs are reflowed to a width of 80 characters.
- Reflow keeps the current indentation of the comment block.
- A comment line that starts with `--|` is preserved by the formatter. Use this
  for examples, diagrams, or text where line breaks and spacing are meaningful.
- End-of-line comments stay attached to the formatted line they followed.
- Consecutive end-of-line comments on plex fields, union fields, enum variants,
  and multiline plex literal fields align their `--` marker.
- Enum variants with explicit `= <value>` discriminants align the `=` marker
  within the same enum variant group, even when variants without explicit values
  appear between them.
- Enum variant alignment groups are split only by empty rows.
- Long plex field, union field, enum variant, and multiline plex literal
  end-of-line comments wrap onto following comment lines with the `--` marker
  aligned and continuation text indented.
- Existing wrapped plex field, union field, enum variant, and multiline plex
  literal end-of-line comments are reattached before wrapping so repeated
  formatting preserves continuation text.
- Comment-only lines inside code constructs remain standalone.
- Comments between, after or before the closing brace of value-pattern `on`
  arms stay in place in the structured layout, keeping surrounding alignment.
  An `on` expression with inner comments is never collapsed onto one line.
- Empty rows between enum variant groups, plex or union field groups, and
  multiline plex literal field groups are preserved, with repeated empty rows
  collapsed to a single empty row.

## Code Layout Rules

- Source-test names remain a single string token, even beyond the normal wrap
  width. String continuation syntax is not valid for declaration names; strings
  inside the test body follow the normal wrapping rules. This also applies to
  token fallback formatting when a declaration uses syntax outside the CST.

- Core syntax spacing is normalised rather than preserving arbitrary user spacing.
- Binding and function tokens such as `::`, `:`, `=`, and `=>` use normalised spacing.
- Binary operators use surrounding spaces.
- Wrapped plain strings split at spaces where possible and otherwise at UTF-8
  character boundaries. A complete character may exceed the remaining byte
  width; formatting never inserts quotes inside its encoded bytes.
- Wrapped plain-string continuations escape literal braces: `+"..."` uses
  interpolation syntax, so wrapping must not turn JSON or other brace text into
  expressions. Formatting preserves the string value and remains idempotent.
- Byte strings retain `\xNN` escapes for invalid UTF-8 bytes, including
  overlong sequences, surrogates and truncated scalars. Valid Unicode stays
  readable. This applies to ordinary/C strings, triple strings and interpolated
  text in both CST and token fallback formatting.
- String continuation fragments that start on separate source lines remain on
  separate lines, indented one level beyond the first string. This preserves
  intentional row and diagram boundaries while same-line fragments may still
  be folded together.
- Long single-branch boolean `on condition => action` statements whose
  condition is a `&&` or `||` chain wrap each chained condition term onto a
  continuation line.
- A `while !condition {` header stays on one line, with one space before the
  prefix `!` and no space between `!` and its boolean operand.
- Consecutive public variable declarations participate in the same name, type,
  and value-column alignment as non-public declarations.
- Multiline value-pattern `on` branches are separated by blank lines, matching
  the layout used when the LSP inserts missing enum variants. Consecutive
  single-line branches remain grouped, with a blank line separating the group
  from adjacent multiline branches. A branch counts as multiline when it wraps
  at its emitted column, even if its source is on one line, so a second pass
  produces the same layout.
- Explicit grouping parentheses are preserved.
- Anonymous plex/union members retain their bare `plex` or `union` form, with
  nested bodies indented recursively. Comments inside a child record are emitted
  once; named nested record fields keep their field name.
- Array types mistakenly used as inferred initialisers, such as
  `digest := [20]u8`, remain together while editing. Formatting does not split
  the element type into a separate statement or change the compiler's
  type-as-initialiser diagnostic. A newline after an array literal still marks
  a separate statement.
- When a multiline plex literal is the final call argument, the call's closing
  parenthesis remains attached to the literal's closing brace as `})`.
- A multiline plex literal or `with` update collapses to one line when its
  formatted fields fit within 80 columns, including the declaration or call
  prefix. Comments, blank lines between field groups and multiline field values
  keep the literal multiline. Compact literals in arrays retain row alignment,
  including rows that were multiline in the input.
- Vertical spacing remains conservative apart from collapsing repeated blank lines.

## Alignment Rules

- Consecutive one-line local variable declarations in the same source paragraph
  align their symbol, type, and `=` columns. In mixed groups, inferred
  variables leave the type column empty (`a :     = 1` beside `b : i32 = 2`).
  Groups without explicit types retain compact `:=` spacing.
- Consecutive one-line local constant bindings in the same source paragraph
  align their symbol, optional type, and second `:` columns.
- Renamed entries inside an `ffi "lib" { ... }` block align their `::` marker
  within the same FFI block group, including any `pub ` prefix.
- Multiline plex literals, including literals whose type target is qualified
  through a module, align field `:` markers and values only within consecutive
  single-line field runs. Multiline fields use compact `field: value` spacing.
  Trailing comments still align within the same field group.
- A source paragraph that mixes local constant bindings and local variable
  declarations is formatted as separate sub-paragraphs, split by a blank line.
- Alignment does not cross blank lines.
- Single-line paragraphs use the normal compact spacing unless the declaration
  form needs explicit type spacing.
- If an aligned right-hand value does not fit within the formatter width, the
  operator stays on the declaration line and the value moves to the next line,
  indented by one extra level.

## Current Scope

The current formatter is intentionally narrow:

- preserve source structure where possible
- reflow comment-only paragraphs
- produce stable `.format` snapshots for formatter tests

The formatter implementation lives in
[src/compiler/format/format.c](../../src/compiler/format/format.c)
and uses the CST when structure-sensitive formatting is required.
## Compound Functions

The formatter writes `fn {` and `}` on their own declaration lines and places
each member on one indented line. Qualified names and comments remain attached
to their member.


Inline `on` return branches retain comparison expressions when followed by
another statement-form `on`. CST comparison-pattern lookahead stops at that
statement boundary, so collapsing a single-return block remains safe and
idempotent rather than moving the comparison outside its return branch.
Source-test names remain a single string token in both structured and fallback
formatting. String layout preserves a missing final newline, empty literals at
wrap boundaries and UTF-8 character boundaries. Extraction binders are retained
when formatting return guards, and slice assignments use the structured CST path.

Fallback token formatting tracks the brace depth of every nested interpolated
string. Only literal text chunks are emitted without quotes; quoted string
values inside interpolation expressions retain their delimiters, including
inside nested interpolations and after returning to the outer text.

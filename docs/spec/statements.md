# Statements

Statement parsing lives in `ast_parse_block_statement` in
`src/compiler/ast/parse.c`. Semantic checks for assignments, loop control,
definite assignment, and unused locals are in `src/compiler/sema/sema.c`.

## Block Statements

```bnf
statement ::= pragma
            | ffi-declaration
            | use-declaration
            | 'defer' statement
            | 'undo' statement
            | assert-statement
            | 'break' [ label ] [ expression ]
            | 'break' [ label ] 'on' expression '=>' expression
            | 'again' [ label ]
            | 'return' [ expression ]
            | destructure-statement
            | block
            | for-statement
            | binding
            | variable
            | expression
```

Statements do not require semicolons. Statement boundaries are inferred from the
token stream and enclosing parser context. Newlines are not general separators,
but they can act as boundary hints where an expression would otherwise consume
the start of the next statement or `on` branch.

## Bindings And Variables

```bnf
binding  ::= IDENT '::' bind-value
           | IDENT ':' type ':' bind-value

variable ::= IDENT ':=' expression
           | IDENT ':' type [ '=' expression-or-undefined ]
```

Bindings introduce constants, functions, FFI functions, module references, or
type aliases. A type bound inside a function is visible only in its scope:
same-named local types in different functions are distinct, including where a
typed plex literal names them. A local type can be qualified like a top-level
type, as in `Kind.Right`, `Kind.Circle { r: 1 }` or `Kind.size`. Variables introduce mutable storage. A local typed variable
without an initializer calls the canonical `core.Default` implementation for
its type when a concrete implementation exists; otherwise it is
zero-initialised.

Assignment to by-value storage rooted in a constant binding is rejected,
including nested plex or union fields and fixed-array elements. This applies
to local, top-level, and imported constant bindings. Target validation follows
field and index projections to the root binding, stopping at pointer
dereferences and indexing through pointers, slices, or dynamic arrays. A
constant pointer or view does not make the storage it refers to immutable.

The same root check applies to range writes such as `array[..] = value`.
An explicit slice assignment fills or copies its elements; assigning to a
slice variable itself still replaces the view. See
[range assignment semantics](expressions.md).

`undefined` is only valid where the parser builds an explicitly typed variable
initializer. It opts out of both `Default` and zero-initialisation. Semantic
definite-assignment checks require it to be assigned before read.

## Unused And Discard Names

Function-local runtime values are expected to be read. This applies to local
variables, parameters, local bindings, and pattern binders.
Method receivers follow the same rule: an unused `self` must be named `_self`
(or `_`). Trait requirements have no body and do not receive unused-parameter
diagnostics.

Names beginning with `_` mark a local as deliberately unused:

```nerd
helper :: fn (_unused: i32) -> i32 {
    _scratch := 10
    return 7
}
```

The bare name `_` is the discard binding. It can be used more than once in the
same scope and is lowered as a fresh internal discard name each time:

```nerd
_ := compute()
_ := compute_again()
```

Assignments do not count as reads. Reading a leading-underscore local is an
error; rename it without the leading `_` before using it as an ordinary value.

## Return Statements

`return` exits the enclosing function. `return expression` is valid only when
the enclosing block-bodied function has an explicit `-> Type`, except that an
unannotated block-bodied `main` may infer an integer process status for
entry-point compatibility. Other block-bodied functions without `-> Type`
return `void`, and a value-bearing `return` is rejected.

An explicit `-> void` also permits fallthrough to the end of the body and bare
`return` for early exits. It does not require a value-returning statement.

Executable entry points may be either `main :: fn ()` or
`main :: fn (args: []string)`. In the argument form, `args[0]` is the
operating-system executable path and additional user arguments start at
`args[1]`.

Executable `main` return types also include `?void`, `?i32`, `void\E`, and
`i32\E`. Optional absence exits with status 1 silently; presence exits with
0 for `void` or with the `i32` payload. Result success follows the same payload
rules. Result failure writes `Error: <displayed E>\n` to stderr and exits with
status 1. Built-in displayable types use their normal interpolation formatting;
other error types must implement core `Display`. The requirement is checked
regardless of which return branch executes. Display happens once after function
cleanup and before runtime shutdown. Supported terminals use red text, reset
before the newline; redirection, nonempty `NO_COLOR`, or `TERM=dumb` produces
plain text. Success never invokes error display, including a successful status 1.


## Destructuring

Destructuring statements support constant binding, mutable binding, typed
binding, and assignment:

```nerd
(x, y) :: pair
(x, y) := pair
(x, y): Pair = pair
(x, y) = pair
{ name, age } := person
```

Tuple and plex destructuring shape is checked against the source expression
type. `_` ignores a value. Patterns may nest tuple and named plex fields. The
source is evaluated once. All selected values are read before destinations are
written. Selected box values transfer ownership and clear the corresponding
source slots; overwritten box destinations are released. Unselected fields of
existing aggregates retain ownership, and general aggregate-field cleanup remains
explicit. Repeated field selection is rejected to prevent duplicate ownership.

## Assignment Targets

Assignment and compound assignment require mutable storage. Valid targets
include mutable locals, mutable module variables, fields or elements reached
through mutable storage, indexes into slices and dynamic arrays, and explicit
pointer dereferences. Numeric tuple fields follow the same root-storage rules,
including nested fields and compound assignment; by-value parameters and immutable
bindings remain immutable.

Function parameters are immutable bindings. Assigning to a parameter name is
rejected, and assigning to fields or fixed-array elements stored directly inside
a by-value parameter is also rejected. Passing a pointer parameter is the normal
way to mutate caller-owned state:

```nerd
move :: fn (state: ^State) {
    state.player_loc = 1  -- writes through the pointer
}
```

The parameter binding itself remains immutable, so assigning a new pointer value
to `state` is still rejected.

## Defer, Undo And Assert

`defer` stores a statement to run when leaving the current scope. Deferred
statements still undergo the same semantic validity checks as if they appeared
normally.

`undo` registers failure-only cleanup in the current lexical scope. Like
`defer`, it accepts one statement or a block, and may follow a preceding
statement on the same line or a new line. Registration happens only when
execution reaches the statement: `acquire()? undo release()` does not register
`release()` if `acquire()` fails.

A return carrying absence or a result error runs active undo actions. This
includes explicit returns and failure propagation through `?`. Ordinary defers
run on every exit. Actions that run are executed together in reverse
registration order. Undo actions are discarded on normal scope exit, success
returns, `break`, and `again`; an undo in an already completed inner scope does
not run for a later failure outside that scope. Cleanup reads the latest local
values, after the return value has been evaluated.

`undo` requires an enclosing optional- or result-returning function. Its action
cannot return, propagate failure, register another undo, or break/continue a
loop outside the cleanup action. Undo cannot be registered from another cleanup
action. Process termination and panics do not constitute failure returns.

```bnf
assert-statement ::= 'assert' expression [ ',' expression ]
```

The first expression is the assertion condition and must type as `bool`. The
optional expression after the comma is the assertion message and must type as
`string`.

```nerd
assert count > 0
assert count > 0, "count must be positive"
assert count > 0, $"count was {count}"
```

An assertion statement has type `void`. If the condition is false at runtime,
the runtime assertion path reports the source location and message. When no
message is supplied, the compiler uses the default assertion message. Both
operands are evaluated once as required values, including when an enclosing loop
or expression has a discarded result.

The standard library `abort` helper has return type `!`. Code after a call to a
`!` function is unreachable for return checking, and that call can appear where a
value would otherwise be required.

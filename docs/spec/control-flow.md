# Control Flow

Control-flow syntax is parsed in `src/compiler/ast/parse.c`; value typing,
exhaustiveness, labels, and loop-control validation are checked in
`src/compiler/sema/sema.c`.

Nerd has two control-flow introducers for these families:

- All loop forms use the `for` keyword.
- All conditional and pattern-branching forms use the `on` keyword.

There are no separate `if`, `while`, `switch`, or `match` keywords in the
current lexer or parser.

## Loops

```bnf
for-statement ::= 'for' for-form [ '$' IDENT ] block [ 'else' block ]
for-form      ::= /* empty */
                | expression
                | IDENT 'in' expression
                | IDENT ',' IDENT 'in' expression
                | [ for-item-list ] ';' [ expression ] ';' [ for-item-list ]
```

Every loop starts with `for`. Supported loop forms are infinite loops, condition
loops, `for-in` loops, and C-style loops. `for-in` binders are identifiers.
A condition-loop header stops at the body brace, including when the body starts
with a typed variable declaration.

Built-in collection iteration over arrays, slices, strings, and dynamic arrays
always binds pointer items; there is no separate pointer-binder spelling. Range
iteration binds integer values. User-defined
iterator iteration is selected when the iterable type has a concrete
`core.Iterator[Item]` implementation whose `next` method has type
`fn (self: ^Iter) -> ?Item`; `nil` ends the loop and a present value binds the item.
Generic and imported iterator implementations are specialised from the iterable
type. Iterables returned by calls are evaluated once, and application code need
not explicitly import or name the `Iterator` trait.

`break` exits the nearest loop or the named labelled loop. `again` resumes the
nearest loop or the named labelled loop. `break` may carry a value when the loop
is used as an expression.

## Loop Values And Else

A loop can produce a value through `break value`. A finite value-producing loop
must make exhaustion explicit with an `else` block that produces a compatible
value. Infinite loops do not need an exhaustion value.

`break $label value` supplies a result to the named loop even from inside other
loops or expression blocks. Only breaks resolving to that target participate in
its result typing and exhaustion checks. Unlabelled breaks belong to their
nearest control target, and a nested declaration of the same label shadows the
outer target. Function bodies do not contribute breaks to an enclosing loop.

```nerd
result := for item in items {
    on item == target => break item
} else {
    break fallback
}
```

## `on`

Every branch form starts with `on`. Nerd also gives a string-literal condition
priority as a compile-time define block:

```bnf
define-on    ::= 'on' [ '!' ] STRING block
```

The body of an inactive define block is removed before name resolution and type
checking. This form is valid both at module scope and inside function or nested
blocks. Ordinary runtime branching has these shapes:

```bnf
bool-on      ::= 'on' expression '=>' branch-expression [ 'else' branch-expression ]
condition-on ::= 'on' '{' { expression '=>' branch-expression | 'else' '=>' branch-expression } '}'
value-on     ::= 'on' expression '{' { pattern-list [ 'as' IDENT ] [ 'on' expression ] '=>' branch-expression | 'else' [ 'as' IDENT ] '=>' branch-expression } '}'
extract-on   ::= 'on' expression '=>' [ '[' IDENT ']' ] branch-expression 'else' [ '[' IDENT ']' ] branch-expression
              | 'on' expression 'else' [ '[' IDENT ']' ] branch-expression
              | 'on' expression 'else' '?' [ '[' IDENT ']' ] block
sum-on       ::= 'on' expression '{' success-pattern-branches '}' 'else' '{' error-pattern-branches '}'
```

Condition branches and guards must type as `bool`. Value-producing block-form
`on` expressions must be exhaustive. Semantic analysis recognises exhaustive
`else`, boolean coverage (`yes`/`no`), and enum variant coverage.

For `?T`, extraction binds the present `T` and the `else` branch represents
absence. For `T\E`, extraction binds successful `T` and may bind `E` after
`else`. When the extraction scrutinee is a bare identifier and a bracketed
binder is omitted, that identifier is an implicit branch-local binder. It names
`T` in the success branch and `E` in a result `else` branch. An optional `else`
branch has no payload, so the identifier retains its `?T` value there. Explicit
bracketed binders remain available for renaming. Full matching applies the first
pattern table to the optional payload or result success payload. Optional
`else { ... }` handles absence; result `else { ... }` is a pattern table over
the error payload.

Bare `expression else [error] { ... }` requires an optional or result subject.
It evaluates the subject once and produces its successful payload, including
`void`. Handler braces are statement scopes, so `break` and `again` retain
their surrounding targets. Fallthrough propagates the captured original error
or absence according to postfix `?` rules, even if the subject was mutated.
Explicit control-flow exits override propagation; unreachable implicit
propagation does not require a compatible enclosing return channel. Optional
absence handlers cannot declare an error binder. Normal `defer` and
failure-only `undo` cleanup applies, including cleanup inside the handler.

Bare `else` binds above assignment and below boolean OR. An unbraced `on`
branch reserves its `else` for the enclosing branch; parenthesise nested bare
handlers. Full `on ... => [value] ... else [error] ...` extraction remains.
The old `on expression else` and `on expression else?` shorthand is rejected.

## Branch Expressions

An `on` branch can be an expression, block, `return`, `break`, or `again`.

Explicit return operands receive the enclosing function's result context before
any context inherited from the surrounding value-producing expression. Nested
`on` assignment branches can therefore return errors, optional absence or
aggregate values of the function's return type while continuing branches yield
the assignment's type.
Statement-only branches type as `void`, including a partial nested `on` used as
the final statement of an outer statement-form branch. Value-producing branches must agree on a
common expected type. A branch with type `!` exits instead of producing a value,
so it does not force the common branch value type.


Consecutive statement-form `on` branches can return comparison values directly.
Comparison-pattern lookahead in both parsers stops at the first token on a
following line, so a same-line comparison pattern keeps its head on one line.
The next statement's `on`, or the next branch head of a multi-line value table
(such as a bare variant `B =>`), keeps its own arrow, and a branch value ending
in a comparison (`A => value == 1`) stays a value. A same-line
comparison pattern with an `on` guard remains a branch head.
Guarded returns may inject an error directly, for example
`on failed => return "reason"!`; the error expression executes only in that branch.

Branch-local bindings retain their lexical scope when nested loop bodies are
revisited during analysis. Shadowing refers to the branch binding, including
value-form `on` bodies and generic specialisations.

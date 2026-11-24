# GLSL conformance notes

There are currently no known gaps. Every case in the accept, reject, IR,
diagnostics, and preprocessor suites is expected to pass without a `GAP`
marker. This file records deliberate policy decisions and fixes so they are
not accidentally undone.

## Deliberate behavior

- Array constructors are rejected with a specific diagnostic. GLSL ES 1.00 has
  no array constructors (only scalar, vector/matrix, and structure
  constructors).
- Expressions nested more deeply than the implementation allows are rejected
  with `expression is nested too deeply` rather than parsed. The parser's own
  recursion is bounded at 200 levels and the resulting expression tree at 4096,
  so a pathological input cannot overflow the C stack in the parser or in any
  later recursive tree walk. The spec permits rejecting a shader that exceeds
  an implementation's nesting limit.
- A *nested* expression is limited by the parser bound (200); a left-associative
  *chain* is limited by the tree bound (4096). The tree bound is really a stack
  budget: the tree walks cost about 672 bytes per level, so 4096 is comfortable
  on the 8 MB stacks the tests run with but not on the 1 MB stack the Windows
  test binaries reserve (they overflow at roughly 1500 levels). `glsl-pathological.c`
  therefore pins a 1000-term chain compiling on Linux and 500 on Windows.
- The 512 -> 4096 raise was driven by dEQP: its
  `performance.compiler.{valid_shader,cache}.multiplication.1000_operations_*`
  cases compile a shader whose whole body is one 1000-operation multiplication
  chain, which the old 512 bound rejected. `performance` is not in the
  conformance mustpass, so this was never a conformance failure - it was a legal
  shader the shim refused.
- Variadic macros, stringize (`#`), and token paste (`##`) are rejected.
  GLSL ES 1.00 has no number-sign based preprocessor operators.
- `#version 300 es` is rejected; only version 100 is supported.

## Fixed by the recursive descent parser

- Ternary `?:` now compiles and validates; the old grammar passed
  `exop_logical_or` instead of `exop_conditional`.
- Structure fields are attached to the struct type (`t->fields_` was missing in
  the first port), so field selection works.
- Function calls with an invalid argument no longer crash; the error is
  reported and the call expression becomes NULL.
- An operator whose operand has no type (e.g. `foo( a * b)` with all three
  names undeclared) no longer crashes the type checker; `sl_expr_type` returns
  NULL and the error already reported stands.
- A statement that runs off the end of the token stream (e.g. `void
  main(){if(1)`) no longer frees an uninitialized statement pointer.
- `#line` is applied before the next line is tokenized, so token, parser, and
  semantic diagnostics use the adjusted line.
- Errors inside a macro expansion are reported at the invocation site rather
  than at the `#define`.
- `#include` reports a clear "not supported" diagnostic at the directive line
  instead of an internal error.
- Semantic errors now affect `GL_COMPILE_STATUS`: `main` signature errors,
  recursion, constant array subscript out of bounds, and preprocessor
  constant-expression errors.
- `break`/`continue` outside a loop, `return value` in a `void` function,
  `void` variables/parameters, and `discard` in a vertex shader are rejected
  with correct line numbers.
- `#version` must appear before any other non-comment content; an unterminated
  `#if` is reported at the `#if` line.
- Structure constructors are implemented end to end (parser, register
  allocation, IR, execution); arguments are matched to fields in declaration
  order.
- Non-void functions that can fall through are rejected (`missing-return`).
  The analysis is conservative around loops, so it may miss some paths but
  does not reject valid infinite loops.
- `if`/`while`/`do`/`for` conditions must be a scalar `bool`. Integer, float
  and sampler conditions are rejected, as GLSL ES 1.00 requires and as dEQP
  checks in `shaders.conditionals.invalid_if.*` (a condition-clause declaration
  must also be `bool`).
- Fragment float/vector/matrix variable declarations without a precision
  qualifier are rejected unless a default float precision was declared first
  (`precision-missing-fragment`). The check currently covers variable
  declarations; function return/parameter precision is not checked.
- GLSL ES 1.00 predefined macros are seeded before user source: `GL_ES` is
  `1`, `__VERSION__` is `100`, and `GL_FRAGMENT_PRECISION_HIGH` is `1` for
  fragment shaders. Standard `#ifdef GL_ES` precision guards therefore work.
- Variadic macros, `#`, and `##` are rejected at the `#define` line.

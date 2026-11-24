# Action list: what the virglrenderer comparison should change

Status: revised. This version supersedes the first draft of this file.

Companion: `ANALYSIS-VIRGLRENDERER-GAP.md` (the findings this list acts on), in
this repo. Upstream reference: `virglrenderer` `18dbf18`, version `1.3.0`, ABI
`1.11.0`, shallow clone at `/tmp/opencode/virglrenderer`.

Scope, as given: **take test code from virglrenderer, try it against
`mulle-aex-gl`, and use what it finds to improve the code here.** That is the
job. Everything below is either that, a negative result worth recording, or work
that other plans already own and this file only points at.

---

## What changed in this revision, and why

A first draft drifted. It recorded the correct verdict — virglrenderer's own
harness targets the virtio-gpu command stream and is not reusable — and then
filled its "testing" track with a *different* programme: our vendored Khronos
WebGL suite, piglit, and deqp. None of those is virglrenderer's test code. piglit
and deqp are external suites virglrenderer **runs**; the Khronos suite is ours.
That substitution cost real time and led away from the scope.

This revision removes it. What is left is the part that does the asked-for job.

Moved out of the plan, kept only as recorded results in §4: running the Khronos
WebGL suite on the aex-gl JS host; piglit and deqp as conformance targets; and
the EGL/GLES2 shim those two would have needed. piglit and deqp are **postponed
until that shim exists** (§7), not abandoned; the Khronos suite stays out of
scope.

---

## §1 The core: fuzz and regress aex-gl's GLSL compiler

### Why this is the item

virglrenderer's fuzzers exist because its protocol decoder takes untrusted input.
Our untrusted input is **GLSL ES 1.00 source text**, feeding a hand-written front
end:

| Component | File | Size |
|---|---|---|
| lexer, parser, AST | `src/compiler/glsl_es_1.c` | 2,824 lines |
| compiler driver | `src/compiler/glsl_es1_compiler.c` | 409 |
| preprocessor | `src/compiler/pp/`, over `mulle-cpp-engine` | — |
| IR, expressions, statements | `src/compiler/sl_ir.c`, `src/compiler/sl_expr.c`, `src/compiler/sl_stmt.c`, `src/compiler/ir.c` | — |
| register allocation | `src/compiler/sl_reg_alloc.c` | — |
| two back ends | `src/backend/aex_spirv_emitter.c`, `src/backend/aex_hlsl_emitter.c` | — |

That is a compiler, and a compiler is the component class where fuzzing pays.
`test/80-glsl` exercises it with hand-picked sources; nothing exercises it with
adversarial ones, and nothing at all checks it for memory errors.

### F1. A libFuzzer harness — **DONE**

*From* `tests/fuzzer/virgl_fuzzer.c` (~7 KB) and `virgl_fuzzer_from_states.c`
(~37 KB): the structure, not the code.

Landed in `experimental/fuzz/`:

| File | What it is |
|---|---|
| `build.sh` | builds the harnesses; derives the source list from `cmake/reflect/_Sources.cmake` minus the D3D11 backend, so it cannot drift |
| `fuzz_glsl_compile.c` | `glsl_es1_compiler_compile_mem` directly — no context, fastest |
| `fuzz_glsl_gles2.c` | `glCreateShader`/`glShaderSource`/`glCompileShader`, i.e. the path a client takes; compiles a vertex and a fragment shader per input |
| `fuzz_glsl_link.c` | the compile path plus `glCreateProgram`/`glAttachShader`/`glLinkProgram`, `glGetProgramiv`, `glGetActive[Uniform\|Attrib]`, `glGetUniformLocation`, `glDetachShader`/`glDeleteShader`/`glDeleteProgram` — the link and teardown path the other two stop short of |
| `corpus/` | five seed shaders (a valid transform+texture pair, loops and a function, structs and arrays, a deliberately broken pair, and a builtins sweep) |
| `glsl.dict` | libFuzzer dictionary of GLSL ES keywords, builtins, qualifiers and operators |
| `README.md` | how to build and run; which corpus directory to pass first |
| `.gitignore` | keeps the build artifacts and generated corpus units out of git while tracking the seeds |

`build.sh` compiles the library once into `build/libmulle-aex-gl-fuzz.a` and
reuses it, so the second harness costs one link. It recompiles all objects when
any header under `src/` changes, because a header can change a struct layout and
an archive built from mixed layouts produces crashes the tests do not reproduce.
Out of tree on purpose: a sanitizer target does not belong in the library's
default CMake build. Verified here: clang 21.1.8, `-fsanitize=address,fuzzer-no-link`
for objects, `-fsanitize=address,fuzzer` at link.

Throughput on this machine: ~130 inputs/s (`compile`), ~55/s (`link`), ~50/s
(`gles2`). The cost is dominated by `glsl_es1_compiler_compile_mem` re-parsing
the ~300 builtin prototypes on every call — that is the real code path, but it
is why a seed corpus matters more than raw cycles. Run a harness with a writable
corpus directory **first** and the tracked seeds second, so generated units do
not pollute `corpus/`:

```sh
./fuzz_glsl_link -dict=glsl.dict corpus_link corpus
```

### F1a. Memory leaks the campaign found — **all fixed**

The fuzzer reported leaks before it reported any crash. All of them were
reachable from the production path (`sl_shader_cleanup` →
`sl_compilation_unit_cleanup`), not just from the harness.

| # | Finding | Fix | State |
|---|---|---|---|
| 1 | **Every function ever parsed was leaked.** `sl_compilation_unit_cleanup` freed the global frame's variables and the symbol table, but nothing ever walked the `sl_function` objects held in `SK_FUNCTION` symbols. `sl_frame_free_function` existed and was only called on parse-error paths. `sl_frame.h` documents a `sl_frame::functions_` list that was never implemented, so the symbol table is the only authoritative list. | `sl_compilation_unit.c`: `sl_compilation_unit_free_functions()`, called before `aex_st_cleanup`. Frees each name's whole overload chain. | FIXED |
| 2 | **Every declared variable leaked its name.** `sl_variable_cleanup` freed the location, value and register allocation but not the `strdup()`d `v->name_`. One leak per declared variable, per shader. | `sl_frame.c`: free `v->name_` in `sl_variable_cleanup`. | FIXED |
| 3 | **Function-call arguments leak on a parse-error path.** `parse_primary_expression` collects argument expressions into `args[]`, but the `call_error:` label freed only the array, never the expressions already parsed into it. Input `void\x0c\x8ce\n=vec4(0e` leaks 576 bytes. The general class — recursive-descent error paths not freeing a partial result — may have siblings; the fuzzer has not reached one in 100 k+ inputs since. | `glsl_es_1.c`: free every non-NULL `args[n]` in `call_error:`, and NULL each slot after `append_parameter()` takes it so nothing is freed twice. | FIXED |

Ordering note for #1, since it is the non-obvious part: teardown order does not
matter. Freeing a statement frees its expressions, and `sl_expr_cleanup` detaches
each from its callee's `callers_` list; freeing a function detaches its own
callers first. Either direction leaves every list consistent.

### F1b. Crashes the campaign found — **both fixed**

After the leaks were gone, a longer run produced two NULL-dereference SEGVs.
Both are reachable from valid GLSL ES 1.00 that a client could submit.

| # | Finding | Fix | State |
|---|---|---|---|
| 1 | **Trailing comma before EOF.** `parse_init_declarator_list` checks for an identifier before the first declarator but not after a `,`, so `vec2 a,` reaches `advance_token()` at EOF, which returns NULL, and the very next use dereferences it. | `glsl_es_1.c`: check the token returned by `advance_token()` at the top of every loop iteration. | FIXED |
| 2 | **A variable that shadows a builtin function name.** `glsl_es1_declare_variable` writes `s->v_.variable_` even when `aex_st_find_or_insert` reports `STR_DUPLICATE`, where `s` is the pre-existing builtin symbol. Its union then disagrees with `s->kind_ == SK_FUNCTION`, and function teardown treated the variable as a function. Input `vec4 log`. | `glsl_es1_assist.c`: only bind the variable into the symbol when this declaration created the symbol (`STR_OK`); the duplicate is already diagnosed. No code reads a variable's `symbol_`, so the binding is write-only bookkeeping. | FIXED |

### F1c. A crash the link-path harness found — **fixed**

The third harness (`fuzz_glsl_link.c`, F1) reaches the program linker and
teardown. Within seconds of its first seeded run it produced a third
NULL-dereference SEGV, from a shape neither earlier harness had hit — a call
whose **argument is an operator expression with an untyped operand**:

```
void main()
{
   foo( a * b);      // foo, a and b are all undeclared
}
```

Under a valid-looking call, the parser reports each undeclared name and still
builds the `a * b` node with NULL children. `glsl_es1_function_call_realize`
asks `sl_expr_type` for each argument's type and *expects NULL* for one it could
not type (`glsl_es1_assist.c:759`), but `sl_expr_type_uncached`'s arithmetic
cases dereferenced the operand types without the `if (!t) return NULL;` guard
that the subscript and component-selection cases already have.

| # | Finding | Fix | State |
|---|---|---|---|
| 1 | **Untyped operand in an arithmetic expression crashes the type checker.** `sl_expr_type_uncached` case `exop_multiply` (and the shared `exop_divide`/`exop_add`/`exop_subtract` case) did `ltype = sl_type_unqualified(sl_expr_type(...)); lkind = ltype->kind_;` with no NULL check, so `foo(a*b)` with undeclared names faulted at address `0x4`. The `gdb`/ASAN frame is `sl_expr_type_uncached` ← `glsl_es1_function_call_realize` ← `parse_primary_expression`. | `sl_expr.c`: return NULL when either operand type is NULL, matching the existing guards in the subscript and selection cases; every caller already treats a NULL type as "already diagnosed". | FIXED |

Reached through the same GLES2 entry points as the two F1b crashes (a client
compiles a shader; it does not need to link anything), so it was only a matter
of time before the first harness stumbled on it. It is reachable with four
operators (`* + / -`); all four are covered by the shared guard. Two minimized
cases are kept in `glsl-fuzz.c`.

### F1d. A crash the link-path harness found — **fixed**

The same harness, minutes later, produced a fourth SEGV, this one in statement
teardown:

```
#0 sl_stmt_free_list       src/compiler/sl_stmt.c:153      next = s->next_;
#1 parse_statement_with_scope  src/compiler/glsl_es_1.c:1947
#2 parse_selection_statement   src/compiler/glsl_es_1.c:2067
```

`parse_statement_with_scope` declared `struct sl_stmt *stmt;` **uninitialized**
and frees it on its error path. `parse_statement_no_new_scope` reports a syntax
error *without writing `*out`* when a statement runs off the end of the token
stream (`peek_token` returns NULL), so the free walked stack garbage. Minimized
to:

```
void main(){if(1)
```

| # | Finding | Fix | State |
|---|---|---|---|
| 1 | **A statement that ends at EOF frees an uninitialized statement pointer.** `parse_statement_with_scope` frees a local `stmt` on error, but the callee leaves it unwritten on several error paths (the EOF one is the easy repro). | `glsl_es_1.c`: `stmt = NULL;` before the first call. The sibling error paths in `parse_compound_statement`, `parse_for_statement` and `parse_condition` already initialize their pointers; `parse_statement_with_scope` was the one that did not. | FIXED |

Both F1c and F1d are in the *parser and type checker* rather than the linker, so
the link harness's value so far has been as a second, differently-biased search,
not as new coverage of the linker itself.


### F2. Keep every finding as a regression test — **DONE**

*From* `tests/test_fuzzer_formats.c` — "tests that triggered bugs revealed by
fuzzying", kept as plain inputs with a comment.

Home is `test/80-glsl/glsl-fuzz.c`, **not** `test/88-regressions/regressions.c`.
That was worth checking rather than assuming: `88-regressions` drives
`demo/src/regression-checks-private.h`, i.e. whole GLES2 scenes, one per forked
process. Fuzz inputs are tiny byte strings and need the `glsl-test.h` driver, so
they belong beside `glsl-accept.c` / `glsl-reject.c`.

`glsl-fuzz.c` carries the raw fuzzer artifacts with their byte lengths (they
contain NUL bytes, so `glsl_test_compile`'s implicit `strlen` would truncate
them): the three initial leak inputs, and each of the four crashes (F1b, F1c,
F1d) as the raw artifact **and** a minimized form. Each case asserts only that
compiling **finishes**; a leak is invisible to a passing run, so leak coverage is
the fuzzer's ASAN build and the valgrind run (F4), not this file. Golden:
`glsl-fuzz.stdout` (11 cases).

### F3. Pathological shader input — **DONE**

*From* `tests/large_shader.h` (1,416 lines of deliberately enormous shader).

`test/80-glsl/glsl-pathological.c` builds four shapes at run time and keeps them
as permanent inputs: a minified fragment shader (16 000 statements on one
line), 40 000 nested parentheses, a 40 000-term `+` chain, and a 500-term chain
that must still be accepted. The oversized shapes are rejected, not truncated;
the compiler must return, and the test covers the two finds below.

### F3a. Two quadratic hot spots — **FIXED**

Sizing up F3 turned up two places quadratic in the size of an input that is
otherwise valid GLSL ES 1.00. Both are fixed now; the measurements below are
before → after, on a plain `-O2` build with standalone timer programs.

| Hot spot | Shape | Before → after |
|---|---|---|
| `pp_token_column` (`src/compiler/pp/pp.c`) | Quadratic in **line length**. The column was derived by scanning back to the previous `\n` for every token, because `mulle-cpp-engine` exposes a token's line and byte range but no column and passes `column = 0` to its own diagnostics. | 16 000 statements on **one line**: **>60 000 ms → 60 ms**; one per line was 364 ms and is now 70 ms. The fix builds a line-start index once per source buffer (`pp_ensure_line_offsets`) and binary-searches it, so a column is O(log n). The index is rebuilt whenever the source buffer changes and freed in `pp_cleanup`. |
| `sl_expr_type` (`src/compiler/sl_expr.c`) | Quadratic, no memoization: a left-leaning chain `1.0 + 1.0 + …` was re-walked for every operator. | 16 000-term chain: **22 101 ms → 30 ms**; the doubling series went from ~4× per step to ~2× (linear). `sl_expr_type` now memoizes its result on the node (`sl_expr.h` `type_cache_`), which is safe because the fields a type depends on are fixed once the tree is built. |

The column fix stayed in this repo, as planned: the index lives in `src/compiler/pp/pp.c`
rather than in `mulle-cpp-lexer`, which is a different repo with uncommitted
work and would be a different change.

### F3b. Recursion depth — **FIXED**

Chasing the type-checker timings surfaced a third, harder defect: a
pathological input **crashed the compiler** rather than being rejected.

Every stage that walks the expression tree - the parser itself, validation
(`sl_expr_validate`), type checking, register allocation, freeing, the
emitters - is recursive, so a deep enough tree overflows the C stack before it
can be diagnosed. `gdb` on a 40 000-term chain:

```
#0 sl_expr_validate (x=...) at src/compiler/sl_expr.c:294
#1 sl_expr_validate_div_sub_add (...) at src/compiler/sl_expr.c:294
#2 sl_expr_validate (...) at src/compiler/sl_expr.c:294
```

and on 40 000 nested parentheses the overflow is in the parser
(`parse_assignment_expression` -> `parse_expression` ->
`parse_primary_expression`, ~8 native frames per level). The chain case is
built by a **loop** in `parse_binary_expression`, so it never grows the
parser's own recursion even as the tree gets deep, and it is the case that
reached `sl_expr_validate`; parentheses grow the parser recursion instead.

The fix bounds both, in `src/compiler/glsl_es_1.c`:

- `GLSL_ES1_MAX_PARSE_DEPTH` (200): a counter in `parse_assignment_expression`,
  which every recursion into a sub-expression goes through, so parentheses, a
  constructor's arguments, a call's arguments, `?:` branches and an
  assignment's right-hand side are all covered by one guard.
- `GLSL_ES1_MAX_EXPRESSION_DEPTH` (512 originally, raised to 4096 later - see
  below): each `sl_expr` records its tree depth (`depth_`, set by the
  `sl_expr_alloc_*` constructors), and the parser rejects a tree that grows
  past the limit inside the loops that build it - so the rejected tree is
  never deeper than the limit and freeing it cannot itself overflow.

The GLSL ES 1.00 spec allows an implementation to reject a shader that exceeds
its nesting limit, and 512 matches the limit a shipping WebGL implementation
(ANGLE) uses. Both reject with a `nested too deeply` diagnostic.

The tree bound was later raised to 4096. A left-associative chain's depth
equals its operand count, and 512 rejected ordinary generated code: dEQP's
`performance.compiler.{valid_shader,cache}.multiplication.1000_operations_*`
cases compile a shader whose whole body is one 1000-operation multiplication
chain. `performance` is not in the conformance mustpass, and ANGLE's 512 would
reject those cases too, so this was never a conformance failure - but the shim
was refusing a legal shader. 4096 is a *stack budget*, not a spec number: the
tree walks cost about 672 bytes per level, which is comfortable on the 8 MB
Linux stacks but not on the 1 MB stack the Windows test binaries reserve. The
pin in `glsl-pathological.c` is therefore a 1000-term chain on Linux and 500 on
Windows; a genuinely nested expression is still limited to 200 levels by the
parser bound.

### F4. valgrind with suppressions — **DONE**

*From* `tests/valgrind.suppressions` plus the meson matrix that runs every unit
test under `valgrind --leak-check=full --quiet --error-exitcode=3
--suppressions=…`.

mulle-test already has the mechanism: `mulle-sde test --valgrind run <test>`
builds `valgrind -q --error-exitcode=77 --leak-check=full --num-callers=500
--track-origins=yes`, and `VALGRIND_OPTIONS` (set in the test project
environment) adds `--suppressions=`. valgrind is Linux-only, so the run needs
`--platform linux` or the Windows leg is attempted under wine. That is
documented in `test/README.md`, and `test/valgrind.suppressions` is the file it
points at.

Running it over `test/80-glsl` first — the fuzz campaign targets the compiler —
found two more leak classes, both on the program side and both reachable from
any client that creates and deletes a program:

| # | Finding | Fix | State |
|---|---|---|---|
| 1 | **Every uniform of a linked program leaked.** `sl_uniform_table_cleanup` was an empty function, so none of the `struct sl_uniform` slabs that `sl_program_link` adds were ever freed. 748 bytes over 17 programs in `glsl-ir`. | `sl_uniforms.c`: walk the tail-cyclic chain and free each uniform. | FIXED |
| 2 | **A function prototype dropped from its overload chain.** When a definition followed its prototype, `glsl_es1_process_function_prototype` set `existing_sym->v_.function_ = f` before reading the old head, orphaning the prototype. 505 bytes in `glsl-accept`, whose `function-prototype-definition` case covers exactly this. | `glsl_es1_assist.c`: read the old head first, splice the definition in front of it, then publish it as the head. `sl_function_call_search` relies on both being present. | FIXED |
| 3 | **An incompatible initializer leaked its statement and lvalue.** `glsl_es1_process_initializer` returns early on "Initializer with incompatible type" without freeing the statement and lvalue variable it just allocated, and nothing else owns them. 736 bytes in `glsl-reject` (`int x = vec2(1.0)`, a runtime initializer). | `glsl_es1_assist.c`: free both on the early return. | FIXED |
| 4 | **The register slab leaked.** `sl_exec_cleanup` freed every register *bank pointer array* but not `exec->slab_`, the block the banks point into. 546 816 bytes over 17 programs in `glsl-ir`. | `sl_execution.c`: free `exec->slab_` in `sl_exec_cleanup`, and initialise it to NULL in `sl_exec_init`. The banks are separate arrays, so there is no aliasing and no double free. | FIXED |

With those fixed, all six tests under `test/80-glsl` (`accept`, `reject`,
`diagnostics`, `preprocessor`, `ir`, `fuzz`) exit 0 under valgrind with an empty
stderr. The GLSL tests need no suppressions.

The Vulkan tests do. Running the C1 closeout under valgrind found two more
defects and one third-party class; extending the run over the whole suite added
three more defects, and the re-specification test added a fourth:

| # | Finding | Fix | State |
|---|---|---|---|
| 5 | **A struct uniform's name overran its buffer.** `sl_uniform_max_ra_name_length` tested `slrak_array` twice; the second branch should have been `slrak_struct`, so a struct member's `".field"` suffix was never counted. `gl_DepthRange.near` is 18 bytes but the table reported 14, and `vk_build_uniform_plan` wrote past a 15-byte `malloc`. | `sl_uniforms.c`: second branch now tests `slrak_struct`. `62-vulkan-struct-uniform` exercises it. | FIXED |
| 6 | **Every Vulkan flush leaked a staging allocation.** `vk_flush` called `vk_upload_buffer(..., 0, ...)`; on a driver that partly succeeds, the fallback overwrote the handles and the first `VkDeviceMemory` was unreachable. `vk_upload_buffer` also leaked on its own error paths. | `aex_vulkan_backend.c`: `vk_flush` allocates the staging buffer directly; `vk_upload_buffer` frees on every error path. | FIXED |
| 7 | **Third-party leaks at `vkCreateInstance`.** Mesa/lavapipe and dbus keep a few allocations alive at exit (248 + 2 195 definitely lost, 528 possibly lost). None is reachable from aex-gl code. | `test/valgrind.suppressions`: three narrow `vkCreateInstance` suppressions. | SUPPRESSED |
| 8 | **A mipmap level's spare texel and row padding were never initialised.** `sampler_2d_set_storage` mallocs the level bitmap and the blitter fills only the `width × height` texels; the one spare texel per row (addressed by the bilinear filter at the far edge) and the 8-byte row padding kept whatever was in the heap. `61-vulkan-mipmap` read the result back and compared it, so valgrind reported "conditional jump depends on uninitialised value" all the way out to the test. | `sampler_2d.c`: `memset` the level allocation to zero before the blit. The padding is defined as far as the sampler is concerned, so "uninitialised" was never a legal value for it. | FIXED |
| 9 | **`sampler_2d_init` left three fields uninitialised.** `is_complete_`, `is_power_of_two_` and `content_revision_` were never set, so a freshly initialised texture had an indeterminate completeness bit and an indeterminate cache revision. `vk_get_sampler` compares `content_revision_` as part of its cache key, so the comparison read uninitialised memory on every draw. | `sampler_2d.c`: set all three to 0 in `sampler_2d_init`. A texture that was never stored into is incomplete and its content revision is 0. | FIXED |
| 10 | **Re-specifying a texture level leaked its old bitmap.** `sampler_2d_set_storage` assigned the new `malloc` over `lvl->bitmap_` without freeing the previous one. `96-unpack-premultiply` uploads the same 1×1 level twice and leaked 16 bytes. A client that re-uploads a texture in place leaks one bitmap per upload. | `sampler_2d.c`: free the previous bitmap once the new allocation succeeded. `gl_es2_impl.c`: `TexImage2D`/`CopyTexImage2D` flush the backend first when the texture is attached to a framebuffer, so a pending GPU readback cannot write into the freed bitmap. | FIXED |
| 11 | **A descriptor-set layout built from the first program hid later programs' samplers.** The Vulkan backend built its one descriptor-set layout from the first program's uniform table. A program compiled later with a sampler at a binding the first program did not use had no matching binding in the layout, so its sampler was never written and the draw sampled black. `67-texture-reupload` compiles a solid program first and a textured program second and hit exactly this. | `aex_vulkan_backend.c`: declare all 16 sampler bindings (1..16) up front. The binding model is fixed (set 0, binding 0 uniform block, binding 1 + location sampler), so one layout covers every program. | FIXED |

Finding 11 is not a leak: `67-texture-reupload` found it while exercising the
re-specification flush. It is recorded here because it sits in the same
closeout, and because the new test would have passed on a backend that sampled
black for a different reason.

With those in place, the whole linux suite is clean under memcheck: `mulle-sde
test --valgrind run --platform linux` from `test/` reports "All linux tests (78)
passed successfully" with `--error-exitcode=77` and leak checking on. The
remaining stderr is the environment's X11 auth notice and a valgrind ioctl
warning, neither an error. `VALGRIND_OPTIONS` is set in the test project
environment to point at the suppressions file, relative to each test's working
directory.

### F5. CI and expectation structure — **partial**

*From* virglrenderer's checked-in expectations (`.gitlab-ci/expectations/{host,virt}`),
one job per (API × mode), a `check` unit-test target, and the fuzzer wired to
OSS-Fuzz.

Map onto us: a checked-in expectation per path, a documented test matrix (we have
`MulleGraphicsWebGLJS/TESTING.md`), and a sanitizer/valgrind target over the
aex-gl suite. The valgrind half of that is done (F4): the target is
`mulle-sde test --valgrind`, and it is documented in `test/README.md`. What is
not done is automation: there are still **no `.github/workflows`** in
`mulle-aex-gl` or the MulleUI project dirs, despite README badges — every run
here is a local command, not a CI job. The out-of-tree fuzzer
(`experimental/fuzz/`) is likewise not wired to any continuous runner.

---

## §2 Code improvements taken from reading virglrenderer

Each of these comes from a specific place in its source, and lands on a specific
place in ours.

| # | Item | From virglrenderer | Effort |
|---|---|---|---|
| C1 | ~~Fences and real sync.~~ **done** — `glFinish()` and `glFlush()` now call the backend `sync_` hook (`src/gl/gl_es2_impl.c`), and the Vulkan backend keeps one `VkFence` (`src/backend/aex_vulkan_backend.c`): `vk_frame_submit` submits without `vkQueueWaitIdle`, and `vk_wait_frame` waits at the next command-buffer/target reuse. `test/64-vulkan-fence` proves both entry points reach `sync_` and that two submit/wait cycles read back the right pixels. | `src/virgl_fence.c` (208 lines): id → sync object, signal/retire. With one process it is a `VkFence` plus a submit that omits `WaitIdle`. | M |
| C2 | ~~A capability descriptor for aex-gl.~~ **done** — one fixed table in `src/gl_es2_caps.{c,h}` owns the version strings, the extension set and every fixed numeric limit. `GetString`, `GetIntegerv`, `GetFloatv` and `GetBooleanv` answer capability names from it and keep only context state in their switches; a host reads it directly through `gl_es2_caps_string` / `gl_es2_caps_for_pname` / `gl_es2_caps_extensions` / `gl_es2_caps_has_extension`. The descriptor fills the gaps the switch left (`GL_MAX_TEXTURE_IMAGE_UNITS`, `GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS`, the uniform/varying vector floors, `GL_MAX_RENDERBUFFER_SIZE`, `GL_SUBPIXEL_BITS`, the four channel bit depths), stops reusing the viewport bound for the texture sizes, advertises the extensions that are really implemented (`GL_OES_standard_derivatives`, `GL_OES_element_index_uint` alongside `GL_OES_depth32`), and makes an unknown `glGetString` name raise `GL_INVALID_ENUM`. `test/98-caps` walks the table and checks the entry points agree. | Field *selection* from `virgl_caps_v1/v2`. Not the capset/blob ABI. | M |
| C4 | ~~One format table.~~ **done** — format acceptance, internalformat choice, upload pairs and readback packing now come from one table in `src/gl_es2_format.{c,h}`: `gl_es2_texture_format_rows_` (internalformat → `s2d_tex_components` + `blitter_format` + bytes/pixel), `gl_es2_transfer_format_rows_` (legal `(format,type)` pairs with separate upload/readback flags), and `gl_es2_renderbuffer_format_rows_` (internalformat → `gl_es2_renderbuffer_format`). `CopyTexImage2D`, `TexImage2D`, `TexSubImage2D`, `ReadPixels` and `RenderbufferStorage` consult it instead of their own switches. `test/99-format-table` walks every row and asserts the entry points agree. | `src/vrend/vrend_formats.c`, 929 lines, one `tex_conv_table` | S |
| C6 | A tracing/event hook. aex-gl has only `AEX_DRAW_DUMP` (a BMP dump); a cheap trace hook helps the acceleration work's measurement loop. | three tracing back ends (percetto / perfetto / sysprof) plus a log callback | S–M |
| C7 | ~~Host-visible log/debug callbacks.~~ **done** — `gl_es2_ctx_set_log_callback()` routes every complete API-log line to a host callback instead of a `FILE*`; `gl_es2_ctx_set_debug_callback()` reports each GL error once, without polling `glGetError()`. The log writer buffers multi-piece lines (`glShaderSource` logs one argument per call) so the callback only ever sees complete lines. Declared in `src/gl/gl_es2_context.h`, implemented in `src/gl/gl_es2_log.c` / `src/gl/gl_es2_context.c`, exercised by `test/69-log-callback`. | `virgl_renderer_set_log_callback` / `virgl_renderer_set_debug_callback` | S |

---

## §3 Real work that is *not* from virglrenderer

Listed so it is clear this comparison did not produce it. Each already belongs
somewhere else.

| Item | Where it belongs |
|---|---|
| ~~C5 Fix the `DetachShader` SIGSEGV~~ **done, not from this comparison** — the program now records its linked shaders (`linked_vertex_shader_`/`linked_fragment_shader_`, refcounted by `num_programs_linked_`) and the draw path uses those, so detach/delete no longer empties what a linked program draws with. Covered by `test/25-detach-after-link` (draws after `DetachShader`+`DeleteShader`, reads back the pixel) and `test/26-detach-textured`. | originally reported in `MulleCGNanovgGL/BUGREPORT-aex-gl-shader-detach.md`; fixed in `src/compiler/sl_program.c` / `src/gl/gl_es2_impl.c` before this list |
| ~~C8 Promote `tc_set_context`/`gl_es2_ctx_init` to public API~~ **done** — the context lifetime functions are now a documented, supported embedding API: `gl_es2_ctx_init` / `gl_es2_ctx_complete_initialization` / `gl_es2_ctx_cleanup` in `src/gl/gl_es2_context.h` and `tc_get_context` / `tc_set_context` in `src/gl/thread_context.h` carry the "Context lifetime API" contract. They are exported from the Windows DLL too: the declarations lacked `GL_ES2_DECL_SPEC`, so `gl_es2_ctx_init` and `tc_set_context` were absent from the 163-symbol export table. The macro now lives in `src/gl/gl_es2_impl_types.h` (shared by both headers) and the table lists 175 symbols. `test/97-multi-context` proves two contexts on one thread keep separate storage. See §7 decision 7. | the WebGL surface calls `tc_set_context` on every bind today; §5 item 12 |
| ~~C9 Resolve the `XXX` cluster~~ **done** — `ValidateProgram` now resolves the program name and records `GL_VALIDATE_STATUS` (a `:1` bit on `struct sl_program`, set from the link result and cleared by `sl_program_init` / `sl_program_link`); `GetProgramiv(GL_VALIDATE_STATUS)` writes the result instead of leaving `*params` untouched. `ShaderBinary` now reports `INVALID_VALUE` for a negative count/length and `INVALID_OPERATION` for "no binary formats" (the spec's Notes make `INVALID_OPERATION` correct here; the earlier `INVALID_ENUM` reading was wrong). `LineWidth` rejects `width <= 0` with `INVALID_VALUE`. `Hint` and `ReleaseShaderCompiler` already conformed. The `DEPTH24_STENCIL8` stencil gap stays a documented table comment: the renderbuffer has one plane per attachment, so a combined depth-stencil format needs its own plan item. `test/68-validate-program` covers the cluster. | aex-gl housekeeping. |
| C11 Ship the Release build as default (3.5×, build setting only) | `MATCHPLAN-AEXGL-SIMD.md` §8 |
| C12 Software-path SIMD kernels | `MATCHPLAN-AEXGL-SIMD.md` §8 |
| D1 Presentation (L0): a window for aex-gl | `MATCHPLAN-AEXGL-ACCELERATION.md` L0 |
| D3 Pin `mulle-aex-gl` as a committed dependency | `MulleGraphicsWebGL/README.md:149-152` |
| D4 Golden-image parity harness | `FEATURE-REQUEST-frame-scene-report.md`, `FEATURE-REQUEST-capture-contract.md` |
| D5 Keep `ANGLE_instanced_arrays`, `WEBGL_depth_texture`, `OES_texture_float`/`half_float` declined | `test/98-caps` (asserts the GL-side names are absent from the descriptor) |

---

## §4 Evaluated and rejected

Recorded so they stay closed.

### Track A — virglrenderer as a GL backend: **DROP**

virglrenderer is not a GL implementation; it is a host-side interposer. It
decodes a guest command stream (TGSI + gallium state + the virtio-gpu protocol)
and replays it on a real host GL/Vulkan/DRM driver. It contains **no software
rasterizer**, so on a machine with no GPU a virglrenderer context has nothing to
draw with — the case `mulle-aex-gl` exists for. Four readings, four results:

| # | Reading | Verdict |
|---|---|---|
| A1 | `vrend` as a GLES2 provider under the `CGWebGLSurface` vtable | **DROP.** It consumes **TGSI**, not GLSL ES. Driving it needs a TGSI back end, a host EGL/GBM context, and the ~60-command virtio-gpu decoder — strictly more machinery than the native GLES2 provider that already works (`native-provider.h`, `native-gles2-provider.h`). |
| A2 | `venus` as an out-of-process Vulkan render server | **DROP for now.** Its only value is process isolation; nothing here asks for it. |
| A3 | `vrend`'s winsys as a **spec to read** for an EGL/GLES2 surface layer | **DO (read only).** `src/vrend/vrend_winsys_egl.c` (1,095) and `vrend_winsys_gbm.c` (612) are a working reference for EGL / GBM / GLX / surfaceless context creation. Read; do not vendor, do not take meson, epoxy, libdrm, or gbm. |
| A4 | virglrenderer to produce reference pixels | **DROP.** The native provider already produces them against a real driver, more cheaply. |

### virglrenderer's own unit tests: not reusable

`tests/` is 11,483 lines over 20 files; `vtest/` is 4,989 over 14.
`testvirgl.c` and `testvirgl_encode.c` are a **fake virtio-gpu client** — they
encode protocol commands into a buffer and submit them — and
`test_virgl_fence` / `_resource` / `_transfer` / `_cursor` / `_gbm` / `_init` /
`_cmd` all test that wire protocol. aex-gl has no wire protocol; you call it as a
library. The fuzzer (§1) is the transferable part.

### Test suites not adopted here

- **Our own vendored Khronos WebGL suite, run on the aex-gl JS host.** Out of
  scope for this comparison: it is not virglrenderer's test code, and it would
  need a DOM surface and an HTML-to-scripts loader in the JS host. Not postponed
  — simply not this job.
- **piglit** — the driver-level GL suite virglrenderer runs in CI
  (`piglit-gles-host`).
- **deqp-gles2** — Khronos's official GLES conformance suite, heavier than piglit
  and sharing the same EGL requirement.

piglit and deqp are **postponed, not dropped**. Both are wanted, and both are
gated on the EGL/GLES2 shim (priced at ~4–8 days in
`ANALYSIS-APITRACE-SUPPORT.md`). That shim now exists: the narrow, opt-in
`AEX_EGL` shim in `src/egl_impl.{c,h}` (surfaceless + pbuffer, one config, a
complete `eglGetProcAddress` table) is covered by `test/100-egl`. dEQP-GLES2
now builds and runs against it (`test/deqp`); piglit still needs `EGL/` headers
and an `egl.pc`, then its own harness and skip list — see
`ANALYSIS-EGL-SHIM.md`. When that exists the suites become their own project, run
against aex-gl — see §7.
Neither is a borrowing from virglrenderer's test code, which is the reason
neither belongs in the plan proper.

---

## §5 Sequenced order

**First — the point of this list, plus cheap and live fixes.**

1. **F1** fuzz the GLSL compiler. — **DONE** (leaks and crashes fixed, §1)
2. **F2** turn each crash into a regression test, as it appears. — **DONE**
3. **F4** valgrind + suppressions — cheap, and finds leaks the fuzzer will not. — **DONE** (four leak classes fixed, §1)
4. **F3** pathological shader input. — **DONE** (fixed inputs added, §1; the two quadratic hot spots and a stack overflow fixed with them)
5. **C5** shader-detach crash — **already fixed** before this list (linked-shader accounting + `test/25-detach-after-link`); the link-path harness (F1) now also drives detach after link.
6. **C4** one format table — **DONE** (`src/gl_es2_format.{c,h}`, `test/99-format-table`); whole classes of format bug are now harder to introduce.

**Next — structural and performance.**

7. **C1** fences/sync — **DONE** (both parts: `glFinish`/`glFlush` reach `sync_`; Vulkan uses one `VkFence` and waits at reuse points, not immediately after submit).
8. **C9** resolve the `XXX` cluster — **DONE** (`ValidateProgram`, `GL_VALIDATE_STATUS`, `ShaderBinary`, `LineWidth`; `test/68-validate-program`). The test also exposed and fixed a corrupt shader program ring and a re-link register leak.
9. **C11** Release build as default — 3.5× for a build-system setting.
10. **F5** CI/expectation structure.
11. **C2** capability descriptor — **DONE** (`src/gl_es2_caps.{c,h}`, `test/98-caps`); **C7** log callbacks — **DONE** (`gl_es2_ctx_set_log_callback` / `gl_es2_ctx_set_debug_callback`, `test/69-log-callback`); **C6** tracing.

**Later / decision-gated.**

11. **A3** winsys reading → **D1** presentation (L0).
12. ~~**C8** public context API + a multi-context test~~ **done** (`test/97-multi-context`); **D3** pin the dependency.
13. **D4** golden-image parity harness.
14. **piglit / deqp** — deqp runs. The narrow `AEX_EGL` shim is implemented
    and tested (`src/egl_impl.{c,h}`, `test/100-egl`), packaged as an opt-in
    `libEGL.so`, and `test/deqp` builds VK-GL-CTS's `deqp-gles2` and runs it
    against the shim: `dEQP-GLES2.info.*` 6/6, `functional.buffer.*` 49/49,
    `functional.shaders.constants.*` 47/81. The failures are library bugs
    (`const`-qualified variables evaluate to zero, `bool == bool` is false,
    minimum aliased point size is 0), not EGL bugs — see
    `ANALYSIS-EGL-SHIM.md`. Still open: piglit packaging (`EGL/` headers,
    `egl.pc`), the piglit harness, and those library bugs.

---

## §6 Explicit non-actions

- **Do not link or vendor virglrenderer** (Track A: it is an interposer, not an
  implementation, and every place it would help is cheaper to solve directly).
- **Do not adopt** dma-buf / iovec / blob / opaque-fd resource plumbing, the
  virtio-gpu command stream, the capset/blob ABI, the proxy/render-server split,
  or vendored Mesa.
- **Do not adopt ANGLE** (`MATCHPLAN-WEBGL1.md:163-169`).
- **Do not replace or weaken the software path** — the GPU paths are compared
  against it, and it is their reference result.
- **Do not make piglit or deqp build dependencies** of the library.
- **Do not put the Khronos suite, piglit, or deqp back into this file** without
  the §7 decision being taken first.

---

## §7 Decision register

No open calls. Every question below has been answered; the remaining work in §5
is ordinary implementation.

### Decisions taken

| # | Decision | Date | Consequence |
|---|---|---|---|
| 1 | Fuzzer covers **both** entry points: `compile_mem` directly, and the public GLES2 path (`glCreateShader`/`glShaderSource`/`glCompileShader`). | 2026-11-23 | F1: two harnesses over one shared archive. The GLES2 variant is the one a real client exercises, so it is worth the second link. |
| 2 | Fuzz regressions live in **`test/80-glsl/glsl-fuzz.c`**, not `test/88-regressions`. | 2026-11-23 | F2. `88-regressions` drives whole GLES2 demo scenes, one per forked process (`demo/src/regression-checks-private.h`); fuzz inputs are byte strings that belong beside `glsl-accept.c` / `glsl-reject.c`. |
| 3 | **piglit and deqp are postponed until the EGL/GLES2 shim exists**, then run as their own project against aex-gl. | 2026-11-23 | §4. The EGL shim (also needed by Apitrace, `ANALYSIS-APITRACE-SUPPORT.md`) becomes the single gate for both suites. |
| 4 | The expressions-leak class from F1a #3 is **fixed at the instance the fuzzer reached** (function-call arguments), not by threading an error-path free through every parse function. | 2026-11-23 | F1a #3 is FIXED and the valgrind run is green. The general class stays open in practice; the fuzzer is the detector. |
| 5 | The two quadratic hot spots (F3a) were first **recorded, not fixed**; a later pass **fixed both** the same day, in `src/compiler/pp/pp.c` (cached line-start index) and `src/compiler/sl_expr.c` (memoized `sl_expr_type`), and added a recursion-depth limit for the crash F3b that the timings exposed. | 2026-11-23 | §1 F3a, F3b. The column fix stayed in `src/compiler/pp/pp.c` rather than moving to `mulle-cpp-lexer`. |
| 6 | A **third harness fuzzes the link path** (`fuzz_glsl_link.c`: compile → attach → link → query → detach → delete), with a five-shader seed corpus and a GLSL token dictionary in `experimental/fuzz/`. | 2026-11-23 | §1 F1, F1c. The compile-only harnesses stop before `sl_program_link` and program teardown, where F4 had already found leaks; the seeded run found the F1c crash within seconds. |
| 7 | **C8: promote** `tc_set_context` / `gl_es2_ctx_init` to a supported public API rather than documenting them as internal. | 2026-11-23 | The functions were already installed in all 78 headers, so "internal" would only have been a label; the EGL shim (`eglMakeCurrent` ≈ `tc_set_context`) needs this layer anyway. The cost is the documented contract plus the multi-context test. The init protocol keeps its split (`ctx_init` never fails → `complete_initialization` may fail → `cleanup` always safe), so callers must still clean up a context whose completion failed. |
| 8 | `ACTION-LIST.md` **stays at the `mulle-aex-gl` repo root**, next to the code it plans, and is versioned with it. | 2026-11-23 | No second copy at the workspace root; the repo root is the only location. It is still untracked in git — the file lives there, tracking it is a separate commit decision. |
| 9 | **C4: `GL_RGB` is stored as RGBA** in the format table, for both the upload and copy paths. | 2026-11-23 | The upload path already stored RGB as RGBA; the copy path stored it as 3-byte RGB, so a texture uploaded once and copied once changed layout. Unifying on the wider storage means one layout per texture and no blitter conversion between two RGB-ish layouts. `AEX_SHOW_ORIGINAL_BUG` restores the narrow 3-byte storage for comparison. The cost is one byte per texel for RGB textures. |
| 10 | **C4: the readback set is preserved as-is**, not widened to match the upload set. | 2026-11-23 | `ReadPixels` historically rejected `LUMINANCE` and `LUMINANCE_ALPHA` (it has no mask for them) while the upload path accepted them. The table records the difference with separate `upload_`/`readback_` flags instead of pretending the two sets are equal. The redundant packed-type checks in `ReadPixels` were removed because the table now enforces the same rule. |
| 11 | **C1: one frame fence, waited at reuse points.** `glFinish` and `glFlush` both call `sync_`; the Vulkan backend submits with a single `VkFence` and defers the wait to the next command-buffer/target reuse. `glFlush` therefore waits for completion rather than merely submitting. | 2026-11-23 | The backend owns one command buffer and one target, so a second frame cannot be in flight without double-buffering; waiting at reuse is the only safe point. `glFlush` waiting is stronger than GLES2 requires but correct, and the seam stays simple: `sync_` is the only submit hook. The one-shot `vk_end_submit` path (readback, probe, sampler upload) remains synchronous by design. |
| 12 | **C2: capabilities are fixed and implementation-global**, not per-context or per-backend. The descriptor speaks GLES2 names; a WebGL front end maps its own names onto them. | 2026-11-23 | aex-gl loads no extensions and a backend only changes speed (`draw_` returning 0 routes one draw to the software rasterizer; the feature is still there), so the observable capability set does not vary. `aex_vulkan_backend_describe` / `aex_d3d11_backend_describe` report the GPU for diagnostics, not capabilities. Keeping the descriptor GLES2-only leaves the WebGL name vocabulary in `MulleGraphicsWebGL`, which is experimental and adapts to the descriptor rather than the other way round. No capset/blob ABI and no per-context `SET_TWEAKS`; that is virglrenderer's negotiation layer and stays out of scope. |

---

## §8 Verification log

The claims that matter, and the command that checked each one. Paths are relative
to `/home/src/srcO/MulleUI/mulle-aex-gl` unless prefixed with `../` or `~/`.

**virglrenderer** (clone at `/tmp/opencode/virglrenderer`)

| Claim | Check |
|---|---|
| version 1.3.0, ABI 1.11.0 | `meson.build` |
| `tests/` 20 files; `vtest/` 14 | `find tests -type f \| wc -l`, same for `vtest` |
| fuzzers present | `tests/fuzzer/{virgl_fuzzer.c,virgl_drm_fuzzer.c,virgl_fuzzer_from_states.c}`; `tests/test_fuzzer_formats.c` header says "triggered bugs revealed by fuzzying" |
| `large_shader.h` 1,416 lines | `wc -l tests/large_shader.h` |
| valgrind matrix + suppressions | `tests/meson.build` (`if with_valgrind`), `tests/valgrind.suppressions` |
| `testvirgl.c`/`testvirgl_encode.c` are a fake virtio-gpu client | they build protocol commands; the `test_virgl_*` set drives the command stream |
| `vrend_winsys_egl.c` 1,095; `gbm.c` 612 | `wc -l` |
| `vrend_formats.c` 929, one `tex_conv_table` | `wc -l`; `grep -c tex_conv_table` |
| `virgl_fence.c` 208 lines | `wc -l src/virgl_fence.c` |
| no software rasterizer in tree | grep over `src/`; `vrend_renderer.c:12449` only hides the `llvmpipe` string for glamor |
| piglit/deqp run from CI, not reusable locally | `.gitlab-ci.yml` jobs `piglit-*-host`, `deqp-*-host` |

**mulle-aex-gl**

| Claim | Check |
|---|---|
| `glsl_es_1.c` 2,824 lines; `glsl_es1_compiler.c` 409 | `wc -l` |
| compiler entry point compiles from memory | `src/compiler/glsl_es1_compiler.h:129` `glsl_es1_compiler_compile_mem`; siblings at `:122`–`:127` |
| preprocessor runs over `mulle-cpp-engine` | `src/compiler/pp/`; `.mulle/etc/sourcetree/config:1` declares `mulle-cpp-engine` |
| format handling spread | `grep -c` format tokens: `src/gl/gl_es2_impl.c` = 203, `src/gl/sampler_2d.c` = 5 |
| 71 test dirs / 78 C tests on disk (69 tracked) / 46 goldens on disk (37 tracked) | `ls -d test/*/ \| grep -v -E '^(test/(cmake\|kitchen\|stash\|dependency))/$' \| wc -l`; `find test -maxdepth 2 -name '*.c' \| wc -l`; `find test -maxdepth 2 -name '*.stdout' ! -name '*.tmp.stdout' \| wc -l`; `git ls-files 'test/*.c' 'test/*.m' \| wc -l`; `git ls-files 'test/*.stdout' \| wc -l` |
| existing GLSL test harness | `test/80-glsl/glsl-test.h` (`glsl_test_init`, `glsl_test_compile`) |
| regression home exists | `test/88-regressions/regressions.c` |
| valgrind suppressions file | `test/valgrind.suppressions` (active: three narrow `vkCreateInstance` driver/dbus/TLS leaks; our own leaks are fixed, not suppressed) |
| `mulle-sde test --valgrind` works | from `test/`: `mulle-sde test --platform linux --valgrind run 80-glsl/glsl-accept.c` → exit 0, empty stderr |
| all `test/80-glsl` clean under valgrind | `accept`, `reject`, `diagnostics`, `preprocessor`, `ir`, `fuzz`, `pathological`: exit 0, empty stderr each |
| `VALGRIND_OPTIONS` is honored | set in the test project env to `-q --error-exitcode=77 --leak-check=full --num-callers=500 --track-origins=yes --suppressions=../valgrind.suppressions`; `mulle-sde test --valgrind run` picks it up |
| no `.github/workflows` | glob `**/.github/workflows/*`: none |
| windowless context | `aex_gl_es2_context_init(32,16,32,64,64)` in `test/20-triangle/gles2-triangle.c:65` and `test/80-glsl/glsl-test.h` |
| `glFinish`/`glFlush` reach the backend sync hook | `src/gl/gl_es2_impl.c:3037-3053` calls `c->backend_->sync_(c->backend_)` when set; the software path has no `sync_` and stays a no-op |
| `sync_` is no longer dead | `src/backend/aex_vulkan_backend.c` `vk_sync` and `src/backend/aex_d3d11_backend.c` `d3d11_sync` are reached from `Finish`/`Flush`; `test/64-vulkan-fence` counts the calls |
| Vulkan no longer serializes per flush | `vk_frame_submit` submits with `frame_fence_` and returns; `vk_wait_frame` waits and resets at `vk_frame_begin`, `vk_discard`, `vk_flush` and `vk_sync`; one-shot `vk_end_submit` still waits by design |
| C1 fence test | `mulle-sde test run 64-vulkan-fence/fence.c` → linux pass, golden `fence.stdout`, Windows skips; under `--platform linux --valgrind` → exit 0 (stderr carries only the environment's X11 auth notice and a valgrind ioctl warning) |
| valgrind found a uniform-name overflow | `sl_uniform_max_ra_name_length` had a duplicate `slrak_array` branch where `slrak_struct` belonged, so a struct member's name was never counted; `gl_DepthRange.near` (18 bytes) was written into a 15-byte buffer. Fixed in `src/compiler/sl_uniforms.c`; `62-vulkan-struct-uniform` is clean under valgrind |
| valgrind found a per-flush Vulkan leak | `vk_flush` called `vk_upload_buffer(..., 0, ...)`; a driver that partly succeeded left the first `VkDeviceMemory` unreachable when the fallback overwrote it. `vk_flush` now allocates the staging buffer directly and `vk_upload_buffer` frees on its error paths. `64-vulkan-fence` and the Vulkan suite are clean under valgrind |
| valgrind found uninitialised mipmap memory | `sampler_2d_set_storage` malloc'd a level and never zeroed the spare edge texel or row padding; `61-vulkan-mipmap` read the result back. Fixed with a `memset` in `src/gl/sampler_2d.c`; `61-vulkan-mipmap` and `63-vulkan-bench` are clean under valgrind |
| valgrind found an uninitialised sampler cache key | `sampler_2d_init` left `is_complete_`, `is_power_of_two_` and `content_revision_` unset; `vk_get_sampler` compares `content_revision_` on every draw. Fixed in `src/gl/sampler_2d.c` |
| valgrind found a texture re-upload leak | `sampler_2d_set_storage` overwrote `lvl->bitmap_` without freeing it; `96-unpack-premultiply` uploads one level twice and leaked 16 bytes. Fixed in `src/gl/sampler_2d.c`, with a backend flush first in `src/gl/gl_es2_impl.c` so a pending readback cannot write into the freed bitmap |
| re-specification regression test | `mulle-sde test run 67-texture-reupload/reupload.c` → linux pass, golden `reupload.stdout` (`texture re-upload OK`), Windows skips; under `--platform linux --valgrind` → exit 0. Draws into a texture-backed framebuffer, re-uploads level 0 before the frame is read back, then draws the texture to the default framebuffer and checks the sampled centre pixel is the new blue upload |
| descriptor-set layout covered every program | `67-texture-reupload` compiles a solid program first and a textured program second; the second program's sampler sits at a binding the first program never used. Before the fix the draw sampled `0 0 0 0`; `aex_vulkan_backend.c` now declares all 16 sampler bindings up front and the test reads `0 0 255 255` |
| full suite after C1 | `mulle-sde test` → all 78 linux tests pass, all 78 windows tests pass (16 skipped) |
| full suite under valgrind | from `test/`: `mulle-sde test --valgrind run --platform linux` → "All linux tests (78) passed successfully", exit 0, with `--error-exitcode=77` and leak checking on |
| C9 validate-program regression test | `mulle-sde test run 68-validate-program/validate.c` → linux pass, golden `validate.stdout` (`program validation OK`); under `--platform linux --valgrind` → exit 0. Covers `GL_VALIDATE_STATUS` before/after `ValidateProgram`, relink clearing it, unknown names, never-linked and failed-link programs, `ShaderBinary` error codes, and `LineWidth` rejection |
| C7 log-callback regression test | `mulle-sde test run 69-log-callback/log-callback.c` → linux pass, golden `log-callback.stdout` (`log callback OK`); under `--platform linux --valgrind` → exit 0. Covers a one-piece line, a multi-piece `glShaderSource` line, the debug callback firing once per latched error, and removing the callback |
| C2 capability descriptor regression test | `mulle-sde test run 98-caps/caps.c` → linux pass, golden `caps.stdout` (`capability descriptor OK`); under `--platform linux --valgrind` → exit 0. Walks every row of `src/gl/gl_es2_caps.c` and asserts `GetIntegerv`/`GetFloatv`/`GetBooleanv`/`GetString` return the table's values (and write nothing past `count_`), that the extension string is exactly the set `gl_es2_caps_has_extension` accepts with near-misses rejected, that the ES2 minimums and the derived relations hold, and that an unknown name raises `GL_INVALID_ENUM` |
| C9 found a corrupt shader program ring | `sl_program_attach_shader` inserted a second program into a shader's circular program list without linking its neighbours; `gl_es2_ctx_cleanup` then wrote into a freed program (`Invalid write of size 8` in `sl_program_detach_shader`). Fixed in `src/compiler/sl_program.c`; `68-validate-program` is clean under valgrind |
| C9 found a re-link register leak | `sl_program_link` allocates a register slab per link; re-linking overwrote the slab and exec-chain pointers without freeing them. `68-validate-program` relinks and valgrind reported 4 definite losses. Fixed in `src/shader/sl_execution.c`; the test is clean under valgrind |

**Toolchain**

| Claim | Check |
|---|---|
| libFuzzer + ASAN work here | `clang -fsanitize=fuzzer,address … && ./a.out -runs=10` → ran, `Done 10 runs`; clang 21.1.8 |
| fuzz campaign clean | `fuzz_glsl_compile -runs=100000` with `ASAN_OPTIONS=detect_leaks=1` → `Done 100000 runs`, no crash, no leak |
| the two crashes were real | 60 k-input run aborted in `parse_init_declarator_list` / `sl_parameter_cleanup`; minimized to `vec2 a,` and `vec4 log` |
| prototype-then-definition leak repro | `float f(float x); float f(float x){return x;}` → ASAN `Direct leak of 400 byte(s) … sl_frame_alloc_function`; now clean |
| incompatible-initializer leak repro | `void main(){int x=vec2(1.0,2.0);}` → valgrind definite loss in `sl_stmt_alloc` + `sl_expr_alloc_variable`; now clean |
| one-line column fix | 16 000 statements one line: >60 000 ms → 60 ms on a `-O2` build; one per line 364 ms → 70 ms |
| type-checker memoization | 16 000-term `+` chain: 22 101 ms → 30 ms; the doubling series turned from ~4× to ~2× per step |
| nesting crash, before | 40 000-term chain / 40 000 nested parens → SIGSEGV; `gdb` backtrace in `sl_expr_validate_div_sub_add` (chain) and `parse_assignment_expression` (parens) |
| nesting crash, after | both exit 0 and report `expression is nested too deeply`; a 500-term chain still compiles |
| `test/80-glsl/glsl-pathological.c` | 4/4 handled; full suite 73/73 linux, 73/73 windows (14 skipped) |
| link harness finds the third crash | `./fuzz_glsl_link -dict=glsl.dict corpus` → SEGV in `sl_expr_type_uncached` on a seeded run (`MS: 0`), minimized to `void main(){foo(a*b);}` |
| untyped-operand crash is the guard | four candidates (`foo(a*b)`, `a+b`, `a/b`, `a-b`) crash the pre-fix object (`sl_expr_type_uncached`) and all four return under the guard |
| link harness finds the fourth crash | same run → SEGV in `sl_stmt_free_list` ← `parse_statement_with_scope`; pre-fix object crashes on `void main(){if(1)`, fixed object returns |
| F1c/F1d regression cases | `mulle-sde test run test/80-glsl/glsl-fuzz.c` → 11/11, golden `glsl-fuzz.stdout` |
| both fuzzers, final campaigns | `fuzz_glsl_link` 27 288 execs, cov 2420/ft 6145, 448 units; `fuzz_glsl_compile` 22 887 execs, cov 2282/ft 6558, 466 units — no new crash or artifact after the F1c/F1d fixes |
| context API not exported from the Windows DLL, before | PE export table of `test/dependency/windows/Debug/bin/libmulle-aex-gl.dll` parsed: 163 symbols, none of `gl_es2_ctx_init` / `gl_es2_ctx_cleanup` / `gl_es2_ctx_complete_initialization` / `gl_es2_ctx` / `gl_es2_ctx_dont_lock` / `gl_es2_ctx_release` / `tc_set_context` / `tc_get_context` / `tc_get_default_context` / `gl_es2_ctx_get_normalized_scissor_rect` |
| context API exported from the Windows DLL, after | same parse: 175 symbols, all 12 present. The declarations now carry `GL_ES2_DECL_SPEC`, which moved to `src/gl/gl_es2_impl_types.h` so `gl_es2_context.h` and `thread_context.h` both see it |
| headers were not self-contained | `#include <mulle-aex-gl/gl_es2_context.h>` alone failed: `src/util/named_object_table.h` used `size_t` without `<stddef.h>`; guarded `<stddef.h>` includes added to `named_object_table.h`, `data_buffer.h`, `sl_program.h`, `sampler_2d.h`, `aex_backend.h`, `gl_es2_context.h` (`rasterizer.h` already had one) |
| multi-context test | `mulle-sde test run 97-multi-context/multi-context.c` → linux and windows both pass, golden `multi-context.stdout`; under `--platform linux --valgrind` → exit 0, empty stderr |
| full suite after the promotion | `mulle-sde test` → all 73 linux tests pass, all 73 windows tests pass (14 skipped) |
| format handling was spread over five switches | `CopyTexImage2D` (`src/gl/gl_es2_impl.c:1856`), `TexImage2D` (`:6388`), `TexSubImage2D` (`:7094`), `ReadPixels` (`:5884`), `RenderbufferStorage` (`:6018`); `GL_RGB` mapped to `s2d_rgb` in `CopyTexImage2D` but `s2d_rgba` in `TexImage2D` |
| one format table | `src/gl_es2_format.{c,h}`: three static tables plus `gl_es2_format_for_*`, `gl_es2_format_*_row_count`/`_row_at`, `gl_es2_format_transfer_error`, `gl_es2_format_readback_error`, `gl_es2_format_blit_for_components`, `gl_es2_format_bytes_for_components` |
| format table test | `mulle-sde test run 99-format-table/format-table.c` → linux and windows both pass, golden `format-table.stdout`; under `--platform linux --valgrind` → exit 0, empty stderr |
| format table test covers every row | walks 5 texture rows, 8 transfer rows, 9 renderbuffer rows; checks lookup-vs-iteration agreement, helper agreement, duplicate internalformats, error helpers vs flags, and each entry point's acceptance |
| storage unification proven | `test/99-format-table` uploads an RGB texture and copies an RGB texture, attaches both and compares readback; the copy path produced 3-byte RGB before the table |
| `AEX_SHOW_ORIGINAL_BUG` still builds | `cc -fsyntax-only -DAEX_SHOW_ORIGINAL_BUG -Isrc -Itest/dependency/Debug/include src/gl/gl_es2_format.c` → exit 0 |
| format functions exported | Windows PE export table: 188 symbols, all 13 `gl_es2_format_*` present; Linux `.so`: `nm -D` shows all 13 |
| `blitter.h` was not self-contained | `#include <mulle-aex-gl/gl_es2_format.h>` alone failed on `blitter.h` using `size_t`; guarded `<stddef.h>` added to `src/raster/blitter.h` |
| full suite after the format table | `mulle-sde test` → all 73 linux tests pass, all 73 windows tests pass (14 skipped) |

**MulleUI**

| Claim | Check |
|---|---|
| governing plans and their dates | `../MATCHPLAN-WEBGL1.md`, `../MATCHPLAN-AEXGL-ACCELERATION.md`, `../MATCHPLAN-SOFTWARE-RENDERER.md`, `../MATCHPLAN-WEBGL1-NATIVE-GLES2.md` — all present |
| native providers call real `gl*` | `MulleGraphicsWebGL/demo-uios/src/native-provider.h`, `MulleGraphicsWebGLJS/demo/src/native-gles2-provider.h` |
| `aexgl_has_extension` / per-backend capability seam | `MulleGraphicsWebGL/src/mulle-webgl-surface-aexgl.c:892` |
| WebGL surface calls `tc_set_context` on every bind | `MulleGraphicsWebGL/src/mulle-webgl-surface-aexgl.c:67,188,222,274,315` |
| declined capabilities are deliberate | `MulleGraphicsWebGLJS/test/98-caps` |
| Khronos suite is ours, not virglrenderer's | `MulleGraphicsWebGLJS/demo/upstream/` (WebGL 1.0.3 + three r79); `results.json` = 43/45 |
| EGL shim priced at ~4–8 days | `ANALYSIS-APITRACE-SUPPORT.md:24`, `:105` |
| dependency not committed | `MulleGraphicsWebGL/README.md:149-152`; `MulleGraphicsWebGL/.mulle/etc/sourcetree/config:4` |
| shader-detach crash report | `../MulleCGNanovgGL/BUGREPORT-aex-gl-shader-detach.md` |
| no `.github/workflows` in MulleUI project dirs | glob `*/.github/workflows/*`: none |

---

## §9 Housekeeping note

The `node` tool was added to `MulleGraphicsWebGLJS` (`.mulle/etc/env/tool.linux`)
during the abandoned Khronos excursion. It is harmless but unrelated to anything
in this list. Remove it with `mulle-sde tool remove node` in that project if it is
not wanted.

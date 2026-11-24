# dEQP-GLES2 against the EGL shim

`deqp-gles2` is the GLES2 module of Khronos's [VK-GL-CTS]. The surfaceless
target is the interesting one here: it `dlopen`s `libEGL.so`, calls plain
`eglGetDisplay(NULL)`, and — because the shim advertises
`EGL_KHR_get_all_proc_addresses` — resolves every ES2 core entry point through
`eglGetProcAddress`. No `libGLESv2` and no window system are involved, which is
exactly the shape of the opt-in `AEX_EGL` shim.

[VK-GL-CTS]: https://github.com/KhronosGroup/VK-GL-CTS

## Build the shim, then dEQP

``` sh
cd test
mulle-sde -DCMAKEFLAGS='-DAEX_EGL=ON' test craft
```

That leaves `libEGL.so` in `test/dependency/Debug/lib`. Then:

``` sh
test/deqp/build-deqp.sh
```

It clones VK-GL-CTS (default `${TMPDIR:-/tmp}/vk-gl-cts-gles2`, override with
`DEQP_SRC`), applies `vk-gl-cts-gles2-only.patch`, and builds
`build-surfaceless/modules/gles2/deqp-gles2`.

The patch exists because VK-GL-CTS builds Vulkan, GLSLang, SPIR-V, Amber and
the Vulkan SC pieces even when only an ES2 module is asked for, and the
surfaceless platform has a `vk::Platform` member. The patch removes all of that
from the build; the GLES2 module does not use any of it. It is written against
commit `05ca62dcffe1353d8e058a6a9d759e3fa1007449`; pin `DEQP_REV` to that if you
want the build to stay reproducible.

## Run

``` sh
test/deqp/run-deqp.sh                                  # dEQP-GLES2.info.*
test/deqp/run-deqp.sh 'dEQP-GLES2.functional.buffer.*'
test/deqp/run-deqp.sh 'dEQP-GLES2.info.*,dEQP-GLES2.functional.buffer.*'
```

The script exits non-zero when any case failed, and prints the failing cases.
`dEQP` itself exits 0 either way.

Three flags are not optional and the script always passes them:

| Flag | Why |
|---|---|
| `--deqp-gl-config-name=rgba8888d32s8ms0` | The shim has one config: RGBA8, 32-bit depth, 8-bit stencil. 8 is the stencil depth real ES 2.0 devices and dEQP's own reference code assume. dEQP accepts it in `eglChooseConfig` (`32 >= 24`, `8 >= 8`) but then post-filters candidates with **exact** equality (`tcuSurfacelessPlatform.cpp`), so its default `rgba8888d24s8ms0` request finds nothing on the depth size. `d32` and `s8` parse. |
| `--deqp-surface-width=256 --deqp-surface-height=256` | dEQP's `DONT_CARE` surface size is `-1x-1`, and a negative pbuffer side is refused (as the EGL spec requires). |
| `--deqp-surface-type=pbuffer` | The shim has no window or pixmap surfaces. |

`run-deqp.sh` changes into the module directory before running: deqp-gles2
loads its shader and data files relative to it.

Point `AEXGL_LIBDIR` at a snapshot of `test/dependency/Debug/lib` when a run
must not race a rebuild — the shim stays mapped for the length of the run, and
overwriting a mapped `.so` is a good way to get a bogus result.

## Status

Run against the committed shim (commit `2247525`), the whole
`dEQP-GLES2.functional.shaders.*` group:

| | |
|---|---|
| cases | 10252 |
| pass | 10201 |
| not-supported | 51 |
| fail | 0 |

`run-deqp.sh` counts dEQP's `Fail` and its `QualityWarning` alike as failures;
there are none of either. The 51 not-supported are dEQP's own verdict on what
the shim reports about itself (below), not failures that were waived or cases
that were skipped. Two full runs were compared case for case and did not
differ, which matters because dEQP's image comparison is not perfectly stable
and a single run can flatter or slander a change.

No group failed. Three are short of their total by exactly the not-supported
cases between them:

| Slice | Result |
|---|---|
| `shaders.operator.*` | 2949/2949 |
| `shaders.random.*` | 1861/1900 |
| `shaders.matrix.*` | 738/738 |
| `shaders.swizzles.*` | 648/648 |
| `shaders.loops.*` | 625/625 |
| `shaders.indexing.*` | 568/568 |
| `shaders.preprocessor.*` | 532/532 |
| `shaders.conversions.*` | 524/524 |
| `shaders.constant_expressions.*` | 463/463 |
| `shaders.functions.*` | 271/271 |
| `shaders.invalid_implicit_conversions.*` | 256/256 |
| `shaders.keywords.*` | 188/188 |
| `shaders.struct.*` | 102/102 |
| `shaders.constants.*` | 81/81 |
| `shaders.scoping.*` | 78/82 |
| `shaders.linkage.*` | 58/58 |
| `shaders.texture_functions.*` | 12/20 |

The counts behind the 51 are all not-supported: `random.*` 39,
`texture_functions.*` 8, `scoping.*` 4. A group reading `n/n` is complete; a
group that is short is short by exactly its share of that 51.

This group is a superset of the mustpass list. The GLES2 mustpass lists 10101
of these 10252 cases; the 151 it leaves out are `invalid.*` and other negative
cases it does not require. Those 10101 cases agree case for case with the
separate mustpass run recorded in the project README.

The matrix and indexing groups are the ones that were not clean a day earlier;
the register-indirection bugs behind both are pinned against regressions in
`test/112-matrix-ops`, which reads the shape of a matrix column back out of a
rendered pixel.

### The 26 failures, and what they were

All 26 now pass; the run above has none. They are written down because each one
names an invariant the shim now holds, and because the first two clusters were
the shim *accepting* something the spec forbids rather than computing a wrong
answer. Every expectation below is dEQP's own, quoted from the case data.

`linkage.*` — 8, from `data/gles2/shaders/linkage.test`:

- `invalid_varying_type_bool` ("boolean varying used") and
  `invalid_varying_type_int` ("integer varying used"), both `expect
  compile_fail`: a `varying` may only be float, vec, mat or an array of those.
  The shaders compiled and dEQP's link then failed on them, which is why it
  grades these two a quality warning rather than a plain failure.
- `invalid_varying_type_struct` ("struct varying used"), `expect compile_fail`.
  Compiled and linked.
- `uniform_struct_precision_conflict_1..4` ("Vertex side struct has highp,
  fragment side struct mediump", and three more precision pairs), `expect
  link_fail`: the same uniform struct declared at a different precision in the
  two shaders. Both linked.
- `varying_illegal_usage_1` ("varying not declared in vertex shader, but
  statically used in fragment shader"), `expect link_fail`. Passed.

`texture_functions.invalid.*` — 4, from
`data/gles2/shaders/invalid_texture_functions.test`, all `expect compile_fail`:

- `texture2d_bias_in_vertex`, `texturecube_bias_in_vertex` —
  `texture2D(s, uv, bias)` / `textureCube(s, vec3, bias)` in a *vertex* shader.
- `texture2dlod_in_fragment`, `texturecubelod_in_fragment` —
  `texture2DLod(s, uv, lod)` / `textureCubeLod(s, vec3, lod)` in a *fragment*
  shader.

`preprocessor.*` — 14, engine-side; see below.

### The 51 not-supported

They are the fixed capability table, not a skip list. ES 2.0 lets an
implementation have zero vertex texture units, and the shim reports
`GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS = 0`, so:

- 39 `shaders.random.texture.vertex.*` stop with "Shader requires 1 sampler(s).
  Implementation supports 0" — dEQP reads the reported limit.
- 8 `shaders.texture_functions.vertex.*` stop with "Vertex shader texture access
  is not supported" — dEQP's own check, same underlying fact.

The remaining 4 are `shaders.scoping.valid.while_condition_variable_hides_*`,
which dEQP's own `scoping.test` guards with `require full_glsl_es_100_support`:
the case declares a variable inside a `while` condition, ESSL 1.00 makes a
while condition an expression, and the shim rejects the declaration. dEQP,
seeing compilation fail, assumes the implementation does not implement the full
GLSL ES 100 and grades the case not-supported rather than failing it. This is
the one place where the two disagree about what is valid, and dEQP's escape
hatch happens to land on the right side of it.

### The EGL layer

It is holding up: display/config/context/surface lifetime, make-current, and
the 142-name `eglGetProcAddress` table all work. Three shim bugs were found and
fixed on the way in: `eglGetError` reported `0` instead of `EGL_SUCCESS`
(`0x3000`) for a fresh thread, a non-zero `EGL_CONTEXT_FLAGS_KHR` was not
handled at all (dEQP always sends the attribute, with `0`), and
`eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS)` answered the empty string, so
dEQP fell back to `dlopen("libGLESv2.so")` instead of `eglGetProcAddress`.

### How it got here

The first full `shaders.*` run (2026-11-23) failed `shaders.constants.*` at
47/81 and had `shaders.builtin_variable.*` failing image comparison. Both root
causes were reproduced with a standalone probe (draw a full-screen triangle,
`ReadPixels` the centre pixel):

- A `const`-qualified variable evaluated to zero:

  ``` glsl
  const float c = 0.5;
  varying float v;
  void main() { v = c; }              // rendered 0.0
  ```

  `float c = 0.5;` (non-const) rendered `0.5`, and `10.0 / 20.0` (literal
  folding) also rendered `0.5`.

- `bool == bool` was false:

  ``` glsl
  bool b = true;
  bool r = (b == true);               // r was false
  ```

  while `float == float`, `float <= float` and `int == int` all worked.

Both are fixed (see the commit log), and `shaders.constants.*` and
`shaders.builtin_variable.*` — the `gl_Max*` comparisons and `pointcoord`
included — are clean now as well.

## `functional.shaders.preprocessor.*`

Run against the committed shim (commit `2247525`):

| | |
|---|---|
| cases | 532 |
| pass | 532 |
| not-supported | 0 |
| fail | 0 |

The GLSL preprocessor belongs to `mulle-cpp-engine`; the shim reaches it through
the adapter in `src/compiler/pp/pp.c` and only sees the engine's output token stream, so
directive-level strictness is the engine's business. 118 of the 532 failed
before this round, and another 14 after the first five reports landed. All of it
is engine-side: the shim has no preprocessor code of its own.

**This is the one group whose result is not self-contained in this
repository.** The engine fixes live in the sibling `mulle-cpp-engine` checkout,
and the shim only sees them after the dependency is rebuilt from it:

``` sh
cd test
mulle-sde test clean tidy
mulle-sde -DCMAKEFLAGS='-DAEX_EGL=ON' test craft
```

`clean tidy` is what makes this work: the dependency is re-stashed from the
sibling `mulle-cpp-engine` / `mulle-cpp-lexer` checkouts, so without it the shim
keeps linking the previously built `libmulle-cpp-engine.so` and the fixes
appear to do nothing — which looks exactly like the shim ignoring them. A build
that skips this still shows the 14.

Those last 14 were seven inputs, all of them engine-side and none of them
shim-side. They are written down because each names a rule the engine now
enforces; they were filed with reproductions in
`BUGREPORT-glsl-preprocessor-residuals.md` in the engine worktree:

| dEQP case | cause |
|---|---|
| `function_definitions.function_definition_with_comments` | trailing comment becomes part of a macro parameter name |
| `function_redefinitions.function_redefinition_2` | same, plus a redefinition rule that must be whitespace-sensitive |
| `object_redefinitions.invalid_object_whitespace` | that same rule: `(AAA - 1.0)` vs `(AAA- 1.0)` must be an error |
| `builtin.invalid_line_file_1`, `_3` | `#line` accepts a non-integer source-string-number and trailing tokens |
| `invalid_conditionals.tokens_after_endif` | trailing tokens after `#endif` are not seen when the region closed is inactive |
| `predefined_macros.line_2` | gcc and clang disagree where a `__LINE__` in a replacement list gets its line; dEQP follows clang |

Nothing is in a skip list. The one case that is a decision rather than a repair is
`line_2`: C11 6.10.8.4 says only "the presumed line number of the current source
line", gcc answers with the line of the macro name and clang with the line of the
closing parenthesis, and dEQP follows clang.

`__FILE__` needs no shim help: ESSL 1.00 §3.4 gives it an integer value, and the
engine's GLSL dialect now expands `__FILE__` — and the second operand of
`#line` — to the source-string-number, so the adapter passes numbers on and a
string token in the engine's output can only be one the shader spelled out.
`test/80-glsl/glsl-preprocessor.c` pins `float(__FILE__)`, `#line 1 10`, and
`test/80-glsl/glsl-reject.c` pins the string literal still being a syntax error.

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

## Status

Run on 2026-11-23 with the shim built from this tree:

| Slice | Result |
|---|---|
| `dEQP-GLES2.info.*` | 6/6 |
| `dEQP-GLES2.functional.buffer.*` | 49/49 |
| `dEQP-GLES2.functional.shaders.constants.*` | 47/81 |

The failures are driver bugs, not shim bugs, and none of them is in a skip
list — a skip list is for things the fixed capability table rules out
(compressed textures, NPOT, float textures, instancing, window surfaces), not
for hiding these. Two root causes were reproduced with a standalone probe
(draw a full-screen triangle, `ReadPixels` the centre pixel):

**`const`-qualified variables evaluate to zero.**

``` glsl
const float c = 0.5;
varying float v;
void main() { v = c; }              // renders 0.0
```

`float c = 0.5;` (non-const) renders `0.5`, and `10.0 / 20.0` (literal folding)
also renders `0.5`. This accounts for the `const_float_*` failures in
`shaders.constants.*`, including `const_float_scope_shawdowing_*` and
`const_float_from_vec[234]_*`.

**`bool == bool` is false.**

``` glsl
bool b = true;
bool r = (b == true);               // r is false
```

`float == float`, `float <= float` and `int == int` all work, and a
`uniform bool` reaches `vec4(bool)` correctly. This accounts for `bool_0_*` and
`bool_1_*`.

Two further failures seen in the shaders slice:

- `shaders.builtin_variable.*` compare `gl_Max*` builtins against
  `glGetIntegerv` in a shader; they fail image comparison on the same
  const/bool paths.
- `shaders.builtin_variable.pointcoord` stops with
  `Invalid GL_ALIASED_POINT_SIZE_RANGE`: the fixed capability table reports a
  minimum point size of `0`, and dEQP rejects a range whose low end is not
  positive.

The EGL layer itself is holding up: display/config/context/surface lifetime,
make-current, and the 142-name `eglGetProcAddress` table all work. Three shim
bugs were found and fixed on the way in: `eglGetError` reported `0` instead of
`EGL_SUCCESS` (`0x3000`) for a fresh thread, a non-zero `EGL_CONTEXT_FLAGS_KHR`
was not handled at all (dEQP always sends the attribute, with `0`), and
`eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS)` answered the empty string, so
dEQP fell back to `dlopen("libGLESv2.so")` instead of `eglGetProcAddress`.

## `functional.shaders.preprocessor.*`

Run on 2026-11-24 against `libsnap21`:

| | |
|---|---|
| cases | 532 |
| pass | 518 |
| not-supported | 0 |
| fail | 14 |

The GLSL preprocessor belongs to `mulle-cpp-engine`; the shim reaches it through
the adapter in `src/pp/pp.c` and only sees the engine's output token stream, so
directive-level strictness is the engine's business. 118 of the cases failed
before this round. They were filed as five reports in that worktree and all five
are accepted and in effect — but only after the dependency is rebuilt from it:

``` sh
cd test
mulle-sde test clean tidy
mulle-sde -DCMAKEFLAGS='-DAEX_EGL=ON' test craft
```

`clean tidy` is what makes this work: the dependency is re-stashed from the
sibling `mulle-cpp-engine` / `mulle-cpp-lexer` checkouts, so without it the shim
keeps linking the previously built `libmulle-cpp-engine.so` and the fix appears
to do nothing.

The 14 that are left are seven inputs, all of them engine-side and none of them
shim-side; they are filed with reproductions in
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

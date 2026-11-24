# Analysis: the narrow EGL shim

Status: **implemented, opt-in** (`src/egl_impl.{c,h}`, `test/100-egl`).
Scope: what `AEX_EGL` builds, what it deliberately does not, and what is left
before piglit or deqp can be pointed at it.

## What it is

A small EGL object model plus a complete `eglGetProcAddress` table, compiled
into `libmulle-aex-gl` only when the CMake option `AEX_EGL` is ON:

```sh
cd test
mulle-sde -DCMAKEFLAGS='-DAEX_EGL=ON' test craft
mulle-sde test run 100-egl/egl.c
```

With the option on, the same object files also produce a self-contained
`libEGL.so.1` plus the `libEGL.so` development symlink, installed next to
`libmulle-aex-gl`. That is the artifact the suites load: this project's normal
artifact is static, and a static archive cannot be `dlopen`ed. It is a copy, not
a facade — the suite finds `eglGetDisplay`, the whole object model and every GL
entry point inside that one file, with no `libmulle-aex-gl.so` needed at
runtime. Nothing is built or installed unless `AEX_EGL` is ON.

The default build compiles `src/egl/egl_impl.c` to an empty translation unit and
exports no `egl*` symbol, so nothing changes for existing consumers. The
Windows leg of `test/100-egl` is skipped (`egl.skip.windows`): the shim is for
the headless Linux path, and PE/COFF has no weak undefined symbols for the
probe.

It exists so a suite that insists on EGL can create a context and render. It
is the gate that `ACTION-LIST.md` §4 priced at 4–8 days; this is the low end of
that estimate (surfaceless/pbuffer only, one config).

## The contract

One display, one config, any number of contexts and pbuffers.

| Piece | Behaviour |
|---|---|
| Display | one static default display; `EGL_DEFAULT_DISPLAY` only; version 1.4 |
| Extension | `EGL_KHR_surfaceless_context` and `EGL_KHR_get_all_proc_addresses`; nothing else |
| Config | one: RGBA8 (32-bit buffer), 32-bit depth, 8-bit stencil, `EGL_PBUFFER_BIT`, ES2 renderable/conformant, no multisample |
| Surface | pbuffer only, size carried in the handle; window and pixmap surfaces are refused with the matching `EGL_BAD_NATIVE_*` |
| Context | ES2 only (`EGL_CONTEXT_CLIENT_VERSION` 2); share groups are `EGL_BAD_PARAMETER` |
| MakeCurrent | sizes the context's default framebuffer to the draw surface, or 1x1 when surfaceless; viewport/scissor are set only when the backing store is (re)created |
| SwapBuffers | a successful no-op: a pbuffer has nothing to present, the pixels are already in the framebuffer that ReadPixels reads |
| Errors | per-thread, cleared on read, exactly as EGL specifies |

Because the drawable *is* the context's default framebuffer, there is no pixel
copy at swap or make-current. That also means a surfaceless context renders
into a 1x1 default framebuffer; suites that use FBOs (virtually all of them)
never notice.

## eglGetProcAddress is the load-bearing piece

piglit and deqp resolve nearly every GL entry point at startup and abort on a
NULL for a core name. `src/egl/egl_impl.c` carries a table of all 142 GLES2 core
names from `src/GLES2/gl2.h`, each pointing at the matching
`aex_gl_es2_*` function. The signatures are ABI-identical by construction (that
is what the compile-time `#define` shim already guarantees), so the table
cannot drift from the C mapping: adding an entry point means editing `gl2.h`
and the table together, and `test/100-egl` walks the whole list.

Unknown names return NULL without raising an EGL error, which is the extension
mechanism. The core EGL entry points resolve through the same call too.

Because the table is complete, the shim advertises
`EGL_KHR_get_all_proc_addresses`, which is exactly the promise that
`eglGetProcAddress` can return core entry points rather than only extensions.
That is not decoration: dEQP checks for the name and, when present, resolves all
core functions through `eglGetProcAddress` instead of opening `libGLESv2`, so the
advertisement is what removes the need for a second shared object.

## What is deliberately absent

- **Presentation.** No window/pixmap surface, no REAL swap, no vsync. L0 (D1 in
  the action list) is still the work item for that.
- **Config variety.** One config. A test that asks for multisampling, 565, or a
  specific native visual gets zero configs and must skip.
- **Share groups.** `aex-gl` contexts are independent; creating with a share
  context is `EGL_BAD_PARAMETER` rather than a silent partial share.
- **EGL the API.** dEQP-EGL and general windowed applications are out of scope;
  this is an adapter for GLES2 suites, not a general EGL.
- **Platform extensions.** No `EGL_KHR_platform_*` / `EGL_EXT_platform_*`,
  `eglGetPlatformDisplay`, images, fences, or client buffers.

These refusals are the same choice as the fixed capability table in
`src/gl/gl_es2_caps.c`: the implementation advertises what it actually does, and
the test asserts the absences.

## dEQP-GLES2 runs (harness in `test/deqp`)

The shared object and the harness are both there. `-DAEX_EGL=ON` builds and
installs `libEGL.so.1.4.0` (SONAME `libEGL.so.1`, plus the `libEGL.so`
symlink); `test/deqp/build-deqp.sh` builds `deqp-gles2` from VK-GL-CTS with
`vk-gl-cts-gles2-only.patch`, and `test/deqp/run-deqp.sh` runs a case pattern
against the shim. See `test/deqp/README.md` for the invocation and the current
result table.

What dEQP needed from the shim beyond the first draft, all found by running it:

- `eglGetError` reported `0` for a fresh thread. `EGL_SUCCESS` is `0x3000`, so
  dEQP treated the first successful call as a failure. The thread state now
  starts at `EGL_SUCCESS`.
- `EGL_CONTEXT_FLAGS_KHR` (with value `0`) is in every dEQP context attribute
  list. It was refused as an unknown attribute. Zero flags are accepted;
  debug/robust/forward-compatible masks are still refused, because the shim
  cannot provide them.
- `eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS)` answered `""`.
  `EGL_KHR_get_all_proc_addresses` has two names: the display extension and
  `EGL_KHR_client_get_all_proc_addresses`. dEQP asks the **client** one before
  it looks at the display string, so an empty answer sent it down the
  `dlopen("libGLESv2.so")` path. The client string now carries
  `EGL_EXT_client_extensions EGL_KHR_client_get_all_proc_addresses`.

dEQP's surfaceless platform uses plain `eglGetDisplay(NULL)` (no platform
extensions), which this shim answers. It then post-filters the chosen configs
with **exact** equality on depth/stencil/samples
(`tcuSurfacelessPlatform.cpp`), so the default `rgba8888d24s8ms0` request
satisfies the EGL requirements (32 >= 24 depth, 8 >= 8 stencil) but is rejected
by that filter over the depth size. Run dEQP with
`--deqp-gl-config-name=rgba8888d32s8ms0` — the parser accepts `d32` and `s8` —
rather than teaching the shim a config that lies about its buffers. It also
needs `--deqp-surface-width/height=256`, because its `DONT_CARE` surface size is
`-1x-1`, and a negative pbuffer side is refused.

### What the first runs say about the library

The EGL layer holds: `dEQP-GLES2.info.*` is 6/6 and
`dEQP-GLES2.functional.buffer.*` is 49/49. `functional.shaders.constants.*` is
47/81, and the failures are driver bugs, reproduced outside dEQP with a
throw-away probe:

1. **`const`-qualified variables evaluate to zero.** `const float c = 0.5;
   v = c;` renders `0.0`, while `float c = 0.5; v = c;` renders `0.5` and
   literal folding of `10.0 / 20.0` is correct. That is the `const_float_*`
   class, including the `scope_shawdowing` and `from_vec[234]` cases.
2. **`bool == bool` is false.** `bool b = true; bool r = (b == true);` leaves
   `r` false, while `int == int`, `float == float` and `float <= float` work,
   and a `uniform bool` reaches `vec4(bool)` correctly. That is `bool_0_*` /
   `bool_1_*`.
3. `shaders.builtin_variable.*` compare `gl_Max*` against `glGetIntegerv`
   inside the shader and fail on the same const/bool paths.
   `shaders.builtin_variable.pointcoord` additionally stops with
   `Invalid GL_ALIASED_POINT_SIZE_RANGE`, because the capability table reports
   a minimum point size of `0`; dEQP rejects a range whose low end is not
   positive.

None of these belongs in a skip list. A skip list is for what the fixed
capability table rules out by design — compressed textures, NPOT, float
textures, instancing, window surfaces — and it has to point at the capability
table so it cannot become a place to hide a real bug. These are real bugs in
the library, and they are what the shader/limits work should address next.

## What is left

1. **piglit packaging.** It needs `include/EGL/egl.h` (this header) and a
   minimal `include/EGL/eglext.h`, plus an `egl.pc`, because it does
   `pkg_check_modules(EGL REQUIRED egl)` and links `-lEGL`.
2. **The piglit harness and its skip list.** Same shape as `test/deqp`, and
   the first run will cost a day or two of abort → patch → rerun.
3. **The library bugs above.** They gate any meaningful pass rate in
   `functional.shaders.*`, and they are independent of EGL.

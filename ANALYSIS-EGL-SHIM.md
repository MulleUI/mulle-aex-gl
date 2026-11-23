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

The default build compiles `src/egl_impl.c` to an empty translation unit and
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
| Config | one: RGBA8 (32-bit buffer), 32-bit depth, 16-bit stencil, `EGL_PBUFFER_BIT`, ES2 renderable/conformant, no multisample |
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
NULL for a core name. `src/egl_impl.c` carries a table of all 142 GLES2 core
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
`src/gl_es2_caps.c`: the implementation advertises what it actually does, and
the test asserts the absences.

## What is left before piglit/deqp run

1. **Packaging: the shared object exists, the dev files do not.** `AEX_EGL`
   now builds and installs `libEGL.so.1.4.0` with SONAME `libEGL.so.1` and the
   `libEGL.so` symlink (see `CMakeLists.txt`). A smoke test that only
   `dlopen("libEGL.so")`s it — the way dEQP does — resolves
   `eglGetDisplay`, reports `EGL 1.4`, advertises both extensions, picks the
   config, creates a pbuffer context, resolves `glClear`/`glReadPixels` through
   `eglGetProcAddress`, and reads back the cleared colour. Still missing for
   piglit's build:

   - `include/EGL/egl.h` (this header) and a minimal `include/EGL/eglext.h`;
   - an `egl.pc`, because piglit does `pkg_check_modules(EGL REQUIRED egl)`.

   No `libGLESv2` is needed. dEQP
   (`framework/platform/lnx/X11/tcuLnxX11EglDisplayFactory.cpp`) dlopens
   `libEGL.so` and, seeing `EGL_KHR_get_all_proc_addresses`, resolves the whole
   ES2 core set (exactly these 142 names, from `glwInitES20.inl`) through
   `eglGetProcAddress`; only without the extension does it open `libGLESv2.so`.
   piglit prefers `dlsym("libGLESv2.so.2")` and falls back to
   `eglGetProcAddress` (`piglit-dispatch-init.c`), so it works either way.
   Shipping a `libGLESv2` with no `gl*` symbols would not help; exporting `gl*`
   aliases is an optimization, not a requirement.

   dEQP's surfaceless platform uses plain `eglGetDisplay(NULL)` (no platform
   extensions), which this shim answers. It then post-filters the chosen
   configs with **exact** equality on depth/stencil/samples
   (`tcuSurfacelessPlatform.cpp`), so the default `rgba8888d24s8ms0` request
   matches at the EGL level (32/16 is "at least") but is rejected by that
   filter. Run dEQP with `--deqp-renderconfig=rgba8888d32s16ms0` — the parser
   accepts `d32` and `s16` — rather than teaching the shim a config that lies
   about its buffers.
2. **The harness.** Fetch/build piglit, point it at the shim, run a subset,
   collect the first missing query. That is the iterative part, not the EGL
   part.
3. **The skip list.** Compressed textures, NPOT, float textures, instancing and
   window configs fail by design. The list must name them and point at the
   capability table, so it never becomes a place to hide a real bug.

An honest first run is a day or two of abort → patch → rerun after (1) exists.
The shim itself is done and covered by `test/100-egl`.
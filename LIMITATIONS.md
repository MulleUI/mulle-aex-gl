# Known limitations

`mulle-aex-gl` is a from-scratch software OpenGL ES 2.0 implementation with an
opt-in headless EGL shim. This file is the list of what it does *not* do and of
the assumptions it makes, so that a reader can tell a deliberate capability gap
from a bug.

The code carries many `XXX`/`TODO` markers. The great majority of them are
performance notes (the rasterizer inner loops), dead code kept for reference
(`#if 0`), or upstream placeholders, and they are **not** this list. If
something is a capability gap it is written down here. Conversely, a marker
that this file does not mention is not a gap; where it looked like a gap, it
was checked:

- `src/gl/gl_es2_impl.c` carried an upstream `XXX` ("fill out `ss_front` and
  `ss_back` when the `glStencilXXX` functions have been implemented") directly
  above the code that fills out every field of both structs. The marker was
  stale and is gone.
- The `XXX` markers in `src/util/ref_range_allocator.c` are inside
  `ref_range_test()`, the file's own diagnostic self-test, not a shipped path.
- The `XXX` in `src/shader/sl_execution.c` is inside an `#if 0` block kept for
  reference.

## Capabilities deliberately absent

### OpenGL ES 2.0

| Absent | What that means |
|---|---|
| `GL_OES_depth_texture` | A texture cannot have a depth format. A framebuffer whose depth attachment is a texture is incomplete. `glReadPixels(..., GL_DEPTH_COMPONENT, ...)` *is* supported, but against a depth **renderbuffer** attachment and only with `GL_UNSIGNED_SHORT` / `GL_UNSIGNED_INT` (`src/gl/gl_es2_impl.c`, and the note in `gl_es2_caps.c`). |
| `GL_OES_packed_depth_stencil` | A renderbuffer is single-plane. `glRenderbufferStorage(GL_DEPTH24_STENCIL8, ...)` is accepted and `glGetRenderbufferParameteriv()` reports it back, but only the depth half is stored, and such a renderbuffer is never renderable: attaching it yields `GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT` rather than a silently stencil-less framebuffer. Combining the two would need a new 8-byte storage format plus matching blitter and rasterizer reads and writes (`src/gl/gl_es2_format.c`). |
| `GL_OES_texture_float` / `GL_OES_texture_half_float` | No float or half-float texture formats. |
| Multisampling | No MSAA. The EGL config reports `EGL_SAMPLES 0` and `EGL_SAMPLE_BUFFERS 0`. |

`GL_OES_texture_npot` is not listed because it is not needed: NPOT textures are
core in ES 2.0, with the core's restrictions.

The advertised extension set — `gl_es2_caps_extensions()` in
`src/gl/gl_es2_caps.c` — is the single source of truth for what *is* claimed.
As of this writing it is `GL_OES_depth24`, `GL_OES_depth32`,
`GL_OES_element_index_uint`, `GL_OES_fbo_render_mipmap`, `GL_OES_rgb8_rgba8`,
`GL_OES_standard_derivatives`.

### Formats

- The software framebuffer is RGBA8 (32-bit). Every color renderbuffer
  internalformat (`GL_RGB8`, `GL_RGBA8`, `GL_RGBA4`, `GL_RGB565`,
  `GL_RGB5_A1`) lands on that one layout, so an `RGB8` renderbuffer stores an
  alpha channel its format does not define and a read of it is undefined.
- Depth renderbuffers are 16- or 32-bit; stencil renderbuffers are 8- or
  16-bit.
- Texture upload and readback accept a fixed set of `(format, type)` pairs
  (`gl_es2_transfer_format_rows_` in `src/gl/gl_es2_format.c`). Notably
  `GL_LUMINANCE` and `GL_LUMINANCE_ALPHA` are uploadable but not readable
  through `glReadPixels`.

## The EGL shim

Everything below refers to the opt-in shim (`-DAEX_EGL=ON`, off by default).
It is an adapter for headless test suites (piglit, dEQP), not a general EGL
implementation. See the header comment in `src/egl/egl_impl.h` for the
contract it does meet.

- One display, one fixed config (RGBA8, 32-bit depth, 8-bit stencil).
- `pbuffer` and surfaceless contexts only. `eglCreateWindowSurface` and
  `eglCreatePixmapSurface` are refused rather than faked.
- No share groups, no multisample or alternate config, no debug,
  robust-access, or forward-compatible context. `EGL_CONTEXT_FLAGS_KHR` is
  accepted only as zero.
- `eglSwapBuffers` is a successful no-op, which is what a pbuffer promises.

## Threading

The shim assumes the ordinary EGL rule, and leans on it:

- A context is current on at most **one thread at a time**. Making the same
  context current on two threads at once is the one thing the shim does not
  defend against.
- The GL context lock serializes GL calls, but `eglMakeCurrent` releases it
  before calling into GL (`aex_egl_size_framebuffer`), because
  `context_set_framebuffer_storage` takes the lock itself. That
  unlock/relock window is safe only under the rule above.
- `eglTerminate` and `eglReleaseThread` detach only the **calling** thread's
  binding. A context that another thread made current stays current there;
  there is no cross-thread bookkeeping of current contexts.

The full note is at the top of `src/egl/egl_impl.c`.

The `gl_es2_context` lock itself is checked in debug builds: `gl_es2_ctx()`
records the owning thread in `lock_owner_`, and `gl_es2_ctx_dont_lock()` — which
by contract may only be reached with the lock held — asserts that the calling
thread is that owner. Build without `NDEBUG` to get the check.

## Shader compiler bounds

The GLSL ES 1.00 front end is hand-written and enforces two fixed depth bounds
(`src/compiler/glsl_es_1.c`):

- `GLSL_ES1_MAX_PARSE_DEPTH` (200): how deeply parentheses and nested
  sub-expressions may nest.
- `GLSL_ES1_MAX_EXPRESSION_DEPTH` (4096): the depth of the expression tree,
  which for a left-associative chain equals its operand count. It is really a
  stack budget: the later tree walks descend a chain recursively.

Both are bounds that a legal but pathological shader can hit; the compiler
reports "expression is nested too deeply" when it does.

## Where the truth lives

- `src/gl/gl_es2_caps.{c,h}` — the capability and extension tables the
  `glGet*` family answers from.
- `test/deqp/README.md` — how the shim is verified against dEQP-GLES2, and the
  library bugs that suite found. The `NotSupported` cases in the mustpass run
  are cases for capabilities the shim does not claim, i.e. the entries above.
- `ACTION-LIST.md` — the working list of fixes and unfinished items.

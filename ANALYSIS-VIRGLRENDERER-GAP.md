# Analysis: `mulle-aex-gl` vs `virglrenderer` — gap analysis

Status: analysis only, no code written.

Scope: what does
[virglrenderer](https://gitlab.freedesktop.org/virgl/virglrenderer) have that
`mulle-aex-gl` does not, what does `mulle-aex-gl` have that virglrenderer does
not, and which of those differences actually matter for this project's stated
job (a self-contained GLES2 backend for headless MulleUI rendering).

## Provenance of this document

| Side | Revision | Notes |
|---|---|---|
| `mulle-aex-gl` | `3b4ac88` (`experiment/register-alias`, 2026-11-21), clean tree | 843 commits |
| `virglrenderer` | `18dbf18` (`main`, 2026-11-19), version `1.3.0`, ABI `1.11.0` | upstream, shallow clone |

Method: both trees were read directly. Every quantitative claim below was
checked with a command against the checkout; the ones the conclusions depend on
are listed in the verification log at the end. Claims taken from upstream
documentation rather than from code are marked *(docs)*.

**Correction to an earlier summary in this session.** A first pass described
`mulle-aex-gl` as having "a single global context". That is wrong and the
section "The context model, correctly" below explains what is actually there.
It matters because that mistake would have produced the most misleading entry in
this whole comparison.

---

## TL;DR

1. **These are not the same category of software, so most of the "gap" is not
   missing work — it is missing purpose.** `mulle-aex-gl` *is* a GLES2
   implementation: it owns the compiler, the rasterizer and the API.
   virglrenderer *is not a GL implementation at all*: it is a host-side
   interposition layer that decodes a guest command stream and replays it on a
   real host GL/Vulkan/native-DRM driver. virglrenderer cannot render a triangle
   on a machine with no GPU; `mulle-aex-gl` can.
2. One genuine, large structural class of gap exists: **virglrenderer is built
   around resources, contexts, fences, capability negotiation and a command
   stream.** Of those five, `mulle-aex-gl` has only contexts, and only partially
   (see §4). They exist there to cross a process and a privilege boundary. We
   have no such boundary, so closing them wholesale would be wrong — but two of
   the five (fences, and a capability descriptor) have real value *inside* a
   single process and are the strong recommendations below.
3. The GL capability gap is one-to-two GL generations wide: virglrenderer's
   `vrend` targets **GL 3.3 core complete, extended through GL 4.5 / GLSL 4.50**
   *(docs: `docs/GL-status.txt`)* across 6 shader stages; we implement
   **GLES2 / GLSL ES 1.00, vertex + fragment only**. That is by design
   (`MATCHPLAN.md`: "GLES2 surface only for now", the `#version 100` path of
   `CAOpenGLLayer`).
4. **The one place the two projects are solving the same problem** is shader
   translation: `vrend_shader.c` (8,619 LOC) maps an IR to GLSL/ESSL, and our
   `aex_spirv_emitter.c` (2,206) + `aex_hlsl_emitter.c` (1,597) map our AST to
   SPIR-V/HLSL. Same class of problem, opposite ends: they consume a *foreign*
   IR from the guest and emit GLSL; we consume *our own* AST and emit GPU
   bytecode/source.
5. We have 142/142 GLES2 core entry points and a working software path; what we
   lack is **evidence**, not code. virglrenderer's correctness story is deqp +
   piglit in host and virt modes with checked-in expectations, run in CI. Ours is
   66 test directories with text goldens. That is the cheapest, highest-value
   thing on this list to close.
6. Along the way this analysis turned up three concrete defects that are not
   gaps: `glFinish()` did not wait for GPU work, the backend `sync_` hook was
   never called by anything, and the Vulkan backend serialized every flush with
   `vkQueueWaitIdle`. All three are fixed by C1 (see "Findings" and
   `ACTION-LIST.md`).

---

## 1. What each project actually is

**`mulle-aex-gl`** — an implementation. Fork of `kingletbv/aex-gl`, Apache-2.0,
C11, dependency-light. It contains:

- a hand-written GLSL ES 1.00 parser (`src/compiler/glsl_es_1.c`, 2,824 LOC) with the
  preprocessor delegated to `mulle-cpp-engine`,
- two levels of IR (`src/compiler/ir.c`, 4,220 LOC `sl_ir.c`) and a **software
  interpreter** over "execution chains" of up to 256 fragment lanes
  (`src/shader/sl_execution.c`, 4,820) — no JIT, no LLVM,
- a software rasterizer, clipper, blitter and sampler
  (`primitive_assembly.c` 3,606, `blitter.c` 3,477, `sampler_2d.c` 2,647,
  `rasterizer.c` 1,304),
- 240 builtin prototypes (`src/shader/builtins.c`, 11,792),
- two optional GPU backends behind a one-call seam: Vulkan (2,332) and D3D11
  (1,739), fed by an AST→SPIR-V and an AST→HLSL emitter.

**virglrenderer** — an interposition layer. ~151k LOC of C, meson build,
requires epoxy, libdrm, gbm, and optionally Vulkan. It contains:

- **`vrend`** (36,133 LOC) — receives *gallium* state plus **TGSI text** shaders
  from a guest Mesa driver, translates TGSI to GLSL/ESSL (`vrend_shader.c`,
  8,619) and replays everything on a host GL/GLES context through
  EGL/GLX/GBM winsys,
- **`venus`** (11,563) — a host-side Vulkan render server (`vkr_*`) driven by
  the venus wire protocol, plus a `proxy` client/server pair (1,827 + `server/`)
  for process or thread isolation,
- **`vdrm`** (18,021) — passthrough to native DRM drivers (msm, amdgpu, i915,
  asahi, panfrost),
- vendored Mesa `gallium`/`mesa` bits (27,281) for TGSI parsing and utility code,
- a ~50-function public C ABI (`virgl_renderer_*`) around a global
  resource table, a polymorphic context vtable, sync-file fences and capsets.

The relationship in one line: **virglrenderer needs a GPU driver underneath it;
`mulle-aex-gl` is the thing that would be underneath.**

There is no software rasterizer anywhere in virglrenderer's tree — the only
occurrence of "llvmpipe" outside a licence header is code in
`vrend_renderer.c:12449` that *hides* the string from the renderer name,
because glamor rejects it. The `venus-lavapipe` CI job reaches a software
rasterizer only by way of an *external* host Vulkan ICD. On a machine with no
GPU a virglrenderer context has nothing to render with. That is the gap that
runs the other way.

---

## 2. Side by side

| Axis | `mulle-aex-gl` | virglrenderer 1.3.0 |
|---|---|---|
| Role | GLES2 implementation (renders) | GL/Vulkan "virtual GPU" host renderer (forwards) |
| Who calls it | in-process C (`aex_gl_es2_*`), via `GLES2/gl2.h` shim for `gl*` | QEMU/vtest over virtio-gpu, via `virgl_renderer_*` |
| Public API | 142/142 GLES2 core entry points | ~50 resource/context/fence/cmd functions |
| Renders without a GPU | **yes** (software rasterizer) | no — needs a host GL, Vulkan or DRM driver |
| GL level | GLES2 / GLSL ES 1.00 | GL 3.3 core complete, extended to GL 4.5 / GLSL 4.50 |
| Shader stages | vertex, fragment (+ internal debug) | vertex, fragment, geometry, tess ctrl/eval, compute |
| Shader input | GLSL ES 1.00 **source**, own parser | **TGSI** (from guest Mesa) |
| Shader output | SPIR-V binary / HLSL source (own AST) | GLSL/ESSL source (`vrend_shader.c`) |
| Execution | software interpreter + CPU SIMD kernels | host GPU driver |
| GPU backends | Vulkan, D3D11 (own emitters) | host GL (EGL/GBM/GLX), host Vulkan (venus), native DRM (vdrm) |
| Objects | per-context `named_object_table` + `ref_range_allocator` | global `virgl_resource` table + context vtable |
| Contexts | multiple, EGL-shaped: TLS current context per thread + process-wide default fallback; no public create/bind API; untested | first-class: id-keyed global table, `virgl_context` vtable, capsets decide the type |
| Cross-context sharing | no | yes (resources are global, attach/detach per context) |
| Memory model | library-allocated CPU buffers are truth | dma-buf / opaque fd / shm / blobs / iovec, map/export |
| Sync | `glFinish`/`glFlush` call backend `sync_`; Vulkan uses one `VkFence`, waited at reuse points | sync-file fences, ctx0 + per-context fences, poll fds, mergeable fences |
| Capability negotiation | one fixed table in `gl_es2_caps.c` (`GetString`/`GetIntegerv`/…) | capsets (virgl1/2, venus, vdrm) + `virgl_caps_v1/v2` + per-context `SET_TWEAKS` |
| Wire protocol | none (one `struct aex_draw_params` per draw) | ~60 CCMDs + object decode bitfields + rings (venus) |
| Surfaces / EGL | none in tree | EGL (1,095), GBM (612), GLX (119) winsys |
| Out-of-process | no | yes (proxy + render server, process/thread/minijail) |
| Tracing | `AEX_DRAW_DUMP` BMP dump; host log/debug callbacks | percetto/perfetto/sysprof backends, log + debug callbacks |
| Correctness evidence | 71 test dirs / 78 test `.c` / 46 golden `.stdout` + software-vs-GPU parity tests | deqp + piglit host **and** virt in CI with checked-in expectations; fuzzers; `check` unit tests; valgrind |
| Build | mulle-sde → CMake, deps: mulle-core, mulle-cpp-engine | meson, deps: epoxy ≥ 1.5.4, libdrm ≥ 2.4.50, gbm ≥ 18, Vulkan (dlopen), venus-protocol, vendored Mesa |
| LOC | ~101.6k (89.9k C + 11.7k headers) | ~151.4k C (incl. vendored Mesa) + ~8k shell/build |

---

## 3. Component mapping — who plays the same role

Only a handful of rows are true matches; the rest are "no counterpart" or a
partial match in the same slot.

| Function | virglrenderer | `mulle-aex-gl` | Match quality |
|---|---|---|---|
| ES2 API surface | guest Mesa (not in repo) | `gl_es2_impl.c` (9,081 LOC, 142 entry points) | we own it, they don't |
| Shader front end | `tgsi_*` in `gallium/auxiliary` (vendored Mesa) | `glsl_es_1.c` + `pp/` + `sl_*` | same slot, different IR |
| Shader back end | `vrend_shader.c` → GLSL/ESSL | `aex_spirv_emitter.c`, `aex_hlsl_emitter.c` | **closest real analogue** |
| Rasterize / execute | host driver | `primitive_assembly.c` + `rasterizer.c` + `sl_execution.c` | we own it, they delegate |
| Blit | `vrend_blitter.c` (922, GL-shader blits) | `blitter.c` (3,477, software) | same purpose, different substrate |
| Format table | `vrend_formats.c` (929, `tex_conv_table`) | inline in `sampler_2d.c` / `gl_es2_impl.c` | comparable, ours is ad hoc |
| Command decode | `vrend_decode.c` (2,169, CCMD stream) | `aex_draw_params.c` (builds one struct per draw) | not a match |
| Resource model | `virgl_resource.{c,h}`, blobs, iovec | — | **no counterpart** |
| Context vtable | `virgl_context.{c,h}` + capsets | `struct gl_es2_context` + TLS current context | partial match, see §4 |
| Fences | `virgl_fence.{c,h}`, rings | — | **no counterpart** |
| Winsys / surfaces | `vrend_winsys_{egl,gbm,glx}.c` | — | **no counterpart** |

---

## 4. The context model, correctly

This is the correction, stated carefully because it changes a gap entry.

`mulle-aex-gl` **supports multiple GLES2 contexts**. What it has is:

- a per-thread *current* context via TLS (`tc_set_context` / `tc_get_context`,
  `src/gl/thread_context.c`),
- a lazily created, process-wide **default context** used when the calling thread
  has no current context (`tc_get_default_context`, cleaned up via `atexit`),
- per-context locking (a `mulle_thread_mutex_t` taken and released around the
  body of `gl_es2_ctx()`),
- and a deliberate EGL shape. The comment in `gl_es2_context.c:1046-1050` is
  unambiguous:

  > No context set on the current thread; find or create the default context,
  > and return that instead. Note that we don't *set* it as the thread's
  > context because we'd like to reflect (from an EGL perspective) that the
  > current context is "none", and GL calls on "none" are GL calls on the
  > default context.

- plus an `is_egl_context_` flag whose comment says "EGL will override this if
  we're called from there" (`gl_es2_context.c:562`).

So the default context is a **fallback for "no current context"**, exactly as
the EGL idea of a null current context works — not the only context. What is
actually missing is narrower and more precise than "one global context":

| EGL/virgl concept | Status here |
|---|---|
| Multiple context objects | **present in machinery**: `gl_es2_ctx_init()` + `gl_es2_ctx_complete_initialization()` on a caller-owned `struct gl_es2_context` |
| Make current / bind per thread | **present**: `tc_set_context()` |
| Null-current-context semantics | **present**: falls back to default context |
| Supported public API to create/bind a context | **missing**: `aex_gl_es2_context_init()` initialises the *current* context, it does not create one; the create/bind functions live in private headers (`gl_es2_context.h`, `thread_context.h`) and are not `GL_ES2_DECL_SPEC`, so on a Windows DLL they are not exported |
| Share groups / cross-context object sharing | **missing**: objects live in per-context `named_object_table` + `ref_range_allocator`; nothing is shared between contexts |
| Display / config / surface layer | **missing**: no EGL files in tree |

Practical consequence: multi-context rendering is reachable today for anyone
including the private headers (which *are* installed — see `cmake/reflect/_Headers.cmake`,
73 private headers plus the one public `src/mulle-aex-gl.h`), but it is
**untested**: `tc_set_context` appears nowhere in `test/` or `demo/`, and no test
directory uses threads. So the honest entry is "mechanism exists, is
EGL-shaped, and has no coverage and no public entry point" — not "single global
context".

Compare virglrenderer: contexts are first-class (`virgl_context` vtable, id-keyed
global table, `attach_resource`/`detach_resource` per context, `submit_cmd`,
`fence_retire`), created through `virgl_renderer_context_create[_with_flags]`
dispatching on capset id. The difference that remains is *sharing* and
*externality*, not multiplicity.

---

## 5. Gap inventory

Legend: **GAP** = worth closing · **SCOPE** = deliberate divergence, do not
chase · **LEAD** = we have it and they do not.

### 5.1 GL / driver capability

| Item | virglrenderer | us | Verdict |
|---|---|---|---|
| GL version | 3.3 core complete → 4.5 *(docs)* | GLES2 2.0 | SCOPE |
| Shader stages | 6 | 2 | SCOPE |
| GLSL level | ES 1.00 → 4.50 | ES 1.00 | SCOPE |
| MSAA | multisample resources, sample shading, `ARB_texture_storage_multisample` | not supported; `GL_SAMPLE_BUFFERS`/`GL_SAMPLES` return 0 | SCOPE (upstream also declines) |
| Compressed textures | BPTC etc. | `GL_INVALID_ENUM`, "Don't support compressed textures" | GAP (cheap for ETC1/ETC2 if ever needed) |
| Depth textures | stencil texturing, `ARB_texture_stencil8` | `GL_OES_depth_texture` unsupported | GAP (small) |
| 3D / array / cube-array textures | yes | 2D + cube map only | SCOPE (no ES2 requirement) |
| Instancing / indirect | `ARB_draw_indirect`, `multi_draw_indirect`, `base_instance` | none | SCOPE |
| Transform feedback | done | none | SCOPE |
| Compute / SSBO / images / atomics | done | none | SCOPE |
| Geometry / tessellation | done | none | SCOPE |
| UBOs | yes | none | SCOPE |
| Queries (occlusion etc.) | yes | none | SCOPE |
| Program binary | guest-side | `ShaderBinary` reports `INVALID_VALUE` for a negative count/length and `INVALID_OPERATION` for "no binary formats"; no format is accepted | minor GAP |
| `ValidateProgram` | — | resolves the name, sets `GL_VALIDATE_STATUS` from the link result, and `GetProgramiv` writes it; a never-linked program reports FALSE with a log message | PARITY (simplified: "valid" means "linked successfully") |
| Format coverage | ~all pipe formats via `tex_conv_table` | 5 internal formats, 4 pixel types, RGBA8 renderbuffer always | SCOPE-ish; adequate for UI |
| Line width > 1 | yes | pinned to 1 | minor GAP |
| Polygon offset | yes | implemented in software rasterizer only — **absent from both GPU pipelines** | GAP (GPU parity) |

### 5.2 Structural

| Item | virglrenderer | us | Verdict |
|---|---|---|---|
| Resource objects | global table, fd types {dma-buf, opaque, shm, opaque-handle}, blobs, iovec attach/detach, map/unmap/map_fixed/export | none; CPU buffers allocated by `gl_es2_renderbuffer_storage` are truth | SCOPE as a whole; **GAP for one piece**: no way to render into or sample from caller-owned memory |
| Cross-context sharing | yes | no | GAP (matters for multi-scene MulleUI) |
| Public context create/bind | yes | private headers only | GAP (small) |
| Fences / async completion | sync-file fences, ctx0 callback, per-context fences, poll fd, mergeable flag | `glFinish`/`glFlush` reach `sync_`; Vulkan submits with a `VkFence` and waits at reuse points | **GAP narrowed** — no sync-file/poll-fd/mergeable fencing, but the dead hook and per-flush serialization are fixed (C1) |
| Capability negotiation | capsets + `virgl_caps_v1/v2` (32+32 boolean bits) + limits + per-context `SET_TWEAKS` | one fixed descriptor in `src/gl_es2_caps.{c,h}`: vendor `"Mulle kybernetiK"`, renderer `"Aex"`, version `"OpenGL ES 2.0.0 Aex 0.01"`, extensions `"GL_OES_depth24 GL_OES_depth32 GL_OES_element_index_uint GL_OES_fbo_render_mipmap GL_OES_rgb8_rgba8 GL_OES_standard_derivatives"`, and every fixed numeric limit; `GetString`/`GetIntegerv`/`GetFloatv`/`GetBooleanv` answer from it and a host can read it directly | **GAP narrowed** — queryable and self-consistent, but still a fixed set with no per-context `SET_TWEAKS` and no capset/blob negotiation (by design, C2) |
| Command stream / replay | ~60 CCMDs, decode bitfields, TGSI text | one `struct aex_draw_params` per draw | SCOPE for a wire protocol; GAP for *recording* (no capture/replay/determinism tooling) |
| Out-of-process | proxy + render server | none | SCOPE |
| EGL / display / surface | EGL/GBM/GLX winsys | none in tree | SCOPE (headless is the point) — but it is the blockers for deqp/piglit/apitrace, see §7 |
| Tracing | three tracing backends + log/debug callbacks | `AEX_DRAW_DUMP` BMP dump; host log/debug callbacks via `gl_es2_ctx_set_log_callback` / `gl_es2_ctx_set_debug_callback` | GAP narrowed (no tracing backend yet) |

### 5.3 Shader pipeline

- **Front end**: their TGSI parser is vendored Mesa (`src/gallium/auxiliary/tgsi`),
  ours is a hand-written GLSL ES 1.00 recursive-descent parser. Neither has the
  other's front end. A TGSI front end would only matter if we wanted to accept
  foreign input (guest Mesa, a capture format) — SCOPE today.
- **Back end**: this is the shared problem. `vrend_shader.c` is a working
  reference for *"emit a GPU shading language from an IR"* — 8,619 LOC covering
  GLSL versions 120→450 across 6 stages, IO arrays, images/SSBO/UBO, separable
  programs. We have no GLSL/ESSL emitter, which means a target platform with
  only a GL driver (no Vulkan, no D3D11) falls back to software entirely. That is
  a **GAP with a clear reference implementation**, but a large one, and only
  worth it if such a platform is a target.
- **What we have that they don't**: the entire register-file/execution layer —
  `sl_ir.c` (4,220), `sl_reg_alloc.c`, `sl_reg_move.c` (**14,279 LOC**, the
  single largest file in either project), the snippet includes
  (`sl_*op_snippet_inc.h`) written so the compiler auto-vectorizes 8-wide, and
  explicit SIMD kernels (`aex_simd_math.h`, `aex_simd_alpha.h`,
  `aex_simd_sample.h`, `sl_reg_move_simd.h`). virglrenderer has nothing
  comparable because a host driver does its own register allocation. **LEAD**,
  and it is our whole reason to exist on machines with no GPU.
- **Fallback discipline**: our `draw_` seam returns 0 to *decline* an
  unsupported draw into the software rasterizer, per draw. virglrenderer has no
  such mechanism — if the host driver lacks something, the guest simply gets the
  error. **LEAD**, and arguably the most interesting design idea in our tree.

### 5.4 Engineering / process

| Item | virglrenderer | us | Verdict |
|---|---|---|---|
| Conformance suites | deqp + piglit, GL **and** GLES, **host and virt** modes, runs in CI with checked-in expectations (`.gitlab-ci/expectations/{host,virt}`) | none; 71 test dirs, 78 `.c` tests, 46 golden `.stdout` | **GAP (highest value / lowest cost)** |
| GPU-vs-software parity | n/a (no software path) | in-repo parity tests (`test/54-vulkan-parity`, `test/43-d3d11-parity`) plus 21 regression sub-checks in `test/88-regressions` | **LEAD** |
| Fuzzing | `tests/fuzzer/` (virgl, from-states, drm) + OSS-Fuzz wiring | `experimental/fuzz/` (libFuzzer + ASAN; compile, GLES2 and link harnesses) and `test/80-glsl/glsl-fuzz.c` regressions | **GAP (partial)** — we parse untrusted shader *source*; harnesses and campaigns exist, but nothing is wired to a continuous runner |
| Memory-safety CI | valgrind option + suppressions, ASAN notes | valgrind over all 78 linux tests with `--error-exitcode=77`, leak checking and narrow suppressions; ASAN through the fuzzers | **PARITY** on the mechanism; CI automation is a GAP |
| Perf regression tracking | `perf-testing/` with Perfetto traces | `63-vulkan-bench`, `research/fps-capacity` (measured ~1.04 µs/draw seam vs ~0.04 µs raw Vulkan) | GAP (partial) |
| Dependency weight | epoxy + libdrm + gbm + (vulkan, venus-protocol) + vendored Mesa | mulle-core + mulle-cpp-engine, C11 | **LEAD** — this is the headless story |
| CI matrix | Linux, Windows (mingw), Android, virt/host, lavapipe | Linux + Windows (mingw cross toolchain) | GAP (minor) |

---

## 6. Deliberate divergences — do not chase these

Recording them explicitly so a future reader does not treat them as backlog:

- **No dma-buf / iovec / blob / opaque-fd resource plumbing.** We are not a
  virtual GPU and there is no second process to hand buffers to. Adopting this
  would import the security model without the boundary it exists to protect.
- **No virtio-gpu protocol, no capsets, no rings.** There is no guest.
- **No GL 4.x, no geometry/tessellation/compute.** `MATCHPLAN.md` locks the
  GLES2 `#version 100` surface for `CAOpenGLLayer`.
- **No EGL/display/surface layer.** Headless is the product.
- **No vendored Mesa.** Vendorning 27k LOC of Mesa to get a TGSI parser would
  destroy the dependency-free property that justifies the fork.
- **No out-of-process render server.** No untrusted client.
- **No video (VA-API) passthrough, no vdrm native-driver passthrough.**

---

## 7. Findings that are not gaps

These came out of reading for this analysis. They are defects or dead code, not
missing features, and none of them requires anything from virglrenderer to fix
— but two of them are exactly the thing virglrenderer's fence model gets right.
All three are fixed by C1; the text below records what was wrong and the fix.

1. **`glFinish()` does not wait for GPU work.** *(Fixed in C1.)*
   `gl_es2_impl.c:3090` was a logged no-op (`gl_es2_log_Finish` only writes an
   API log line) with the comment "all drawing starts and completes immediately
   at the draw call". That reasoning holds for the software path and is false
   for the GPU backends, which defer. `glFlush()` (`:3097`) was the same. A
   caller that reads a GPU backend's output through a path the core does not
   intercept got a race. Both now call the backend `sync_` hook.
2. **The `sync_` hook is dead.** *(Fixed in C1.)*
   `struct aex_backend::sync_` is documented as "used when the caller needs
   GPU-completion timing (glFinish-style)", and both backends assign it
   (`aex_vulkan_backend.c:2049`, `aex_d3d11_backend.c:1204`), but **no core code
   path ever called it**: the only `->sync_` hits in the tree were those two
   assignments. `glFinish()` is precisely the caller it was written for; wiring
   it was a few lines and fixed (1).
3. **The Vulkan backend serializes.** *(Fixed in C1.)*
   Every flush used to end with `vkQueueSubmit` + `vkQueueWaitIdle`
   (`:1490-1491`, and `:294-295` for the one-shot path). No `VkFence`, no
   semaphores, no double buffering. Combined with (1) and (2) this meant the
   GPU path could not overlap CPU and GPU at all — which is the entire thing
   virglrenderer's `virgl_fence` layer exists to solve, and the reason its
   `get_fencing_fd`/`export_fence`/`MERGEABLE` machinery is worth reading even
   though we should not copy the layer. The backend now keeps one `VkFence`,
   submits without `vkQueueWaitIdle`, and waits at the next command-buffer or
   target reuse (`vk_wait_frame`).

Running the C1 closeout under valgrind (the practice virglrenderer's CI applies
to its own tests) turned up five more defects that are not gaps and are now
fixed: a struct uniform's `".field"` suffix was not counted by
`sl_uniform_max_ra_name_length`, so `gl_DepthRange.near` overran a 15-byte
buffer in `vk_build_uniform_plan`; `vk_flush` routed its staging buffer
through `vk_upload_buffer(..., 0, ...)`, whose fallback could orphan the first
`VkDeviceMemory`; a mipmap level's spare edge texel and row padding were never
initialised, so the bilinear filter and the readback compared heap garbage;
`sampler_2d_init` left `is_complete_`, `is_power_of_two_` and
`content_revision_` unset, so the Vulkan sampler cache compared an
uninitialised revision on every draw; and re-specifying a texture level
overwrote its bitmap without freeing the old one. The new
`test/67-texture-reupload` (written to exercise the re-specification flush)
found a sixth: the Vulkan backend built its one descriptor-set layout from the
first program's uniform table, so a program compiled later with a sampler at a
binding the first program did not use sampled black. All six are recorded in
`ACTION-LIST.md` §F4.

The C9 closeout (the `XXX` cluster in `gl_es2_impl.c`) found two more defects
that only the new `test/68-validate-program` could see. `sl_program_attach_shader`
added a second program to a shader's circular program list without linking its
neighbours, so `gl_es2_ctx_cleanup` walked a corrupt ring and wrote into a freed
program (`Invalid write of size 8` in `sl_program_detach_shader`). And
`sl_program_link` allocates a register slab per link, but re-linking overwrote the
slab and exec-chain pointers without freeing the old ones, so every
`glLinkProgram` after the first leaked its predecessor's registers. Both are
fixed in `src/compiler/sl_program.c` and `src/shader/sl_execution.c`, and the test is clean under
valgrind. C7 added the host log/debug callbacks
(`gl_es2_ctx_set_log_callback` / `gl_es2_ctx_set_debug_callback`), covered by
`test/69-log-callback`; the log writer buffers multi-piece lines so a callback
sees complete lines even for `glShaderSource`.

Also worth recording because it bounds expectations: the ANGLE spike decided
against ANGLE (C++/GN, unbuildable under mulle-sde), and
`ANALYSIS-APITRACE-SUPPORT.md` already priced stock-Apitrace support at ~4-8
days for a single headless EGL/GLES2 app, with the cost in EGL semantics rather
than in the 142 forwarders. virglrenderer does not change either conclusion, but
its CI is the proof that "our GLES2 passes GLES2" is a purchasable thing.

---

## 8. Where we lead

Worth stating plainly, because a gap analysis that only lists deficits
misrepresents a fork whose entire thesis is *doing the thing the other project
cannot*:

- **We render with no GPU and no driver of any kind.** virglrenderer at its
  core is `vrend` replaying onto a host GL context; strip the host driver and
  nothing renders. Our software path is the reference against which our own GPU
  backends are tested.
- **Own, dependency-free GLSL ES 1.00 front end** — hand-written parser, no
  Carburetta/generated code, no Mesa.
- **Two GPU shader emitters from one AST** (SPIR-V and HLSL), both declining
  cleanly into software per draw when they cannot express something.
- **D3D11 as a renderer.** virglrenderer's Windows D3D11 usage is
  share-texture interop inside the EGL winsys
  (`virgl_egl_win32_create_d3d11_texture2d`, `EGL_D3D11_TEXTURE_ANGLE`), not a
  renderer.
- **In-repo software-vs-GPU parity testing**, which an upstream that has no
  software path cannot do.
- **A C11, two-dependency, mulle-sde build** against their epoxy + libdrm + gbm
  + Vulkan + vendored Mesa.

---

## 9. Recommendations

Ordered by value per unit of effort. None of these requires looking at
virglrenderer again; the reference there is mostly for *shape*.

1. **Make `glFinish()`/`glFlush()` call the backend `sync_` hook, and give the
   Vulkan backend a fence.** *(Done — C1.)* Fixed findings (1)-(3), removed a
   real correctness hazard and the only structural blocker to CPU/GPU overlap.
   Reference for the shape: `virgl_fence.{c,h}` (208 LOC) — a hash of id → sync
   object, signal/retire — but scoped to one process it collapses to a
   `VkFence` plus a submit without `WaitIdle`.
2. **Fuzz the GLSL ES 1.00 parser and preprocessor.** Input is untrusted shader
   text and the parser is hand-written. A libFuzzer harness around the compiler
   entry points is a day or two, and it is the coverage hole with real
   consequences. Reference for the harness shape: `tests/fuzzer/`.
3. **Get a conformance number.** Run a GLES2 subset of deqp/piglit through the
   existing `GLES2/gl2.h` shim. Both suites want an EGL-ish way to get a
   context and a surface; that shim is already priced at ~4-8 days in
   `ANALYSIS-APITRACE-SUPPORT.md`, and the suite then drives the 142 entry
   points we already have. This converts "we implement GLES2" into "we pass
   GLES2", which is the single biggest credibility gap in the table above.
4. **A small capability descriptor.** A struct (limits, supported extensions,
   backend capabilities, per-draw supported subset) queryable at runtime,
   replacing the fixed `GetString` literals and letting a caller ask "can this
   backend take this draw?" instead of guessing. Model it on `virgl_caps_v1/v2`
   for field selection, not for scope.
5. **Expose context create/bind, and make cross-context sharing a decision.**
   Either promote `gl_es2_ctx_init`/`tc_set_context` to supported API with a
   test (cheap, and it makes an existing EGL-shaped design honest), or
   deliberately close the door. Currently it is neither documented nor tested.
6. **A caller-owned-memory target.** If MulleUI ever wants a compositor to read
   what we rendered without a copy, the precondition is a way to render into and
   sample from memory the caller owns. That is a tiny slice of virglrenderer's
   resource model (`map`/`unmap`, one shared buffer) without any of the fd/blob
   machinery. Do this only when a consumer needs it.
7. **Only if a target platform lacks Vulkan and D3D11: a GLSL/ESSL backend for
   our AST.** `vrend_shader.c` is the reference implementation of the problem.
   Large; do not start it speculatively.

Explicitly *not* recommended: importing the resource/blob/dma-buf model, the
command protocol, the capset/blob ABI, the proxy/render-server split, or
vendoring Mesa. Those are answers to questions we do not have.

---

## 10. Verification log

The claims that matter most, and the command that checked each one.

**virglrenderer**

| Claim | Check |
|---|---|
| version 1.3.0 | `meson.build:26` |
| dir LOC: vrend 36,133 / drm 18,021 / gallium 14,154 / mesa 13,127 / venus 11,563 / proxy 1,827 | per-dir `wc -l` over `*.[ch]` |
| `vrend_shader.c` 8,619; `vrend_renderer.c` 13,967; `vrend_decode.c` 2,169; `vrend_blitter.c` 922; `vrend_formats.c` 929 | `wc -l` |
| `venus` is host-side `vkr_*`; `vn_*` are protocol types from the venus-protocol subproject | grep for `vn_renderer`/`vkr_` in `src/venus` |
| ~50 exported functions | `src/virglrenderer.h` `VIRGL_EXPORT` survey |
| capset ids VIRGL=1, VIRGL2=2, GFXSTREAM_VULKAN=3, VENUS=4, CROSS_DOMAIN=5, DRM=6 | `src/drm/drm-uapi/virtgpu_drm.h:166-171` |
| GL 3.3 complete → 4.5 | `docs/GL-status.txt` |
| MSAA feature bits | `FEAT(multisample, ...)`, `FEAT(texture_multisample, ...)` in `vrend_renderer.c:296,327` |
| host GLES selectable | `EGL_OPENGL_ES2_BIT` in `vrend_winsys_egl.c:334`; `vrend_state.use_gles` |
| Windows D3D11 is share-texture interop, not a renderer | `virgl_egl_win32_create_d3d11_texture2d`, `EGL_D3D11_TEXTURE_ANGLE` in `vrend_winsys_egl.{c,h}` |
| deqp + piglit, GL and GLES, host and virt, in CI | `.gitlab-ci.yml` jobs `deqp-gl-host`, `deqp-gles-host`, `piglit-gl-host`, `piglit-gles-host`, `deqp-gl-virt`, `deqp-gles-virt`, `piglit-gl-virt`, `piglit-gles-virt`, `virgl-traces`, `venus-lavapipe`; `.gitlab-ci/expectations/{host,virt}` |
| unit tests, fuzzers, vtest | `tests/` (14 `.c` + shared `testvirgl` encoder), `tests/fuzzer/`, `vtest/` |
| requirements epoxy ≥ 1.5.4, libdrm ≥ 2.4.50, gbm ≥ 18 | `meson.build`, `src/meson.build` |
| no software rasterizer in tree | grep: no software/llvmpipe/swiftshader renderer under `src/` (lavapipe is an external host ICD in CI) |

**mulle-aex-gl**

| Claim | Check |
|---|---|
| 142/142 GLES2 core entry points | 142 `#define glX aex_gl_es2_X` lines in `src/GLES2/gl2.h`, every one of which `test/113-egl-proc-table` resolves through `eglGetProcAddress`; `grep -c 'GL_ES2_FUNCTION_ID(' src/gl/gl_es2_impl.c` = 144 (142 GL + `run_debug_shader`, `get_shader_debug_string`) |
| total ~101.6k LOC | `find src -name '*.[ch]' \| xargs wc -l` = 101,598 |
| the 9 module sizes quoted | `wc -l` on each file |
| **multiple contexts, TLS current, default fallback** | `src/thread_context.{c,h}`; `gl_es2_ctx()` at `gl_es2_context.c:826`; comment at `:833-837`; `is_egl_context_` comment at `:562` |
| `aex_gl_es2_context_init` initialises the *current* context, does not create one | `gl_es2_context.c:954-992` |
| create/bind live in private headers, not `GL_ES2_DECL_SPEC` | `gl_es2_context.h:500-508`, `thread_context.h:31-46`; `cmake/reflect/_Headers.cmake` (`PUBLIC_HEADERS` = `src/mulle-aex-gl.h` only; 73 private headers), and `cmake/share/Headers.cmake:100-110` builds `INSTALL_PRIVATE_HEADERS` from `PRIVATE_HEADERS`, which `CMakeLists.txt:96-97` then installs |
| no sharing across contexts | no `share`/share-group code in `gl_es2_context.{c,h}` other than a comment about renderbuffers attached to several framebuffers |
| `tc_set_context` unused by tests/demo | grep over `test/` and `demo/`: no hits |
| no EGL in tree | `find . -iname '*egl*'` excluding 3rdparty/craftorder: empty |
| no Fence/Sync/Query objects in the API | grep `Fence\|Sync\|Query` in `gl_es2_impl.h`: empty |
| `glFinish`/`glFlush` reach the backend sync hook | `gl_es2_impl.c:3037-3053` calls `c->backend_->sync_(c->backend_)` when set |
| `sync_` is no longer dead | `test/64-vulkan-fence/fence.c` counts `sync_` calls through a shim; both `glFinish` and `glFlush` reach it |
| Vulkan no longer serializes per flush | `aex_vulkan_backend.c` `vk_frame_submit` submits with `frame_fence_` and returns; `vk_wait_frame` waits at reuse; the one-shot `vk_end_submit` path still waits by design |
| MSAA unsupported | `gl_es2_impl.c:3744,3967,4283` — `SAMPLE_BUFFERS`/`SAMPLES` return false/0, "not supported as of yet" |
| compressed textures rejected | `gl_es2_impl.c:1738-1752`, `GL_INVALID_ENUM`, "Don't support compressed textures" |
| extension string is `src/gl/gl_es2_caps.c` `gl_es2_cap_extensions_` only | moved out of `gl_es2_impl.c` `GetString` by C2; the descriptor is now the single source of truth |
| vertex + fragment stages only | `src/compiler/sl_shader.h:39-42` |
| points implemented (upstream said missing) | `primitive_assembly_expand_point_rows` at `primitive_assembly.c:1274`, used at `:1516` |
| all 7 primitive modes | `primitive_assembly.h:58-64` |
| 66 test directories | `ls -d test/*/ \| wc -l` = 66 |
| ~1.04 µs/draw seam overhead | `research/fps-capacity/README.md` (as measured there) |

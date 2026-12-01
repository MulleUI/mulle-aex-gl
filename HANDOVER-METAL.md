# Metal backend handover

Status: **implemented (colour + depth + stencil), uncommitted.** The seam in
`aex_metal_backend.h` is unchanged; the device, command queue, shader translation
and draw code live behind it in an Apple-only Objective-C adapter.

## What exists

| File | Role |
|------|------|
| `src/backend/aex_metal_backend.h` | Fixed public API (unchanged). |
| `src/backend/aex_metal_backend.c` | Pure-C seam: `create/destroy/describe/probe_clear/probe_triangle` plus the `draw_`/`flush_`/`sync_`/`discard_` vtable, delegating to the adapter on `__APPLE__`. Stubs on other platforms (`create()` returns NULL). |
| `src/backend/metal/aex_metal_adapter.h` | Private C-visible adapter API. |
| `src/backend/metal/aex_metal_adapter.m` | Objective-C (manual retain/release, `-fno-objc-arc`): device, queue, pipeline cache, depth-stencil state cache, colour render target, private depth-stencil target, vertex/uniform buffers, texture+sampler upload, deferred readback (colour + depth/stencil). |
| `src/backend/metal/CMakeLists.txt` | Apple-only `STATIC` library `aex-metal-adapter`, `enable_language(OBJC)`, links Metal/Foundation. |
| `src/backend/aex_msl_emitter.{h,c}` | GLSL ES 1.00 AST → Metal Shading Language emitter (sibling of the HLSL/SPIR-V emitters). |
| `CMakeLists.txt` | On Apple, `add_subdirectory(src/backend/metal)` and link `aex-metal-adapter` into the library (and into `aex-egl`). |
| `demo/CMakeLists.txt` | On Apple, compiles the adapter into the demo's world build and links Metal/Foundation. |

## What it renders

- Colour draws: uniforms (16-byte slots with padding, including arrays such as
  NanoVG's `vec4 frag[11]`), texture samplers, blending, culling, scissor,
  triangle fans and line loops (expanded on the CPU).
- **Depth test** (all `GL_DEPTH_FUNC` compares, depth writes) and **stencil test**
  (all `GL_STENCIL_FUNC`/`GL_STENCIL_OP`, per-side compare/write masks and the
  function reference). Also `glPolygonOffset` is ignored, `glDepthRange` maps via
  the emitted clip-space Z conversion.
- Anything else declines (`draw_` returns 0) and the software rasterizer renders
  it, so a decline is always correct. Multi-sample, cube samplers and
  struct/array-of-struct uniforms currently decline.

## Depth / stencil: how it works around the shared-storage restriction

Metal rejects shared-storage depth/stencil textures on this device class
("Depth, Stencil, DepthStencil textures cannot be allocated with
MTLStorageModeShared or MTLStorageModeManaged"). The adapter therefore keeps the
depth-stencil render target (`MTLPixelFormatDepth32Float_Stencil8`) in **private**
storage and shuttles it to/from the CPU zbuf/stencil_buf with **blit encoders**:

- seed (CPU → texture): the CPU zbuf (integer depth in `[0, max_z_]`) is decoded
  into a dense `float` staging buffer (4 bytes/texel) and the stencil into a dense
  byte buffer (1 byte/texel); each is blitted into the texture with
  `MTLBlitOptionDepthFromDepthStencil` / `MTLBlitOptionStencilFromDepthStencil`.
- readback (texture → CPU): the reverse blits into the same staging buffers, then
  depth is re-encoded to `[0, max_z_]` and copied into the CPU buffers.
- Staging buffers are persistent, 256-byte-row-aligned `MTLBuffer`s.

This mirrors the D3D11 backend's `UpdateSubresource`/`MAP` seeding+readback and
keeps the CPU buffers current, so a software draw after GPU draws (and vice
versa, via the framebuffer generation) stays correct.

## The MSL emitter

The emitter prints from the checked AST, device-free, like the HLSL emitter. It
keeps the uniform struct and the shader globals (`varyings`, `gl_Position`,
`gl_FragColor`, ...) in two structs passed to the entry point (and to helper
functions as leading reference parameters, since MSL has no mutable program-scope
variables). Identifier collisions with MSL keywords are renamed (`vertex` →
`vertex_`); duplicate hoisted locals are renamed like the HLSL emitter does.

## Verification

- `mulle-sde check` (Debug, cmake/ninja).
- Device-free emitter golden: `test/33-msl-emit` (`msl-emit.stdout`).
- Metal suite: `test/29-metal-probe`, `34-metal-triangle`, `35-metal-seam`,
  `36-metal-uniform`, `37-metal-blend`, `39-metal-sampler`, `40-metal-depth`
  (near/far depth test **and** a software follow-up draw that must respect the
  GPU-written depth), `41-metal-strip`, `42-metal-matrix`, `44-metal-cull`,
  `56-metal-nanovg-fill` (NanoVG's real fill shader: uniform arrays, helper
  functions, control flow, mask sampler), `57-metal-stencil` (software vs Metal
  stencil parity) and `59-metal-fan-loop`.
- The `nanovg` demo runs `--backend metal` (NanoVG created with
  `NVG_ANTIALIAS | NVG_STENCIL_STROKES`, so 398 of 552 draws use the stencil
  path) and produces the same image as `--backend software`: mean absolute
  difference 0.46, **no pixel differing by more than 32**.

## Landmines

- Depth-stencil textures cannot use shared storage on Intel Macs, so the
  depth-stencil target is private and round-trips through blit encoders (never
  `getBytes`/`replaceRegion`).
- The render pipeline bakes the depth/stencil attachment pixel formats, so a
  depth/stencil pass needs its own pipeline variant (the cache key includes it).
- The `PASF_*` stencil-func enum has different numeric values from the `PAZF_*`
  depth-func enum; they need separate Metal mappings.
- The `demo` world-build does not pick up `.m` files from `../src` (the parent's
  match pattern is `.c` only), so `demo/CMakeLists.txt` adds the adapter
  explicitly on Apple.

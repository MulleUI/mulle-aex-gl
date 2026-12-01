# Metal vs Vulkan on macOS

Status: **Vulkan works on macOS through MoltenVK and renders correctly. But
native Metal is *not* slower — the earlier "Vulkan is ~18% faster" reading was a
benchmark artifact. The benchmark measures a full host↔GPU round trip
(CPU-bound), and the only real difference was ~2.3 ms of avoidable CPU work in
our Metal adapter, not the graphics API. Both backends are Metal underneath.
That CPU work has since been fixed (the clear is now done on the GPU), and the
gap is gone: Metal is back at parity with — even slightly ahead of — Vulkan.**

Scope: what it took to turn the Linux-only Vulkan backend on for macOS, the
SPIR-V emitter bug that was blocking it, why the naive Metal-vs-Vulkan
comparison is misleading, the real (small) difference it exposed, and the Metal
artefact found while comparing the two.

Reference machine: 2018 Mac, Intel UHD Graphics 630 (integrated). Vulkan via
the LunarG loader `1.4.328` + MoltenVK `1.4.0` (reports Vulkan `1.4.323`).

## The headline numbers, and what they actually mean

Headless `nanovg`, 1000x600, 300 frames with 20 warmup, median per-frame time:

| backend | median frame | frames/s |
| ------- | ------------ | -------- |
| `vulkan` (MoltenVK) | 11.0 ms | ~89 |
| `metal` (native)    | 13.1 ms | ~75 |
| `software`          | ~1867 ms | ~0.5 |

The tempting reading is "Vulkan beats native Metal." That is wrong, and the
data says so as soon as you vary the workload instead of trusting one number.

**1. The two scale identically, because they are the same engine.** Varying the
draw count with `--tiles` (each step roughly quadruples the draw count):

| tiles | metal | vulkan |
| ----- | ----- | ------ |
| 1x1   | 12.84 | 10.22 |
| 2x2   | 35.39 | 31.08 |
| 3x3   | 74.37 | **74.65** |
| 4x4   | 130.75 | **129.40** |

The *marginal* cost per draw is identical (~7.9 ms per tile-set for both), and
at 3x3/4x4 native Metal is actually marginally faster. Of course they track each
other: MoltenVK is a Metal implementation (SPIR-V → MSL → `MTLCommandBuffer`).
There is no separate "Vulkan GPU" that could be 18% faster than Metal.

**2. The delta is a small per-frame cost that grows with resolution.**

| size | metal | vulkan | delta |
| ---- | ----- | ------ | ----- |
| 128x128  | 7.88 | 7.12 | 0.76 |
| 320x240  | 8.64 | 7.57 | 1.07 |
| 640x480  | 11.14 | 9.37 | 1.77 |
| 1000x600 | 13.10 | 10.41 | 2.68 |

So it is ~0.7 ms of fixed per-frame overhead plus ~3.3 µs per 1000 pixels. Not
a throughput gap.

**3. The benchmark is CPU-bound, and the frame is dominated by work that is not
the GPU.** `AEX_METAL_TIMING=1` prints, per frame, the host block in
`waitUntilCompleted` and the command buffer's own `GPUStartTime`/`GPUEndTime`:

```
1000x600:  wait_ms≈3.0   gpu_ms≈2.6      (frame 13.1 ms)
 128x128:  wait_ms≈1.7   gpu_ms≈1.2      (frame  7.9 ms)
```

The GPU runs for ~1.3–2.6 ms; the rest of the frame is CPU: NanoVG tessellation
plus our backend's per-draw recording *plus a full host sync every frame*
(`sync_` is commit/`waitUntilCompleted` for Metal, submit/`vkWaitForFences` for
Vulkan). This benchmark therefore cannot show GPU throughput at all.

**4. The one real difference is CPU depth/stencil re-seeding in the Metal
adapter.** After the benchmark's per-frame clear, Metal re-derives and uploads
the target from the CPU every frame. Timed with the same diagnostic:

```
metal-timing ds_seed_ms=2.146    (once per frame, 1000x600)
metal-timing color_seed_ms=0.188 (once per frame, 1000x600)
```

`seed_ds` is a pure-CPU double loop over every texel of a depth+stencil buffer
(`src/backend/metal/aex_metal_adapter.m`). The Vulkan backend does the same
"seed after clear" conceptually, but clears depth/stencil on the **GPU**
(`vkCmdClearDepthStencilImage`) and uploads the colour staging with a blit. So
~2.3 ms/frame the Metal path burns on the CPU is ~2.3 ms the Vulkan path does on
the GPU — which, plus the 0.7 ms fixed term, is the whole "18%".

(The diagnostic's `fprintf` runs inside the timed frame, so the `RESULT`
median is inflated while `AEX_METAL_TIMING=1` is set — use it for the
wait/GPU/seed breakdown, not for the headline number.)

**Bottom line:** native Metal is not slower than MoltenVK. The earlier number
was an artifact of a CPU-bound, fully-synchronized benchmark, plus a genuine
inefficiency in our Metal adapter (per-frame CPU re-seed). Fixing that re-seed
— clearing depth/stencil on the GPU instead — closed the gap: Metal went from
13.1 ms to 11.1 ms at 1000x600, at parity with Vulkan, with a bit-identical
image (same checksum).

## The fix: clear depth/stencil on the GPU

`glClear` used to reach the backends through `discard_`, which carried no
information about *what* was cleared. So after every full-screen clear the
Metal adapter re-derived its whole private depth-stencil texture from the CPU
buffers (`seed_ds`, an O(width x height) conversion loop) — ~2.1 ms/frame at
1000x600. The Vulkan backend instead cleared depth/stencil on the GPU.

`aex_backend::discard_` now also receives a clear mask (`aex_clear_color`,
`aex_clear_depth`, `aex_clear_stencil`), the depth/stencil clear values, and the
framebuffer generation the next draw will carry. The Metal adapter uses them:

- **Depth/stencil** are cleared with `MTLLoadActionClear` in the next
  depth-stencil render pass, skipping `seed_ds`. An aspect the clear does not
  name keeps its contents (`Load`). `seed_ds` now runs only once, to establish
  the initial texture.
- **Colour** is still re-seeded from the CPU buffer, because that is exact and
  already reflects the colour write masks.
- The GPU clear is used only while the framebuffer generation is unchanged. A
  software draw bumps it (it wrote the CPU depth/stencil), which cancels the
  deferred clear and falls back to a CPU seed — so a GPU/software mix stays
  correct.
- `glClear` only takes this path when the depth/stencil write masks are full
  (a plain GPU clear ignores them); otherwise it falls back to `flush_` and the
  software clear, which honours the masks.

Effect at 1000x600 (`ds_seed` runs 1x instead of 35x in a 35-frame run):

| size | metal before | metal after | vulkan |
| ---- | ------------ | ----------- | ------ |
| 128x128  | 7.88 | 8.24 | 8.08 |
| 320x240  | 8.64 | 8.71 | 8.15 |
| 640x480  | 11.14 | 10.25 | 9.69 |
| 1000x600 | 13.10 | **11.04** | 11.22 |

And the 300-frame run: metal **11.13 ms** (was 13.1), vulkan 11.43 ms. The
image is unchanged - the 5- and 300-frame checksums are identical before and
after. All 12 metal tests pass, including `40-metal-depth` (clears colour +
depth + stencil) and `57-metal-stencil`.

The **windowed** demos are not a backend benchmark at all: they present through
SDL's software window surface at vsync, so a ~20 ms frame snaps to two 16.7 ms
refresh intervals on a 60 Hz display and both backends read 30.0 fps:

```
nanovg-window --backend vulkan →  30.0 fps (locked, tear-free)
nanovg-window --backend metal  →  30.0 fps (locked, tear-free)
```

Use the headless `nanovg` `RESULT` line to compare backends.

## Turning Vulkan on for macOS

Two things were in the way.

1. **The build never saw `<vulkan/vulkan.h>`.** The `vulkan` dependency is
   declared `only-platform-linux` in `.mulle/etc/sourcetree/config`, so
   `aex_vulkan_backend.c` compiled to its `#else` stub on macOS (the built object
   had zero `vk*` symbols). Fix: a small CMake probe in both `demo/CMakeLists.txt`
   and the library root `CMakeLists.txt` that finds the loader when
   `/usr/local/include/vulkan/vulkan.h` and `/usr/local/lib/libvulkan.dylib`
   exist, adds the include dir and links the loader. On macOS it is **opt-in**
   (`-DAEX_VULKAN=ON`, default OFF), so a stock macOS build keeps the Linux-only
   stub; a Linux build is untouched either way. The library also gains an install
   rpath to the loader directory, because `libvulkan` installs with an `@rpath`
   install name and an installed shared library has its build rpath stripped.

2. **MoltenVK would not enumerate its device.** A portability driver only
   exposes physical devices when the instance requests
   `VK_KHR_portability_enumeration` *and* sets
   `VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR`; without them
   `vkEnumeratePhysicalDevices` returns zero devices and the backend bailed.
   Both are now added in `aex_vulkan_backend_create`, but only when the loader
   actually advertises the extension (`vkEnumerateInstanceExtensionProperties`),
   so a non-portability driver is unaffected.

With those in place the real backend compiles in (69 `vk*` symbols vs 0) and
`--backend vulkan` runs. `demo/cmake` and the test project both build it; the
demo window selector (`demo_set_backend_from_argv`) now offers
`software|metal|vulkan` too.

## The SPIR-V emitter bug that blocked MoltenVK

Once the backend was live, every fragment pipeline failed:

```
[mvk-error] SPIR-V to MSL conversion error: nullptr
[mvk-error] VK_ERROR_INITIALIZATION_FAILED: Fragment shader function could not be compiled into pipeline.
```

Draws were declined, so the benchmark silently fell back to the software
rasterizer (~3.8 s/frame).

**Root cause: sampler descriptor bindings were derived from the uniform-table
*location*, not the sampler index.** `aex_spirv_emitter.c` emitted

```c
OpDecorate %tex Binding (1 + location)
```

and the draw wrote `dstBinding = 1 + location_`. But the descriptor set layout
declares a fixed `binding 0 = uniform block, bindings 1..16 = samplers`, and the
MSL emitter (which the working Metal path uses) assigns texture slots by the
**sampler index** (`tex_idx++`). For the NanoVG program the samplers sit at
locations 15 and 17, i.e. bindings **16 and 18** — and binding 18 is not in the
layout. MoltenVK's bundled SPIRV-Cross rejected the fragment module with a null
error string, which surfaced as the `nullptr` above.

The modules themselves were fine otherwise: `spirv-val`, `spirv-dis` and the
standalone `spirv-cross --msl` all accepted them. It was only MoltenVK's
descriptor-aware MSL conversion that tripped.

**Fix: bind by sampler index.** `aex_spirv_emitter.c` now emits
`Binding (1 + si)` where `si` is the running sampler count, and `vk_draw` writes
`dstBinding = 1 + si` over the plan's sampler list. The plan's now-unused
`location_` field was dropped. The bindings become compact (`tex` → 1,
`maskTex` → 2) and stay inside the layout, matching the MSL emitter's model.
This applies to the uniform-table path and the standalone path in
`build_uniforms`.

Related MoltenVK tidiness: the backend hard-coded
`VK_FORMAT_D24_UNORM_S8_UINT` for the depth-stencil target, which MoltenVK does
not support and substitutes, logging an error on every frame
(`VK_ERROR_FORMAT_NOT_SUPPORTED ... Using VK_FORMAT_D32_SFLOAT_S8_UINT
instead`). The format is now probed with
`vkGetPhysicalDeviceFormatProperties` (prefer `D32_SFLOAT_S8_UINT`, fall back to
`D24_UNORM_S8_UINT`) and the image-view aspect mask handles both. Output is
unchanged (same checksum); the per-frame error log is gone.

### Debugging it

`AEX_VK_DUMP=DIR` writes every emitted module pair to `DIR`
(`aex-NNN-vs.spv` / `aex-NNN-fs.spv`, indexed in emission order) for offline
inspection:

```sh
spirv-val --target-env vulkan1.1 /tmp/vkdump/aex-000-fs.spv
spirv-dis /tmp/vkdump/aex-000-fs.spv
spirv-cross --msl /tmp/vkdump/aex-000-fs.spv
```

MoltenVK's own diagnostics need `MVK_CONFIG_LOG_LEVEL=4`, and its SPIR-V dump
(each module it converts, plus the MSL it produces) needs `MVK_DEBUG=1`.

### Correctness

Vulkan now matches the software rasterizer. `--dump FILE.ppm` from
`--backend software` and `--backend vulkan`, same frame count, differ on 0.65%
of pixels by more than ±8 (one faded thumbnail) and by ±1 rounding everywhere
else:

```
software vs vulkan: differing bytes=430743/1800000  max=100  (per-pixel >8: 3870/600000)
```

The six Vulkan tests pass: `60-vulkan-shader-features`, `61-vulkan-mipmap`,
`62-vulkan-struct-uniform`, `63-vulkan-bench`, `64-vulkan-fence`,
`67-texture-reupload`. `64` and `67` were previously *failing* only because the
test build had no Vulkan; with the library enabled they run and pass.

## The Metal artefact

Comparing the same frame across all three backends showed **Metal** — not
Vulkan — is the odd one out:

```
software vs vulkan:  0.65% of pixels differ by >8   (Vulkan: correct, ±1 rounding)
software vs metal:   38%   of bytes differ          (Metal: magenta patches)
```

Sample pixels at 1000x600:

| (x,y) | software | vulkan | metal |
| ----- | -------- | ------ | ----- |
| 600,590 | (57, 96, 108) | (58, 96, 108) | **(157, 54, 233)** |
| 100,60  | (38, 40, 45)  | (40, 41, 46)  | **(72, 29, 85)** |

Magenta `(r>200, b>200, g<80)` shows up over the demo's "eyes", the widget
panel's shadow and the bottom strip — the regions drawn with **gradients**
(`nvgBoxGradient` / `nvgRadialGradient`, which use the `frag[11]` uniform array)
and some image draws. Solid fills, text and the thumbnail grid are correct.

**It is pre-existing, not caused by the Metal batching work.** Swapping in the
pre-batching adapter (`/tmp/aex_metal_adapter.m.bak`) reproduced the *identical*
image — same 38.25%, same bytes, same magenta at the same pixels. It is also not
a read-back artefact: the windowed path (`present-N.bmp` via `AEX_DEMO_DUMP`)
shows the same, with a constant ~1087 magenta pixel baseline in the eyes. The
depth/stencil GPU-clear fix above also leaves it unchanged (38.3%, identical
checksums), so it is unrelated to the clear path.

Vulkan renders those same draws correctly, so the divergence is in the Metal
adapter (its MSL uniform struct / texture upload), not in the shared seam or the
scene code. Next step is the MSL uniform block layout for the `frag[11]` array
and the image-pattern path against `aex_pack_uniform_block`.

## Reproducing

```sh
mulle-sde -d demo craft
D="$HOME/.mulle/var/cache/sde/<demo-kitchen>/Debug"

# comparison (correct numbers)
"$D/nanovg" --backend vulkan --frames 300 --warmup 20 --no-fps
"$D/nanovg" --backend metal  --frames 300 --warmup 20 --no-fps
"$D/nanovg" --backend software --frames 5 --no-fps      # ~1.9 s/frame

# why the comparison is misleading: scale the workload
for t in "1 1" "2 2" "3 3" "4 4"; do
  set -- $t
  "$D/nanovg" --backend metal  --tiles $1 $2 --frames 60 --warmup 10 --no-fps
  "$D/nanovg" --backend vulkan --tiles $1 $2 --frames 60 --warmup 10 --no-fps
done

# where the Metal time actually goes (GPU vs host vs CPU re-seed)
AEX_METAL_TIMING=1 "$D/nanovg" --backend metal --frames 30 --no-fps

# dumps for a pixel diff
"$D/nanovg" --backend software --frames 4 --warmup 1 --no-fps --dump /tmp/sw.ppm
"$D/nanovg" --backend vulkan   --frames 4 --warmup 1 --no-fps --dump /tmp/vk.ppm
"$D/nanovg" --backend metal    --frames 4 --warmup 1 --no-fps --dump /tmp/mtl.ppm
```

## Test status

`mulle-sde test` from `test/`:

- With `-DAEX_VULKAN=ON`: **107 of 109 pass**. The only failures are the two
  pre-existing EGL linker failures (`100-egl`, `113-egl-proc-table`), which need
  the opt-in `-DAEX_EGL=ON` shim.
- Default (Vulkan off on macOS): **105 of 109**. `64-vulkan-fence` and
  `67-texture-reupload` additionally report an output mismatch, because those two
  drive the real Vulkan backend and it is a stub. The other Vulkan tests
  (`50`-`63`) skip cleanly when `aex_vulkan_backend_create()` returns NULL, and
  all Metal tests pass in both configurations.

Enabling Vulkan in the library build flips `64-vulkan-fence` and
`67-texture-reupload` from *output mismatch* to *pass*.

## Files touched

| File | Change |
| ---- | ------ |
| `src/backend/aex_spirv_emitter.c` | sampler binding = `1 + sampler index` (was `1 + location`); drop dead `idx` |
| `src/backend/aex_vulkan_backend.c` | portability enumeration; depth-format probe; `dstBinding = 1 + si`; `AEX_VK_DUMP`; drop dead `location_`; `discard_` signature |
| `src/backend/aex_backend.h` | `discard_` gains clear mask, depth/stencil values, generation; `aex_clear_*` bits |
| `src/backend/aex_metal_backend.c` | `discard_` wrapper passes the new clear info |
| `src/backend/metal/aex_metal_adapter.m` | GPU depth/stencil clear (skip `seed_ds`); `AEX_METAL_TIMING` diagnostic |
| `src/gl/gl_es2_impl.c` | `glClear` reports the cleared attachments/values; skips the fast path on masked clears |
| `test/64-vulkan-fence/fence.c` | shim `discard_` signature |
| `CMakeLists.txt` | enable Vulkan on macOS (library), install rpath |
| `demo/CMakeLists.txt` | enable Vulkan on macOS (demo) |
| `demo/src/demo-common.c` / `.h` | add `vulkan` to the windowed backend selector |
| `demo/README.md` | "Vulkan on macOS" section with the numbers and the Metal caveat |
| `METAL-VULKAN.md` | this file |

## Next steps

- **The magenta artefact** (below): the Metal adapter's MSL uniform struct /
  image-pattern path.

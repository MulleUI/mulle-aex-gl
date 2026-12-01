# mulle-aex-gl SDL3 demos

GLES2 scenes rendered entirely by `mulle-aex-gl` and presented through an SDL3
software window surface. There is no GL, EGL, or window-system rendering
context: `aex_gl_es2_context_init` owns the framebuffer, `glReadPixels` copies
it out, and SDL converts/blob-copies the RGBA pixels into the window surface.
The one exception is `nanovg`, a headless benchmark that can also hand its
draws to a GPU backend (see [Choosing a backend](#choosing-a-backend)).

The demos are a `mulle-project-demo` project. It compiles the parent library
sources directly, so changes in `mulle-aex-gl/src` are picked up without
installing the library first.

## Build and run

From the `mulle-aex-gl` directory:

``` sh
mulle-sde -d demo craft
mulle-sde -d demo run sdl3-triangle
```

Available scenes:

| Demo            | Source                       | Scene                                      |
| --------------- | ---------------------------- | ------------------------------------------ |
| `sdl3-triangle` | `src/main-sdl3-triangle.c`   | Spinning triangle                          |
| `coverage`      | `src/main-coverage.c`        | Triangle coverage grid                     |
| `lines`         | `src/main-lines.c`           | Sixteen colored line segments              |
| `z-triangles`   | `src/main-z-triangles.c`     | Depth-tested triangles                     |
| `mipmap`        | `src/main-mipmap.c`          | Trilinear mipmapped smiley triangle        |
| `world`         | `src/main-world.c`           | Rotating “World is Yours” line globe       |
| `pixi-filters`  | `src/main-pixi-filters.c`    | CRT, glitch, zoom blur, shockwave, ASCII   |
| `nanovg`        | `src/main-nanovg.c`          | NanoVG benchmark (software or GPU)         |
| `regressions`   | `src/main-regressions.c`     | Pass/fail checks for the fixed GLES bugs   |

`regressions` runs one check per reviewed fix and prints a PASS/FAIL line for
each. The same checks are shared with `test/88-regressions` through
`src/regression-checks-private.h`; pass `--exit` to run them without waiting
for the window to close. On a pre-fix tree the scene reports the original
failures.

## Choosing a backend

Every scene but `nanovg` renders through the software rasterizer, which is the
default and needs nothing extra. `nanovg` has no window and takes the renderer
on the command line, so the same scene can run on the software path or on a GPU
backend:

``` sh
mulle-sde -d demo run nanovg --backend software   # default
mulle-sde -d demo run nanovg --backend vulkan     # Linux; or macOS via MoltenVK
mulle-sde -d demo run nanovg --backend d3d11      # Windows, or Wine
mulle-sde -d demo run nanovg --backend metal      # macOS, with the Metal framework
```

`vulkan`, `d3d11` and `metal` exit with `backend unavailable` when the machine
cannot provide one, so `software` always works. Each run prints a
`RESULT backend=... tiles=... median_ms=... checksum=...` line: the median and
p95 times are what you compare across backends. The checksum marks regressions
within one backend, not between backends, because the GPU paths differ from the
software rasterizer on exact triangle edges. `--tiles COLS ROWS` multiplies the
scene into a grid to put more work on the GPU, and `--dump FILE.ppm` writes the
read-back framebuffer. The library API behind the switch, and which draws a
backend will take, are in the Backends section of the
[main README](../README.md#backends).

### Vulkan on macOS

Vulkan is a first-class backend on Linux. On macOS it also works through
[MoltenVK](https://github.com/KhronosGroup/MoltenVK), but it is **opt-in**
(`-DAEX_VULKAN=ON`, default OFF): build with

```sh
mulle-sde -d demo -DCMAKEFLAGS='-DAEX_VULKAN=ON' craft
```

and the demo (and the library) find the installed LunarG loader
(`/usr/local/lib/libvulkan.dylib`) and enable the backend. A stock macOS build
keeps the Linux-only stub, so `--backend vulkan` reports `backend unavailable`.
The backend requests `VK_KHR_portability_enumeration` (guarded on the loader
advertising it), which MoltenVK needs before it will enumerate its physical
device.

Vulkan-on-Metal is a translation layer. Headless `nanovg` on the reference
machine (2018 Mac, Intel UHD 630 iGPU, 1000x600) reports ~11.0 ms for `vulkan`
and ~11.1 ms for `metal` — at parity, as expected when both are Metal
underneath. An earlier reading had `metal` at ~13.1 ms; that was **not** Vulkan
beating native Metal. The two scale identically with draw count, the scene is
CPU-bound (~10 ms CPU vs ~2.6 ms GPU), and the gap was a per-frame CPU cost in
the Metal adapter: `seed_ds` re-converted the whole depth+stencil buffer on the
CPU after each clear. It now clears depth/stencil on the GPU (via the clear
info passed to the backend's `discard_` hook), and the gap is gone. See
[`METAL-VULKAN.md`](../METAL-VULKAN.md) for the full breakdown.
`AEX_METAL_TIMING=1` prints the per-frame GPU time and seed cost.

The `metal` path currently has a pre-existing artefact: some NanoVG gradient
and image draws sample the wrong values (magenta patches, e.g. over the demo's
"eyes" and panel shadow), so treat the `vulkan` render as the correct one to
compare pixels against. `AEX_VK_DUMP=DIR`
writes each emitted SPIR-V module pair (`aex-NNN-vs.spv` / `aex-NNN-fs.spv`) to
`DIR` for inspection with `spirv-val`/`spirv-dis`/`spirv-cross`.

## Showing the original bugs

Each reviewed fix stays behind the `AEX_SHOW_ORIGINAL_BUG` switch, so the same
tree can be rebuilt to run the pre-fix code. The switch is honoured in
`src/raster/blend.c`, `src/raster/blitter.c`, `src/gl/gl_es2_context.c`, `src/gl/gl_es2_impl.c`,
`src/raster/primitive_assembly.c` and `src/gl/sampler_2d.c`; without it the fixes are
compiled in and nothing changes.

Craft the library with the define added to `CFLAGS` (turn vibecoding off first,
crafting is refused while it is on), then run the regressions scene:

``` sh
mulle-sde craft --clean -- -DCFLAGS=-DAEX_SHOW_ORIGINAL_BUG
mulle-sde -d demo craft --clean
xvfb-run -a mulle-sde -d demo run --exit regressions
```

The scene then reports the original failures instead of PASS: truncated unorm8
colors (`254` instead of `255`), masked subtract clobbering the destination,
the 32-bit depth clear writing `0x00008000`, the binding queries returning
`-1`, negative repeat sampling landing on the first column, the stencil-only
clear raising an error, the detach-after-link draw crashing, and the 4-fragment
sampler chain stopping early and leaving stale texel rows. Rebuild without the define to get the fixed behaviour back.

Verified against a standalone build of the sources with the define: all nine
checks fail. The stencil read-modify-write check cannot isolate its own fix:
pre-fix it fails because the stencil-only clear did not take, and in the fixed
tree the engine starts a new fragment batch for each primitive, so both
overlapping triangles invert from a value the previous triangle already wrote
either way. Reproducing that failure needs overlapping fragments inside a
single batch, which this engine does not produce, so the extra per-fragment
stencil re-evaluation from `fix/stencil-fragment-rmw` is commented out in
`src/raster/primitive_assembly.c` and the branch is dropped as a non-bug. The check
stays as coverage for the stencil operation sequence.

Close with Escape or the window close button. Every demo shows an FPS counter
in the top-left corner, updated every 500 ms. `pixi-filters` cycles through its
five PixiJS-derived filters every four seconds; keys `1`–`5` select one
directly, and `--filter N` pins one for headless capture. `--time SECONDS`
freezes the animation, and `--dump-scene PATH` writes the unfiltered 256x256
input as a BMP without opening a window.

PixiJS filter shaders are adapted from https://github.com/pixijs/filters
under the MIT license; see `LICENSES/PixiJS-Filters.txt`. The glitch filter
uses a `keep` multiplier for transparent fill instead of `discard` or an early
`return`; the AEX shader path mishandles those inside this branch and produces
black scanlines.

## Presentation and frame pacing

Everything is drawn into a CPU framebuffer by `mulle-aex-gl` and presented
through SDL's **software window surface** — there is no GL/EGL context. Each
windowed frame therefore does a full `glReadPixels` copy-out, a vertical flip
(GL's origin is bottom-left), an `SDL_BlitSurface` into the window surface, and
`SDL_UpdateWindowSurface`.

Frame pacing is **vsync**, not a fixed sleep: `demo_present` calls
`SDL_SetWindowSurfaceVSync(window, 1)` once (the window-surface path defaults to
vsync disabled). vsync quantizes the frame period to the smallest whole number
of refresh intervals that covers the frame's work: on a 60 Hz display that is
60 fps while the work fits in 16.7 ms, and 30 fps once it needs more (the wait
then lands on 33.3 ms).

The NanoVG window sits right on that boundary, which is why it reads a *hard*
30. Measured with `AEX_FPS=1` at 800x500 on the reference machine (metal):

```
vsync ON   30.0 fps   render=14.5ms  readback=2.9ms  present=15.6ms
vsync OFF  52.0 fps   render=12.4ms  readback=3.0ms  present= 3.6ms
```

The real work is render + readback + blit ≈ 19 ms — a couple of ms over the
16.7 ms of a 60 Hz interval — so every frame misses the vblank and the presenter
blocks until the *next* one. That `present=15.6ms` is almost entirely that wait
(with vsync off the same blit is ~3.6 ms). It is also why the CPU looks idle:
the thread spends roughly half of each 33 ms frame blocked in the vsync wait
rather than working. So 30 fps here is a presentation artifact, not a slow
backend; `AEX_NO_VSYNC=1` disables the pacing and shows the uncapped ~52 fps.

For backend throughput, use the headless `nanovg` benchmark — no window, no
presentation, frames rendered back-to-back, timing reported in its `RESULT`
line. Compare backends there.

`AEX_FPS=1` prints the frame rate and the render/readback/present breakdown to
stderr once per second (handy when there is no visible window), and
`AEX_NO_VSYNC=1` turns the pacing off for that measurement. `AEX_DEMO_DUMP=DIR`
writes the presented frame (`present-N.bmp`) and the window surface
(`window-N.bmp`) for each frame, and `AEX_DEMO_DUMP_RAW=1` additionally writes
the RGBA window surface.

## Original PixiJS comparison

`compare/pixi-filters.html` runs the original `pixi-filters` shaders in a
browser as a visual reference. Generate the shared scene once, then serve the
comparison directory:

``` sh
mulle-sde -d demo run pixi-filters --dump-scene compare/pixi-scene.bmp
python3 -m http.server 8000 -d compare
```

Open `http://localhost:8000/pixi-filters.html?filter=crt&time=0.5`. `filter`
accepts `crt`, `glitch`, `zoom`, `shockwave`, or `ascii`; `time` freezes the
animation for reproducible screenshots; `size` sets the ASCII cell size and
defaults to `20`, matching the native demo. Keys `1`–`5` switch filters live.
The harness loads PixiJS 7 and pixi-filters 5.3.0 from jsDelivr; both are
MIT-licensed. The native demo still samples a 256x256 scene while PixiJS
filters an 800x600 sprite, so compare the filter character rather than
expecting pixel-exact output.

The SDL3 dependency is `release-3.2.0` and is built from
`https://github.com/libsdl-org/SDL/archive/release-3.2.0.tar.gz` with the
`SDL-craftinfo` copied from `MulleSDL`.

## Headless verification

Run under Xvfb with a short timeout:

``` sh
xvfb-run -a mulle-sde -d demo run --timeout 2 sdl3-triangle
```

`mulle-sde` returns 124 for the intentional timeout. The demo was also
captured under Xvfb with ImageMagick `import`; the resulting frame contained
the three triangle vertex colors on the dark clear color.

Most demos use an 800x600 window. `coverage` uses its original 160x160 canvas
scaled 4x to 640x640 so the 16x16 pixel-coverage triangles stay legible.

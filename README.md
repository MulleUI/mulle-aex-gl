# mulle-aex-gl

Part of [MulleUI](https://github.com/MulleUI) — UIKit-shaped modular GUI libraries for mulle-objc.

#### A software implementation of OpenGL ES 2.0

`mulle-aex-gl` is a [mulle-sde](//github.com/mulle-sde) C library fork of
[Aex-GL](https://github.com/kingletbv/aex-gl), a software implementation
of OpenGL ES 2.0.

The purpose of the fork is to provide MulleUI with a self-contained GLES2
backend for headless rendering with minimal external dependencies and
hassle. And also with a different parser and a lot of bug fixes.

Rendering is done in software by default and needs nothing but a C compiler.
Where a GPU and its headers are present, draws can be handed to an optional
[Vulkan, D3D11 or Metal backend](#backends) instead, and any draw a backend cannot
render falls back to the software rasterizer.

- upstream: `kingletbv/aex-gl`, Apache-2.0
- fork base: see [UPSTREAM.md](UPSTREAM.md)



| Release Version                                       | Release Notes  | AI Documentation
|-------------------------------------------------------|----------------|---------------
| ![Mulle kybernetiK tag](https://img.shields.io/github/tag/MulleUI/mulle-aex-gl.svg) ![standard: C11](pix/c11.svg) ![apis: posix-windows](pix/apis-posix-windows.svg) ![memory: allocator](pix/memory-allocator.svg) ![threads: threadsafe](pix/thread-threadsafe.svg) [![Build Status](https://github.com/MulleUI/mulle-aex-gl/workflows/CI/badge.svg)](//github.com/MulleUI/mulle-aex-gl/actions) | [RELEASENOTES](RELEASENOTES.md) | [DeepWiki for mulle-aex-gl](https://deepwiki.com/MulleUI/mulle-aex-gl)





## Status

The mulle-sde build integration is in place:

- the GLSL parser is hand-written (`src/compiler/glsl_es_1.c`); the original
  `grammar/glsl_es_1.cbrt` is archived and not built,
- the preprocessor is provided by `mulle-cpp-engine` (`mulle-cpp-lexer` is
  pulled in with it), so there are no generated preprocessor sources or
  Carburetta build/runtime dependencies,
- threading uses mulle-core (`mulle-thread`), not raw pthreads or Win32,

Implements:

- vertex and fragment shader compilation and execution at GLSL ES 1.00 level,
- 32-bit RGBA framebuffer,
- 16-bit stencil buffering,
- 16- and 32-bit depth buffering,
- all blending modes,
- points and lines and triangles,
- `dFdx()`, `dFdy()` and `fwidth()`.


### Headless EGL shim, dEQP verified

An opt-in shim (`-DAEX_EGL=ON`, off by default) builds a `libEGL.so` on top of
the library, so it can be used as an EGL/GLES2 implementation.

mulle-aex-gl has been verified against dEQP-GLES2: the complete GLES2 mustpass list
(`aosp_mustpass/main/gles2-main.txt`, 17165 cases) runs with **0 failures**
(16668 pass, 494 NotSupported for capabilities the shim does not claim, 3
CompatibilityWarning). See [test/deqp/README.md](test/deqp/README.md) for how to
reproduce it.


## Backends

The software rasterizer is the default and the reference path: no GPU, no
driver, no extra dependency, and it is what the dEQP suite exercises. A GPU
backend is optional, sits behind one seam, and is chosen per context.

| Backend  | Available where                                  | Shaders
|----------|--------------------------------------------------|-----------------------
| software | everywhere                                       | none (default path)
| Vulkan   | Linux, where the Vulkan loader and headers exist | GLSL ES 1.00 to SPIR-V
| D3D11    | Windows (mingw or Cygwin), also under Wine       | GLSL ES 1.00 to HLSL
| Metal    | reserved seam, no device yet                     | none yet

No build switch selects a backend. The Vulkan backend compiles when
`<vulkan/vulkan.h>` is present and the D3D11 backend on Windows; everywhere
else each one stubs itself out, so its `*_create()` returns NULL. Metal is
reserved rather than absent: `src/backend/aex_metal_backend.h` fixes the same
interface, and `aex_metal_backend_create()` returns NULL today, so macOS runs
the software rasterizer until an Objective-C device path fills that seam.

A backend is a `struct aex_backend` (`src/backend/aex_backend.h`) installed on
the current context with `aex_gl_es2_set_backend()`. Because `create` returns
NULL on a machine that cannot run the backend, "use the GPU when there is one,
otherwise software" needs no conditional compilation:

``` c
#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

aex_gl_es2_context_init( 32, 16, 0, 640, 480);

aex_gl_es2_set_backend( aex_vulkan_backend_create()); /* NULL: pure software */
```

A backend is not all or nothing. It declines (returns 0) any draw it cannot
render and the software rasterizer renders that draw instead, so the picture
stays correct either way. `aex_gl_es2_set_backend( NULL)` returns to the pure
software path; `aex_vulkan_backend_destroy()`, `aex_d3d11_backend_destroy()`
and `aex_metal_backend_destroy()` release the device, which the context does
not own.

The quickest way to see the paths is the `nanovg` demo, which takes the backend
on the command line and prints timing and a pixel checksum for each run:

``` sh
mulle-sde -d demo craft
mulle-sde -d demo run nanovg --backend software
mulle-sde -d demo run nanovg --backend vulkan
mulle-sde -d demo run nanovg --backend d3d11
```

The `d3d11-*` and `vulkan-*` suites in `test/` are the reference usage and the
per-feature tests; `29-metal-probe` is the placeholder probe for the Metal
seam. See [test/README.md](test/README.md).


### You are here

![Overview](overview.dot.svg)





## Add

Use [mulle-sde](https://mulle-sde.github.io/) to add mulle-aex-gl to your project:

``` sh
mulle-sde add github:MulleUI/mulle-aex-gl
```

To only add the sources of mulle-aex-gl with dependency
sources use [clib](https://github.com/clibs/clib):


``` sh
clib install --out src/MulleUI MulleUI/mulle-aex-gl
```

Add `-isystem src/MulleUI` to your `CFLAGS` and compile all the sources that were downloaded with your project.


## Install

Use [mulle-sde](https://mulle-sde.github.io/) to build and install mulle-aex-gl and all dependencies:

``` sh
mulle-sde install --prefix /usr/local \
   https://github.com/MulleUI/mulle-aex-gl/archive/latest.tar.gz
```

### Manual Installation

Install the requirements:

| Requirements                                 | Description
|----------------------------------------------|-----------------------
| [mulle-cpp-engine](https://github.com/mulle-cc/mulle-cpp-engine)             | Part of [MulleUI](https://github.com/MulleUI) — UIKit-shaped modular GUI libraries for mulle-objc.

Download the latest [tar](https://github.com/MulleUI/mulle-aex-gl/archive/refs/tags/latest.tar.gz) or [zip](https://github.com/MulleUI/mulle-aex-gl/archive/refs/tags/latest.zip) archive and unpack it.

Install **mulle-aex-gl** into `/usr/local` with [cmake](https://cmake.org):

``` sh
PREFIX_DIR="/usr/local"
cmake -B build                               \
      -DMULLE_SDK_PATH="${PREFIX_DIR}"       \
      -DCMAKE_INSTALL_PREFIX="${PREFIX_DIR}" \
      -DCMAKE_PREFIX_PATH="${PREFIX_DIR}"    \
      -DCMAKE_BUILD_TYPE=Release &&
cmake --build build --config Release &&
cmake --install build --config Release
```

## Third-party notices

Generated or published upstream code is fetched at a pinned revision, never
committed. See [3rdparty/README.md](3rdparty/README.md) for the full list.

* **Khronos GLES2 headers** — the Windows fallback of `src/GLES2/gl2.h` is
  fetched by [3rdparty/fetch-khronos-headers.sh](3rdparty/fetch-khronos-headers.sh)
  from the Khronos OpenGL/EGL registries at pinned revisions (MIT/Apache-2.0).
  The copy is not stored in this repository.
* **dEQP / VK-GL-CTS** — the GLES2 conformance suite is cloned at a pinned
  revision by [test/deqp/build-deqp.sh](test/deqp/build-deqp.sh); no dEQP code
  is committed.
* **NanoVG** — the benchmark sources under
  [demo/bench/nanovg/](demo/bench/nanovg/README.md) are vendored (NanoVG and
  FontStash zlib, stb public domain).
* **Natural Earth** — the `world` demo's coastline data
  ([3rdparty/world/](3rdparty/README.md)) is public domain.

The PixiJS filter shaders adapted in `demo/src/main-pixi-filters.c` come from
[pixi-filters](https://github.com/pixijs/filters) and are MIT-licensed; see
[demo/LICENSES/PixiJS-Filters.txt](demo/LICENSES/PixiJS-Filters.txt). The
browser comparison harness loads PixiJS and pixi-filters from jsDelivr at
runtime; both are MIT-licensed.

## License

Apache License 2.0. See [LICENSE](LICENSE). This fork preserves the upstream
license and attribution.

## Author

[Nat!](https://mulle-kybernetik.com/weblog) for Mulle kybernetiK  




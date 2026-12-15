# mulle-aex-gl

#### Part of [MulleUI](https://github.com/MulleUI) — UIKit-shaped modular GUI libraries for mulle-objc.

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




## Documentation & Guides

* [API Summary](asset/dox/api/toc)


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

### Platform verification

| Platform | Status |
|---|---|
| Linux   | build, test suite 109/109, full dEQP-GLES2 green |
| Windows | build with mingw-clang, test suite 109/109 (18 skipped), run under Wine |
| macOS   | not verified |

macOS has no CI job and has never been built or tested in this tree, so the
Metal backend and the SDL3 demo are unverified there. Do not read the
platform table as a three-platform guarantee.

Verification details — which suite covers what, the numbers behind each row,
and the traps that make a red run look real when it is not — are in
[VERIFICATION.md](VERIFICATION.md).


## Backends

The software rasterizer is the default and the reference path: no GPU, no
driver, no extra dependency, and it is what the dEQP suite exercises. A GPU
backend is optional, sits behind one seam, and is chosen per context.

| Backend  | Available where                                  | Shaders
|----------|--------------------------------------------------|-----------------------
| software | everywhere                                       | none (default path)
| Vulkan   | Linux, where the Vulkan loader and headers exist | GLSL ES 1.00 to SPIR-V
| D3D11    | Windows (mingw or Cygwin), also under Wine       | GLSL ES 1.00 to HLSL
| Metal    | macOS, where the Metal framework exists          | GLSL ES 1.00 to MSL

No build switch selects a backend. The Vulkan backend compiles when
`<vulkan/vulkan.h>` is present, the D3D11 backend on Windows and the Metal
backend on macOS; everywhere else each one stubs itself out, so its
`*_create()` returns NULL. The Metal device, command queue and draw code is an
Apple-only Objective-C adapter (`src/backend/metal/aex_metal_adapter.m`) behind
the same pure-C seam (`src/backend/aex_metal_backend.h`), so nothing above
`aex_backend.h` knows what language the backend is written in.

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
mulle-sde -d demo run nanovg --backend metal
```

The `d3d11-*`, `vulkan-*` and `metal-*` suites in `test/` are the reference
usage and the per-feature tests; `29-metal-probe` is the Metal device probe.
See [test/README.md](test/README.md).


### You are here

![Overview](overview.dot.svg)





## Add





### Add mulle-aex-gl as a cmake subproject

In your code include its header:

``` c
#include <mulle-aex-gl/mulle-aex-gl.h>
```

Add mulle-aex-gl and its dependencies to your `CMakeLists.txt` with
[FetchContent](https://cmake.org/cmake/help/latest/module/FetchContent.html):

``` cmake
include( FetchContent)

include_directories( SYSTEM "${CMAKE_BINARY_DIR}/include")

set( STDTHREADS_TAG "master" CACHE STRING "branch or tag to fetch stdthreads from")

FetchContent_Declare( STDTHREADS
   GIT_REPOSITORY 
   GIT_TAG        "${STDTHREADS_TAG}")
FetchContent_MakeAvailable( STDTHREADS)

set( PTHREAD_TAG "master" CACHE STRING "branch or tag to fetch pthread from")

FetchContent_Declare( PTHREAD
   GIT_REPOSITORY 
   GIT_TAG        "${PTHREAD_TAG}")
FetchContent_MakeAvailable( PTHREAD)

set( MULLE__CORE_TAG "master" CACHE STRING "branch or tag to fetch mulle-core from")

FetchContent_Declare( MULLE__CORE
   GIT_REPOSITORY https://github.com/mulle-core/mulle-core.git
   GIT_TAG        "${MULLE__CORE_TAG}")
FetchContent_MakeAvailable( MULLE__CORE)

set( MULLE__CPP__LEXER_TAG "master" CACHE STRING "branch or tag to fetch mulle-cpp-lexer from")

FetchContent_Declare( MULLE__CPP__LEXER
   GIT_REPOSITORY https://github.com/mulle-cc/mulle-cpp-lexer.git
   GIT_TAG        "${MULLE__CPP__LEXER_TAG}")
FetchContent_MakeAvailable( MULLE__CPP__LEXER)

set( MULLE__CPP__ENGINE_TAG "master" CACHE STRING "branch or tag to fetch mulle-cpp-engine from")

FetchContent_Declare( MULLE__CPP__ENGINE
   GIT_REPOSITORY https://github.com/mulle-cc/mulle-cpp-engine.git
   GIT_TAG        "${MULLE__CPP__ENGINE_TAG}")
FetchContent_MakeAvailable( MULLE__CPP__ENGINE)

set( MULLE__AEX__GL_TAG "master" CACHE STRING "branch or tag to fetch mulle-aex-gl from")

FetchContent_Declare( MULLE__AEX__GL
   GIT_REPOSITORY https://github.com/MulleUI/mulle-aex-gl.git
   GIT_TAG        "${MULLE__AEX__GL_TAG}")
FetchContent_MakeAvailable( MULLE__AEX__GL)

target_link_libraries( ${PROJECT_NAME} PUBLIC mulle-aex-gl)
```

Or add to your mulle-sde project with:

``` sh
mulle-sde add github:MulleUI/mulle-aex-gl
```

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
| [mulle-cpp-engine](https://github.com/mulle-cc/mulle-cpp-engine)             | A pure-C C preprocessor engine for `mulle-cc`, `mulle-cpp` and the GLSL ES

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




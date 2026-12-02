# Third-party material

Everything in this tree is either the fork's own work or the upstream
`kingletbv/aex-gl` code, with a few exceptions collected here. The rule for
this directory:

* **Generated or published upstream code is fetched, not committed.** The
  repository keeps only the pin and the script that re-fetches it, so the
  copy cannot silently drift from what upstream publishes.
* **Committed data has to earn its place**: public-domain data with no
  canonical repository to fetch from, or a deliberate, documented exception.

## `khronos/` — fetched, never committed

`src/GLES2/gl2.h` is a thin wrapper over a real Khronos `<GLES2/gl2.h>`. On
Linux that real header is the system one, reached with `#include_next`. The
mingw/Windows toolchain ships no GLES2 headers at all, so the wrapper falls
back to a copy under `3rdparty/khronos/`. That copy is **not** stored in this
repository — it is fetched at a pinned revision and verified by SHA-256:

``` sh
3rdparty/fetch-khronos-headers.sh
```

Run it once before a Windows/mingw build. It materializes:

| File | Registry | Revision |
|---|---|---|
| `GLES2/gl2.h` | [OpenGL-Registry] | `b5347190693b1aac68e2c4c55ea19ce1f5c70306` |
| `GLES2/gl2platform.h` | [OpenGL-Registry] | `b5347190693b1aac68e2c4c55ea19ce1f5c70306` |
| `KHR/khrplatform.h` | [EGL-Registry] | `57b4876de0f33677ece92dd9de0ef105ce69139d` |

`gl2.h` is generated (its banner reads "Generated on date 20231129").
Licenses: `gl2.h` and `gl2platform.h` are MIT, `khrplatform.h` is Apache-2.0
with an MIT-style permission notice; each file carries its own header.

`3rdparty/khronos/` is in `.gitignore`. The wrapper and `demo/CMakeLists.txt`
both tolerate its absence (the demo only adds the include directory when it
exists).

> The fetched headers use `#include <GLES2/...>` and `<KHR/...>`, so this
> directory ends up on the compiler include path. Be careful what else lands
> here — it is searched like a system include root.

[OpenGL-Registry]: https://github.com/KhronosGroup/OpenGL-Registry
[EGL-Registry]: https://github.com/KhronosGroup/EGL-Registry

## `world/` — Natural Earth map data (committed)

`world.c` / `world.h` / `world.bin` are a wireframe coastline dataset used by
the `world` demo scene. Source: [Natural Earth] free vector data
(<https://www.naturalearthdata.com/about/terms-of-use/>, public domain). The
data was post-processed into a float array of coordinate pairs — one line per
coastline segment — for the line-drawing demo, and the post-processed form
also appears at <https://firecrest.com/static/wireframe.html>.

There is no canonical repository for the post-processed form, and the
transform is not scripted, so the result is committed rather than fetched.
Recreating it means re-running the (undocumented) post-processing on the
Natural Earth source.

[Natural Earth]: https://www.naturalearthdata.com/

## Not here

* **dEQP / VK-GL-CTS** — the GLES2 conformance suite is never committed. See
  [`test/deqp/`](../test/deqp/README.md): `build-deqp.sh` clones VK-GL-CTS at a
  pinned revision and applies a pinned patch.
* **nanovg** — the vendored benchmark sources live under
  [`demo/bench/nanovg/`](../demo/bench/nanovg/README.md) with their own
  provenance note.
* **PixiJS filters** — adapted shaders in `demo/src/main-pixi-filters.c`, MIT,
  see `demo/LICENSES/PixiJS-Filters.txt`.

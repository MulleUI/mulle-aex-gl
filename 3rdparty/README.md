# Third-party material

Everything in this tree is either the fork's own work or the upstream
`kingletbv/aex-gl` code, with a few exceptions collected here. The rule for
this directory:

* **Committed data has to earn its place**: public-domain data with no
  canonical repository to fetch from, or a deliberate, documented exception.

## GLES2 headers — not here

`src/GLES2/gl2.h` used to be a thin wrapper over a real Khronos
`<GLES2/gl2.h>`: on Linux through `#include_next`, and on mingw/Windows through
a copy fetched into `3rdparty/khronos/` by `fetch-khronos-headers.sh`. Both are
gone. The wrapper now defines the GLES2 types and constants itself, from the
`GL_ES2_*` values in `src/gl/gl_es2_impl.h`, so there is nothing to fetch and
the installed header no longer depends on where it sits on disk.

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

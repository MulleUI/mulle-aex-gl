# nanovg benchmark — vendored third-party sources

This directory is the only place in the demo that carries third-party source
code. It is vendored deliberately: the `nanovg` scene is the headless
throughput benchmark and needs the exact NanoVG renderer to compare backends.
Unlike the Khronos headers (see [`3rdparty/README.md`](../../../3rdparty/README.md)),
there is no build-time fetch for it.

## Sources

| File | Origin | Version | License |
|---|---|---|---|
| `nanovg.c`, `nanovg.h`, `nanovg_gl.h` | [NanoVG](https://github.com/memononen/nanovg) | — | zlib |
| `fontstash.h` | [FontStash](https://github.com/memononen/fontstash) | — | zlib |
| `stb_image.h` | [stb](https://github.com/nothings/stb) | v2.30 | public domain / MIT |
| `stb_truetype.h` | stb | v1.26 | public domain / MIT |
| `stb_image_resize2.h` | stb | v2.18 | public domain / MIT |

Each file carries its own copyright header.

`nanovg-trace-functions.{c,h}` and `nanovg-trace-support.inc` are **fork
work**, not upstream: they add the call-tracing hooks used by the benchmark.

## Assets

`assets/` holds the sample assets shipped with the upstream NanoVG demo:

* `Roboto-Regular.ttf`, `Roboto-Bold.ttf` — Roboto, Apache-2.0 (Google).
* `entypo.ttf` — Entypo, CC BY-SA.
* `NotoEmoji-Regular.ttf` — Noto Emoji, OFL-1.1.
* `images/image1.jpg` … `image12.jpg` — NanoVG demo sample images.

The fonts are embedded via FontStash and the images via `stb_image`; both are
the ones NanoVG's own demo uses, kept verbatim so the benchmark matches.

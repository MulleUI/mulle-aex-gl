# Verification state

What has actually been run, with numbers, and what to do before claiming
something works. **Read this before re-running a suite.** Re-confirming a
result that is already recorded here is wasted hours; re-run only the part
your change touches.

Last full sweep: **2026-12-12 / 13**, tree at `89f9ae7` plus the uncommitted
header work of that day. Numbers below are from that tree; if a later commit
touches the rasterizer, the shader compiler or the GL entry points, the
affected rows need a re-run.

## Status per platform

| platform | build | suite | conclusion |
|---|---|---|---|
| Linux | passes | 109/109 | **holds** |
| Windows (mingw-clang, via wine) | passes | 109/109, 18 skipped | holds, harness caveat below |
| macOS | never built here | never run | **unknown — do not claim** |

macOS has no CI job and has never been built or tested by an agent on this
machine. The Metal adapter (`src/backend/metal/*.m`) and the SDL3 demo are
unverified. Before any three-platform claim, someone needs `mulle-sde craft`,
`mulle-sde test run` and one `--backend metal` demo run on real hardware.

## dEQP-GLES2: 0 failures across ~18,300 executed cases

Two different runs, both green. Do not "correct" one against the other:

* **The public conformance claim** lives in `cola/info.md.bud` and renders into
  `README.md`: the GLES2 mustpass list (`aosp_mustpass/main/gles2-main.txt`,
  17,165 cases) runs with 0 failures (16,668 pass, 494 NotSupported,
  3 CompatibilityWarning). The mustpass list is what conformance means.
* **The full tree** (`dEQP-GLES2.*`, 19,825 cases, superset of mustpass) was
  run on 2026-12-12 against the opt-in EGL shim: 18,327 cases executed, zero
  failures. Numbers below.

| group | executed | pass | not supported | **fail** |
|---|---|---|---|---|
| functional | 17,485 | — | — | 0 |
| accuracy | 196 | — | — | 0 |
| capability | 88 | — | — | 0 |
| info | 6 | — | — | 0 |
| **subtotal (1 h window)** | **18,060** | **17,473** | **584** | **0** |
| stress (own run) | 267 | 182 | 85 | **0** |
| performance | 286 seen of 1,783 | — | — | — |

Run details: dEQP `vulkan-cts-1.4.7.1-377-g05ca62d`, config
`rgba8888d32s8ms0`, pbuffer 256x256, `-DAEX_EGL=ON`. 18,061 cases were started
inside a 3600 s window and 18,060 finished (the last one was cut off); the
separate stress run adds 267. The 584 `NotSupported` are capability-gated (no
vertex texture units, no float render targets, OOM tests disabled), not
failures.

**Never completed: `dEQP-GLES2.performance.*`** — 1,783 timing-measurement
cases, inherently slow, and not a pass/fail conformance signal. Do not spend an
hour+ on them to "finish" the suite; the functional, accuracy, capability and
stress groups are the conformance story and they are green.

Do **not** re-run the full suite on a whim. Re-run one group:

``` sh
test/deqp/run-deqp.sh 'dEQP-GLES2.functional.state_query.*'   # ~0.5 s, 396 cases
test/deqp/run-deqp.sh 'dEQP-GLES2.functional.shaders.*'       # the big one
test/deqp/run-deqp.sh 'dEQP-GLES2.stress.*'
```

Requires the EGL build first: `cd test && mulle-sde -DCMAKEFLAGS='-DAEX_EGL=ON' test craft`.
dEQP itself lives in `/tmp/vk-gl-cts-gles2` (`test/deqp/build-deqp.sh`
recreates it). Set `DEQP_LOG` to an absolute path and `AEXGL_LIBDIR` to a
snapshot of the lib dir if a rebuild may race the run.

## Unit suites

``` sh
cd test && mulle-sde test craft       # builds linux + windows
cd test && mulle-sde test run
```

Linux 109/109. Windows 109/109 with 18 skipped (EGL-only and PE-weak-symbol
tests: `100-egl`, `110-blitter-mask8`, `113-egl-proc-table` are skipped by
design).

### Windows harness caveat

`mulle-sde test run` on Windows drives tests through `winedbg`, which
sometimes hangs at process exit and reports `TEST CRASHED (124)`. Because the
Windows leg is serial, one hang aborts the rest of the suite, so a red Windows
run is not evidence of a product bug. Confirm by running the `.exe` under
`wine` directly — it exits 0 with byte-identical stdout apart from CRLF. Seen
on `79-scissor-clear` and `97-multi-context`; both are pre-existing.

## EGL shim

Default builds must stay clean: `nm -D` on `libmulle-aex-gl.so` shows **0**
`egl*` symbols. With `-DAEX_EGL=ON` it shows 29, and `test/113-egl-proc-table`
resolves **142/142** gl* mappings through `eglGetProcAddress`. That test reads
`src/GLES2/gl2.h` at run time, so adding a mapping without a proc-table row
fails it.

## Demo

``` sh
mulle-sde -d demo craft
cd demo && <builddir>/nanovg --backend software
```

Verified 2026-12-12 on Linux and under wine: prints one `RESULT backend=software
... checksum=...` line. The checksum differs between runs because the scene is
time-animated — that is expected, not a regression.

## Notes that save time

- `mulle-sde reflect` in root, `demo` and `test` is idempotent on a clean
  tree. The `match.d` / `ignore.d` rule directories are tracked (they were
  hidden by an `*.d` gitignore glob until `89f9ae7`).
- `test/112-matrix-ops` has a stdout golden; the test exits 0 silently, so the
  golden is what catches a no-op.
- `mulle-sde log` is disabled under vibecoding when a test folder exists; use
  `mulle-sde test log`.
- The dependency siblings (`mulle-cpp-engine`, `mulle-cpp-lexer`) are pinned in
  `test/.mulle/etc/env/environment-global.sh`; `mulle-sde test clean <dep>` +
  `mulle-sde test craft` rebuilds from the local checkouts. The test project
  builds the siblings in place, so a stale `.so` is possible — check the
  timestamp before believing a green run.

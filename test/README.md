# Run tests

Run the tests from this `test` directory (the mulle-sde test project root).
The commands do not work from the repository root. From the repository root,
change into the test directory first:

``` sh
cd test
mulle-sde test run 88-regressions/regressions.c
```

Each test is specified by a file with file extension `.c`. This file is
compiled and linked with **mulle-aex-gl-test**.

To run the pre-fix code behind the `AEX_SHOW_ORIGINAL_BUG` switch, add the
define to `CFLAGS` for the same command:

``` sh
mulle-sde -DCFLAGS="-DAEX_SHOW_ORIGINAL_BUG" test run 88-regressions/regressions.c
```

The current tree reports `headless GLES2 regressions OK`: all 20 checks pass,
including the framebuffer-attachment checks (2D/renderbuffer attachments report
the cube face as `NONE`, level-N attachments use their level for dimensions,
format, clear and copy, `CopyTexImage2D`/`CopyTexSubImage2D` use the source mip
level, deleting a bound texture restores the default binding, attachment
queries report the attached level, and RGB render targets keep a usable pixel
layout for drawing and readback). The `AEX_SHOW_ORIGINAL_BUG` build reports
the original switch-guarded failures; the framebuffer-attachment fixes are not
behind the switch, so those checks pass in both builds.

* run specific test with `mulle-sde test run <testfile>`
* rerun only failed tests with `mulle-sde test rerun`


Extension   | Description
------------|-------------------------
`.c`      | Test source
`.stdin`    | Command standard input
`.stdout`   | Expected command standard output


There are quite a few more options to tweak each test. 
See [mulle-test](//github.com/mulle-sde/mulle-test) for more info.


## The opt-in EGL test

`100-egl/egl.c` exercises the narrow EGL shim in `src/egl_impl.{c,h}`. The shim
is off by default, so that test probes weakly for `eglGetDisplay`: in a default
build it reports a skip on stderr and still passes, which keeps one golden for
both modes. To actually run the EGL checks, configure the library with the
CMake option:

``` sh
cd test
mulle-sde -DCMAKEFLAGS='-DAEX_EGL=ON' test craft
mulle-sde test run 100-egl/egl.c
```

The Windows leg is skipped by `egl.skip.windows`. Besides the shim inside the
library, `-DAEX_EGL=ON` builds a self-contained `libEGL.so.1` (+ `libEGL.so`)
from the same object files; it is the artifact piglit/deqp `dlopen`. Turning
the option off again does not prune the staged copy — the dependency directory
is a cache — so delete `libEGL.so*` from `dependency/<config>/lib` if you need
the default state to be clean. See `ANALYSIS-EGL-SHIM.md` for what the shim does
and does not implement.

### Proc-table coverage

`113-egl-proc-table/egl-proc-table.c` guards the shim against drift. `100-egl`
resolves a hand-copied list of the 142 `gl*` names in `src/GLES2/gl2.h`, so an
entry point added to the header and to the library but not to the shim's
`aex_egl_procs_` table would leave that copy green. This test instead reads
`#define gl<Name> aex_gl_es2_<Name>` straight out of `src/GLES2/gl2.h` at run
time and demands that `eglGetProcAddress` resolve every one, so the header is
the source of truth and the list cannot go stale.

Like `100-egl` it skips cleanly when the shim is compiled out, and it is skipped
on Windows (`egl-proc-table.skip.windows`). The path to `gl2.h` is found
relative to the test's working directory; set the `AEX_GL2_H` environment
variable to override it for an unusual layout.

``` sh
cd test
mulle-sde -DCMAKEFLAGS='-DAEX_EGL=ON' test craft
mulle-sde test run 113-egl-proc-table/egl-proc-table.c
```

## GPU backend suites

The optional Vulkan and D3D11 backends behind `src/backend/aex_backend.h` are
tested by the directories named `d3d11-*` and `vulkan-*` under `test/`. `probe`
and `seam` are the smoke tests (device creation, then one triangle through the
whole pipeline); `uniform`, `sampler`, `blend`, `depth`, `strip`, `cull`,
`parity`, `bench` and the rest cover one feature each. The shader emitters have
device-free tests of their own: `32-hlsl-emit` (skipped on Windows),
`33-hlsl-d3dcompile` (Windows only) and `49-spirv-emit`, which dumps the
emitted `vs.spv`/`fs.spv` and goldens their word counts. `29-metal-probe` is the
counterpart for the reserved Metal seam (`src/backend/aex_metal_backend.h`); it
succeeds by absence until a device path exists.

A backend the machine cannot provide makes its test succeed quietly instead of
failing, so the suite is green on every platform: a `d3d11-*` test returns
success where there is no D3D11 device, and a `vulkan-*` test is skipped on
Windows by its `*.skip.windows`. The main `README.md` shows how to choose a
backend and how to watch one work through the `nanovg` demo.

## Running dEQP-GLES2 against the shim

`test/deqp/` builds Khronos's `deqp-gles2` from VK-GL-CTS and runs it against
the opt-in `libEGL.so`:

``` sh
cd test
mulle-sde -DCMAKEFLAGS='-DAEX_EGL=ON' test craft

test/deqp/build-deqp.sh
test/deqp/run-deqp.sh 'dEQP-GLES2.functional.buffer.*'
```

`run-deqp.sh` exits non-zero when a case fails and lists the failures. The
build needs three patches to VK-GL-CTS to drop its Vulkan/SPIR-V half; they are
in `test/deqp/vk-gl-cts-gles2-only.patch`. The current results, the flags that
are not optional, and the library bugs the suite found are in
`test/deqp/README.md`.


## Memory checking with valgrind

mulle-test has a built-in memcheck mode. valgrind is Linux-only, so pin the
platform (otherwise the Windows leg is attempted and fails under wine):

``` sh
cd test
mulle-sde test --platform linux --valgrind run 80-glsl/glsl-fuzz.c
```

Run it from `test/` and name the test relative to that directory; the
suppressions path in `VALGRIND_OPTIONS` is relative to each test's own
directory.

This runs the test under `valgrind -q --error-exitcode=77 --leak-check=full
--num-callers=500 --track-origins=yes`; a leak makes the test fail with exit
code 77. `--valgrind-no-leaks` skips the leak checker when only memory errors
are wanted.

Every linux test in the suite is clean under this run: `mulle-sde test
--valgrind run --platform linux` from `test/` reports "All linux tests (79)
passed successfully" with `--error-exitcode=77` and leak checking on. That
includes the Vulkan tests, which create a real device and submit real work.
The leaks valgrind found are fixed, not suppressed: a function prototype
dropped from an overload chain, the uniform slabs of a linked program, the
register slab of an execution, a texture level's old bitmap on re-upload, and
uninitialised mipmap padding. See `ACTION-LIST.md` F4.

`test/valgrind.suppressions` is the place for suppressions. It carries three
narrow entries for the leaks a Vulkan instance leaves in Mesa/libvulkan and
dbus; those are outside this library and would otherwise fail the Vulkan tests
under `--error-exitcode=77`. Everything mulle-aex-gl owns is fixed, not
suppressed. `VALGRIND_OPTIONS` in the test project environment points at the
file (`--suppressions=../valgrind.suppressions`, relative to each test's working
directory). Add a suppression only for a leak from outside this library, keep it
narrow, and say why.

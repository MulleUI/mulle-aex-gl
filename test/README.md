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

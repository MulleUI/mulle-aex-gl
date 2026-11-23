# GLSL fuzzing harnesses

libFuzzer + AddressSanitizer harnesses for the GLSL ES 1.00 compiler. They are
built out of tree on purpose: `-fsanitize=fuzzer,address` is a development-only
toolchain and does not belong in the library's normal mulle-sde build.

Everything here is a *detector*. Findings become permanent regression cases in
`test/80-glsl/glsl-fuzz.c` (see `ACTION-LIST.md` §1 F1 and §7 decision 2).

## Build

```sh
./build.sh
```

The script finds the crafted dependency directory (or honors
`MULLE_AEX_GL_SDK`), compiles the library once into
`build/libmulle-aex-gl-fuzz.a`, and links the three harnesses against it. A
changed header forces a full recompile, because a struct-layout change can
leave the archive ABI-inconsistent.

## Harnesses

| Harness | Path exercised |
|---|---|
| `fuzz_glsl_compile` | `glsl_es1_compiler_compile_mem()` directly. The fast variant; leave it running for long campaigns. |
| `fuzz_glsl_gles2` | The public GLES2 path: `glCreateShader` / `glShaderSource` / `glCompileShader`, plus the info log. Both a vertex and a fragment shader are compiled from each input. |
| `fuzz_glsl_link` | Compile both halves, then `glCreateProgram` / `glAttachShader` / `glLinkProgram`, query uniforms and attributes, `glUseProgram`, `glDetachShader`, `glDeleteShader`, `glDeleteProgram`. The only harness that reaches the linker and program teardown. |

All three treat the input as shader source text and assert only that the call
returns. Accepting or rejecting is fine; crashing, hanging, or reading out of
bounds is not.

## Run

```sh
# short smoke run
./fuzz_glsl_compile -runs=10000

# long campaign, writing new units to corpus_link/ (pass it first!)
./fuzz_glsl_link -dict=glsl.dict -max_total_time=1800 corpus_link corpus

# replay one artifact
./fuzz_glsl_link -runs=1 crash-<hash>
```

Leak detection is disabled in the GLES2 and link harnesses
(`__asan_default_options` sets `detect_leaks=0`), because the GL context is
process-global and is never torn down. Leak checking is valgrind's job
(`test/README.md`, "Memory checking with valgrind").

## Corpus

`corpus/` holds five hand-written seeds (one per shader shape) and is tracked.
`glsl.dict` holds GLSL keywords, builtins and operators.

libFuzzer writes generated units into the **first** corpus directory on the
command line, so pass `corpus_link` first and the tracked seeds second. If you
reverse the order, the generated units land in `corpus/`; `.gitignore` ignores
them there, but the directory grows to hundreds of files.

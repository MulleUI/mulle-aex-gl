//
//  fuzz_glsl_compile.c
//  mulle-aex-gl
//
//  libFuzzer entry point for the GLSL ES 1.00 compiler, at the lowest level:
//  straight into glsl_es1_compiler_compile_mem().
//
//  The input is treated as shader source text. It goes through preprocessor,
//  lexer, parser, semantic checks, IR and register allocation. The result is
//  not inspected. What matters is that the compiler *returns* - it may accept
//  or reject anything, but it must not crash, hang, or read out of bounds.
//
//  This is the fast variant, and the one to leave running for a long time: it
//  needs no GL object layer and no context. For the path a WebGL client
//  actually takes (glShaderSource + glCompileShader), see fuzz_glsl_gles2.c.
//
//  Build with experimental/fuzz/build.sh. This is deliberately not part of the
//  library's mulle-sde build: -fsanitize=fuzzer is a development-only tool and
//  has no business in a shipped static library.
//
//  Findings become named cases in test/80-glsl/glsl-fuzz.c (see ACTION-LIST.md F2).
//

#include <mulle-aex-gl/glsl_es1_compiler.h>

#include <limits.h>
#include <stddef.h>
#include <stdint.h>


int   LLVMFuzzerTestOneInput( const uint8_t *data, size_t size)
{
   struct glsl_es1_compiler   compiler;

   if( size > (size_t) INT_MAX)
      return( 0);

   glsl_es1_compiler_init( &compiler);

   glsl_es1_compiler_compile_mem( &compiler,
                                  "<fuzz>",
                                  (const char *) data,
                                  size);

   glsl_es1_compiler_cleanup( &compiler);

   return( 0);
}

//
//  fuzz_glsl_gles2.c
//  mulle-aex-gl
//
//  libFuzzer entry point for the GLSL ES 1.00 compiler, driven through the
//  public GLES2 entry points: glCreateShader + glShaderSource + glCompileShader,
//  the way a WebGL client compiles a shader.
//
//  This is a superset of fuzz_glsl_compile.c: it reaches the same compiler, plus
//  the shader-object layer, the source-set path and the info log. Slower per
//  input, so use fuzz_glsl_compile.c for long campaigns and this one for the
//  paths that only the GL layer exposes.
//
//  The input is treated as shader source text. Both a vertex and a fragment
//  shader are compiled from it, so one input covers both stages. The result is
//  not inspected; what matters is that compiling *returns*.
//
//  Build with experimental/fuzz/build.sh.
//
//  Findings become named cases in test/80-glsl/glsl-fuzz.c (see ACTION-LIST.md F2).
//

#include <mulle-aex-gl/gl_es2_impl.h>

#include <limits.h>
#include <stddef.h>
#include <stdint.h>


/* The GLES2 context is process-global and has no public teardown, so libFuzzer
 * never reaches a point where it could be freed. Exit-time leak checking would
 * therefore report the context itself on every run. Leak checking here is
 * valgrind's job (ACTION-LIST.md F4), so turn ASAN's leak check off. */
const char   *__asan_default_options( void)
{
   return( "detect_leaks=0");
}


int   LLVMFuzzerInitialize( int *argc, char ***argv)
{
   (void) argc;
   (void) argv;

   if( aex_gl_es2_context_init( 32, 16, 32, 64, 64) != 0)
   {
      /* A context that cannot be created is a real failure, not a fuzz finding. */
      __builtin_trap();
   }
   return( 0);
}


static void   compile_one( gl_es2_enum type,
                           const gl_es2_char *source,
                           gl_es2_int len)
{
   gl_es2_uint   shader;

   shader = aex_gl_es2_CreateShader( type);
   if( ! shader)
      return;

   aex_gl_es2_ShaderSource( shader, 1, &source, &len);
   aex_gl_es2_CompileShader( shader);
   aex_gl_es2_DeleteShader( shader);
}


int   LLVMFuzzerTestOneInput( const uint8_t *data, size_t size)
{
   const gl_es2_char   *source;

   if( size > (size_t) INT_MAX)
      return( 0);

   source = (const gl_es2_char *) data;

   compile_one( GL_ES2_VERTEX_SHADER, source, (gl_es2_int) size);
   compile_one( GL_ES2_FRAGMENT_SHADER, source, (gl_es2_int) size);

   return( 0);
}

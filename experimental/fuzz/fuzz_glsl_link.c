//
//  fuzz_glsl_link.c
//  mulle-aex-gl
//
//  libFuzzer entry point for the GLSL ES 1.00 compiler and the program
//  linker, driven through the public GLES2 entry points: compile a vertex and
//  a fragment shader, attach both to a program and link it, then ask the
//  program about itself (link status, info log, active uniforms and
//  attributes, uniform locations), detach the shaders, delete them and delete
//  the program.
//
//  This is the one path the other two harnesses do not reach.
//  fuzz_glsl_compile.c stops at compile_mem(); fuzz_glsl_gles2.c stops at
//  CompileShader/DeleteShader. Two of the leak classes found in ACTION-LIST.md
//  F4 lived in sl_program_link() and program teardown - the uniform table and
//  the register slab - so this is the production path with the least fuzzing.
//
//  The input is split in half: the first half is compiled as a vertex shader,
//  the second half as a fragment shader. Neither half has to be valid;
//  what matters is that the sequence *returns*.
//
//  Build with experimental/fuzz/build.sh. Findings become named cases in
//  test/80-glsl (see ACTION-LIST.md F2).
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


static gl_es2_uint   compile( gl_es2_enum type,
                              const gl_es2_char *source,
                              gl_es2_int len)
{
   gl_es2_uint   shader;

   shader = aex_gl_es2_CreateShader( type);
   if( ! shader)
      return( 0);

   aex_gl_es2_ShaderSource( shader, 1, &source, &len);
   aex_gl_es2_CompileShader( shader);
   return( shader);
}


static void   inspect_program( gl_es2_uint program)
{
   gl_es2_char   name[ 256];
   gl_es2_sizei  length;
   gl_es2_int    size;
   gl_es2_enum   type;
   gl_es2_int    count;
   gl_es2_int    i;

   /* Both counts are only meaningful after a successful link, but a program
    * object answers either way, so ask unconditionally. */
   count = 0;
   aex_gl_es2_GetProgramiv( program, GL_ES2_ACTIVE_UNIFORMS, &count);
   for( i = 0; i < count; ++i)
   {
      length = 0;
      size = 0;
      type = 0;
      name[ 0] = 0;
      aex_gl_es2_GetActiveUniform( program, (gl_es2_uint) i,
                                   (gl_es2_sizei) sizeof( name),
                                   &length, &size, &type, name);
      if( length && length < (gl_es2_sizei) sizeof( name))
      {
         name[ length] = 0;
         (void) aex_gl_es2_GetUniformLocation( program, name);
      }
   }

   count = 0;
   aex_gl_es2_GetProgramiv( program, GL_ES2_ACTIVE_ATTRIBUTES, &count);
   for( i = 0; i < count; ++i)
   {
      length = 0;
      size = 0;
      type = 0;
      name[ 0] = 0;
      aex_gl_es2_GetActiveAttrib( program, (gl_es2_uint) i,
                                  (gl_es2_sizei) sizeof( name),
                                  &length, &size, &type, name);
      if( length && length < (gl_es2_sizei) sizeof( name))
      {
         name[ length] = 0;
         (void) aex_gl_es2_GetAttribLocation( program, name);
      }
   }

   aex_gl_es2_UseProgram( program);
}


int   LLVMFuzzerTestOneInput( const uint8_t *data, size_t size)
{
   const gl_es2_char   *source;
   gl_es2_uint          vertex;
   gl_es2_uint          fragment;
   gl_es2_uint          program;
   size_t               half;

   if( size < 2 || size > (size_t) INT_MAX)
      return( 0);

   source = (const gl_es2_char *) data;
   half = size / 2;

   vertex = compile( GL_ES2_VERTEX_SHADER, source, (gl_es2_int) half);
   fragment = compile( GL_ES2_FRAGMENT_SHADER, source + half,
                       (gl_es2_int) (size - half));

   program = aex_gl_es2_CreateProgram();
   if( program)
   {
      if( vertex)
         aex_gl_es2_AttachShader( program, vertex);
      if( fragment)
         aex_gl_es2_AttachShader( program, fragment);

      aex_gl_es2_LinkProgram( program);
      inspect_program( program);
      aex_gl_es2_UseProgram( 0);

      /* Detach and delete the shaders before deleting the program: a linked
       * program has to stay drawable without its attachments (the defect
       * behind test/25-detach-after-link). */
      if( vertex)
      {
         aex_gl_es2_DetachShader( program, vertex);
         aex_gl_es2_DeleteShader( vertex);
      }
      if( fragment)
      {
         aex_gl_es2_DetachShader( program, fragment);
         aex_gl_es2_DeleteShader( fragment);
      }

      aex_gl_es2_DeleteProgram( program);
   }
   else
   {
      if( vertex)
         aex_gl_es2_DeleteShader( vertex);
      if( fragment)
         aex_gl_es2_DeleteShader( fragment);
   }

   return( 0);
}

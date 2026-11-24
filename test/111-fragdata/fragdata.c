/* Headless GLES2 gl_FragData[0] as the fragment color output.
 *
 * GLSL ES 1.00 7.2 declares gl_FragData as an array of gl_MaxDrawBuffers
 * elements, and writing gl_FragData[n] "specifies the fragment data that will
 * be used by the subsequent fixed functionality pipeline for data n". In ES 2.0
 * gl_MaxDrawBuffers is 1, so the only element is element 0 and that element is
 * the fragment color. The shim declared gl_FragData but never read it back: a
 * fragment shader that wrote it rendered nothing, because the color the
 * rasterizer stored came out of gl_FragColor, which such a shader leaves
 * untouched. deqp's shaders.fragdata.valid_static_index / valid_uniform_index /
 * valid_dynamic_index cases show it as a black image where a green one is
 * expected.
 *
 * The same section adds the rule that ties the two outputs together:
 *
 *    If a shader statically assigns a value to gl_FragColor, it may not assign
 *    a value to any element of gl_FragData. If a shader statically writes a
 *    value to any element of gl_FragData, it may not assign a value to
 *    gl_FragColor. That is, a shader may assign values to either gl_FragColor or
 *    gl_FragData, but not both.
 *
 * with a static assignment defined as one that "would write to x, whether or not
 * run-time flow of control will cause that statement to be executed". The shim
 * accepted such shaders; deqp's shaders.fragdata.write_fragcolor_and_fragdata_*
 * cases require a compile error.
 *
 * This test draws with each shape of gl_FragData write and reads the pixels
 * back to confirm where the color came from, and checks that a shader writing
 * both outputs is rejected at compile time - including one whose gl_FragData
 * write sits in a function that is never called. It runs on the software path;
 * no GPU backend is installed.
 *
 * Output policy: like test/109-stencil8, failures go to stderr and stdout only
 * ever carries the success line the golden holds. */

#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>
#include <string.h>


#define SIZE   16


static const char   *vertex_source =
   "#version 100\n"
   "attribute vec2 aPos;\n"
   "void main()\n"
   "{\n"
   "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
   "}\n";

static const char   *fragdata_source =
   "#version 100\n"
   "precision mediump float;\n"
   "uniform vec4 uColor;\n"
   "void main()\n"
   "{\n"
   "   gl_FragData[ 0] = uColor;\n"
   "}\n";

/* gl_FragData indexed by a uniform: at run time the index is 0, but the compiler
 * cannot know that, so this exercises the dynamic-index path rather than the
 * static one. */
static const char   *fragdata_uniform_source =
   "#version 100\n"
   "precision mediump float;\n"
   "uniform vec4 uColor;\n"
   "uniform mediump int uIndex;\n"
   "void main()\n"
   "{\n"
   "   gl_FragData[ uIndex] = uColor;\n"
   "}\n";

static const char   *fragcolor_source =
   "#version 100\n"
   "precision mediump float;\n"
   "uniform vec4 uColor;\n"
   "void main()\n"
   "{\n"
   "   gl_FragColor = uColor;\n"
   "}\n";

static const char   *fragcolor_and_fragdata_source =
   "#version 100\n"
   "precision mediump float;\n"
   "uniform vec4 uColor;\n"
   "void main()\n"
   "{\n"
   "   gl_FragColor = uColor;\n"
   "   gl_FragData[ 0] = uColor;\n"
   "}\n";

/* The gl_FragData write is not reachable from main(), but a static assignment
 * counts whether or not it would be executed. */
static const char   *fragcolor_and_unused_fragdata_source =
   "#version 100\n"
   "precision mediump float;\n"
   "uniform vec4 uColor;\n"
   "void unused( void)\n"
   "{\n"
   "   gl_FragData[ 0] = vec4( 1.0);\n"
   "}\n"
   "void main()\n"
   "{\n"
   "   gl_FragColor = uColor;\n"
   "}\n";

static const char   *both_writes_needle = "both gl_FragColor and gl_FragData";


/* Compiles a fragment shader; returns 1 if it compiled, 0 if it was rejected.
 * The info log is copied into log, which the caller sizes. */
static int   compile_fragment( const char *source,
                               gl_es2_uint *shader,
                               char *log, size_t log_size)
{
   gl_es2_int     status;
   gl_es2_sizei   length;

   *shader = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( *shader, 1, &source, NULL);
   aex_gl_es2_CompileShader( *shader);

   status = 0;
   aex_gl_es2_GetShaderiv( *shader, GL_ES2_COMPILE_STATUS, &status);

   length = 0;
   log[ 0] = 0;
   if( ! status)
   {
      aex_gl_es2_GetShaderInfoLog( *shader, (gl_es2_sizei) log_size, &length, log);
      log[ length < (gl_es2_sizei) log_size ? length : (gl_es2_sizei) log_size - 1] = 0;
   }
   return( !! status);
}


/* A fragment shader that must be rejected; needle is a substring the info log
 * has to carry, so that it is rejected for the expected reason. */
static int   check_rejects( const char *name, const char *source, const char *needle)
{
   char          log[ 512];
   gl_es2_uint   shader;

   if( compile_fragment( source, &shader, log, sizeof( log)))
   {
      fprintf( stderr, "%s: expected the shader to be rejected, but it compiled\n",
               name);
      aex_gl_es2_DeleteShader( shader);
      return( 1);
   }
   if( ! strstr( log, needle))
   {
      fprintf( stderr, "%s: rejection did not mention \"%s\":\n%s", name, needle, log);
      aex_gl_es2_DeleteShader( shader);
      return( 1);
   }
   aex_gl_es2_DeleteShader( shader);
   return( 0);
}


/* Links a fresh vertex + fragment program, binding aPos to location 0. Returns
 * the program name, or 0 if the fragment shader did not compile or the link
 * failed; the log goes to stderr in that case. */
static gl_es2_uint   build_program( const char *fragment_source,
                                    gl_es2_int *color_location)
{
   char          frag_log[ 512];
   char          link_log[ 512];
   gl_es2_uint   vertex_shader;
   gl_es2_uint   fragment_shader;
   gl_es2_uint   program;
   gl_es2_int    status;
   gl_es2_sizei  length;

   vertex_shader = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( vertex_shader, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( vertex_shader);
   status = 0;
   aex_gl_es2_GetShaderiv( vertex_shader, GL_ES2_COMPILE_STATUS, &status);
   if( ! status)
   {
      length = 0;
      aex_gl_es2_GetShaderInfoLog( vertex_shader, sizeof( link_log), &length, link_log);
      link_log[ length < sizeof( link_log) ? length : sizeof( link_log) - 1] = 0;
      fprintf( stderr, "vertex shader failed to compile:\n%s", link_log);
      aex_gl_es2_DeleteShader( vertex_shader);
      return( 0);
   }

   if( ! compile_fragment( fragment_source, &fragment_shader,
                           frag_log, sizeof( frag_log)))
   {
      fprintf( stderr, "expected the fragment shader to compile, but it failed:\n%s",
               frag_log);
      aex_gl_es2_DeleteShader( vertex_shader);
      return( 0);
   }

   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, vertex_shader);
   aex_gl_es2_AttachShader( program, fragment_shader);
   aex_gl_es2_BindAttribLocation( program, 0, "aPos");
   aex_gl_es2_LinkProgram( program);

   aex_gl_es2_DeleteShader( vertex_shader);
   aex_gl_es2_DeleteShader( fragment_shader);

   status = 0;
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   if( ! status)
   {
      length = 0;
      aex_gl_es2_GetProgramInfoLog( program, sizeof( link_log), &length, link_log);
      link_log[ length < sizeof( link_log) ? length : sizeof( link_log) - 1] = 0;
      fprintf( stderr, "program failed to link:\n%s", link_log);
      aex_gl_es2_DeleteProgram( program);
      return( 0);
   }

   *color_location = aex_gl_es2_GetUniformLocation( program, "uColor");
   if( *color_location < 0)
   {
      fprintf( stderr, "uColor uniform not found\n");
      aex_gl_es2_DeleteProgram( program);
      return( 0);
   }
   return( program);
}


/* Draws the full viewport in green. A shader that indexes gl_FragData with a
 * uniform gets that uniform set to 0 - the only index that names the color
 * output. */
static void   draw_full( gl_es2_uint program, gl_es2_int color_location)
{
   float         positions[ 8];
   gl_es2_int    index_location;

   positions[ 0] = -1.0f;
   positions[ 1] = -1.0f;
   positions[ 2] =  1.0f;
   positions[ 3] = -1.0f;
   positions[ 4] = -1.0f;
   positions[ 5] =  1.0f;
   positions[ 6] =  1.0f;
   positions[ 7] =  1.0f;

   aex_gl_es2_UseProgram( program);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, positions);
   aex_gl_es2_Uniform4f( color_location, 0.0f, 1.0f, 0.0f, 1.0f);

   index_location = aex_gl_es2_GetUniformLocation( program, "uIndex");
   if( index_location >= 0)
      aex_gl_es2_Uniform1i( index_location, 0);

   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
}


/* Draws the full viewport with `fragment_source` and requires the centre pixel
 * to be the green it wrote. A shader whose color output the rasterizer ignores
 * leaves the red clear color in place. */
static int   check_output( const char *name, const char *fragment_source)
{
   gl_es2_uint     program;
   gl_es2_int      color_location;
   unsigned char   pixel[ 4];

   program = build_program( fragment_source, &color_location);
   if( ! program)
      return( 1);

   aex_gl_es2_ClearColor( 1.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);

   draw_full( program, color_location);

   aex_gl_es2_ReadPixels( SIZE / 2, SIZE / 2, 1, 1,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);
   aex_gl_es2_DeleteProgram( program);

   if( (pixel[ 0] != 0) || (pixel[ 1] != 255) ||
       (pixel[ 2] != 0) || (pixel[ 3] != 255))
   {
      fprintf( stderr,
               "%s: centre pixel was %u,%u,%u,%u, expected 0,255,0,255\n",
               name,
               (unsigned int) pixel[ 0], (unsigned int) pixel[ 1],
               (unsigned int) pixel[ 2], (unsigned int) pixel[ 3]);
      return( 1);
   }
   return( 0);
}


int   main( int argc, char *argv[])
{
   int   r;

   r = aex_gl_es2_context_init( 32, 8, 32, SIZE, SIZE);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init( 32, 8, 32) failed: %d\n", r);
      return( 1);
   }

   aex_gl_es2_PixelStorei( GL_ES2_PACK_ALIGNMENT, 1);
   aex_gl_es2_Viewport( 0, 0, SIZE, SIZE);

   /* The color of a shader that writes gl_FragData comes from gl_FragData[0],
    * whether the index is static or a run-time value the compiler cannot fold. */
   if( check_output( "fragdata-static", fragdata_source))
      return( 1);
   if( check_output( "fragdata-uniform-index", fragdata_uniform_source))
      return( 1);

   /* gl_FragColor is still the color output for a shader that writes it. */
   if( check_output( "fragcolor", fragcolor_source))
      return( 1);

   /* Writing both outputs is a compile error, and the gl_FragData write counts
    * as a static assignment even from a function that is never called. */
   if( check_rejects( "fragcolor-and-fragdata",
                      fragcolor_and_fragdata_source, both_writes_needle))
      return( 1);
   if( check_rejects( "fragcolor-and-unused-fragdata",
                      fragcolor_and_unused_fragdata_source, both_writes_needle))
      return( 1);

   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glGetError reported an error\n");
      return( 1);
   }

   printf( "headless GLES2 gl_FragData color output OK\n");
   return( 0);
}

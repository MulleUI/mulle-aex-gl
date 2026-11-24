/* Stencil comparison operand order test.
 *
 * The stencil test passes when
 *
 *     ( ref & mask ) <func> ( stencil & mask )
 *
 * with the reference value on the *left*: GL_LESS passes if ref < stencil,
 * GL_GREATER if ref > stencil, and so on (ES 2.0 v2.0.25 4.1.5; the Khronos
 * glStencilFunc reference page spells all eight out). The shim compared the
 * other way around - `stencil <func> ref` - which turns every ordering
 * function into its opposite. EQUAL and NOTEQUAL are symmetric and were
 * unaffected, which is why only the ordering functions showed up.
 *
 * dEQP-GLES2 finds this as all 20 fbo.render.stencil.* cases: the test draws a
 * quad with GL_GREATER and the reference value on the side the spec selects,
 * so with the operands swapped the quad lands on the other half of the
 * framebuffer, an image-sized difference.
 *
 * The test primes the stencil buffer to 5 on the left half and 0 on the right,
 * then draws the same full-screen quad four times, once per ordering function,
 * each with a colour of its own. Correct operand order paints blue on the left
 * and yellow on the right; swapped operands paint yellow on the left and blue
 * on the right.
 *
 * Output policy: like test/103-rgb-read-alpha, failures go to stderr and stdout
 * only ever carries the success line the golden holds. */

#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>
#include <string.h>


#define SIZE   16


static int   check_shader( gl_es2_uint shader)
{
   gl_es2_char   log[ 512];
   gl_es2_int    status;
   gl_es2_sizei  length;

   aex_gl_es2_GetShaderiv( shader, GL_ES2_COMPILE_STATUS, &status);
   if( status)
      return( 0);

   aex_gl_es2_GetShaderInfoLog( shader, sizeof( log), &length, log);
   log[ length < sizeof( log) ? length : sizeof( log) - 1] = 0;
   fprintf( stderr, "shader compile failed: %s\n", log);
   return( 1);
}


static int   check_program( gl_es2_uint program)
{
   gl_es2_char   log[ 512];
   gl_es2_int    status;
   gl_es2_sizei  length;

   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   if( status)
      return( 0);

   aex_gl_es2_GetProgramInfoLog( program, sizeof( log), &length, log);
   log[ length < sizeof( log) ? length : sizeof( log) - 1] = 0;
   fprintf( stderr, "program link failed: %s\n", log);
   return( 1);
}


static gl_es2_int   color_location;


/* Draws an axis aligned quad in normalized device coordinates. */
static void   draw_quad( gl_es2_uint program, float x0, float y0, float x1, float y1)
{
   float   positions[ 8];

   positions[ 0] = x0;
   positions[ 1] = y0;
   positions[ 2] = x1;
   positions[ 3] = y0;
   positions[ 4] = x0;
   positions[ 5] = y1;
   positions[ 6] = x1;
   positions[ 7] = y1;

   aex_gl_es2_UseProgram( program);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, positions);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
}


/* Draws the full viewport with a stencil function of its own and `color`, and
 * leaves the stencil buffer alone. */
static void   draw_with_func( gl_es2_uint program,
                              gl_es2_enum func,
                              gl_es2_int  ref,
                              float r, float g, float b)
{
   aex_gl_es2_StencilFunc( func, ref, 0xFF);
   aex_gl_es2_StencilOp( GL_ES2_KEEP, GL_ES2_KEEP, GL_ES2_KEEP);
   aex_gl_es2_UseProgram( program);
   aex_gl_es2_Uniform4f( color_location, r, g, b, 1.0f);
   draw_quad( program, -1.0f, -1.0f, 1.0f, 1.0f);
}


static int   is_color( const unsigned char *pixel, unsigned char r, unsigned char g, unsigned char b)
{
   return( (pixel[ 0] == r) && (pixel[ 1] == g) && (pixel[ 2] == b) && (pixel[ 3] == 255));
}


int   main( int argc, char *argv[])
{
   static const char   *vertex_source =
      "#version 100\n"
      "attribute vec2 aPos;\n"
      "void main()\n"
      "{\n"
      "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
      "}\n";
   static const char   *fragment_source =
      "#version 100\n"
      "precision mediump float;\n"
      "uniform vec4 uColor;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = uColor;\n"
      "}\n";
   unsigned char        left[ 4];
   unsigned char        right[ 4];
   gl_es2_uint          vertex_shader;
   gl_es2_uint          fragment_shader;
   gl_es2_uint          program;
   int                  r;

   /* A 16 bit stencil buffer on the default framebuffer is all this needs. */
   r = aex_gl_es2_context_init( 32, 16, 0, SIZE, SIZE);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init failed: %d\n", r);
      return( 1);
   }

   aex_gl_es2_PixelStorei( GL_ES2_PACK_ALIGNMENT, 1);

   vertex_shader = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( vertex_shader, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( vertex_shader);
   if( check_shader( vertex_shader))
      return( 1);

   fragment_shader = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( fragment_shader, 1, &fragment_source, NULL);
   aex_gl_es2_CompileShader( fragment_shader);
   if( check_shader( fragment_shader))
      return( 1);

   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, vertex_shader);
   aex_gl_es2_AttachShader( program, fragment_shader);
   aex_gl_es2_BindAttribLocation( program, 0, "aPos");
   aex_gl_es2_LinkProgram( program);
   if( check_program( program))
      return( 1);

   color_location = aex_gl_es2_GetUniformLocation( program, "uColor");
   if( color_location < 0)
   {
      fprintf( stderr, "uColor uniform not found\n");
      return( 1);
   }

   aex_gl_es2_Viewport( 0, 0, SIZE, SIZE);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_ClearStencil( 0);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);

   /* Prime the stencil buffer: 5 over the left half, 0 over the right. */
   aex_gl_es2_Enable( GL_ES2_STENCIL_TEST);
   aex_gl_es2_StencilFunc( GL_ES2_ALWAYS, 5, 0xFF);
   aex_gl_es2_StencilOp( GL_ES2_REPLACE, GL_ES2_REPLACE, GL_ES2_REPLACE);
   aex_gl_es2_UseProgram( program);
   aex_gl_es2_Uniform4f( color_location, 0.0f, 0.0f, 0.0f, 1.0f);
   draw_quad( program, -1.0f, -1.0f, 0.0f, 1.0f);

   /* GL_GREATER with ref 3: 3 > 0 passes on the right, 3 > 5 fails on the
    * left. Green marks the right half. */
   draw_with_func( program, GL_ES2_GREATER, 3, 0.0f, 1.0f, 0.0f);
   /* GL_LESS with ref 3: 3 < 5 passes on the left. Red marks the left half. */
   draw_with_func( program, GL_ES2_LESS, 3, 1.0f, 0.0f, 0.0f);
   /* GL_LEQUAL with ref 5: 5 <= 5 passes on the left only. Blue marks the
    * left half. */
   draw_with_func( program, GL_ES2_LEQUAL, 5, 0.0f, 0.0f, 1.0f);
   /* GL_GEQUAL with ref 1: 1 >= 0 passes on the right only. Yellow marks the
    * right half. */
   draw_with_func( program, GL_ES2_GEQUAL, 1, 1.0f, 1.0f, 0.0f);

   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glGetError reported an error\n");
      return( 1);
   }

   aex_gl_es2_ReadPixels( SIZE / 4, SIZE / 2, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, left);
   aex_gl_es2_ReadPixels( 3 * SIZE / 4, SIZE / 2, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, right);

   /* Left half (stencil 5): blue from GL_LEQUAL. Right half (stencil 0):
    * yellow from GL_GEQUAL. With the operands swapped these come out the other
    * way around. */
   if( ! is_color( left, 0, 0, 255))
   {
      fprintf( stderr,
               "left half (stencil 5) was %u,%u,%u,%u, expected blue 0,0,255,255\n",
               (unsigned int) left[ 0], (unsigned int) left[ 1],
               (unsigned int) left[ 2], (unsigned int) left[ 3]);
      return( 1);
   }
   if( ! is_color( right, 255, 255, 0))
   {
      fprintf( stderr,
               "right half (stencil 0) was %u,%u,%u,%u, expected yellow 255,255,0,255\n",
               (unsigned int) right[ 0], (unsigned int) right[ 1],
               (unsigned int) right[ 2], (unsigned int) right[ 3]);
      return( 1);
   }

   aex_gl_es2_Disable( GL_ES2_STENCIL_TEST);
   aex_gl_es2_DeleteShader( vertex_shader);
   aex_gl_es2_DeleteShader( fragment_shader);
   aex_gl_es2_DeleteProgram( program);

   printf( "headless GLES2 stencil function order OK\n");
   return( 0);
}

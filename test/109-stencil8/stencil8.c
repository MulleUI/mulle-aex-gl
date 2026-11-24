/* Headless GLES2 8 bit stencil buffer.
 *
 * The core library supports 16 and 8 bit stencil. 16 bit is its own history
 * (test/50-stencil pins it); 8 bit exists because the EGL shim advertises an
 * 8 bit stencil in its single config, matching deqp's canonical
 * rgba8888d24s8ms0 and the real ES2 devices deqp was written against.
 *
 * context_init( 32, 8, 32, ...) asks for the 8 bit plane, which is one byte
 * per pixel instead of two. Three things on that path are easy to get wrong and
 * none of them shows up in a 16 bit run:
 *
 *   - the clear, which runs blitter_blit_apply_mask8(). Its fast path built
 *     the left and right edge masks the wrong way around and handed that
 *     helper an un-replicated value, so a stencil clear only landed on every
 *     eighth column and left the other seven bytes alone. deqp's
 *     depth_stencil_clear.stencil* cases show it as a striped image diff.
 *     A scissored clear reaches the same helper with a left edge that is not
 *     on a byte boundary and a width that is not a multiple of 8 - the
 *     partial-word case deqp's *_scissored cases hit - so that is checked too.
 *   - the stencil compare, which loads one element per fragment. Loading a
 *     32 bit word from an 8 bit plane reads three neighbouring pixels, so the
 *     test in a fragment would depend on its neighbours.
 *   - the glStencilFunc reference value, which the spec clamps to the plane's
 *     width rather than reducing it modulo the width. deqp's
 *     fragment_ops.stencil probes 1 << bits and -1, which only land somewhere
 *     sensitive when the plane is 8 bits (the 16 bit variant degenerates: the
 *     generated cells are zero sized).
 *
 * The clear and compare are checked over a whole row rather than a sample, so
 * a clear that misses columns shows up. The renderbuffer half pins the format
 * fix: a GL_STENCIL_INDEX8 renderbuffer must report a stencil size of 8, not
 * the 16 the old code stored it as.
 *
 * It runs on the software path; no GPU backend is installed. */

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


/* Draws the full viewport in `color`, leaving the stencil buffer untouched. */
static void   draw_full( gl_es2_uint program, float r, float g, float b)
{
   float   positions[ 8];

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
   aex_gl_es2_Uniform4f( color_location, r, g, b, 1.0f);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
}


static int   is_color( const unsigned char *pixel,
                       unsigned char r, unsigned char g, unsigned char b)
{
   return( (pixel[ 0] == r) && (pixel[ 1] == g) && (pixel[ 2] == b) && (pixel[ 3] == 255));
}


/* Clears the stencil to `value` over the whole viewport, then draws green
 * where GL_LEQUAL `ref` passes. Every pixel of the middle row must be green
 * when ref <= value and red when ref > value. A clear that misses columns, or
 * a compare that reads the wrong element, shows up as a mismatch here. */
static int   check_clear_and_compare( gl_es2_uint program,
                                      gl_es2_int value, gl_es2_int ref)
{
   unsigned char   pixel[ 4];
   int             x, want_green;

   want_green = (ref <= value);

   aex_gl_es2_ClearColor( 1.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);

   aex_gl_es2_ClearStencil( value);
   aex_gl_es2_Clear( GL_ES2_STENCIL_BUFFER_BIT);

   aex_gl_es2_StencilFunc( GL_ES2_LEQUAL, ref, 0xFF);
   aex_gl_es2_StencilOp( GL_ES2_KEEP, GL_ES2_KEEP, GL_ES2_KEEP);
   draw_full( program, 0.0f, 1.0f, 0.0f);

   for( x = 0; x < SIZE; ++x)
   {
      aex_gl_es2_ReadPixels( x, SIZE / 2, 1, 1,
                             GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);
      if( want_green ? ! is_color( pixel, 0, 255, 0)
                     : ! is_color( pixel, 255, 0, 0))
      {
         fprintf( stderr,
                  "clear %d, LEQUAL %d: pixel x=%d was %u,%u,%u,%u, expected %s\n",
                  (int) value, (int) ref, x,
                  (unsigned int) pixel[ 0], (unsigned int) pixel[ 1],
                  (unsigned int) pixel[ 2], (unsigned int) pixel[ 3],
                  want_green ? "green" : "red");
         return( 1);
      }
   }
   return( 0);
}


/* A scissored stencil clear touches only its rectangle, which drives the 8 bit
 * clear with a non-zero left edge and a width that need not be a multiple of 8.
 * That is the partial-word case inside blitter_blit_apply_mask8() - the one
 * deqp's depth_stencil_clear.*_scissored cases reach - and the enclosing
 * compare then has to read the same bytes back. The rectangle is 8 wide with a
 * left edge at x=2 and runs from y=4 to 12; both the scissor rectangle and
 * glReadPixels() are symmetric about the middle row, so the check reads row 8
 * without having to reconcile the two y directions. */
static int   check_scissored_clear( gl_es2_uint program)
{
   unsigned char   pixel[ 4];
   int             x;

   aex_gl_es2_ClearColor( 1.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);

   aex_gl_es2_ClearStencil( 0);
   aex_gl_es2_Clear( GL_ES2_STENCIL_BUFFER_BIT);

   aex_gl_es2_Enable( GL_ES2_SCISSOR_TEST);
   aex_gl_es2_Scissor( 2, 4, 8, 8);
   aex_gl_es2_ClearStencil( 0xAB);
   aex_gl_es2_Clear( GL_ES2_STENCIL_BUFFER_BIT);
   aex_gl_es2_Disable( GL_ES2_SCISSOR_TEST);

   /* LEQUAL 0x80 passes inside the cleared rectangle (0x80 <= 0xAB) and fails
    * everywhere else (0x80 <= 0 is false). */
   aex_gl_es2_StencilFunc( GL_ES2_LEQUAL, 0x80, 0xFF);
   aex_gl_es2_StencilOp( GL_ES2_KEEP, GL_ES2_KEEP, GL_ES2_KEEP);
   draw_full( program, 0.0f, 1.0f, 0.0f);

   for( x = 0; x < SIZE; ++x)
   {
      int   want_green = (x >= 2) && (x < 10);

      aex_gl_es2_ReadPixels( x, 8, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);
      if( want_green ? ! is_color( pixel, 0, 255, 0)
                     : ! is_color( pixel, 255, 0, 0))
      {
         fprintf( stderr,
                  "scissored clear: pixel x=%d was %u,%u,%u,%u, expected %s\n", x,
                  (unsigned int) pixel[ 0], (unsigned int) pixel[ 1],
                  (unsigned int) pixel[ 2], (unsigned int) pixel[ 3],
                  want_green ? "green" : "red");
         return( 1);
      }
   }
   return( 0);
}


/* Clears the stencil to `clear_value`, REPLACEs every pixel with `ref` under
 * ALWAYS, then draws green where the stored stencil equals `stored`. */
static void   replace_then_compare( gl_es2_uint program,
                                    gl_es2_int clear_value, gl_es2_int ref,
                                    gl_es2_int stored, unsigned char *pixel)
{
   aex_gl_es2_ClearColor( 1.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_ClearStencil( clear_value);
   aex_gl_es2_Clear( GL_ES2_STENCIL_BUFFER_BIT);

   aex_gl_es2_StencilFunc( GL_ES2_ALWAYS, ref, 0xFF);
   aex_gl_es2_StencilOp( GL_ES2_REPLACE, GL_ES2_REPLACE, GL_ES2_REPLACE);
   /* Same colour as the clear, so a failed compare below leaves red behind. */
   draw_full( program, 1.0f, 0.0f, 0.0f);

   aex_gl_es2_StencilFunc( GL_ES2_EQUAL, stored, 0xFF);
   aex_gl_es2_StencilOp( GL_ES2_KEEP, GL_ES2_KEEP, GL_ES2_KEEP);
   draw_full( program, 0.0f, 1.0f, 0.0f);

   aex_gl_es2_ReadPixels( SIZE / 2, SIZE / 2, 1, 1,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);
}


/* glStencilFunc clamps its reference value to the width of the stencil plane
 * (ES 2.0 v2.0.25 4.1.5), it does not cut it down modulo that width. deqp's
 * fragment_ops.stencil probes the out-of-range values 1 << bits and -1; on an
 * 8 bit plane those clamp to 255 and 0. A REPLACE with ref 256 must therefore
 * store 255 where an unclamped reference would store 0, and each case is
 * checked from both sides - the clamped value matches and the modulo value
 * does not. */
static int   check_ref_clamp( gl_es2_uint program)
{
   unsigned char   pixel[ 4];

   /* ref 256 clamps to 255: EQUAL 255 matches ... */
   replace_then_compare( program, 0, 256, 255, pixel);
   if( ! is_color( pixel, 0, 255, 0))
   {
      fprintf( stderr, "REPLACE ref 256 stored no 255 (clamped value missing)\n");
      return( 1);
   }

   /* ... and EQUAL 0 does not, which is where the modulo value 256 & 0xFF
    * would have landed. */
   replace_then_compare( program, 0xAB, 256, 0, pixel);
   if( ! is_color( pixel, 255, 0, 0))
   {
      fprintf( stderr, "ref 256 matched a stored 0 (reference was truncated, not clamped)\n");
      return( 1);
   }

   /* ref -1 clamps to 0: EQUAL 0 matches ... */
   replace_then_compare( program, 0xAB, -1, 0, pixel);
   if( ! is_color( pixel, 0, 255, 0))
   {
      fprintf( stderr, "REPLACE ref -1 stored no 0 (clamped value missing)\n");
      return( 1);
   }

   /* ... and EQUAL 255 does not, where the modulo value -1 & 0xFF would be. */
   replace_then_compare( program, 0xAB, -1, 255, pixel);
   if( ! is_color( pixel, 255, 0, 0))
   {
      fprintf( stderr, "ref -1 matched a stored 255 (reference was truncated, not clamped)\n");
      return( 1);
   }

   return( 0);
}


static int   check_renderbuffer_stencil_size( gl_es2_enum format, gl_es2_int expected)
{
   gl_es2_uint   renderbuffer;
   gl_es2_int    size;

   renderbuffer = 0;
   aex_gl_es2_GenRenderbuffers( 1, &renderbuffer);
   aex_gl_es2_BindRenderbuffer( GL_ES2_RENDERBUFFER, renderbuffer);
   aex_gl_es2_RenderbufferStorage( GL_ES2_RENDERBUFFER, format, SIZE, SIZE);
   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glRenderbufferStorage( 0x%04x) raised an error\n",
               (unsigned int) format);
      aex_gl_es2_DeleteRenderbuffers( 1, &renderbuffer);
      return( 1);
   }

   size = -1;
   aex_gl_es2_GetRenderbufferParameteriv( GL_ES2_RENDERBUFFER,
                                          GL_ES2_RENDERBUFFER_STENCIL_SIZE, &size);
   aex_gl_es2_DeleteRenderbuffers( 1, &renderbuffer);
   if( size != expected)
   {
      fprintf( stderr,
               "GL_RENDERBUFFER_STENCIL_SIZE for format 0x%04x was %d, expected %d\n",
               (unsigned int) format, (int) size, (int) expected);
      return( 1);
   }
   return( 0);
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
   gl_es2_int    bits;
   gl_es2_uint   vertex_shader;
   gl_es2_uint   fragment_shader;
   gl_es2_uint   program;
   int           r;

   /* An 8 bit stencil buffer on the default framebuffer. */
   r = aex_gl_es2_context_init( 32, 8, 32, SIZE, SIZE);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init( 32, 8, 32) failed: %d\n", r);
      return( 1);
   }

   bits = -1;
   aex_gl_es2_GetIntegerv( GL_ES2_STENCIL_BITS, &bits);
   if( bits != 8)
   {
      fprintf( stderr, "GL_STENCIL_BITS was %d, expected 8\n", (int) bits);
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
   aex_gl_es2_Enable( GL_ES2_STENCIL_TEST);

   /* 0xAB is not a multiple of 8, so a clear that only reaches the byte at the
    * start of each 8 byte word leaves a striped buffer that any column checks
    * out. Both the byte-covering clear and the enclosing compare are needed. */
   if( check_clear_and_compare( program, 0xAB, 0x80))   /* 0x80 <= 0xAB: green */
      return( 1);
   if( check_clear_and_compare( program, 0xAB, 0xC0))   /* 0xC0 > 0xAB: red  */
      return( 1);
   if( check_clear_and_compare( program, 0xAB, 0xAB))   /* equal: green       */
      return( 1);
   if( check_clear_and_compare( program, 0xAB, 0xAC))   /* one over: red      */
      return( 1);

   if( check_scissored_clear( program))
      return( 1);

   if( check_ref_clamp( program))
      return( 1);

   aex_gl_es2_Disable( GL_ES2_STENCIL_TEST);

   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glGetError reported an error\n");
      return( 1);
   }

   /* The renderbuffer layout is a separate door into the same kind of storage.
    * GL_STENCIL_INDEX8 is the one stencil format ES2 has; it must report 8, not
    * the 16 the old code stored it as. GL_STENCIL_INDEX16 is desktop GL, not
    * ES2 - the format table does not carry it, so the call is rejected. */
   if( check_renderbuffer_stencil_size( GL_ES2_STENCIL_INDEX8, 8))
      return( 1);

   aex_gl_es2_DeleteShader( vertex_shader);
   aex_gl_es2_DeleteShader( fragment_shader);
   aex_gl_es2_DeleteProgram( program);

   printf( "headless GLES2 8 bit stencil OK\n");
   return( 0);
}

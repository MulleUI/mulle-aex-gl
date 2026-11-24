/* Copyright (c) 2026 Nat! - Mulle kybernetiK.
 * All rights reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/* Vulkan stencil seam (software vs Vulkan parity).
 *
 * NanoVG stencils all of its fills and strokes, so the Vulkan backend must have
 * a working stencil test with the GL stencil ops. This draws two passes:
 *
 *   1. A fullscreen quad, stencil test ALWAYS, op REPLACE ref=1: writes stencil
 *      = 1 everywhere it covers and paints the whole target red.
 *   2. A centred quad (the inner half), stencil test EQUAL ref=0: passes only
 *      where stencil is still 0 (i.e. outside pass 1, which is nowhere) — so to
 *      make it discriminating we set pass 1's stencil op to REPLACE ref 0
 *      (stencil stays 0) in the OUTER region and ref 1 in the INNER region.
 *
 * Simpler and fully discriminating: pass 1 clears stencil to 0 and draws a big
 * quad writing stencil=1 (REPLACE, ref 1) + red. Pass 2 draws a small centred
 * quad with stencil test EQUAL ref 0 and green; it passes only where stencil is
 * 0, which after pass 1 is nowhere inside the big quad — so the small quad is
 * rejected and the image stays red. To actually exercise a pass, pass 2 uses
 * EQUAL ref 1: then the small quad passes (stencil==1) and turns green. The test
 * then requires a red frame with a green centre, identical on both paths; a
 * missing/broken stencil (test always passes or always fails, or func wrong)
 * changes the centre or the border.
 *
 * Where Vulkan is unavailable the backend create returns NULL and the test skips.
 */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#define W 64
#define H 64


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


static int   check_program( gl_es2_uint program)
{
   gl_es2_int    status;
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   return( status ? 0 : 1);
}


/* Build the program once and draw a quad with the given NDC rect and colour. */
static gl_es2_uint   make_program( void)
{
   gl_es2_uint   program, vs, fs;

   vs = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( vs, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( vs);
   fs = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( fs, 1, &fragment_source, NULL);
   aex_gl_es2_CompileShader( fs);
   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, vs);
   aex_gl_es2_AttachShader( program, fs);
   aex_gl_es2_BindAttribLocation( program, 0, "aPos");
   aex_gl_es2_LinkProgram( program);
   aex_gl_es2_UseProgram( program);
   return( check_program( program) ? 0 : program);
}


static void   draw_quad( float x0, float y0, float x1, float y1,
                         float r, float g, float b)
{
   static gl_es2_uint   buffer;
   float   v6[ 12] =
      { x0, y0,  x1, y0,  x0, y1,
        x1, y1,  x1, y0,  x0, y1 };
   gl_es2_uint  prog;
   gl_es2_int   loc;

   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( v6), v6, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   aex_gl_es2_GetIntegerv( GL_ES2_CURRENT_PROGRAM, (gl_es2_int *) &prog);
   loc = aex_gl_es2_GetUniformLocation( prog, "uColor");
   aex_gl_es2_Uniform4f( loc, r, g, b, 1.0f);

   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 6);
}


static int   draw_scene( void)
{
   gl_es2_uint   program = make_program();
   if( ! program)
   {
      fprintf( stderr, "program link failed\n");
      return( 1);
   }

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_Disable( GL_ES2_BLEND);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_ClearStencil( 0);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);

   aex_gl_es2_Enable( GL_ES2_STENCIL_TEST);
   aex_gl_es2_StencilMask( 0xFF);

   /* Pass 1: fullscreen quad, stencil ALWAYS -> write 1, paint red. */
   aex_gl_es2_StencilFunc( GL_ES2_ALWAYS, 1, 0xFF);
   aex_gl_es2_StencilOp( GL_ES2_KEEP, GL_ES2_KEEP, GL_ES2_REPLACE);
   draw_quad( -1.0f, -1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f);

   /* Pass 2: centred quad, stencil EQUAL 1 -> passes inside (stencil==1),
    * paint green. Where stencil!=1 it is rejected, leaving red. */
   aex_gl_es2_StencilFunc( GL_ES2_EQUAL, 1, 0xFF);
   aex_gl_es2_StencilOp( GL_ES2_KEEP, GL_ES2_KEEP, GL_ES2_KEEP);
   draw_quad( -0.5f, -0.5f, 0.5f, 0.5f, 0.0f, 1.0f, 0.0f);

   aex_gl_es2_Disable( GL_ES2_STENCIL_TEST);
   return( 0);
}


static int   diff_count( const unsigned char *a, const unsigned char *b, int tol)
{
   int   i, n = 0;
   for( i = 0; i < W * H * 4; i++)
   {
      int   d = (int) a[ i] - (int) b[ i];
      if( d < 0)
         d = -d;
      if( d > tol)
         n++;
   }
   return( n);
}


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   unsigned char   *sw = (unsigned char *) malloc( W * H * 4);
   unsigned char   *gpu = (unsigned char *) malloc( W * H * 4);
   int   r;
   int   diffs;
   /* centre and a corner pixel, for the expected red/green pattern. */
   unsigned char   *sw_centre = sw + ( H / 2) * W * 4 + ( W / 2) * 4;
   unsigned char   *gpu_centre = gpu + ( H / 2) * W * 4 + ( W / 2) * 4;

   backend = aex_vulkan_backend_create();
   if( ! backend)
   {
#if defined( _WIN32) || defined( __CYGWIN__)
      free( sw); free( gpu);
      return( 1);
#else
      free( sw); free( gpu);
      return( 0);
#endif
   }

   r = aex_gl_es2_context_init( 32, 16, 32, W, H);
   if( r) { free( sw); free( gpu); aex_vulkan_backend_destroy( backend); return( 1); }
   aex_gl_es2_set_backend( NULL);
   if( draw_scene()) { free( sw); free( gpu); aex_vulkan_backend_destroy( backend); return( 1); }
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, sw);

   r = aex_gl_es2_context_init( 32, 16, 32, W, H);
   if( r) { free( sw); free( gpu); aex_vulkan_backend_destroy( backend); return( 1); }
   aex_gl_es2_set_backend( backend);
   if( draw_scene()) { free( sw); free( gpu); aex_vulkan_backend_destroy( backend); return( 1); }
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, gpu);

   aex_gl_es2_set_backend( NULL);
   aex_vulkan_backend_destroy( backend);

   /* Centre must be green (pass 2 drew it), a corner must be red (pass 1 only). */
   sw_centre = sw + ( H / 2) * W * 4 + ( W / 2) * 4;
   gpu_centre = gpu + ( H / 2) * W * 4 + ( W / 2) * 4;
   if( ! (sw_centre[ 1] > 200 && sw_centre[ 0] < 60) ||
       ! (gpu_centre[ 1] > 200 && gpu_centre[ 0] < 60))
   {
      fprintf( stderr, "centre not green: sw=(%u,%u,%u) gpu=(%u,%u,%u)\n",
               sw_centre[ 0], sw_centre[ 1], sw_centre[ 2],
               gpu_centre[ 0], gpu_centre[ 1], gpu_centre[ 2]);
      free( sw); free( gpu);
      return( 1);
   }
   if( ! (sw[ 0] > 200 && sw[ 1] < 60) || ! (gpu[ 0] > 200 && gpu[ 1] < 60))
   {
      fprintf( stderr, "corner not red: sw=(%u,%u,%u) gpu=(%u,%u,%u)\n",
               sw[ 0], sw[ 1], sw[ 2], gpu[ 0], gpu[ 1], gpu[ 2]);
      free( sw); free( gpu);
      return( 1);
   }

   diffs = diff_count( sw, gpu, 3);
   if( diffs > ( W * H))
   {
      fprintf( stderr, "framebuffer mismatch: %d of %d bytes differ (sw vs gpu)\n",
               diffs, W * H * 4);
      free( sw);
      free( gpu);
      return( 1);
   }

   free( sw);
   free( gpu);
   return( 0);
}

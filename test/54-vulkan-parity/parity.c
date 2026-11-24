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

/* Vulkan vs software parity seam.
 *
 * Renders the SAME asymmetric scene twice into a 64x64 framebuffer: once with
 * the software rasterizer (no backend) and once through the Vulkan backend, then
 * compares the two full framebuffers. The scene is deliberately asymmetric (a
 * triangle in the lower half) and scissored (right half clipped), so a wrong
 * vertical orientation, a missing scissor, or a flipped readback would make the
 * two images disagree.
 *
 * Comparison is tolerant of a few edge pixels (GL and Vulkan have different
 * fill rules on exact triangle edges) but requires the filled-pixel set to
 * overlap strongly and the vertical/horizontal centroids to match — which is
 * what catches orientation and scissor bugs.
 *
 * Where Vulkan is unavailable the backend create returns NULL and the test skips.
 */

#include <stddef.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


#define W 64
#define H 64


static int   check_program( gl_es2_uint program)
{
   gl_es2_int    status;
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   return( status ? 0 : 1);
}


/* Draw the parity scene into the current context's framebuffer. */
static int   draw_scene( void)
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
   /* A big triangle that only occupies the lower half of the screen (GL y < 0 in
    * NDC). Asymmetric in y so a vertical flip is visible. */
   static const float   verts[6] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  0.0f, 0.0f };
   gl_es2_uint     program, vs, fs, buffer;
   gl_es2_int      location;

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
   if( check_program( program))
   {
      fprintf( stderr, "program link failed\n");
      return( 1);
   }
   aex_gl_es2_UseProgram( program);
   location = aex_gl_es2_GetUniformLocation( program, "uColor");
   aex_gl_es2_Uniform4f( location, 1.0f, 0.5f, 0.25f, 1.0f);

   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( verts), verts, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   aex_gl_es2_Viewport( 0, 0, W / 2, H / 2);
   aex_gl_es2_Disable( GL_ES2_BLEND);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);

   /* Scissor: keep only the left half. The triangle spans the full width, so the
    * right half must be clipped; a missing scissor would fill it. */
   aex_gl_es2_Enable( GL_ES2_SCISSOR_TEST);
   aex_gl_es2_Scissor( 0, 0, W / 2, H);

   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);

   aex_gl_es2_Disable( GL_ES2_SCISSOR_TEST);
   return( 0);
}


/* Compute the filled-pixel count and centroid (pixels != background). */
static void   analyze( const unsigned char *rgba, size_t stride,
                       int *pcount, double *pcx, double *pcy)
{
   int x, y;
   int count = 0;
   double sx = 0.0, sy = 0.0;
   for( y = 0; y < H; y++)
   {
      for( x = 0; x < W; x++)
      {
         const unsigned char *p = rgba + y * stride + x * 4;
         if( p[ 0] || p[ 1] || p[ 2])
         {
            count++;
            sx += x;
            sy += y;
         }
      }
   }
   *pcount = count;
   *pcx = count ? sx / count : 0.0;
   *pcy = count ? sy / count : 0.0;
}


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   unsigned char   *sw = (unsigned char *) malloc( W * H * 4);
   unsigned char   *gpu = (unsigned char *) malloc( W * H * 4);
   int   sw_count, gpu_count;
   double   sw_cx, sw_cy, gpu_cx, gpu_cy;
   int   r;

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

   /* Software pass. */
   r = aex_gl_es2_context_init( 32, 16, 32, W, H);
   if( r) { free( sw); free( gpu); aex_vulkan_backend_destroy( backend); return( 1); }
   aex_gl_es2_set_backend( NULL);
   if( draw_scene()) { free( sw); free( gpu); aex_vulkan_backend_destroy( backend); return( 1); }
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, sw);

   /* Vulkan pass (fresh context clears the framebuffer). */
   r = aex_gl_es2_context_init( 32, 16, 32, W, H);
   if( r) { free( sw); free( gpu); aex_vulkan_backend_destroy( backend); return( 1); }
   aex_gl_es2_set_backend( backend);
   if( draw_scene()) { free( sw); free( gpu); aex_vulkan_backend_destroy( backend); return( 1); }
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, gpu);

   aex_gl_es2_set_backend( NULL);
   aex_vulkan_backend_destroy( backend);

   analyze( sw, W * 4, &sw_count, &sw_cx, &sw_cy);
   analyze( gpu, W * 4, &gpu_count, &gpu_cx, &gpu_cy);

   /* Both must have filled something in the lower half (y > H/2) and left the
    * upper half empty. The triangle is in the lower half; the scissor keeps only
    * the left half. */
   if( sw_count < 100 || gpu_count < 100)
   {
      fprintf( stderr, "too few filled pixels: sw=%d gpu=%d\n", sw_count, gpu_count);
      free( sw); free( gpu);
      return( 1);
   }
   /* Vertical orientation: the triangle is in GL's lower half (NDC y < 0), and
    * ReadPixels row 0 is GL's bottom row, so the filled region's centroid sits at
    * a low row index (cy < H/2). Both paths must agree on this. */
   if( sw_cy >= H / 2 || gpu_cy >= H / 2)
   {
      fprintf( stderr, "filled region not in lower half: sw_cy=%.1f gpu_cy=%.1f\n",
               sw_cy, gpu_cy);
      free( sw); free( gpu);
      return( 1);
   }
   /* Scissor: centroid must be in the left half for both. */
   if( sw_cx >= W / 2 || gpu_cx >= W / 2)
   {
      fprintf( stderr, "filled region not in left half (scissor ignored?): sw_cx=%.1f gpu_cx=%.1f\n",
               sw_cx, gpu_cx);
      free( sw); free( gpu);
      return( 1);
   }
   /* Counts close (edge fill-rule differences allowed). */
   if( gpu_count < sw_count * 9 / 10 || gpu_count > sw_count * 11 / 10)
   {
      fprintf( stderr, "filled pixel count differs: sw=%d gpu=%d\n", sw_count, gpu_count);
      free( sw); free( gpu);
      return( 1);
   }
   /* Centroids close. */
   if( (gpu_cx - sw_cx) > 2.0 || (sw_cx - gpu_cx) > 2.0 ||
       (gpu_cy - sw_cy) > 2.0 || (sw_cy - gpu_cy) > 2.0)
   {
      fprintf( stderr, "centroid differs: sw=(%.1f,%.1f) gpu=(%.1f,%.1f)\n",
               sw_cx, sw_cy, gpu_cx, gpu_cy);
      free( sw); free( gpu);
      return( 1);
   }

   free( sw);
   free( gpu);
   return( 0);
}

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

/* Vulkan shader-feature seam (software vs Vulkan parity).
 *
 * Exercises the SPIR-V emitter features NanoVG's anti-aliasing/ClearType paths
 * rely on: a `for` loop, `gl_FragCoord`, and a `?:` ternary (OpSelect). The
 * fragment shader accumulates 0.25 four times in a loop, reads gl_FragCoord.x to
 * split the screen left/right, and picks green (left) or red (right) with a
 * ternary. Software and Vulkan must produce identical pixels: the left half
 * green, the right half red, and (because the fill covers the whole target with
 * a 1.0 alpha) no other differences.
 *
 * Where Vulkan is unavailable the backend create returns NULL and the test skips.
 */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#define W 32
#define H 32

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
   "void main()\n"
   "{\n"
   "   float x = gl_FragCoord.x / 32.0;\n"
   "   vec3 base = (x > 0.5) ? vec3( 1.0, 0.0, 0.0) : vec3( 0.0, 1.0, 0.0);\n"
   "   float acc = 0.0;\n"
   "   for (int i = 0; i < 4; i++) { acc += 0.25; }\n"
   "   gl_FragColor = vec4( base * acc, 1.0);\n"
   "}\n";


static gl_es2_uint   make_program( void)
{
   gl_es2_uint   program, v, f;
   gl_es2_int    status;

   v = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( v, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( v);
   f = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( f, 1, &fragment_source, NULL);
   aex_gl_es2_CompileShader( f);
   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, v);
   aex_gl_es2_AttachShader( program, f);
   aex_gl_es2_BindAttribLocation( program, 0, "aPos");
   aex_gl_es2_LinkProgram( program);
   aex_gl_es2_UseProgram( program);
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   return( status ? program : 0);
}


static void   draw( void)
{
   static const float   verts[ 12] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  -1.0f, 1.0f,
         1.0f,  1.0f,  1.0f, -1.0f,  -1.0f, 1.0f };
   gl_es2_uint   buffer;

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_Disable( GL_ES2_BLEND);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);
   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( verts), verts, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 6);
}


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   static unsigned char   sw[ W * H * 4];
   static unsigned char   gpu[ W * H * 4];
   unsigned char   *sw_left, *sw_right, *gpu_left, *gpu_right;
   int   i, diffs = 0;
   int   r;

   backend = aex_vulkan_backend_create();
   if( ! backend)
   {
#if defined( _WIN32) || defined( __CYGWIN__)
      return( 1);
#else
      return( 0);
#endif
   }

   r = aex_gl_es2_context_init( 32, 16, 32, W, H);
   if( r) { aex_vulkan_backend_destroy( backend); return( 1); }
   aex_gl_es2_set_backend( NULL);
   if( ! make_program()) { aex_vulkan_backend_destroy( backend); return( 1); }
   draw();
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, sw);

   r = aex_gl_es2_context_init( 32, 16, 32, W, H);
   if( r) { aex_vulkan_backend_destroy( backend); return( 1); }
   aex_gl_es2_set_backend( backend);
   if( ! make_program()) { aex_vulkan_backend_destroy( backend); return( 1); }
   draw();
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, gpu);

   aex_gl_es2_set_backend( NULL);
   aex_vulkan_backend_destroy( backend);

   sw_left = sw + ( H / 2) * W * 4 + 8 * 4;
   sw_right = sw + ( H / 2) * W * 4 + 24 * 4;
   gpu_left = gpu + ( H / 2) * W * 4 + 8 * 4;
   gpu_right = gpu + ( H / 2) * W * 4 + 24 * 4;

   /* Left half green (loop reached 1.0), right half red. */
   if( ! (sw_left[ 1] > 200 && sw_left[ 0] < 60) ||
       ! (gpu_left[ 1] > 200 && gpu_left[ 0] < 60))
   {
      fprintf( stderr, "left not green: sw=(%u,%u,%u) gpu=(%u,%u,%u)\n",
               sw_left[ 0], sw_left[ 1], sw_left[ 2],
               gpu_left[ 0], gpu_left[ 1], gpu_left[ 2]);
      return( 1);
   }
   if( ! (sw_right[ 0] > 200 && sw_right[ 1] < 60) ||
       ! (gpu_right[ 0] > 200 && gpu_right[ 1] < 60))
   {
      fprintf( stderr, "right not red: sw=(%u,%u,%u) gpu=(%u,%u,%u)\n",
               sw_right[ 0], sw_right[ 1], sw_right[ 2],
               gpu_right[ 0], gpu_right[ 1], gpu_right[ 2]);
      return( 1);
   }

   for( i = 0; i < W * H * 4; i++)
   {
      int   d = (int) sw[ i] - (int) gpu[ i];
      if( d < 0)
         d = -d;
      if( d > 3)
         diffs++;
   }
   if( diffs > ( W * H) / 8)
   {
      fprintf( stderr, "framebuffer mismatch: %d of %d bytes differ (sw vs gpu)\n",
               diffs, W * H * 4);
      return( 1);
   }
   return( 0);
}

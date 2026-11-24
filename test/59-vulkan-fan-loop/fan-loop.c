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

/* Vulkan triangle-fan / line-loop seam (software vs Vulkan parity).
 *
 * GLES2 has triangle fans and line loops, which have no direct Vulkan topology.
 * The backend expands them on the CPU into a triangle-list / line-list index
 * sequence. This draws a fan (a pentagon-ish filled shape) and a line loop (a
 * closed square outline), once through software and once through Vulkan, and
 * requires the filled-pixel counts to agree. A missing expansion or wrong index
 * order changes the covered area.
 *
 * Where Vulkan is unavailable the backend create returns NULL and the test skips.
 */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#define W 48
#define H 48


static gl_es2_uint   make_program( void)
{
   static const char   *vs =
      "#version 100\n"
      "attribute vec2 aPos;\n"
      "void main()\n"
      "{\n"
      "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
      "}\n";
   static const char   *fs =
      "#version 100\n"
      "precision mediump float;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = vec4( 1.0, 1.0, 1.0, 1.0);\n"
      "}\n";
   gl_es2_uint   program, v, f;
   gl_es2_int    status;

   v = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( v, 1, &vs, NULL);
   aex_gl_es2_CompileShader( v);
   f = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( f, 1, &fs, NULL);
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


static int   count_nonblack( void)
{
   static unsigned char   px[ W * H * 4];
   int   i, n = 0;
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, px);
   for( i = 0; i < W * H; i++)
      if( px[ i * 4] || px[ i * 4 + 1] || px[ i * 4 + 2])
         n++;
   return( n);
}


static void   clear( void)
{
   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_Disable( GL_ES2_BLEND);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);
}


/* A triangle fan: a pentagon around the centre (5 rim verts, first = centre is
 * NOT how fans work; a fan is centre + rim). Use centre then 5 rim points. */
static int   fan_count( void)
{
   static const float   fan[ 12] =
      { 0.0f, 0.0f,  -0.8f, 0.0f,  -0.25f, 0.7f,  0.6f, 0.5f,  0.6f, -0.5f,  -0.25f, -0.7f };
   gl_es2_uint   buffer;

   clear();
   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( fan), fan, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_FAN, 0, 6);
   return( count_nonblack());
}


static int   loop_count( void)
{
   static const float   loop[ 8] =
      { -0.8f, -0.8f,  0.8f, -0.8f,  0.8f, 0.8f,  -0.8f, 0.8f };
   gl_es2_uint   buffer;

   clear();
   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( loop), loop, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);
   aex_gl_es2_DrawArrays( GL_ES2_LINE_LOOP, 0, 4);
   return( count_nonblack());
}


static int   run_pass( int *p_fan, int *p_loop)
{
   if( ! make_program())
   {
      fprintf( stderr, "program link failed\n");
      return( 1);
   }
   *p_fan = fan_count();
   *p_loop = loop_count();
   return( 0);
}


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   int   sw_fan, sw_loop, gpu_fan, gpu_loop;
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
   if( run_pass( &sw_fan, &sw_loop)) { aex_vulkan_backend_destroy( backend); return( 1); }

   r = aex_gl_es2_context_init( 32, 16, 32, W, H);
   if( r) { aex_vulkan_backend_destroy( backend); return( 1); }
   aex_gl_es2_set_backend( backend);
   if( run_pass( &gpu_fan, &gpu_loop)) { aex_vulkan_backend_destroy( backend); return( 1); }

   aex_gl_es2_set_backend( NULL);
   aex_vulkan_backend_destroy( backend);

   if( sw_fan < 100 || gpu_fan < 100)
   {
      fprintf( stderr, "fan not filled: sw=%d gpu=%d\n", sw_fan, gpu_fan);
      return( 1);
   }
   if( sw_loop < 20 || gpu_loop < 20)
   {
      fprintf( stderr, "loop not drawn: sw=%d gpu=%d\n", sw_loop, gpu_loop);
      return( 1);
   }
   /* Filled areas must agree (edge rules differ by a few pixels). */
   if( gpu_fan < sw_fan * 85 / 100 || gpu_fan > sw_fan * 115 / 100)
   {
      fprintf( stderr, "fan area differs: sw=%d gpu=%d\n", sw_fan, gpu_fan);
      return( 1);
   }
   if( gpu_loop < sw_loop * 70 / 100 || gpu_loop > sw_loop * 130 / 100)
   {
      fprintf( stderr, "loop area differs: sw=%d gpu=%d\n", sw_loop, gpu_loop);
      return( 1);
   }
   return( 0);
}

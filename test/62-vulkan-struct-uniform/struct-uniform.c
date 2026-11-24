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

/* Vulkan struct uniforms (software vs Vulkan parity).
 *
 * A GLSL struct uniform (`struct Light { vec4 color; float intensity; };
 * uniform Light light;`) flattens in the uniform table into per-field locations
 * with dotted names (light.color, light.intensity). The SPIR-V emitter resolves
 * a field selection like light.color to that block member. This sets both fields
 * and draws a fullscreen quad whose colour is light.color.rgb * light.intensity;
 * software and Vulkan must produce the same colour.
 *
 * Where Vulkan is unavailable the backend create returns NULL and the test skips.
 */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#define W 16
#define H 16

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
   "struct Light { vec4 color; float intensity; };\n"
   "uniform Light light;\n"
   "void main()\n"
   "{\n"
   "   gl_FragColor = vec4( light.color.rgb * light.intensity, 1.0);\n"
   "}\n";

static gl_es2_uint   g_program;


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
   g_program = program;
   return( status ? program : 0);
}


static void   draw( void)
{
   static const float   verts[ 12] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  -1.0f, 1.0f,
         1.0f,  1.0f,  1.0f, -1.0f,  -1.0f, 1.0f };
   gl_es2_int   loc_color, loc_int;
   gl_es2_uint   buffer;

   loc_color = aex_gl_es2_GetUniformLocation( g_program, "light.color");
   loc_int = aex_gl_es2_GetUniformLocation( g_program, "light.intensity");
   aex_gl_es2_Uniform4f( loc_color, 0.8f, 0.4f, 0.2f, 1.0f);
   aex_gl_es2_Uniform1f( loc_int, 0.5f);

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_Disable( GL_ES2_BLEND);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( verts), verts, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 6);
}


static int   run( unsigned char *out)
{
   int   r = aex_gl_es2_context_init( 32, 16, 32, W, H);
   if( r) return 1;
   if( ! make_program())
   {
      fprintf( stderr, "program link failed\n");
      return( 1);
   }
   draw();
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, out);
   return( 0);
}


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   static unsigned char   sw[ W * H * 4];
   static unsigned char   gpu[ W * H * 4];
   unsigned char   *sw_c, *gpu_c;
   int   i, diffs = 0;

   backend = aex_vulkan_backend_create();
   if( ! backend)
   {
#if defined( _WIN32) || defined( __CYGWIN__)
      return( 1);
#else
      return( 0);
#endif
   }

   aex_gl_es2_set_backend( NULL);
   if( run( sw)) { aex_vulkan_backend_destroy( backend); return( 1); }

   aex_gl_es2_set_backend( backend);
   if( run( gpu)) { aex_gl_es2_set_backend( NULL); aex_vulkan_backend_destroy( backend); return( 1); }

   aex_gl_es2_set_backend( NULL);
   aex_vulkan_backend_destroy( backend);

   sw_c = sw + ( H / 2) * W * 4 + ( W / 2) * 4;
   gpu_c = gpu + ( H / 2) * W * 4 + ( W / 2) * 4;

   /* light.color.rgb (0.8,0.4,0.2) * 0.5 -> ~(102,51,25). */
   if( ! (sw_c[ 0] > 80 && sw_c[ 0] < 125) ||
       ! (gpu_c[ 0] > 80 && gpu_c[ 0] < 125) ||
       ! (sw_c[ 1] > 35 && sw_c[ 1] < 70) ||
       ! (gpu_c[ 1] > 35 && gpu_c[ 1] < 70))
   {
      fprintf( stderr, "struct uniform not applied: sw=(%u,%u,%u) gpu=(%u,%u,%u)\n",
               sw_c[ 0], sw_c[ 1], sw_c[ 2], gpu_c[ 0], gpu_c[ 1], gpu_c[ 2]);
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

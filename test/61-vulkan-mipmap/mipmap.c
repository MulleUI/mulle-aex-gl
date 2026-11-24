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

/* Vulkan mipmapped sampling (software vs Vulkan parity).
 *
 * The Vulkan backend now uploads every mip level the sampler holds, so mipmapped
 * min filters sample real data instead of only level 0. This builds a 256x256
 * black/white checkerboard, generates its mipmaps, and draws it minified into a
 * 16x16 target with GL_LINEAR_MIPMAP_LINEAR. At that minification the checker
 * averages to mid-gray, which can only happen if a high mip level is sampled.
 * Software and Vulkan must agree (both a mid-gray field, within a small
 * tolerance); a backend that sampled only level 0 would show a harsh black/white
 * pattern instead.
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

#define TW 256
#define TH 256
#define W 16
#define H 16

static const char   *vertex_source =
   "#version 100\n"
   "attribute vec2 aPos;\n"
   "attribute vec2 aUV;\n"
   "varying vec2 vUV;\n"
   "void main()\n"
   "{\n"
   "   vUV = aUV;\n"
   "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
   "}\n";

static const char   *fragment_source =
   "#version 100\n"
   "precision mediump float;\n"
   "uniform sampler2D tex;\n"
   "varying vec2 vUV;\n"
   "void main()\n"
   "{\n"
   "   gl_FragColor = texture2D( tex, vUV);\n"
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
   aex_gl_es2_BindAttribLocation( program, 1, "aUV");
   aex_gl_es2_LinkProgram( program);
   aex_gl_es2_UseProgram( program);
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   return( status ? program : 0);
}


static void   make_texture( void)
{
   static unsigned char   px[ TW * TH * 4];
   int   x, y;
   gl_es2_uint   t;

   for( y = 0; y < TH; y++)
      for( x = 0; x < TW; x++)
      {
         int   c = ((x / 8) + (y / 8)) & 1;
         unsigned char   *p = px + ( y * TW + x) * 4;
         p[ 0] = p[ 1] = p[ 2] = c ? 255 : 0;
         p[ 3] = 255;
      }
   aex_gl_es2_GenTextures( 1, &t);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, t);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, TW, TH, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, px);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MIN_FILTER, GL_ES2_LINEAR_MIPMAP_LINEAR);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAG_FILTER, GL_ES2_LINEAR);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_WRAP_S, GL_ES2_CLAMP_TO_EDGE);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_WRAP_T, GL_ES2_CLAMP_TO_EDGE);
   aex_gl_es2_GenerateMipmap( GL_ES2_TEXTURE_2D);
}


static void   draw( void)
{
   static const float   verts[ 24] =
      { -1.0f, -1.0f, 0.0f, 0.0f,   1.0f, -1.0f, 1.0f, 0.0f,  -1.0f, 1.0f, 0.0f, 1.0f,
         1.0f,  1.0f, 1.0f, 1.0f,   1.0f, -1.0f, 1.0f, 0.0f,  -1.0f, 1.0f, 0.0f, 1.0f };
   gl_es2_uint   buffer;

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_Disable( GL_ES2_BLEND);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( verts), verts, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 16, NULL);
   aex_gl_es2_EnableVertexAttribArray( 1);
   aex_gl_es2_VertexAttribPointer( 1, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 16, (void *) 8);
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
   make_texture();
   draw();
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, out);
   return( 0);
}


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   static unsigned char   sw[ W * H * 4];
   static unsigned char   gpu[ W * H * 4];
   unsigned char   *sw_center, *gpu_center;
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

   sw_center = sw + ( H / 2) * W * 4 + ( W / 2) * 4;
   gpu_center = gpu + ( H / 2) * W * 4 + ( W / 2) * 4;

   /* A mipmapped minified checker averages to mid-gray on both paths. */
   if( ! (sw_center[ 0] > 80 && sw_center[ 0] < 180) ||
       ! (gpu_center[ 0] > 80 && gpu_center[ 0] < 180))
   {
      fprintf( stderr, "not mid-gray (mips not sampled?): sw=(%u,%u,%u) gpu=(%u,%u,%u)\n",
               sw_center[ 0], sw_center[ 1], sw_center[ 2],
               gpu_center[ 0], gpu_center[ 1], gpu_center[ 2]);
      return( 1);
   }

   for( i = 0; i < W * H * 4; i++)
   {
      int   d = (int) sw[ i] - (int) gpu[ i];
      if( d < 0)
         d = -d;
      if( d > 8)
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

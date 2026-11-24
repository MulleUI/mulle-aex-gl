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

/* Re-specifying a texture that a framebuffer is rendering into.
 *
 * A GPU backend keeps the framebuffer's colour bitmap as its readback target
 * and writes the rendered pixels back into it when the frame is flushed. A
 * second TexImage2D on the same level frees that bitmap and replaces it. If the
 * flush happens after the free, the backend writes into freed memory. The
 * upload path therefore flushes the backend before it re-specifies storage
 * (src/gl/gl_es2_impl.c, gl_es2_flush_before_texture_respecify).
 *
 * The test draws into a texture-backed framebuffer and re-uploads the texture
 * before anything reads the frame back. It then draws the texture to the
 * default framebuffer and checks that the *new* upload is what gets sampled.
 * Under valgrind the same sequence catches the write into the freed bitmap;
 * without the guard it reports an invalid write in the backend's flush.
 *
 * Two programs are used on purpose: the solid program first, the textured
 * program second. A Vulkan backend that caches its descriptor-set layout from
 * the first program it sees would miss the sampler's binding and sample black;
 * this test catches that too.
 *
 * Where Vulkan is unavailable aex_vulkan_backend_create() returns NULL and the
 * test skips on non-Windows (returns 0); on Windows the .skip.windows marker
 * skips it.
 */

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>


#define W 64
#define H 64


static const char   *solid_vertex_source =
   "#version 100\n"
   "attribute vec2 aPos;\n"
   "void main()\n"
   "{\n"
   "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
   "}\n";

static const char   *solid_fragment_source =
   "#version 100\n"
   "precision mediump float;\n"
   "uniform vec4 uColor;\n"
   "void main()\n"
   "{\n"
   "   gl_FragColor = uColor;\n"
   "}\n";

static const char   *textured_vertex_source =
   "#version 100\n"
   "attribute vec2 aPos;\n"
   "attribute vec2 aUV;\n"
   "varying vec2 vUV;\n"
   "void main()\n"
   "{\n"
   "   vUV = aUV;\n"
   "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
   "}\n";

static const char   *textured_fragment_source =
   "#version 100\n"
   "precision mediump float;\n"
   "uniform sampler2D tex;\n"
   "varying vec2 vUV;\n"
   "void main()\n"
   "{\n"
   "   gl_FragColor = texture2D( tex, vUV);\n"
   "}\n";


static int   check_shader( const char *what, gl_es2_uint shader)
{
   gl_es2_char   log[ 512];
   gl_es2_int    status;
   gl_es2_sizei  length;

   aex_gl_es2_GetShaderiv( shader, GL_ES2_COMPILE_STATUS, &status);
   if( status)
      return( 0);

   aex_gl_es2_GetShaderInfoLog( shader, sizeof( log), &length, log);
   log[ length < sizeof( log) ? length : sizeof( log) - 1] = 0;
   fprintf( stderr, "%s shader compile failed: %s\n", what, log);
   return( 1);
}


static gl_es2_uint   make_program( const char *vertex_source,
                                   const char *fragment_source,
                                   int with_uv)
{
   gl_es2_uint   program;
   gl_es2_uint   v;
   gl_es2_uint   f;
   gl_es2_int    status;

   v = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( v, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( v);
   if( check_shader( "vertex", v))
      return( 0);

   f = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( f, 1, &fragment_source, NULL);
   aex_gl_es2_CompileShader( f);
   if( check_shader( "fragment", f))
      return( 0);

   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, v);
   aex_gl_es2_AttachShader( program, f);
   aex_gl_es2_BindAttribLocation( program, 0, "aPos");
   if( with_uv)
      aex_gl_es2_BindAttribLocation( program, 1, "aUV");
   aex_gl_es2_LinkProgram( program);
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   if( ! status)
   {
      fprintf( stderr, "program link failed\n");
      return( 0);
   }
   return( program);
}


/* A full-screen quad with texture coordinates 0..1. */
static void   make_quad( gl_es2_uint *pbuffer)
{
   static const float   vertices[ 16] =
      { -1.0f, -1.0f, 0.0f, 0.0f,   1.0f, -1.0f, 1.0f, 0.0f,
        -1.0f,  1.0f, 0.0f, 1.0f,   1.0f,  1.0f, 1.0f, 1.0f };

   aex_gl_es2_GenBuffers( 1, pbuffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, *pbuffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( vertices), vertices,
                          GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE,
                                   4 * sizeof( float), NULL);
   aex_gl_es2_EnableVertexAttribArray( 1);
   aex_gl_es2_VertexAttribPointer( 1, 2, GL_ES2_FLOAT, GL_ES2_FALSE,
                                   4 * sizeof( float), (void *) (2 * sizeof( float)));
}


static void   upload_solid( gl_es2_uint texture, unsigned char r,
                            unsigned char g, unsigned char b)
{
   static unsigned char   px[ W * H * 4];
   int   i;

   for( i = 0; i < W * H; i++)
   {
      px[ i * 4 + 0] = r;
      px[ i * 4 + 1] = g;
      px[ i * 4 + 2] = b;
      px[ i * 4 + 3] = 255;
   }

   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, W, H, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, px);
}


int   main( int argc, char *argv[])
{
   static unsigned char   pixels[ W * H * 4];
   unsigned char   *centre;
   struct aex_backend   *backend;
   gl_es2_uint   solid_program;
   gl_es2_uint   textured_program;
   gl_es2_uint   quad;
   gl_es2_uint   texture;
   gl_es2_uint   framebuffer;
   gl_es2_int    location;
   gl_es2_enum   status;
   int   r;

   backend = aex_vulkan_backend_create();
   if( ! backend)
   {
#if defined( _WIN32) || defined( __CYGWIN__)
      fprintf( stderr, "aex_vulkan_backend_create failed: no Vulkan device\n");
      return( 1);
#else
      return( 0);
#endif
   }

   r = aex_gl_es2_context_init( 32, 0, 0, W, H);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init failed: %d\n", r);
      aex_vulkan_backend_destroy( backend);
      return( 1);
   }
   aex_gl_es2_set_backend( backend);

   solid_program = make_program( solid_vertex_source, solid_fragment_source, 0);
   textured_program = make_program( textured_vertex_source,
                                    textured_fragment_source, 1);
   if( ! solid_program || ! textured_program)
      return( 1);

   make_quad( &quad);

   /* The texture starts out red and is attached to a framebuffer. */
   aex_gl_es2_GenTextures( 1, &texture);
   upload_solid( texture, 255, 0, 0);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MIN_FILTER,
                             GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAG_FILTER,
                             GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_WRAP_S,
                             GL_ES2_CLAMP_TO_EDGE);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_WRAP_T,
                             GL_ES2_CLAMP_TO_EDGE);

   aex_gl_es2_GenFramebuffers( 1, &framebuffer);
   aex_gl_es2_BindFramebuffer( GL_ES2_FRAMEBUFFER, framebuffer);
   aex_gl_es2_FramebufferTexture2D( GL_ES2_FRAMEBUFFER, GL_ES2_COLOR_ATTACHMENT0,
                                    GL_ES2_TEXTURE_2D, texture, 0);
   status = aex_gl_es2_CheckFramebufferStatus( GL_ES2_FRAMEBUFFER);
   if( status != GL_ES2_FRAMEBUFFER_COMPLETE)
   {
      fprintf( stderr, "incomplete framebuffer: 0x%04x\n", (unsigned int) status);
      return( 1);
   }

   /* Draw green into the texture. Nothing reads the frame back yet, so the
    * backend still holds the draw and the texture's bitmap as its target. */
   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_Disable( GL_ES2_DEPTH_TEST);
   aex_gl_es2_UseProgram( solid_program);
   location = aex_gl_es2_GetUniformLocation( solid_program, "uColor");
   aex_gl_es2_Uniform4f( location, 0.0f, 1.0f, 0.0f, 1.0f);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, quad);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);

   /* Re-specify the texture's level 0 while that draw is still pending. The
    * upload path must flush first, because the flush writes into the bitmap
    * that this call replaces. */
   upload_solid( texture, 0, 0, 255);

   /* Draw the texture to the default framebuffer. The sampled colour must be
    * the new blue upload, not the green framebuffer render. */
   aex_gl_es2_BindFramebuffer( GL_ES2_FRAMEBUFFER, 0);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_UseProgram( textured_program);
   aex_gl_es2_ActiveTexture( GL_ES2_TEXTURE0);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   location = aex_gl_es2_GetUniformLocation( textured_program, "tex");
   aex_gl_es2_Uniform1i( location, 0);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, quad);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixels);

   centre = &pixels[ (H / 2 * W + W / 2) * 4];
   if( centre[ 0] > 4 || centre[ 1] > 4 || centre[ 2] < 251 || centre[ 3] != 255)
   {
      fprintf( stderr, "re-upload not sampled: got %u %u %u %u, want 0 0 255 255\n",
               centre[ 0], centre[ 1], centre[ 2], centre[ 3]);
      return( 1);
   }

   aex_gl_es2_set_backend( NULL);
   aex_vulkan_backend_destroy( backend);

   printf( "texture re-upload OK\n");
   return( 0);
}

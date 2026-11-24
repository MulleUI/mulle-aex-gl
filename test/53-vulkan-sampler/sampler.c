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

/* Vulkan sampler / texture seam.
 *
 * Uploads a 2x2 RGBA texture (one known colour) with glTexImage2D, binds it to
 * texture unit 0, points a sampler2D uniform at unit 0 with glUniform1i, and
 * draws a full-screen triangle whose fragment shader samples the texture at a
 * fixed uv. The readback pixel must equal the texture colour, which proves the
 * whole path: sampler uniform -> texture unit -> sampler_2d image -> Vulkan
 * combined image sampler upload and bind.
 *
 * Where Vulkan is unavailable the backend create returns NULL and the test skips.
 */

#include <stddef.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#include <stdio.h>


static int   check_program( gl_es2_uint program)
{
   gl_es2_int    status;
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   return( status ? 0 : 1);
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
      "uniform sampler2D uTex;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = texture2D( uTex, vec2( 0.5, 0.5));\n"
      "}\n";
   /* 2x2 RGBA, all texels the same known colour: (0.5, 0.25, 1.0, 1.0)
    * -> (128, 64, 255, 255). */
   static const unsigned char   texels[16] =
      { 128, 64, 255, 255,  128, 64, 255, 255,
        128, 64, 255, 255,  128, 64, 255, 255 };
   static const float   verts[6] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  0.0f, 1.0f };
   struct aex_backend   *backend;
   struct aex_backend   *previous_backend;
   unsigned char   pixel[4];
   gl_es2_uint     program, vs, fs, buffer, texture;
   gl_es2_int      location;
   int             r;

   backend = aex_vulkan_backend_create();
   if( ! backend)
   {
#if defined( _WIN32) || defined( __CYGWIN__)
      return( 1);
#else
      return( 0);
#endif
   }

   r = aex_gl_es2_context_init( 32, 16, 32, 64, 64);
   if( r)
   {
      aex_vulkan_backend_destroy( backend);
      return( 1);
   }
   previous_backend = aex_gl_es2_set_backend( backend);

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
   location = aex_gl_es2_GetUniformLocation( program, "uTex");

   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( verts), verts, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   aex_gl_es2_GenTextures( 1, &texture);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 2, 2, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, texels);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MIN_FILTER, GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAG_FILTER, GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_WRAP_S, GL_ES2_CLAMP_TO_EDGE);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_WRAP_T, GL_ES2_CLAMP_TO_EDGE);
   aex_gl_es2_Uniform1i( location, 0);

   aex_gl_es2_Viewport( 0, 0, 64, 64);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);
   aex_gl_es2_Disable( GL_ES2_BLEND);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);

   aex_gl_es2_ReadPixels( 32, 32, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);

   aex_gl_es2_set_backend( previous_backend);
   aex_vulkan_backend_destroy( backend);

   if( pixel[0] != 128 || pixel[1] != 64 || pixel[2] != 255 || pixel[3] != 255)
   {
      fprintf( stderr, "unexpected sampler pixel: %u %u %u %u (want 128 64 255 255)\n",
               pixel[0], pixel[1], pixel[2], pixel[3]);
      return( 1);
   }

   return( 0);
}

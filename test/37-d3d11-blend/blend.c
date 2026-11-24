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

/* D3D11 blend + target seeding seam.
 *
 * Draws two overlapping full-ish-screen triangles through the backend:
 *   1. an opaque red triangle,
 *   2. a 50%-alpha green triangle with SRC_ALPHA / ONE_MINUS_SRC_ALPHA blend.
 * The overlap pixel must be a red/green blend (~128,128,0), not pure green.
 * That only happens if (a) the second draw's offscreen target was seeded from
 * the first draw's result (the current framebuffer), and (b) the D3D11 blend
 * state matches GLES2's. A single draw into a freshly-cleared target cannot
 * produce a blend, so this is a real test of both.
 *
 * On non-Windows builds the backend create returns NULL and the test skips.
 */

#include <stddef.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_d3d11_backend.h>

#include <stdio.h>


static int   check_program( gl_es2_uint program)
{
   gl_es2_int    status;
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   return( status ? 0 : 1);
}


int   main( int argc, char *argv[])
{
   /* Fragment colour is a uniform so the two draws differ by one value. */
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
   /* Two large triangles that overlap in the middle of the 64x64 target. */
   static const float   verts[6] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  0.0f, 1.0f };
   struct aex_backend   *backend;
   struct aex_backend   *previous_backend;
   unsigned char   pixel[4];
   gl_es2_uint     program, vs, fs, buffer;
   gl_es2_int      location;
   int             r;

   backend = aex_d3d11_backend_create();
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
      aex_d3d11_backend_destroy( backend);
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
   location = aex_gl_es2_GetUniformLocation( program, "uColor");

   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( verts), verts, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   aex_gl_es2_Viewport( 0, 0, 64, 64);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);

   /* Draw 1: opaque red. */
   aex_gl_es2_Disable( GL_ES2_BLEND);
   aex_gl_es2_Uniform4f( location, 1.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);

   /* Draw 2: 50%-alpha green, standard source-alpha blending. */
   aex_gl_es2_Enable( GL_ES2_BLEND);
   aex_gl_es2_BlendFunc( GL_ES2_SRC_ALPHA, GL_ES2_ONE_MINUS_SRC_ALPHA);
   aex_gl_es2_Uniform4f( location, 0.0f, 1.0f, 0.0f, 0.5f);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);

   aex_gl_es2_ReadPixels( 32, 32, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);

   aex_gl_es2_set_backend( previous_backend);
   aex_d3d11_backend_destroy( backend);

   /* Overlap = red*(1-0.5) + green*0.5 = (0.5, 0.5, 0) -> ~128,128,0. If seeding
    * or blending were missing we would see pure green (0,255,0) or pure red. */
   if( pixel[0] < 120 || pixel[0] > 136 ||
       pixel[1] < 120 || pixel[1] > 136 ||
       pixel[2] > 8)
   {
      fprintf( stderr, "unexpected blend pixel: %u %u %u %u (want ~128 128 0 255)\n",
               pixel[0], pixel[1], pixel[2], pixel[3]);
      return( 1);
   }

   return( 0);
}

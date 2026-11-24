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

/* D3D11 cached-target reseed invariant.
 *
 * The backend keeps its render target resident across draws and skips re-seeding
 * it from the CPU framebuffer when nothing changed the framebuffer in between.
 * A glClear between draws DOES change it, so the next draw must re-seed from the
 * freshly cleared CPU buffer rather than drawing onto stale target contents.
 *
 * Sequence: draw red over the whole target; glClear to blue; draw a small green
 * quad in the lower-left. The cleared area outside the quad must be blue (not the
 * stale red). This fails loudly if the generation-based invalidation is missing.
 *
 * On non-Windows builds the backend create returns NULL and the test skips.
 */

#include <stddef.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_d3d11_backend.h>

#include <stdio.h>


#define W 64
#define H 64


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
      "uniform vec4 uColor;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = uColor;\n"
      "}\n";
   /* Full-screen triangle. */
   static const float   big[6] =
      { -1.0f, -1.0f,  3.0f, -1.0f,  -1.0f, 3.0f };
   /* Small quad in the lower-left corner. */
   static const float   small[8] =
      { -1.0f, -1.0f,  -0.5f, -1.0f,  -1.0f, -0.5f,  -0.5f, -0.5f };
   struct aex_backend   *backend;
   struct aex_backend   *previous_backend;
   unsigned char   outside[4], inside[4];
   gl_es2_uint     program, vs, fs, bigbuf, smallbuf;
   gl_es2_int      colorloc;
   gl_es2_float    red[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
   gl_es2_float    green[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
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

   r = aex_gl_es2_context_init( 32, 16, 32, W, H);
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
   colorloc = aex_gl_es2_GetUniformLocation( program, "uColor");

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_Disable( GL_ES2_BLEND);

   /* Draw 1: red everywhere. */
   aex_gl_es2_GenBuffers( 1, &bigbuf);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, bigbuf);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( big), big, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);
   aex_gl_es2_Uniform4fv( colorloc, 1, red);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);

   /* Clear to blue. */
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 1.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);

   /* Draw 2: small green quad in the lower-left. */
   aex_gl_es2_GenBuffers( 1, &smallbuf);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, smallbuf);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( small), small, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);
   aex_gl_es2_Uniform4fv( colorloc, 1, green);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);

   /* Inside the small quad (lower-left): green. Outside it (upper-right): blue. */
   aex_gl_es2_ReadPixels( 8, 8, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, inside);
   aex_gl_es2_ReadPixels( 56, 56, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, outside);

   aex_gl_es2_set_backend( previous_backend);
   aex_d3d11_backend_destroy( backend);

   if( inside[1] < 250 || inside[0] > 5 || inside[2] > 5)
   {
      fprintf( stderr, "inside not green: %u %u %u\n", inside[0], inside[1], inside[2]);
      return( 1);
   }
   if( outside[2] < 250 || outside[0] > 5 || outside[1] > 5)
   {
      fprintf( stderr, "outside not blue (stale target?): %u %u %u\n",
               outside[0], outside[1], outside[2]);
      return( 1);
   }

   return( 0);
}

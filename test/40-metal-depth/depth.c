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

/* Metal depth-test seam.
 *
 * Clears colour to black and depth to 1.0, enables GL_DEPTH_TEST with LEQUAL and
 * depth writes. Draws a NEAR red triangle (z = 0.2), then a FAR green triangle
 * (z = 0.8) that fully covers the same pixels. With depth testing the near red
 * must survive (the far green fails LEQUAL). Without a real depth buffer the
 * green (drawn last) would win. This only passes if the backend attaches and
 * seeds a depth buffer, not just an inert depth-stencil state.
 *
 * On non-Apple builds the backend create returns NULL and the test skips.
 */

#include <stddef.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_metal_backend.h>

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
      "uniform float uZ;\n"
      "void main()\n"
      "{\n"
      "   gl_Position = vec4( aPos, uZ, 1.0);\n"
      "}\n";
   static const char   *fragment_source =
      "#version 100\n"
      "precision mediump float;\n"
      "uniform vec4 uColor;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = uColor;\n"
      "}\n";
   static const float   verts[6] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  0.0f, 1.0f };
   struct aex_backend   *backend;
   struct aex_backend   *previous_backend;
   unsigned char   pixel[4];
   gl_es2_uint     program, vs, fs, buffer;
   gl_es2_int      zloc, cloc;
   int             r;

   backend = aex_metal_backend_create();
   if( ! backend)
   {
#if defined( __APPLE__)
      return( 1);
#else
      return( 0);
#endif
   }

   r = aex_gl_es2_context_init( 32, 16, 32, 64, 64);
   if( r)
   {
      aex_metal_backend_destroy( backend);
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
   zloc = aex_gl_es2_GetUniformLocation( program, "uZ");
   cloc = aex_gl_es2_GetUniformLocation( program, "uColor");

   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( verts), verts, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   aex_gl_es2_Viewport( 0, 0, 64, 64);
   aex_gl_es2_Enable( GL_ES2_DEPTH_TEST);
   aex_gl_es2_DepthFunc( GL_ES2_LEQUAL);
   aex_gl_es2_DepthMask( GL_ES2_TRUE);
   aex_gl_es2_ClearDepthf( 1.0f);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);
   aex_gl_es2_Disable( GL_ES2_BLEND);

   /* Near red first. */
   aex_gl_es2_Uniform1f( zloc, 0.2f);
   aex_gl_es2_Uniform4f( cloc, 1.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);

   /* Far green second; must fail the depth test against the near red. */
   aex_gl_es2_Uniform1f( zloc, 0.8f);
   aex_gl_es2_Uniform4f( cloc, 0.0f, 1.0f, 0.0f, 1.0f);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);

   aex_gl_es2_ReadPixels( 32, 32, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);

   /* Depth readback: switch to the software path (which flushes the GPU depth
    * back into the CPU zbuf) and draw at z=0.5. That must fail against the near
    * red the GPU wrote at z=0.2, so the centre stays red. If the GPU depth were
    * not copied back, the software draw would win and paint the centre blue. */
   aex_gl_es2_set_backend( NULL);
   aex_gl_es2_Uniform1f( zloc, 0.5f);
   aex_gl_es2_Uniform4f( cloc, 0.0f, 0.0f, 1.0f, 1.0f);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);
   aex_gl_es2_ReadPixels( 32, 32, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);

   aex_metal_backend_destroy( backend);

   if( pixel[0] < 250 || pixel[1] > 5 || pixel[2] > 5 || pixel[3] != 255)
   {
      fprintf( stderr, "unexpected depth pixel: %u %u %u %u (want red 255 0 0 255)\n",
               pixel[0], pixel[1], pixel[2], pixel[3]);
      return( 1);
   }

   return( 0);
}

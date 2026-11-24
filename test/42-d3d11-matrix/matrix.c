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

/* D3D11 matrix-uniform seam.
 *
 * A `uniform mat4 uM` is set with glUniformMatrix4fv (column-major) and the
 * fragment shader computes `uM * vec4(1,0,0,0)`, which is column 0 of uM. That
 * exercises the whole matrix path: the cbuffer declares a column_major float4x4,
 * pack_cbuffer lays the 16 floats out as four padded columns, and the emitter
 * turns `uM * vec` into HLSL `mul(uM, vec)` with matching semantics. Column 0 is
 * (0.25, 0.5, 0.75, 1.0) so the readback must be (64,128,191,255).
 *
 * It also builds a mat3 from three column vectors. GLSL initializes matrix
 * constructors by columns, HLSL by rows; without a transpose the constructor
 * produces the transpose and `C * vec3(1,0,0)` yields row 0 instead of column 0.
 * The constructor column 0 is (0.125, 0.25, 0.375), so averaging both paths
 * must read back about (48, 96, 143, 255).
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
      "uniform mat4 uM;\n"
      "void main()\n"
      "{\n"
      "   vec4 a = uM[0] * 0.5 + (uM * vec4( 1.0, 0.0, 0.0, 0.0)) * 0.5;\n"
      "   mat3 C = mat3( vec3( 0.125, 0.25, 0.375),\n"
      "                  vec3( 0.0),\n"
      "                  vec3( 0.0));\n"
      "   vec4 b = vec4( C * vec3( 1.0, 0.0, 0.0), 1.0);\n"
      "   gl_FragColor = (a + b) * 0.5;\n"
      "}\n";
   /* Column-major mat4; column 0 = (0.25, 0.5, 0.75, 1.0). */
   static const float   m[16] =
      { 0.25f, 0.5f, 0.75f, 1.0f,
        0.0f,  0.0f, 0.0f,  0.0f,
        0.0f,  0.0f, 0.0f,  0.0f,
        0.0f,  0.0f, 0.0f,  0.0f };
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
   location = aex_gl_es2_GetUniformLocation( program, "uM");
   if( location < 0)
   {
      fprintf( stderr, "uM uniform not found\n");
      return( 1);
   }
   aex_gl_es2_UniformMatrix4fv( location, 1, GL_ES2_FALSE, m);

   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( verts), verts, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   aex_gl_es2_Viewport( 0, 0, 64, 64);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);
   aex_gl_es2_Disable( GL_ES2_BLEND);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);

   aex_gl_es2_ReadPixels( 32, 32, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);

   aex_gl_es2_set_backend( previous_backend);
   aex_d3d11_backend_destroy( backend);

   if( pixel[0] < 47 || pixel[0] > 49 ||
       pixel[1] < 95 || pixel[1] > 97 ||
       pixel[2] < 142 || pixel[2] > 144 ||
       pixel[3] != 255)
   {
      fprintf( stderr, "unexpected matrix pixel: %u %u %u %u (want ~48 96 143 255)\n",
               pixel[0], pixel[1], pixel[2], pixel[3]);
      return( 1);
   }

   return( 0);
}

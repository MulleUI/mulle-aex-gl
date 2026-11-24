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

/* D3D11 face-culling parity seam.
 *
 * Renders one triangle (a fixed winding) with GL_CULL_FACE on, glCullFace(BACK),
 * under both glFrontFace(CCW) and glFrontFace(CW), through the software path and
 * the D3D11 backend, and requires both paths to agree on whether the triangle is
 * drawn (filled) or culled (empty) in each case. This pins the mapping from the
 * software rasterizer's winding notion to D3D's CullMode/FrontCounterClockwise.
 *
 * On non-Windows builds the backend create returns NULL and the test skips.
 */

#include <stddef.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_d3d11_backend.h>

#include <stdio.h>
#include <stdlib.h>


#define W 32
#define H 32


static int   check_program( gl_es2_uint program)
{
   gl_es2_int    status;
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   return( status ? 0 : 1);
}


/* Draw one triangle (BL, BR, TL -> a specific winding) under the given front
 * face. Returns 0 on success. */
static int   draw( gl_es2_enum front_face)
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
      "void main()\n"
      "{\n"
      "   gl_FragColor = vec4( 1.0, 0.0, 0.0, 1.0);\n"
      "}\n";
   /* Big triangle: BL(-1,-1), BR(1,-1), TL(-1,1). */
   static const float   verts[6] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  -1.0f, 1.0f };
   gl_es2_uint     program, vs, fs, buffer;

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

   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( verts), verts, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_Disable( GL_ES2_BLEND);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);
   aex_gl_es2_Enable( GL_ES2_CULL_FACE);
   aex_gl_es2_CullFace( GL_ES2_BACK);
   aex_gl_es2_FrontFace( front_face);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);
   aex_gl_es2_Disable( GL_ES2_CULL_FACE);
   return( 0);
}


static int   count_filled( const unsigned char *rgba)
{
   int i, n = 0;
   for( i = 0; i < W * H; i++)
      if( rgba[ i * 4 + 0] || rgba[ i * 4 + 1] || rgba[ i * 4 + 2])
         n++;
   return( n);
}


/* Render the triangle with the given front face using backend (NULL=software)
 * and return the filled-pixel count. */
static int   render_count( struct aex_backend *backend, gl_es2_enum front_face)
{
   unsigned char   *buf = (unsigned char *) malloc( W * H * 4);
   int   n;

   aex_gl_es2_context_init( 32, 16, 32, W, H);
   aex_gl_es2_set_backend( backend);
   if( draw( front_face)) { free( buf); return( -1); }
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, buf);
   n = count_filled( buf);
   free( buf);
   return( n);
}


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   int   sw_ccw, gpu_ccw, sw_cw, gpu_cw;

   backend = aex_d3d11_backend_create();
   if( ! backend)
   {
#if defined( _WIN32) || defined( __CYGWIN__)
      return( 1);
#else
      return( 0);
#endif
   }

   sw_ccw  = render_count( NULL, GL_ES2_CCW);
   gpu_ccw = render_count( backend, GL_ES2_CCW);
   sw_cw   = render_count( NULL, GL_ES2_CW);
   gpu_cw  = render_count( backend, GL_ES2_CW);

   aex_gl_es2_set_backend( NULL);
   aex_d3d11_backend_destroy( backend);

   if( sw_ccw < 0 || gpu_ccw < 0 || sw_cw < 0 || gpu_cw < 0)
   {
      fprintf( stderr, "render failed\n");
      return( 1);
   }

   /* Both paths must agree per front-face setting: either both fill or both
    * cull. (Which one is filled depends on the triangle's winding; we do not
    * assume, we require agreement.) */
   if( (sw_ccw == 0) != (gpu_ccw == 0) ||
       (sw_cw == 0) != (gpu_cw == 0))
   {
      fprintf( stderr, "cull disagreement: CCW sw=%d gpu=%d, CW sw=%d gpu=%d\n",
               sw_ccw, gpu_ccw, sw_cw, gpu_cw);
      return( 1);
   }
   /* Sanity: the two front-face settings must give opposite results (one culled,
    * one drawn) in the software path; otherwise the test is not exercising
    * culling at all. */
   if( (sw_ccw == 0) == (sw_cw == 0))
   {
      fprintf( stderr, "software did not cull either way: CCW=%d CW=%d\n",
               sw_ccw, sw_cw);
      return( 1);
   }

   return( 0);
}

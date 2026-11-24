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

/* Vulkan cull-face seam (software vs Vulkan parity).
 *
 * The Vulkan backend derives its rasterizer cull mode and front face from the
 * seam's permitted_orientations (the GL winding that is visible after cull-face
 * and front-face are applied). The SPIR-V vertex emitter negates gl_Position.y,
 * which reverses screen-space winding, so getting the Vulkan front face right is
 * the subtle part. This draws both a CCW and a CW triangle with
 * glCullFace(GL_BACK) and the default front face (CCW), through the software
 * rasterizer and through Vulkan, and requires the two filled-pixel counts to
 * match. A wrong front-face mapping flips which triangle survives.
 *
 * Where Vulkan is unavailable the backend create returns NULL and the test skips.
 */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#define W 32
#define H 32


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
      "   gl_FragColor = vec4( 1.0, 0.0, 0.0, 1.0);\n"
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


/* Draw one triangle with glCullFace(GL_BACK) and front = CCW, count filled px. */
static int   draw_and_count( const float *verts)
{
   gl_es2_uint     buffer;
   unsigned char   px[ W * H * 4];
   int   i, n = 0;

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_Disable( GL_ES2_BLEND);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);

   aex_gl_es2_Enable( GL_ES2_CULL_FACE);
   aex_gl_es2_CullFace( GL_ES2_BACK);
   aex_gl_es2_FrontFace( GL_ES2_CCW);

   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( float) * 6, verts, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);

   aex_gl_es2_Disable( GL_ES2_CULL_FACE);
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, px);
   for( i = 0; i < W * H; i++)
      if( px[ i * 4])
         n++;
   return( n);
}


static int   run_pass( int *p_ccw, int *p_cw)
{
   /* CCW (in GL coords): (-0.9,-0.9),(0.9,-0.9),(0,0.9) -> front, kept. */
   static const float   ccw[ 6] =
      { -0.9f, -0.9f,  0.9f, -0.9f,  0.0f, 0.9f };
   /* CW: swap two vertices -> back, culled. */
   static const float   cw[ 6] =
      { 0.9f, -0.9f,  -0.9f, -0.9f,  0.0f, 0.9f };

   if( ! make_program())
   {
      fprintf( stderr, "program link failed\n");
      return( 1);
   }
   *p_ccw = draw_and_count( ccw);
   *p_cw = draw_and_count( cw);
   return( 0);
}


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   int   sw_ccw, sw_cw, gpu_ccw, gpu_cw;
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
   if( run_pass( &sw_ccw, &sw_cw)) { aex_vulkan_backend_destroy( backend); return( 1); }

   r = aex_gl_es2_context_init( 32, 16, 32, W, H);
   if( r) { aex_vulkan_backend_destroy( backend); return( 1); }
   aex_gl_es2_set_backend( backend);
   if( run_pass( &gpu_ccw, &gpu_cw)) { aex_vulkan_backend_destroy( backend); return( 1); }

   aex_gl_es2_set_backend( NULL);
   aex_vulkan_backend_destroy( backend);

   /* CCW front face must be kept, CW must be culled, on both paths. */
   if( sw_ccw < 50 || gpu_ccw < 50)
   {
      fprintf( stderr, "CCW triangle not drawn: sw=%d gpu=%d\n", sw_ccw, gpu_ccw);
      return( 1);
   }
   if( sw_cw != 0 || gpu_cw != 0)
   {
      fprintf( stderr, "CW triangle not culled: sw=%d gpu=%d\n", sw_cw, gpu_cw);
      return( 1);
   }
   /* Counts agree (edge fill rules may differ by a few pixels). */
   if( gpu_ccw < sw_ccw * 9 / 10 || gpu_ccw > sw_ccw * 11 / 10)
   {
      fprintf( stderr, "CCW fill count differs: sw=%d gpu=%d\n", sw_ccw, gpu_ccw);
      return( 1);
   }
   return( 0);
}

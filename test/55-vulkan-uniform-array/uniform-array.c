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

/* Vulkan uniform (block) seam.
 *
 * Renders a triangle whose colour comes from a `uniform vec4 uColor` set with
 * glUniform4f, through the Vulkan backend. This proves trap 10: the uniform
 * block is packed in uniform-table location order, matching the program-level
 * block the emitter declares, so a glUniform* write reaches the shader. The
 * colour is asymmetric (0.25, 0.5, 0.75, 1.0 -> 64,128,191,255) so a packing
 * error (wrong slot, wrong component) shows up as a wrong pixel.
 *
 * Where Vulkan is unavailable aex_vulkan_backend_create() returns NULL and the
 * test skips, keeping the suite green.
 */

#include <stddef.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#include <stdio.h>


/* Vulkan uniform-array seam.
 *
 * Renders a triangle whose colour comes from `uniform vec4 frag[2]`, set with
 * glUniform4fv, reading frag[1]. This is the exact NanoVG shape
 * (`uniform vec4 frag[UNIFORMARRAY_SIZE]` indexed by a literal): the emitter
 * must declare one OpTypeArray member covering both 16-byte slots and index it
 * with OpAccessChain. frag[0] and frag[1] carry distinct asymmetric colours so
 * reading the wrong element (or a packing error) shows up as a wrong pixel.
 *
 * Where Vulkan is unavailable aex_vulkan_backend_create() returns NULL and the
 * test skips, keeping the suite green.
 */

#include <stddef.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#include <stdio.h>


static int   check_shader( gl_es2_uint shader)
{
   gl_es2_char   log[512];
   gl_es2_int    status;
   gl_es2_sizei  length;

   aex_gl_es2_GetShaderiv( shader, GL_ES2_COMPILE_STATUS, &status);
   if( status)
      return( 0);

   aex_gl_es2_GetShaderInfoLog( shader, sizeof( log), &length, log);
   log[ length < sizeof( log) ? length : sizeof( log) - 1] = 0;
   fprintf( stderr, "shader compile failed: %s\n", log);
   return( 1);
}


static int   check_program( gl_es2_uint program)
{
   gl_es2_char   log[512];
   gl_es2_int    status;
   gl_es2_sizei  length;

   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   if( status)
      return( 0);

   aex_gl_es2_GetProgramInfoLog( program, sizeof( log), &length, log);
   log[ length < sizeof( log) ? length : sizeof( log) - 1] = 0;
   fprintf( stderr, "program link failed: %s\n", log);
   return( 1);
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
      "uniform vec4 frag[2];\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = frag[1];\n"
      "}\n";
   static const float   vertices[6] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  0.0f, 1.0f };
   /* frag[0] = red, frag[1] = the asymmetric target (0.25,0.5,0.75,1). */
   static const float   frag[8] =
      { 1.0f, 0.0f, 0.0f, 1.0f,   0.25f, 0.5f, 0.75f, 1.0f };
   struct aex_backend   *backend;
   struct aex_backend   *previous_backend;
   unsigned char   pixel[4];
   gl_es2_uint     program;
   gl_es2_uint     vertex_shader;
   gl_es2_uint     fragment_shader;
   gl_es2_uint     buffer;
   gl_es2_int      location;
   int             r;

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

   r = aex_gl_es2_context_init( 32, 16, 32, 64, 64);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init failed: %d\n", r);
      aex_vulkan_backend_destroy( backend);
      return( 1);
   }

   previous_backend = aex_gl_es2_set_backend( backend);

   vertex_shader = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( vertex_shader, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( vertex_shader);
   if( check_shader( vertex_shader))
      return( 1);

   fragment_shader = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( fragment_shader, 1, &fragment_source, NULL);
   aex_gl_es2_CompileShader( fragment_shader);
   if( check_shader( fragment_shader))
      return( 1);

   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, vertex_shader);
   aex_gl_es2_AttachShader( program, fragment_shader);
   aex_gl_es2_BindAttribLocation( program, 0, "aPos");
   aex_gl_es2_LinkProgram( program);
   if( check_program( program))
      return( 1);

   aex_gl_es2_UseProgram( program);

   location = aex_gl_es2_GetUniformLocation( program, "frag[0]");
   if( location < 0)
   {
      fprintf( stderr, "frag[0] uniform not found\n");
      return( 1);
   }
   aex_gl_es2_Uniform4fv( location, 2, frag);

   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER,
                          sizeof( vertices),
                          vertices,
                          GL_ES2_STATIC_DRAW);

   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   aex_gl_es2_Viewport( 0, 0, 64, 64);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT |
                     GL_ES2_DEPTH_BUFFER_BIT |
                     GL_ES2_STENCIL_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);

   aex_gl_es2_ReadPixels( 32, 32, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);

   aex_gl_es2_set_backend( previous_backend);
   aex_vulkan_backend_destroy( backend);

   /* Reading frag[1] = (0.25,0.5,0.75,1) -> 64,128,191,255. If the array were
    * mis-indexed or mis-packed we'd instead see frag[0] red (255,0,0,255) or
    * zeros. Allow a +-1 UNORM tolerance. */
   if( pixel[0] < 63 || pixel[0] > 65 ||
       pixel[1] < 127 || pixel[1] > 129 ||
       pixel[2] < 190 || pixel[2] > 192 ||
       pixel[3] != 255)
   {
      fprintf( stderr, "unexpected pixel: %u %u %u %u (want ~64 128 191 255)\n",
               pixel[0], pixel[1], pixel[2], pixel[3]);
      return( 1);
   }

   /* Success is silent; the exit code is the result. */
   return( 0);
}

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

/* Software-vs-Vulkan throughput benchmark.
 *
 * Runs the same workload as test/47-d3d11-bench (4000 small textured, blended
 * triangle-strip draws into a fixed 256x256 target, one readback at the end)
 * through the software rasterizer and, when available, the Vulkan backend, and
 * reports wall-clock time for each. Doing the readback once after all draws
 * means the timing reflects rasterization, not per-draw GPU->CPU copies.
 *
 * This is a benchmark, not a correctness test: it always exits 0. It prints a
 * machine-readable line per path to stdout and a human summary to stderr.
 *
 * On platforms without the Vulkan backend aex_vulkan_backend_create() returns
 * NULL and only the software timing is reported.
 */

#include <stddef.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#include <stdio.h>
#include <stdlib.h>

#if defined( _WIN32) || defined( __CYGWIN__)
#include <windows.h>
static double now_seconds( void)
{
   LARGE_INTEGER f, c;
   QueryPerformanceFrequency( &f);
   QueryPerformanceCounter( &c);
   return( (double) c.QuadPart / (double) f.QuadPart);
}
#else
#include <time.h>
static double now_seconds( void)
{
   struct timespec ts;
   clock_gettime( CLOCK_MONOTONIC, &ts);
   return( (double) ts.tv_sec + (double) ts.tv_nsec / 1e9);
}
#endif


#define W 256
#define H 256
#define DRAW_COUNT 4000


static int   check_program( gl_es2_uint program)
{
   gl_es2_int    status;
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   return( status ? 0 : 1);
}


/* Build the program/buffers once; the caller re-inits the context per path. */
struct scene
{
   gl_es2_uint   program;
   gl_es2_uint   pbuf;
   gl_es2_uint   tbuf;
   gl_es2_uint   tex;
   gl_es2_int    texloc;
   gl_es2_int    offsetloc;
};


static int   scene_build( struct scene *s)
{
   static const char   *vertex_source =
      "#version 100\n"
      "attribute vec2 aPos;\n"
      "attribute vec2 aTex;\n"
      "uniform vec2 uOffset;\n"
      "varying vec2 vTex;\n"
      "void main()\n"
      "{\n"
      "   vTex = aTex;\n"
      "   gl_Position = vec4( aPos + uOffset, 0.0, 1.0);\n"
      "}\n";
   static const char   *fragment_source =
      "#version 100\n"
      "precision mediump float;\n"
      "varying vec2 vTex;\n"
      "uniform sampler2D uTex;\n"
      "uniform vec4 uColor;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = texture2D( uTex, vTex) * uColor;\n"
      "}\n";
   /* Small quad, 0.25 NDC wide, textured. */
   static const float   pos[8] =
      { -0.125f, -0.125f,  0.125f, -0.125f,  -0.125f, 0.125f,  0.125f, 0.125f };
   static const float   tex[8] =
      { 0.0f, 0.0f,  1.0f, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f };
   unsigned char   *texels;
   int   i;
   gl_es2_uint     vs, fs;

   vs = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( vs, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( vs);
   fs = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( fs, 1, &fragment_source, NULL);
   aex_gl_es2_CompileShader( fs);
   s->program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( s->program, vs);
   aex_gl_es2_AttachShader( s->program, fs);
   aex_gl_es2_BindAttribLocation( s->program, 0, "aPos");
   aex_gl_es2_BindAttribLocation( s->program, 1, "aTex");
   aex_gl_es2_LinkProgram( s->program);
   if( check_program( s->program))
   {
      fprintf( stderr, "program link failed\n");
      return( 1);
   }
   aex_gl_es2_UseProgram( s->program);
   s->texloc = aex_gl_es2_GetUniformLocation( s->program, "uTex");
   s->offsetloc = aex_gl_es2_GetUniformLocation( s->program, "uOffset");

   aex_gl_es2_GenBuffers( 1, &s->pbuf);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, s->pbuf);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( pos), pos, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   aex_gl_es2_GenBuffers( 1, &s->tbuf);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, s->tbuf);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( tex), tex, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 1);
   aex_gl_es2_VertexAttribPointer( 1, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   texels = (unsigned char *) malloc( 16 * 16 * 4);
   for( i = 0; i < 16 * 16; i++)
   {
      texels[ i * 4 + 0] = (unsigned char) (i * 5);
      texels[ i * 4 + 1] = (unsigned char) (i * 3);
      texels[ i * 4 + 2] = (unsigned char) (i * 7);
      texels[ i * 4 + 3] = 255;
   }
   aex_gl_es2_GenTextures( 1, &s->tex);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, s->tex);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 16, 16, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, texels);
   free( texels);
   aex_gl_es2_ActiveTexture( GL_ES2_TEXTURE0);
   aex_gl_es2_Uniform1i( s->texloc, 0);
   return( 0);
}


static int   run_workload( struct aex_backend *backend, const char *label)
{
   struct scene   s;
   unsigned char  *buf = (unsigned char *) malloc( W * H * 4);
   gl_es2_float   color[4] = { 1.0f, 0.5f, 0.25f, 1.0f };
   int   i;
   double   t0, t1;
   gl_es2_int   colorloc;

   aex_gl_es2_context_init( 32, 16, 32, W, H);
   aex_gl_es2_set_backend( backend);
   if( scene_build( &s))
   {
      free( buf);
      return( 1);
   }
   colorloc = aex_gl_es2_GetUniformLocation( s.program, "uColor");
   aex_gl_es2_Uniform4fv( colorloc, 1, color);

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);
   aex_gl_es2_Enable( GL_ES2_BLEND);
   aex_gl_es2_BlendFunc( GL_ES2_SRC_ALPHA, GL_ES2_ONE_MINUS_SRC_ALPHA);

   t0 = now_seconds();
   for( i = 0; i < DRAW_COUNT; i++)
   {
      gl_es2_float   offset[2];
      /* Walk the quad around the screen so rasterization is spread out. */
      offset[0] = (gl_es2_float) ((i * 37) % 200 - 100) / 100.0f;
      offset[1] = (gl_es2_float) ((i * 71) % 200 - 100) / 100.0f;
      aex_gl_es2_Uniform2fv( s.offsetloc, 1, offset);
      aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
   }
   /* Single readback after all draws. */
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, buf);
   t1 = now_seconds();

   free( buf);
   aex_gl_es2_set_backend( NULL);

   fprintf( stderr, "%-10s %d draws in %.3f s  (%.1f draws/s)\n",
            label, DRAW_COUNT, t1 - t0, (double) DRAW_COUNT / (t1 - t0));
   /* Machine-readable line, on stderr: the timings are not reproducible, so
    * stdout has to stay empty for mulle-test (a test without a .stdout golden
    * must not write to stdout). */
   fprintf( stderr, "BENCH %s %.6f\n", label, t1 - t0);
   return( 0);
}


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;

   run_workload( NULL, "software");

   backend = aex_vulkan_backend_create();
   if( backend)
   {
      char   device_name[128];
      int    device_type = 0;
      uint32_t api_version = 0;
      if( aex_vulkan_backend_describe( backend, device_name, sizeof( device_name),
                                       &device_type, &api_version))
      {
         const char *type_name = "unknown";
         switch( device_type)
         {
            case 1: type_name = "integrated"; break;
            case 2: type_name = "discrete"; break;
            case 3: type_name = "virtual"; break;
            case 4: type_name = "cpu"; break;
            case 0: type_name = "other"; break;
            default: break;
         }
         fprintf( stderr, "vulkan device: type=%s api=%u.%u.%u device=\"%s\"\n",
                  type_name,
                  (unsigned) (api_version >> 22),
                  (unsigned) ((api_version >> 12) & 0x3ff),
                  (unsigned) (api_version & 0xfff),
                  device_name);
      }
      run_workload( backend, "vulkan");
      aex_vulkan_backend_destroy( backend);
   }
   else
   {
      fprintf( stderr, "vulkan backend unavailable; software only\n");
   }
   return( 0);
}

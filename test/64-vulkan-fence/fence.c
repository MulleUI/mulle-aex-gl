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

/* C1 fences and sync: glFinish()/glFlush() reach the backend sync hook, and the
 * Vulkan backend's frame fence keeps the readback correct without waiting
 * immediately after the queue submit.
 *
 * The Vulkan backend is wrapped in a counting shim so the test can prove the GL
 * entry points call sync_ instead of relying on a pixel result alone. Two frames
 * are drawn with different colours; the first is finished with glFinish(), the
 * second with glFlush(). After each frame the centre pixel is read back through
 * glReadPixels (which flushes the backend) and compared with the colour the
 * shader writes. A wait that is skipped, a fence that is never reset, or a
 * readback that races the submit all show up as a wrong pixel or a crash.
 *
 * The backend uses a single command buffer and a single target, so it cannot
 * keep two frames in flight at once; the fence moves the wait to the next reuse
 * of the command buffer and target rather than keeping it next to vkQueueSubmit.
 *
 * Where Vulkan is unavailable aex_vulkan_backend_create() returns NULL and the
 * test skips on non-Windows (returns 0); on Windows the .skip.windows marker
 * skips it.
 */

#include <stddef.h>
#include <string.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#include <stdio.h>


#define W 64
#define H 64


/* A pass-through backend that counts calls into the sync, flush, draw and
 * discard hooks. The context only sees the shim; every call is forwarded to the
 * real Vulkan backend, so behaviour is unchanged. */
struct counting_backend {
   struct aex_backend   shim;
   struct aex_backend   *real;
   int                  sync_calls;
   int                  flush_calls;
   int                  draw_calls;
   int                  discard_calls;
};


static int   counting_draw( struct aex_backend *b, struct aex_draw_params *params)
{
   struct counting_backend   *cb = (struct counting_backend *) b->data_;

   cb->draw_calls++;
   return( cb->real->draw_ ? cb->real->draw_( cb->real, params) : 0);
}


static int   counting_flush( struct aex_backend *b)
{
   struct counting_backend   *cb = (struct counting_backend *) b->data_;

   cb->flush_calls++;
   return( cb->real->flush_ ? cb->real->flush_( cb->real) : 1);
}


static int   counting_sync( struct aex_backend *b)
{
   struct counting_backend   *cb = (struct counting_backend *) b->data_;

   cb->sync_calls++;
   return( cb->real->sync_ ? cb->real->sync_( cb->real) : 1);
}


static void   counting_discard( struct aex_backend *b, void *rgba, size_t stride,
                                unsigned int width, unsigned int height,
                                unsigned int mask, float clear_depth,
                                unsigned int clear_stencil,
                                unsigned long generation)
{
   struct counting_backend   *cb = (struct counting_backend *) b->data_;

   cb->discard_calls++;
   if( cb->real->discard_)
      cb->real->discard_( cb->real, rgba, stride, width, height,
                          mask, clear_depth, clear_stencil, generation);
}


static void   counting_init( struct counting_backend *cb, struct aex_backend *real)
{
   memset( cb, 0, sizeof( *cb));
   cb->real = real;
   cb->shim.data_ = cb;
   cb->shim.draw_ = counting_draw;
   cb->shim.flush_ = counting_flush;
   cb->shim.sync_ = counting_sync;
   cb->shim.discard_ = counting_discard;
}


static int   check_shader( gl_es2_uint shader)
{
   gl_es2_char   log[ 512];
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
   gl_es2_char   log[ 512];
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


static int   check_pixel( const char *what, const unsigned char *pixel,
                          int r, int g, int b, int a)
{
   if( pixel[ 0] < r - 1 || pixel[ 0] > r + 1 ||
       pixel[ 1] < g - 1 || pixel[ 1] > g + 1 ||
       pixel[ 2] < b - 1 || pixel[ 2] > b + 1 ||
       pixel[ 3] != a)
   {
      fprintf( stderr, "%s: got %u %u %u %u, want ~%d %d %d %d\n",
               what, pixel[ 0], pixel[ 1], pixel[ 2], pixel[ 3], r, g, b, a);
      return( 1);
   }
   return( 0);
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
   static const float   vertices[ 6] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  0.0f, 1.0f };
   struct counting_backend   cb;
   struct aex_backend   *backend;
   struct aex_backend   *previous_backend;
   unsigned char   pixel[ 4];
   gl_es2_uint     vertex_shader;
   gl_es2_uint     fragment_shader;
   gl_es2_uint     program;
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

   r = aex_gl_es2_context_init( 32, 0, 0, W, H);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init failed: %d\n", r);
      aex_vulkan_backend_destroy( backend);
      return( 1);
   }

   counting_init( &cb, backend);
   previous_backend = aex_gl_es2_set_backend( &cb.shim);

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
   location = aex_gl_es2_GetUniformLocation( program, "uColor");

   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( vertices), vertices,
                          GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_Disable( GL_ES2_DEPTH_TEST);

   /* Frame 1: glFinish() submits the batch and waits on the frame fence. */
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_Uniform4f( location, 0.25f, 0.5f, 0.75f, 1.0f);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);
   aex_gl_es2_Finish();
   aex_gl_es2_ReadPixels( W / 2, H / 2, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                          pixel);
   if( check_pixel( "finish frame", pixel, 64, 128, 191, 255))
      return( 1);

   /* Frame 2: glFlush() submits and waits as well, and the fence must be
    * reusable after the previous wait. The target is carried over, so the new
    * draw overwrites the centre without a re-seed. */
   aex_gl_es2_Uniform4f( location, 0.75f, 0.25f, 0.125f, 1.0f);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);
   aex_gl_es2_Flush();
   aex_gl_es2_ReadPixels( W / 2, H / 2, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                          pixel);
   if( check_pixel( "flush frame", pixel, 191, 64, 32, 255))
      return( 1);

   /* Part A: both entry points must have reached the backend sync hook. */
   if( cb.sync_calls < 2)
   {
      fprintf( stderr, "glFinish/glFlush did not call sync_ (calls=%d)\n",
               cb.sync_calls);
      return( 1);
   }

   aex_gl_es2_set_backend( previous_backend);
   aex_vulkan_backend_destroy( backend);

   printf( "Vulkan fence sync OK\n");
   return( 0);
}

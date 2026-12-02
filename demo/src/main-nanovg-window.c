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

/* Windowed NanoVG demo.
 *
 * Same scene as the headless `nanovg` benchmark (the NanoVG demo data, animated
 * mouse + graph), but presented live in an SDL window so it can be watched. The
 * NanoVG context is created with NVG_ANTIALIAS | NVG_STENCIL_STROKES, so this is
 * a good live stress test of the backend's stencil path.
 *
 *   nanovg-window [--backend software|metal]
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MULLE__AEX__GL_BUILD 1
#include <GLES2/gl2.h>
#include "aex_backend.h"
#undef MULLE__AEX__GL_BUILD

/* Embed the nanovg implementation (definitions, not imports), as the headless
 * nanovg demo does. */
#define MULLE__NANOVG_INCLUDE_STATIC 1

#define FONS_USE_STB_TRUETYPE
#include "../bench/nanovg/nanovg.c"
#include "../bench/nanovg/nanovg-trace-functions.c"
#include "../bench/nanovg/demo.c"
#include "../bench/nanovg/perf.h"
#include "../bench/nanovg/perf.c"

#define NANOVG_GLES2_IMPLEMENTATION
#define MULLE__NANOVG_GL_INCLUDE_STATIC 1
#include "../bench/nanovg/nanovg_gl.h"

#include "demo-common.h"


#define WINDOW_WIDTH  800
#define WINDOW_HEIGHT 500


int   main( int argc, char *argv[])
{
   SDL_Event      event;
   SDL_Window    *window;
   NVGcontext    *vg;
   DemoData       data;
   PerfGraph      fps;
   unsigned char *pixels;
   Uint64         started;
   Uint64         last_ticks;
   Uint64         fps_mark;
   unsigned int   fps_count;
   int            running;
   Uint64         perf_freq;
   Uint64         t0;
   Uint64         t1;
   Uint64         t2;
   Uint64         t3;
   Uint64         acc_render;
   Uint64         acc_readback;
   Uint64         acc_present;
   unsigned int   acc_frames;

   if( ! SDL_Init( SDL_INIT_VIDEO))
   {
      fprintf( stderr, "SDL_Init failed: %s\n", SDL_GetError());
      return( 1);
   }

   window = SDL_CreateWindow( "mulle-aex-gl NanoVG",
                              WINDOW_WIDTH,
                              WINDOW_HEIGHT,
                              0);
   if( window == NULL)
   {
      fprintf( stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
      SDL_Quit();
      return( 1);
   }

   if( aex_gl_es2_context_init( 32, 16, 32, WINDOW_WIDTH, WINDOW_HEIGHT))
   {
      fprintf( stderr, "aex_gl_es2_context_init failed\n");
      SDL_DestroyWindow( window);
      SDL_Quit();
      return( 1);
   }

   if( demo_set_backend_from_argv( argc, argv))
   {
      SDL_DestroyWindow( window);
      SDL_Quit();
      return( 1);
   }

   vg = nvgCreateGLES2( NVG_ANTIALIAS | NVG_STENCIL_STROKES);
   if( ! vg)
   {
      fprintf( stderr, "nvgCreateGLES2 failed\n");
      demo_destroy_backend();
      SDL_DestroyWindow( window);
      SDL_Quit();
      return( 1);
   }

   memset( &data, 0, sizeof( data));
   if( loadDemoData( vg, &data) == -1)
   {
      fprintf( stderr, "loadDemoData failed\n");
      nvgDeleteGLES2( vg);
      demo_destroy_backend();
      SDL_DestroyWindow( window);
      SDL_Quit();
      return( 1);
   }

   initGraph( &fps, GRAPH_RENDER_FPS, "Frame Time");

   pixels = malloc( (size_t) WINDOW_WIDTH * WINDOW_HEIGHT * 4);
   if( ! pixels)
   {
      fprintf( stderr, "out of memory\n");
      freeDemoData( vg, &data);
      nvgDeleteGLES2( vg);
      demo_destroy_backend();
      SDL_DestroyWindow( window);
      SDL_Quit();
      return( 1);
   }

   started = SDL_GetTicks();
   last_ticks = started;
   fps_mark = started;
   fps_count = 0;
   running = 1;
   perf_freq = SDL_GetPerformanceFrequency();
   acc_render = 0;
   acc_readback = 0;
   acc_present = 0;
   acc_frames = 0;

   while( running)
   {
      float   t;
      float   mx;
      float   my;

      while( SDL_PollEvent( &event))
      {
         if( event.type == SDL_EVENT_QUIT)
            running = 0;
         else if( event.type == SDL_EVENT_KEY_DOWN &&
                  event.key.key == SDLK_ESCAPE)
            running = 0;
      }

      t  = (float) ( SDL_GetTicks() - started) / 1000.0f;
      mx = (float) WINDOW_WIDTH * (0.5f + 0.25f * sinf( t * 0.7f));
      my = (float) WINDOW_HEIGHT * (0.5f + 0.25f * cosf( t * 0.9f));

      t0 = SDL_GetPerformanceCounter();

      aex_gl_es2_Viewport( 0, 0, WINDOW_WIDTH, WINDOW_HEIGHT);
      aex_gl_es2_ClearColor( 0.3f, 0.3f, 0.32f, 1.0f);
      aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);

      nvgBeginFrame( vg, (float) WINDOW_WIDTH, (float) WINDOW_HEIGHT, 1.0f);
      renderGraph( vg, 10.f, 10.f, &fps);
      renderDemo( vg, mx, my, (float) WINDOW_WIDTH, (float) WINDOW_HEIGHT, t, 0, &data);
      nvgEndFrame( vg);
      aex_gl_es2_Finish();
      t1 = SDL_GetPerformanceCounter();

      aex_gl_es2_ReadPixels( 0,
                             0,
                             WINDOW_WIDTH,
                             WINDOW_HEIGHT,
                             GL_ES2_RGBA,
                             GL_ES2_UNSIGNED_BYTE,
                             pixels);
      t2 = SDL_GetPerformanceCounter();

      if( demo_present( window, pixels))
         running = 0;
      t3 = SDL_GetPerformanceCounter();

      acc_render   += t1 - t0;
      acc_readback += t2 - t1;
      acc_present  += t3 - t2;
      acc_frames++;

      /* Feed the real frame time (including present and the vsync wait) so the
       * on-screen graph reflects the actual rate, not a fixed 60. */
      {
         Uint64   now_ticks = SDL_GetTicks();

         updateGraph( &fps, (float) ( now_ticks - last_ticks) / 1000.0f);
         last_ticks = now_ticks;

         if( getenv( "AEX_FPS"))
            fps_count++;

         if( now_ticks - fps_mark >= 1000)
         {
            if( getenv( "AEX_FPS"))
            {
               double   per_frame_ms = 1000.0 / (double) perf_freq /
                                        (double) ( acc_frames ? acc_frames : 1);

               fprintf( stderr,
                        "%.1f fps  render=%.2fms readback=%.2fms present=%.2fms (n=%u)\n",
                        (float) fps_count * 1000.0f / (float) ( now_ticks - fps_mark),
                        (double) acc_render * per_frame_ms,
                        (double) acc_readback * per_frame_ms,
                        (double) acc_present * per_frame_ms,
                        acc_frames);
            }
            fps_count = 0;
            fps_mark = now_ticks;
            acc_render = 0;
            acc_readback = 0;
            acc_present = 0;
            acc_frames = 0;
         }
      }

   }

   free( pixels);
   freeDemoData( vg, &data);
   nvgDeleteGLES2( vg);
   demo_destroy_backend();
   SDL_DestroyWindow( window);
   SDL_Quit();
   return( 0);
}

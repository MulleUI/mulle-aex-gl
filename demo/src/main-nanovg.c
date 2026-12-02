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

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MULLE__AEX__GL_BUILD 1
#include <GLES2/gl2.h>
#include "aex_backend.h"
#include "aex_vulkan_backend.h"
#include "aex_d3d11_backend.h"
#include "aex_metal_backend.h"
#undef MULLE__AEX__GL_BUILD

/* We compile the nanovg implementation into this executable, so its API is a
 * set of definitions, not DLL imports. On Windows these keep the entry points
 * from being marked __declspec( dllimport). */
#define MULLE__NANOVG_INCLUDE_STATIC 1

#define FONS_USE_STB_TRUETYPE
#include "../bench/nanovg/nanovg.c"
#include "../bench/nanovg/nanovg-trace-functions.c"
#include "../bench/nanovg/demo.c"
#include "../bench/nanovg/perf.h"
#include "../bench/nanovg/perf.c"

#define NANOVG_GLES2_IMPLEMENTATION
/* We embed the nanovg GLES2 implementation in this executable, so the entry
 * points are definitions, not imports. Keeps the Windows build from marking
 * them __declspec( dllimport). */
#define MULLE__NANOVG_GL_INCLUDE_STATIC 1
#include "../bench/nanovg/nanovg_gl.h"


static double   now_seconds( void)
{
   struct timespec   ts;

#if defined( _WIN32)
   /* mingw has no clock_gettime64, which _TIME_BITS=64 turns clock_gettime
    * into; timespec_get is available and needs no extra library. */
   timespec_get( &ts, TIME_UTC);
#else
   clock_gettime( CLOCK_MONOTONIC, &ts);
#endif
   return( (double) ts.tv_sec + (double) ts.tv_nsec / 1000000000.0);
}


static int   compare_double( const void *a, const void *b)
{
   double   da;
   double   db;

   da = *(const double *) a;
   db = *(const double *) b;
   return( da < db ? -1 : da > db);
}


static void   usage( const char *name)
{
   fprintf( stderr,
            "usage: %s [--frames N] [--warmup N] [--width N] [--height N] "
            "[--backend software|vulkan|d3d11|metal] [--tiles COLS ROWS] "
            "[--dump FILE.ppm]\n",
            name);
}




int   main( int argc, char *argv[])
{
   DemoData      data;
   NVGcontext    *vg;
   PerfGraph     fps;
   double        *samples;
   double        start;
   double        stop;
   double        total;
   double        readback_ms;
   double        median;
   double        p95;
   double        readback_start;
   unsigned char *pixels;
   unsigned long long   checksum;
   const char   *dump_path;
   const char   *backend_name;
   struct aex_backend *backend;
   int          show_fps;
   int          tiles_cols;
   int          tiles_rows;
   int          frame;
   int          frames;
   int          height;
   int          i;
   int          warmup;
   int          width;

   frames = 120;
   warmup = 5;
   width  = 1000;
   height = 600;
   dump_path = NULL;
   backend_name = "software";
   backend = NULL;
   show_fps = 1;
   tiles_cols = 1;
   tiles_rows = 1;

   for( i = 1; i < argc; i++)
   {
      if( ! strcmp( argv[ i], "--"))
         continue;
      if( ! strcmp( argv[ i], "--frames") && i + 1 < argc)
         frames = atoi( argv[ ++i]);
      else if( ! strcmp( argv[ i], "--warmup") && i + 1 < argc)
         warmup = atoi( argv[ ++i]);
      else if( ! strcmp( argv[ i], "--width") && i + 1 < argc)
         width = atoi( argv[ ++i]);
      else if( ! strcmp( argv[ i], "--height") && i + 1 < argc)
         height = atoi( argv[ ++i]);
      else if( ! strcmp( argv[ i], "--dump") && i + 1 < argc)
         dump_path = argv[ ++i];
      else if( ! strcmp( argv[ i], "--backend") && i + 1 < argc)
         backend_name = argv[ ++i];
      else if( ! strcmp( argv[ i], "--tiles") && i + 2 < argc)
      {
         tiles_cols = atoi( argv[ ++i]);
         tiles_rows = atoi( argv[ ++i]);
      }
      else if( ! strcmp( argv[ i], "--no-fps"))
         show_fps = 0;
      else if( ! strcmp( argv[ i], "--help") || ! strcmp( argv[ i], "-h"))
      {
         usage( argv[ 0]);
         return( 0);
      }
      else
      {
         usage( argv[ 0]);
         return( 1);
      }
   }

   if( frames < 1 || warmup < 0 || width < 1 || height < 1 ||
       tiles_cols < 1 || tiles_rows < 1)
   {
      usage( argv[ 0]);
      return( 1);
   }

   if( aex_gl_es2_context_init( 32, 16, 0, width, height))
   {
      fprintf( stderr, "aex_gl_es2_context_init failed\n");
      return( 1);
   }

   if( ! strcmp( backend_name, "vulkan"))
   {
      backend = aex_vulkan_backend_create();
      if( ! backend)
      {
         fprintf( stderr, "vulkan backend unavailable\n");
         return( 1);
      }
   }
   else if( ! strcmp( backend_name, "d3d11"))
   {
      backend = aex_d3d11_backend_create();
      if( ! backend)
      {
         fprintf( stderr, "d3d11 backend unavailable\n");
         return( 1);
      }
   }
   else if( ! strcmp( backend_name, "metal"))
   {
      backend = aex_metal_backend_create();
      if( ! backend)
      {
         fprintf( stderr, "metal backend unavailable\n");
         return( 1);
      }
   }
   else if( ! strcmp( backend_name, "software"))
      backend = NULL;
   else
   {
      fprintf( stderr, "unknown backend %s\n", backend_name);
      return( 1);
   }
   aex_gl_es2_set_backend( backend);

   vg = nvgCreateGLES2( NVG_ANTIALIAS | NVG_STENCIL_STROKES);
   if( ! vg)
   {
      fprintf( stderr, "nvgCreateGLES2 failed\n");
      return( 1);
   }

   memset( &data, 0, sizeof( data));
   if( loadDemoData( vg, &data) == -1)
   {
      fprintf( stderr, "loadDemoData failed\n");
      nvgDeleteGLES2( vg);
      return( 1);
   }

   initGraph( &fps, GRAPH_RENDER_FPS, "Frame Time");

   samples = malloc( sizeof( double) * (size_t) frames);
   if( ! samples)
   {
      fprintf( stderr, "out of memory\n");
      freeDemoData( vg, &data);
      nvgDeleteGLES2( vg);
      return( 1);
   }

   for( frame = 0; frame < warmup + frames; frame++)
   {
      float   t;
      float   mx;
      float   my;

      t  = (float) frame / 60.0f;
      mx = (float) width * (0.5f + 0.25f * sinf( t * 0.7f));
      my = (float) height * (0.5f + 0.25f * cosf( t * 0.9f));

      start = now_seconds();

      aex_gl_es2_Viewport( 0, 0, width, height);
      aex_gl_es2_ClearColor( 0.3f, 0.3f, 0.32f, 1.0f);
      aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);

      nvgBeginFrame( vg, (float) width, (float) height, 1.0f);
      if( show_fps)
      {
         nvgSave( vg);
         renderGraph( vg, 10.f, 10.f, &fps);
         nvgRestore( vg);
      }
      {
         int   ty;
         int   tx;

         for( ty = 0; ty < tiles_rows; ty++)
            for( tx = 0; tx < tiles_cols; tx++)
            {
               float   tw;
               float   th;
               float   tx0;
               float   ty0;

               tw  = (float) width / (float) tiles_cols;
               th  = (float) height / (float) tiles_rows;
               tx0 = (float) tx * tw;
               ty0 = (float) ty * th;

               nvgSave( vg);
               nvgScissor( vg, tx0, ty0, tw, th);
               nvgTranslate( vg, tx0, ty0);
               nvgScale( vg, 1.0f / (float) tiles_cols, 1.0f / (float) tiles_rows);
               renderDemo( vg, mx, my, (float) width, (float) height, t, 0, &data);
               nvgRestore( vg);
            }
      }
      nvgEndFrame( vg);
      aex_gl_es2_Finish();

      stop = now_seconds();
      updateGraph( &fps, (float) ( stop - start));

      if( frame >= warmup)
         samples[ frame - warmup] = stop - start;
   }

   pixels = malloc( (size_t) width * (size_t) height * 4);
   if( ! pixels)
   {
      fprintf( stderr, "out of memory\n");
      free( samples);
      freeDemoData( vg, &data);
      nvgDeleteGLES2( vg);
      return( 1);
   }

   readback_start = now_seconds();
   aex_gl_es2_ReadPixels( 0,
                          0,
                          width,
                          height,
                          GL_ES2_RGBA,
                          GL_ES2_UNSIGNED_BYTE,
                          pixels);
   readback_ms = now_seconds() - readback_start;

   checksum = 1469598103934665603ULL;
   for( i = 0; i < width * height * 4; i++)
   {
      checksum ^= pixels[ i];
      checksum *= 1099511628211ULL;
   }

   if( dump_path)
   {
      FILE  *fp;

      fp = fopen( dump_path, "wb");
      if( ! fp)
         fprintf( stderr, "could not open %s for writing\n", dump_path);
      else
      {
         fprintf( fp, "P6\n%d %d\n255\n", width, height);
         for( frame = height - 1; frame >= 0; frame--)
         {
            unsigned char  *row;

            row = pixels + (size_t) frame * (size_t) width * 4;
            for( i = 0; i < width; i++)
               fwrite( row + (size_t) i * 4, 1, 3, fp);
         }
         fclose( fp);
      }
   }

   qsort( samples, (size_t) frames, sizeof( double), compare_double);

   total = 0.0;
   for( i = 0; i < frames; i++)
      total += samples[ i];

   median = samples[ frames / 2];
   p95    = samples[ (frames * 95) / 100];
   if( p95 < samples[ frames - 1] && (frames * 95) / 100 == frames - 1)
      p95 = samples[ frames - 1];

   printf( "RESULT backend=%s tiles=%dx%d width=%d height=%d frames=%d warmup=%d "
           "min_ms=%.3f median_ms=%.3f mean_ms=%.3f p95_ms=%.3f "
           "max_ms=%.3f fps=%.2f readback_ms=%.3f checksum=%llu\n",
           backend_name,
           tiles_cols,
           tiles_rows,
           width,
           height,
           frames,
           warmup,
           samples[ 0] * 1000.0,
           median * 1000.0,
           total * 1000.0 / (double) frames,
           p95 * 1000.0,
           samples[ frames - 1] * 1000.0,
           (double) frames / total,
           readback_ms * 1000.0,
           checksum);

   free( pixels);
   free( samples);
   freeDemoData( vg, &data);
   nvgDeleteGLES2( vg);
   return( 0);
}

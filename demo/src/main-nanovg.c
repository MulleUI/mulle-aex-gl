#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MULLE__AEX__GL_BUILD 1
#include <GLES2/gl2.h>
#undef MULLE__AEX__GL_BUILD

#define FONS_USE_STB_TRUETYPE
#include "../bench/nanovg/nanovg.c"
#include "../bench/nanovg/nanovg-trace-functions.c"
#include "../bench/nanovg/demo.c"

#define NANOVG_GLES2_IMPLEMENTATION
#include "../bench/nanovg/nanovg_gl.h"


static double   now_seconds( void)
{
   struct timespec   ts;

   clock_gettime( CLOCK_MONOTONIC, &ts);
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
            "usage: %s [--frames N] [--warmup N] [--width N] [--height N] [--dump FILE.ppm]\n",
            name);
}


int   main( int argc, char *argv[])
{
   DemoData      data;
   NVGcontext    *vg;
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
   int           frame;
   int           frames;
   int           height;
   int           i;
   int           warmup;
   int           width;

   frames = 120;
   warmup = 5;
   width  = 1000;
   height = 600;
   dump_path = NULL;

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

   if( frames < 1 || warmup < 0 || width < 1 || height < 1)
   {
      usage( argv[ 0]);
      return( 1);
   }

   if( aex_gl_es2_context_init( 32, 16, 0, width, height))
   {
      fprintf( stderr, "aex_gl_es2_context_init failed\n");
      return( 1);
   }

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
      renderDemo( vg, mx, my, (float) width, (float) height, t, 0, &data);
      nvgEndFrame( vg);
      aex_gl_es2_Finish();

      stop = now_seconds();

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

   printf( "RESULT width=%d height=%d frames=%d warmup=%d "
           "min_ms=%.3f median_ms=%.3f mean_ms=%.3f p95_ms=%.3f "
           "max_ms=%.3f fps=%.2f readback_ms=%.3f checksum=%llu\n",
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

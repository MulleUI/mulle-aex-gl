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

/* Regression scene:
 *
 * Each check exercises one of the bugs that the fix/<name> branches address, using
 * only the public GLES2 entry points. Run it against the current tree to see
 * everything pass, or against a pre-fix tree to see the original failures.
 *
 * From the mulle-aex-gl directory:
 *
 *   mulle-sde -d demo -DCFLAGS="-DAEX_SHOW_ORIGINAL_BUG" run regressions
 *
 * The current tree prints PASS for every check; the pre-fix tree prints the
 * original failures. Rebuild without the define to restore the fixed code.
 *
 * Every check runs in its own re-executed process. That keeps a crash (the
 * glDetachShader-after-link bug used to crash the draw path) from hiding the
 * results of the other checks.
 */

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __linux__
#include <unistd.h>
#endif

#include "demo-common.h"

#include "regression-checks-private.h"


static const char   *self_path( const char *argv0)
{
#ifdef __linux__
   static char   path[ 4096];
   ssize_t       length;

   length = readlink( "/proc/self/exe", path, sizeof( path) - 1);
   if( length > 0)
   {
      path[ length] = 0;
      return( path);
   }
#endif
   return( argv0);
}


/* Writes the check's final framebuffer as raw top-down RGBA, so the parent can
 * show what was actually rendered. */
static int   write_frame( const char *path, const unsigned char *rgba)
{
   FILE   *fp;

   fp = fopen( path, "wb");
   if( ! fp)
      return( 1);
   fwrite( rgba, 1, (size_t) W * H * 4, fp);
   fclose( fp);
   return( 0);
}


static unsigned char   *read_frame( const char *path)
{
   FILE   *fp;
   size_t   count;
   unsigned char   *rgba;

   fp = fopen( path, "rb");
   if( ! fp)
      return( NULL);
   rgba = malloc( (size_t) W * H * 4);
   if( ! rgba)
   {
      fclose( fp);
      return( NULL);
   }
   count = fread( rgba, 1, (size_t) W * H * 4, fp);
   fclose( fp);
   if( count != (size_t) W * H * 4)
   {
      free( rgba);
      return( NULL);
   }
   return( rgba);
}


/* Re-exec the demo with a single check selected, so a crash in one check does
 * not abort the others. The child writes the final framebuffer to frame_path,
 * so the parent can show what the check actually rendered.
 *
 * Uses SDL's portable process API so the same code runs on POSIX and Windows;
 * a crashed child shows up as a negative or abnormal exit code. */
static int   run_check( const char *argv0, int index, const char *frame_path)
{
   char          index_text[ 16];
   const char   *args[ 5];
   SDL_Process  *process;
   int           exitcode;

   snprintf( index_text, sizeof( index_text), "%d", index);
   args[ 0] = self_path( argv0);
   args[ 1] = "--run-check";
   args[ 2] = index_text;
   args[ 3] = frame_path;
   args[ 4] = NULL;

   /* pipe_stdio is false, so the child inherits our stdout/stderr and its
    * PASS/FAIL lines and diagnostics show up directly. */
   process = SDL_CreateProcess( args, false);
   if( ! process)
   {
      fprintf( stderr, "could not re-exec %s: %s\n", args[ 0], SDL_GetError());
      return( 1);
   }

   exitcode = 0;
   if( ! SDL_WaitProcess( process, true, &exitcode))
   {
      fprintf( stderr, "wait for check %d failed: %s\n", index, SDL_GetError());
      SDL_DestroyProcess( process);
      return( 1);
   }
   SDL_DestroyProcess( process);

   if( exitcode == 0)
      return( 0);

   if( exitcode == 127)
      fprintf( stderr, "could not re-exec %s\n", args[ 0]);
   else if( exitcode < 0)
      fprintf( stderr, "check crashed (exit code %d)\n", exitcode);

   return( 1);
}


/* Paints the framebuffer each check rendered into its tile. A failed check
 * still shows its frame; the status bar at the bottom turns red. Checks whose
 * frame is not meaningful only get a pass/fail colored tile. */
static void   paint_results( SDL_Window *window,
                             const int *results,
                             unsigned char *const *frames)
{
   SDL_Surface   *frame_surface;
   SDL_Surface   *surface;
   SDL_Rect      dst_rect;
   SDL_Rect      src_rect;
   SDL_Rect      status_rect;
   Uint32        green;
   Uint32        red;
   Uint32        dark;
   int           frame_height;
   int           i;
   int           status_height;
   int           tile_width;

   surface = SDL_GetWindowSurface( window);
   if( ! surface)
      return;

   green = SDL_MapSurfaceRGB( surface, 0x40, 0xC0, 0x40);
   red   = SDL_MapSurfaceRGB( surface, 0xC0, 0x40, 0x40);
   dark  = SDL_MapSurfaceRGB( surface, 0x20, 0x20, 0x20);
   SDL_FillSurfaceRect( surface, NULL, dark);

   status_height = 32;
   frame_height = surface->h - status_height;

   src_rect.x = 0;
   src_rect.y = 0;
   src_rect.w = W;
   src_rect.h = H;

   for( i = 0; i < NUM_REGRESSION_CHECKS; i++)
   {
      dst_rect.x = (i * surface->w) / NUM_REGRESSION_CHECKS;
      dst_rect.w = ((i + 1) * surface->w) / NUM_REGRESSION_CHECKS - dst_rect.x;
      tile_width = dst_rect.w;
      dst_rect.y = 0;
      dst_rect.h = frame_height;

      if( frames[ i])
      {
         frame_surface = SDL_CreateSurfaceFrom( W, H, SDL_PIXELFORMAT_RGBA32,
                                                frames[ i], W * 4);
         if( frame_surface)
         {
            SDL_BlitSurfaceScaled( frame_surface, &src_rect, surface, &dst_rect,
                                   SDL_SCALEMODE_NEAREST);
            SDL_DestroySurface( frame_surface);
         }
      }

      status_rect.x = dst_rect.x;
      status_rect.y = frame_height;
      status_rect.w = tile_width;
      status_rect.h = status_height;
      SDL_FillSurfaceRect( surface, &status_rect, results[ i] ? red : green);
   }

   SDL_UpdateWindowSurface( window);
}


/* Build a per-check frame file path that works on POSIX and Windows. The
 * child process and this parent share the file, so it only has to be unique
 * within one run; SDL_GetTicks() plus the index is enough. */
static void   frame_path_for( char *buf, size_t size, int index)
{
   const char   *dir;

   dir = getenv( "TMPDIR");
   if( ! dir)
      dir = getenv( "TEMP");
   if( ! dir)
      dir = getenv( "TMP");
   if( ! dir)
      dir = ".";

   snprintf( buf, size, "%s/mulle-aex-gl-regression-%u-%d.rgba",
             dir, (unsigned int) SDL_GetTicks(), index);
}


int   main( int argc, char *argv[])
{
   SDL_Event   event;
   SDL_Window  *window;
   char        frame_path[ 256];
   char        title[ 128];
   unsigned char   *frames[ NUM_REGRESSION_CHECKS];
   int         i;
   int         passed;
   int         failed;
   int         result;
   int         results[ NUM_REGRESSION_CHECKS];
   int         wait_for_user;

   if( argc >= 4 && ! strcmp( argv[ 1], "--run-check"))
   {
      unsigned char   *rgba;

      i = atoi( argv[ 2]);
      if( i < 0 || i >= NUM_REGRESSION_CHECKS)
         return( 2);

      result = regression_checks[ i]();
      if( regression_check_has_frame[ i])
      {
         rgba = malloc( (size_t) W * H * 4);
         if( rgba)
         {
            if( ! capture_frame( rgba))
               write_frame( argv[ 3], rgba);
            free( rgba);
         }
      }
      return( result);
   }

   wait_for_user = 1;
   for( i = 1; i < argc; i++)
      if( ! strcmp( argv[ i], "--exit"))
         wait_for_user = 0;

   if( ! SDL_Init( SDL_INIT_VIDEO))
   {
      fprintf( stderr, "SDL_Init failed: %s\n", SDL_GetError());
      return( 1);
   }

   window = SDL_CreateWindow( "mulle-aex-gl regressions", 1024, 160, 0);
   if( ! window)
   {
      fprintf( stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
      SDL_Quit();
      return( 1);
   }

   passed = 0;
   failed = 0;
   for( i = 0; i < NUM_REGRESSION_CHECKS; i++)
   {
      frame_path_for( frame_path, sizeof( frame_path), i);
      result = run_check( argv[ 0], i, frame_path);
      results[ i] = result;
      frames[ i] = regression_check_has_frame[ i] ? read_frame( frame_path)
                                                  : NULL;
      remove( frame_path);
      if( result)
         failed++;
      else
         passed++;
      printf( "[%s] %s\n", result ? "FAIL" : "PASS",
              regression_check_names[ i]);
      fflush( stdout);
   }

   printf( "%d passed, %d failed\n", passed, failed);
   fflush( stdout);

   snprintf( title, sizeof( title),
             "mulle-aex-gl regressions%s: %d passed, %d failed",
#if defined( AEX_SHOW_ORIGINAL_BUG)
             " (original bug build)",
#else
             "",
#endif
             passed, failed);
   SDL_SetWindowTitle( window, title);
   paint_results( window, results, frames);

   while( wait_for_user)
   {
      while( SDL_PollEvent( &event))
      {
         if( event.type == SDL_EVENT_QUIT)
            wait_for_user = 0;
         else if( event.type == SDL_EVENT_KEY_DOWN &&
                  event.key.key == SDLK_ESCAPE)
            wait_for_user = 0;
      }
   }

   for( i = 0; i < NUM_REGRESSION_CHECKS; i++)
      free( frames[ i]);

   SDL_DestroyWindow( window);
   SDL_Quit();

   return( failed ? 1 : 0);
}

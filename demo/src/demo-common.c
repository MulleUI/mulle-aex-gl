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

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "demo-common.h"
#include "aex_backend.h"
#include "aex_metal_backend.h"
#include "aex_vulkan_backend.h"


static struct aex_backend   *demo_backend;
static void                 (*demo_backend_destroy_fn)( struct aex_backend *);


int   demo_set_backend_from_argv( int argc, char *argv[])
{
   const char   *name = "software";
   int           i;

   for( i = 1; i < argc; i++)
   {
      if( ! strcmp( argv[ i], "--backend") && i + 1 < argc)
         name = argv[ ++i];
   }

   if( ! strcmp( name, "software"))
   {
      fprintf( stderr, "backend: software\n");
      return( 0);
   }
   if( ! strcmp( name, "metal"))
   {
#if defined( __APPLE__)
      demo_backend = aex_metal_backend_create();
      if( ! demo_backend)
      {
         fprintf( stderr, "metal backend unavailable\n");
         return( 1);
      }
      demo_backend_destroy_fn = aex_metal_backend_destroy;
      aex_gl_es2_set_backend( demo_backend);
      fprintf( stderr, "backend: metal\n");
      return( 0);
#else
      fprintf( stderr, "metal backend unavailable on this platform\n");
      return( 1);
#endif
   }
   if( ! strcmp( name, "vulkan"))
   {
      demo_backend = aex_vulkan_backend_create();
      if( ! demo_backend)
      {
         fprintf( stderr, "vulkan backend unavailable\n");
         return( 1);
      }
      demo_backend_destroy_fn = aex_vulkan_backend_destroy;
      aex_gl_es2_set_backend( demo_backend);
      fprintf( stderr, "backend: vulkan\n");
      return( 0);
   }

   fprintf( stderr, "unknown backend %s (use software|metal|vulkan)\n", name);
   return( 1);
}


void   demo_destroy_backend( void)
{
   if( demo_backend)
   {
      aex_gl_es2_set_backend( NULL);
      if( demo_backend_destroy_fn)
         (*demo_backend_destroy_fn)( demo_backend);
      demo_backend = NULL;
      demo_backend_destroy_fn = NULL;
   }
}


int   demo_check_shader( gl_es2_uint shader)
{
   char   log[ 512];
   gl_es2_int  status;
   gl_es2_sizei length;

   aex_gl_es2_GetShaderiv( shader, GL_ES2_COMPILE_STATUS, &status);
   if( status)
      return( 0);

   aex_gl_es2_GetShaderInfoLog( shader, sizeof( log), &length, log);
   log[ length < sizeof( log) ? length : sizeof( log) - 1] = 0;
   fprintf( stderr, "shader compile failed: %s\n", log);
   return( 1);
}


int   demo_check_program( gl_es2_uint program)
{
   char   log[ 256];
   gl_es2_int  status;
   gl_es2_sizei length;

   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   if( status)
      return( 0);

   aex_gl_es2_GetProgramInfoLog( program, sizeof( log), &length, log);
   log[ length < sizeof( log) ? length : sizeof( log) - 1] = 0;
   fprintf( stderr, "shader link failed: %s\n", log);
   return( 1);
}


static const uint8_t   fps_font[ 14][ 7] =
{
   { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E }, /* 0 */
   { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E }, /* 1 */
   { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F }, /* 2 */
   { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E }, /* 3 */
   { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 }, /* 4 */
   { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E }, /* 5 */
   { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E }, /* 6 */
   { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 }, /* 7 */
   { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E }, /* 8 */
   { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C }, /* 9 */
   { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 }, /* F */
   { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 }, /* P */
   { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E }, /* S */
   { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }  /* space */
};


static int   fps_glyph_index( char c)
{
   if( c >= '0' && c <= '9')
      return( c - '0');

   switch( c)
   {
      case 'F' : return( 10);
      case 'P' : return( 11);
      case 'S' : return( 12);
      default  : return( 13);
   }
}


static void   draw_fps_character( unsigned char *pixels,
                                  int width,
                                  int height,
                                  int x,
                                  int y,
                                  int scale,
                                  char c)
{
   const uint8_t   *glyph;
   int   column;
   int   row;
   int   sx;
   int   sy;

   glyph = fps_font[ fps_glyph_index( c)];
   for( row = 0; row < 7; row++)
   {
      for( column = 0; column < 5; column++)
      {
         if( ! (glyph[ row] & (1 << (4 - column))))
            continue;

         for( sy = 0; sy < scale; sy++)
         {
            for( sx = 0; sx < scale; sx++)
            {
               int   px;
               int   py;
               unsigned char   *pixel;

               px = x + column * scale + sx;
               py = y + row * scale + sy;
               if( px < 0 || px >= width || py < 0 || py >= height)
                  continue;

               pixel = pixels + (py * width + px) * 4;
               pixel[ 0] = 0xFF;
               pixel[ 1] = 0xFF;
               pixel[ 2] = 0xFF;
               pixel[ 3] = 0xFF;
            }
         }
      }
   }
}


static void   draw_fps( unsigned char *pixels,
                        int width,
                        int height,
                        unsigned int fps)
{
   char   text[ 16];
   int   length;
   int   scale;
   int   text_height;
   int   text_width;
   int   x;
   int   y;
   int   row;
   int   column;

   snprintf( text, sizeof( text), "FPS %u", fps);
   length = (int) strlen( text);
   scale = 2;
   text_width = length * 6 * scale - scale;
   text_height = 7 * scale;

   x = 8;
   y = 8;

   for( row = y - 4; row < y + text_height + 4; row++)
   {
      for( column = x - 4; column < x + text_width + 4; column++)
      {
         unsigned char   *pixel;

         if( column < 0 || column >= width || row < 0 || row >= height)
            continue;

         pixel = pixels + (row * width + column) * 4;
         pixel[ 0] = (unsigned char) (pixel[ 0] / 3);
         pixel[ 1] = (unsigned char) (pixel[ 1] / 3);
         pixel[ 2] = (unsigned char) (pixel[ 2] / 3);
         pixel[ 3] = 0xFF;
      }
   }

   for( length = 0; text[ length]; length++)
      draw_fps_character( pixels,
                          width,
                          height,
                          x + length * 6 * scale,
                          y,
                          scale,
                          text[ length]);
}


static void   write_rgba_bmp( FILE *fp,
                              const unsigned char *rgba,
                              int width,
                              int height,
                              int pitch)
{
   unsigned char   header[ 54];
   unsigned char   zero[ 3] = { 0, 0, 0 };
   uint32_t        filesize;
   uint32_t        offset;
   uint32_t        hdrsize;
   int32_t         w;
   int32_t         h;
   uint16_t        planes;
   uint16_t        bpp;
   int             pad;
   int             stride;
   int             x;
   int             y;

   stride = (width * 3 + 3) & ~3;
   pad = stride - width * 3;
   filesize = (uint32_t) (54 + stride * height);
   offset = 54;
   hdrsize = 40;
   w = width;
   h = height;
   planes = 1;
   bpp = 24;

   memset( header, 0, sizeof( header));
   header[ 0] = 'B';
   header[ 1] = 'M';
   memcpy( header + 2, &filesize, 4);
   memcpy( header + 10, &offset, 4);
   memcpy( header + 14, &hdrsize, 4);
   memcpy( header + 18, &w, 4);
   memcpy( header + 22, &h, 4);
   memcpy( header + 26, &planes, 2);
   memcpy( header + 28, &bpp, 2);
   fwrite( header, 1, 54, fp);

   for( y = height - 1; y >= 0; y--)
   {
      const unsigned char   *row;

      row = rgba + (size_t) y * pitch;
      for( x = 0; x < width; x++)
      {
         unsigned char   bgr[ 3];

         bgr[ 0] = row[ x * 4 + 2];
         bgr[ 1] = row[ x * 4 + 1];
         bgr[ 2] = row[ x * 4 + 0];
         fwrite( bgr, 1, 3, fp);
      }
      if( pad)
         fwrite( zero, 1, (size_t) pad, fp);
   }
}


int   demo_present( SDL_Window *window, unsigned char *pixels)
{
   static Uint64   fps_last_ticks;
   static unsigned int   fps_frames;
   static unsigned int   fps_value;
   SDL_Surface   *destination;
   SDL_Surface   *source;
   int   height;
   int   width;
   Uint64   now;

   now = SDL_GetTicks();
   if( ! fps_last_ticks)
      fps_last_ticks = now;
   fps_frames++;
   if( now - fps_last_ticks >= 500)
   {
      fps_value = (unsigned int) (((Uint64) fps_frames * 1000 +
                                  (now - fps_last_ticks) / 2) /
                                 (now - fps_last_ticks));
      fps_frames = 0;
      fps_last_ticks = now;
   }

   destination = SDL_GetWindowSurface( window);
   if( ! destination)
   {
      fprintf( stderr, "SDL_GetWindowSurface failed: %s\n", SDL_GetError());
      return( 1);
   }

   /* Pace to the display refresh instead of a fixed sleep. The window-surface
    * path defaults to vsync disabled; enable it once. */
   {
      static int   vsync_configured;

      if( ! vsync_configured)
      {
         /* AEX_NO_VSYNC=1 disables the pacing, for measuring the uncapped rate. */
         int   enable = getenv( "AEX_NO_VSYNC") ? 0 : 1;

         vsync_configured = 1;
         if( ! SDL_SetWindowSurfaceVSync( window, enable))
            fprintf( stderr, "notice: window-surface vsync unavailable: %s\n",
                     SDL_GetError());
      }
   }

   SDL_GetWindowSize( window, &width, &height);
   source = SDL_CreateSurfaceFrom( width,
                                   height,
                                   SDL_PIXELFORMAT_RGBA32,
                                   pixels,
                                   width * 4);
   if( ! source)
   {
      fprintf( stderr, "SDL_CreateSurfaceFrom failed: %s\n", SDL_GetError());
      return( 1);
   }

   if( ! SDL_SetSurfaceBlendMode( source, SDL_BLENDMODE_NONE))
   {
      fprintf( stderr, "SDL_SetSurfaceBlendMode failed: %s\n", SDL_GetError());
      SDL_DestroySurface( source);
      return( 1);
   }

   if( ! SDL_FlipSurface( source, SDL_FLIP_VERTICAL))
   {
      fprintf( stderr, "SDL_FlipSurface failed: %s\n", SDL_GetError());
      SDL_DestroySurface( source);
      return( 1);
   }

   /* The on-screen window is opaque. A shader may leave alpha 0 where it does
    * not write (e.g. the ASCII filter's background), and the window surface is
    * an alpha format, so force the presented frame opaque to keep anything
    * behind the window from showing through. */
   {
      size_t   count;
      size_t   i;

      count = (size_t) width * (size_t) height;
      for( i = 0; i < count; i++)
         pixels[ i * 4 + 3] = 0xFF;
   }

   draw_fps( pixels, width, height, fps_value);

   if( ! SDL_BlitSurface( source, NULL, destination, NULL))
   {
      fprintf( stderr, "SDL_BlitSurface failed: %s\n", SDL_GetError());
      SDL_DestroySurface( source);
      return( 1);
   }

   {
      const char   *dump_dir;

      dump_dir = getenv( "AEX_DEMO_DUMP");
      if( dump_dir)
      {
         static int   dump_index;
         char         path[ 1024];
         FILE         *dump_fp;
         SDL_Surface  *converted;

         snprintf( path, sizeof( path), "%s/present-%d.bmp", dump_dir, dump_index);
         dump_fp = fopen( path, "wb");
         if( dump_fp)
         {
            write_rgba_bmp( dump_fp, pixels, width, height, width * 4);
            fclose( dump_fp);
         }

         converted = SDL_ConvertSurface( destination, SDL_PIXELFORMAT_RGBA32);
         if( converted)
         {
            if( getenv( "AEX_DEMO_DUMP_RAW"))
            {
               snprintf( path, sizeof( path), "%s/window-%d.rgba", dump_dir, dump_index);
               dump_fp = fopen( path, "wb");
               if( dump_fp)
               {
                  fwrite( converted->pixels, 1,
                          (size_t) converted->pitch * (size_t) converted->h, dump_fp);
                  fclose( dump_fp);
               }
            }
            snprintf( path, sizeof( path), "%s/window-%d.bmp", dump_dir, dump_index);
            dump_fp = fopen( path, "wb");
            if( dump_fp)
            {
               write_rgba_bmp( dump_fp, converted->pixels, converted->w, converted->h, (int) converted->pitch);
               fclose( dump_fp);
            }
            SDL_DestroySurface( converted);
         }
         dump_index++;
      }
   }

   SDL_DestroySurface( source);

   if( ! SDL_UpdateWindowSurface( window))
   {
      fprintf( stderr, "SDL_UpdateWindowSurface failed: %s\n", SDL_GetError());
      return( 1);
   }

   return( 0);
}


void  demo_gradient_background( int width, int height)
{
   int   row;

   for( row = 0; row < height; row++)
   {
      uint8_t   rgba[4];

      rgba[0] = (uint8_t) ((row * 256) / (2 * height));
      rgba[1] = 0;
      rgba[2] = (uint8_t) ((row * 256) / (4 * height) + 64);
      rgba[3] = 255;

      aex_gl_es2_ClearColor( rgba[0] / 255.0f,
                             rgba[1] / 255.0f,
                             rgba[2] / 255.0f,
                             rgba[3] / 255.0f);
      aex_gl_es2_Scissor( 0, height - row - 1, width, 1);
      aex_gl_es2_Enable( GL_ES2_SCISSOR_TEST);
      aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   }

   aex_gl_es2_Scissor( 0, 0, width, height);
   aex_gl_es2_Disable( GL_ES2_SCISSOR_TEST);
}

#include <mulle-aex-gl/sl_shader.h>
#include <mulle-aex-gl/aex_spirv_emitter.h>

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>


static int   write_spv( const char *path, const uint32_t *words, size_t n)
{
   FILE   *fp;

   fp = fopen( path, "wb");
   if( ! fp)
   {
      fprintf( stderr, "cannot open %s\n", path);
      return( 1);
   }
   if( fwrite( words, sizeof( uint32_t), n, fp) != n)
   {
      fclose( fp);
      fprintf( stderr, "short write %s\n", path);
      return( 1);
   }
   fclose( fp);
   return( 0);
}


static int   emit( const char *label, const char *src, int is_vertex, const char *dir)
{
   uint32_t   *words = NULL;
   size_t      n = 0;
   char        path[ 512];
   int         r;

   r = aex_spirv_translate( src, is_vertex, &words, &n);
   if( r)
   {
      fprintf( stderr, "aex_spirv_translate(%s) failed\n", label);
      return( 1);
   }
   if( n < 5 || words[ 0] != 0x07230203u)
   {
      fprintf( stderr, "%s: bad SPIR-V header\n", label);
      free( words);
      return( 1);
   }
   snprintf( path, sizeof( path), "%s/%s.spv", dir, label);
   r = write_spv( path, words, n);
   printf( "%s: %zu words\n", label, n);
   free( words);
   return( r);
}


int   main( int argc, char *argv[])
{
   const char   *dir;
   int           r;

   dir = argc > 1 ? argv[ 1] : ".";

   r = 0;
   r |= emit( "vs",
      "#version 100\n"
      "attribute vec2 aPos;\n"
      "attribute vec2 aTex;\n"
      "uniform vec2 uScale;\n"
      "varying vec2 vTex;\n"
      "void main()\n"
      "{\n"
      "   vTex = aTex;\n"
      "   gl_Position = vec4( aPos * uScale, 0.0, 1.0);\n"
      "}\n",
      1, dir);

   r |= emit( "fs",
      "#version 100\n"
      "precision mediump float;\n"
      "uniform sampler2D uTex;\n"
      "uniform vec4 uColor;\n"
      "varying vec2 vTex;\n"
      "void main()\n"
      "{\n"
      "   vec4 c = texture2D( uTex, vTex);\n"
      "   gl_FragColor = c * uColor;\n"
      "}\n",
      0, dir);

   return( r);
}

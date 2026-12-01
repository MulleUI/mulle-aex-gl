#include <mulle-aex-gl/aex_metal_backend.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   unsigned char        *rgba;
   unsigned int          width = 64;
   unsigned int          height = 64;
   static const float    positions[ 6] = { -0.8f, -0.8f,  0.8f, -0.8f,  0.0f, 0.8f };
   unsigned char         center[ 4];
   unsigned char         corner[ 4];
   int                   r;

   backend = aex_metal_backend_create();
   if( ! backend)
   {
#if defined( __APPLE__)
      fprintf( stderr, "aex_metal_backend_create failed\n");
      return( 1);
#else
      return( 0);
#endif
   }

   rgba = (unsigned char *) malloc( width * height * 4);
   if( ! rgba)
   {
      aex_metal_backend_destroy( backend);
      return( 1);
   }

   r = aex_metal_backend_probe_triangle( backend, width, height, positions,
                                         200, 100, 50, 255, rgba);
   aex_metal_backend_destroy( backend);
   if( r)
   {
      fprintf( stderr, "aex_metal_backend_probe_triangle failed: %d\n", r);
      free( rgba);
      return( 1);
   }

   memcpy( center, rgba + ( ( height / 2) * width + ( width / 2)) * 4, 4);
   if( center[ 0] != 200 || center[ 1] != 100 || center[ 2] != 50 || center[ 3] != 255)
   {
      fprintf( stderr, "centre pixel mismatch: got %u %u %u %u\n",
               center[ 0], center[ 1], center[ 2], center[ 3]);
      free( rgba);
      return( 1);
   }

   memcpy( corner, rgba + 0, 4);
   if( corner[ 0] != 0 || corner[ 1] != 0 || corner[ 2] != 0 || corner[ 3] != 255)
   {
      fprintf( stderr, "corner pixel mismatch: got %u %u %u %u\n",
               corner[ 0], corner[ 1], corner[ 2], corner[ 3]);
      free( rgba);
      return( 1);
   }

   free( rgba);
   return( 0);
}

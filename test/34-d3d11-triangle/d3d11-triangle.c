#include <mulle-aex-gl/aex_d3d11_backend.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Render one triangle through the whole D3D11 pipeline (GLSL->HLSL->D3DCompile,
 * input layout, vertex buffer, constant buffer, draw, readback) and check the
 * pixels. This is the Step 4 acceptance test: it runs on the acceptance host
 * (Wine). On non-Windows the backend is a stub, so the test is a silent success
 * there (the same shape as the 31 device probe). */
int   main( int argc, char *argv[])
{
#if defined( _WIN32) || defined( __CYGWIN__)
   struct aex_backend   *backend;
   unsigned char        *rgba;
   unsigned int         width = 64;
   unsigned int         height = 64;
   /* A triangle that covers the centre of the viewport. NDC y points up, so the
    * "top" vertex has positive y. */
   static const float   positions[ 6] =
      { -0.8f, -0.8f,   0.8f, -0.8f,   0.0f, 0.8f };
   unsigned char        center[ 4];
   unsigned char        corner[ 4];
   int                  r;

   backend = aex_d3d11_backend_create();
   if( !backend)
   {
      fprintf( stderr, "aex_d3d11_backend_create failed\n");
      return( 1);
   }

   rgba = (unsigned char *) malloc( width * height * 4);
   if( !rgba)
   {
      aex_d3d11_backend_destroy( backend);
      return( 1);
   }

   /* Distinct, asymmetric color so a channel swap is caught. */
   r = aex_d3d11_backend_probe_triangle( backend, width, height, positions,
                                         200, 100, 50, 255, rgba);
   aex_d3d11_backend_destroy( backend);
   if( r)
   {
      fprintf( stderr, "aex_d3d11_backend_probe_triangle failed: %d\n", r);
      free( rgba);
      return( 1);
   }

   /* Centre pixel (inside the triangle) must be the fill color. */
   memcpy( center, rgba + ( ( height / 2) * width + ( width / 2)) * 4, 4);
   if( center[ 0] != 200 || center[ 1] != 100 || center[ 2] != 50 || center[ 3] != 255)
   {
      fprintf( stderr, "centre pixel mismatch: got %u %u %u %u, want 200 100 50 255\n",
               center[ 0], center[ 1], center[ 2], center[ 3]);
      free( rgba);
      return( 1);
   }

   /* Bottom-left corner must be the clear color (black, opaque). */
   memcpy( corner, rgba + 0, 4);
   if( corner[ 0] != 0 || corner[ 1] != 0 || corner[ 2] != 0 || corner[ 3] != 255)
   {
      fprintf( stderr, "corner pixel mismatch: got %u %u %u %u, want 0 0 0 255\n",
               corner[ 0], corner[ 1], corner[ 2], corner[ 3]);
      free( rgba);
      return( 1);
   }

   free( rgba);
   return( 0);
#else
   return( 0);
#endif
}

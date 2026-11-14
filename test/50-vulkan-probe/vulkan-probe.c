#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#include <stdio.h>


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   char                  name[ 256];
   int                   device_type;
   uint32_t              api_version;
   int                   r;

   backend = aex_vulkan_backend_create();
   if( ! backend)
   {
      /* No usable Vulkan device (no loader, no device, or a build without
       * Vulkan headers); nothing to probe. Success by absence, so the suite
       * stays green on platforms without Vulkan. */
      return( 0);
   }

   if( aex_vulkan_backend_describe( backend, name, sizeof( name),
                                    &device_type, &api_version))
   {
      const char   *type_name = "other";
      switch( device_type)
      {
         case 1: type_name = "integrated"; break;
         case 2: type_name = "discrete";   break;
         case 3: type_name = "virtual";    break;
         case 4: type_name = "cpu";        break;
         default: break;
      }
      fprintf( stderr, "vulkan device: type=%s api=%u.%u.%u name=\"%s\"\n",
               type_name,
               ( api_version >> 22) & 0x7f,
               ( api_version >> 12) & 0x3ff,
               api_version & 0xfff,
               name);
   }

   /* Clear a small target to an asymmetric colour (R != G != B, A != 255) so a
    * channel swap or a lost alpha shows up, and read the first pixel back. */
   r = aex_vulkan_backend_probe_clear( backend, 8, 8, 0x12, 0x34, 0x56, 0x78);
   aex_vulkan_backend_destroy( backend);

   if( r)
   {
      fprintf( stderr, "aex_vulkan_backend_probe_clear failed: %d\n", r);
      return( 1);
   }

   return( 0);
}

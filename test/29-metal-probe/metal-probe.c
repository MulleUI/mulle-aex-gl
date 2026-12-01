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

/* Metal device probe (sketch).
 *
 * The Metal backend (src/backend/aex_metal_backend.h) is a reserved seam: it
 * exists so callers and tests can be written against it, but no MTL device is
 * created yet, so aex_metal_backend_create() returns NULL everywhere and this
 * test succeeds by absence -- the same shape as test/50-vulkan-probe. When the
 * Objective-C device path lands on the Mac, create() starts returning a backend
 * here and the probe exercises the clear/readback loop, exactly as
 * test/31-d3d11-probe does for D3D11.
 */

#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_metal_backend.h>

#include <stdio.h>


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   char                  name[ 256];
   int                   device_type;
   int                   r;

   backend = aex_metal_backend_create();
   if( ! backend)
   {
#if defined( __APPLE__)
      fprintf( stderr, "aex_metal_backend_create failed: no Metal device\n");
      return( 1);
#else
      /* No Metal runtime on this platform; nothing to probe. Success by
       * absence keeps the suite green everywhere. */
      return( 0);
#endif
   }

   if( aex_metal_backend_describe( backend, name, sizeof( name), &device_type))
      fprintf( stderr, "metal device: type=%d name=\"%s\"\n", device_type, name);

   /* Clear a small target to an asymmetric colour (R != G != B, A != 255) so a
    * channel swap or a lost alpha shows up, and read the first pixel back. */
   r = aex_metal_backend_probe_clear( backend, 8, 8, 0x12, 0x34, 0x56, 0x78);
   aex_metal_backend_destroy( backend);

   if( r)
   {
      fprintf( stderr, "aex_metal_backend_probe_clear failed: %d\n", r);
      return( 1);
   }

   return( 0);
}

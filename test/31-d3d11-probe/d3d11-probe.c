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

/* D3D11 device probe.
 *
 * This is the Step 2 gate from the acceleration plan: before any shader emitter
 * or draw path exists, prove that a D3D11 device can be created, used to clear a
 * render target, and read back to the CPU — the whole device/readback loop — on
 * the target where the backend will run (Windows, or Wine on Linux). If this
 * passes, the toolchain (mingw link of d3d11/dxgi, the D3D11 runtime, the
 * device) is sound and the emitter work has a foundation.
 *
 * On non-Windows builds there is no D3D11 runtime; aex_d3d11_backend_create()
 * returns NULL and the test reports "skipped" without failing, so the native
 * test suite stays green.
 */

#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_d3d11_backend.h>

#include <stdio.h>


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   int                   r;

   backend = aex_d3d11_backend_create();
   if( ! backend)
   {
#if defined( _WIN32) || defined( __CYGWIN__)
      fprintf( stderr, "aex_d3d11_backend_create failed: no D3D11 device\n");
      return( 1);
#else
      /* No D3D11 runtime on this platform; nothing to probe. Success by
       * absence, so the native suite stays green. */
      return( 0);
#endif
   }

   /* Clear a small target to a non-trivial colour and read the first pixel back.
    * The colour is deliberately asymmetric (R != G != B, A != 255) so a channel
    * swap or a lost alpha shows up. */
   r = aex_d3d11_backend_probe_clear( backend, 8, 8, 0x12, 0x34, 0x56, 0x78);
   aex_d3d11_backend_destroy( backend);

   if( r)
   {
      fprintf( stderr, "aex_d3d11_backend_probe_clear failed: %d\n", r);
      return( 1);
   }

   /* Success is silent; the exit code is the result. No .stdout golden, so the
    * test behaves identically (green) on every platform. */
   return( 0);
}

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

#include "aex_metal_backend.h"

#include <stdlib.h>

#if defined( __APPLE__)
# include "metal/aex_metal_adapter.h"
#endif

/* The Metal backend seam stays pure C. On Apple the actual Metal device work
 * lives in src/backend/metal/aex_metal_adapter.m, built as a small adapter
 * library and linked into the main library. Non-Apple builds keep the old stub
 * behavior: create() returns NULL and the software rasterizer keeps rendering.
 */

#if defined( __APPLE__)

struct aex_metal_backend
{
   struct aex_backend         base_;
   struct aex_metal_adapter  *adapter_;
};


static struct aex_metal_backend   *metal_self( struct aex_backend *backend)
{
   return( (struct aex_metal_backend *) backend->data_);
}


static int   aex_metal_backend_draw( struct aex_backend *backend,
                                     struct aex_draw_params *params)
{
   struct aex_metal_backend   *self;

   if( ! backend)
      return( 0);
   self = metal_self( backend);
   return( aex_metal_adapter_draw( self->adapter_, params));
}


static int   aex_metal_backend_flush( struct aex_backend *backend)
{
   struct aex_metal_backend   *self;

   if( ! backend)
      return( 0);
   self = metal_self( backend);
   return( aex_metal_adapter_flush( self->adapter_));
}


static int   aex_metal_backend_sync( struct aex_backend *backend)
{
   struct aex_metal_backend   *self;

   if( ! backend)
      return( 0);
   self = metal_self( backend);
   return( aex_metal_adapter_sync( self->adapter_));
}


static void   aex_metal_backend_discard( struct aex_backend *backend,
                                         void *rgba, size_t stride,
                                         unsigned int width, unsigned int height,
                                         unsigned int mask, float clear_depth,
                                         unsigned int clear_stencil,
                                         unsigned long generation)
{
   struct aex_metal_backend   *self;

   if( ! backend)
      return;
   self = metal_self( backend);
   aex_metal_adapter_discard( self->adapter_, rgba, stride, width, height,
                              mask, clear_depth, clear_stencil, generation);
}


struct aex_backend   *aex_metal_backend_create( void)
{
   struct aex_metal_backend  *backend;
   struct aex_metal_adapter  *adapter;

   adapter = aex_metal_adapter_create();
   if( ! adapter)
      return( NULL);

   backend = (struct aex_metal_backend *) calloc( 1, sizeof( *backend));
   if( ! backend)
   {
      aex_metal_adapter_destroy( adapter);
      return( NULL);
   }

   backend->base_.data_    = backend;
   backend->base_.draw_    = aex_metal_backend_draw;
   backend->base_.flush_   = aex_metal_backend_flush;
   backend->base_.sync_    = aex_metal_backend_sync;
   backend->base_.discard_ = aex_metal_backend_discard;
   backend->adapter_       = adapter;
   return( &backend->base_);
}


void   aex_metal_backend_destroy( struct aex_backend *backend)
{
   struct aex_metal_backend   *self;

   if( ! backend)
      return;

   self = (struct aex_metal_backend *) backend->data_;
   if( ! self)
      self = (struct aex_metal_backend *) backend;

   aex_metal_adapter_destroy( self->adapter_);
   free( self);
}


int   aex_metal_backend_describe( struct aex_backend *backend,
                                  char *device_name, size_t device_name_size,
                                  int *pdevice_type)
{
   struct aex_metal_backend   *self;

   if( ! backend)
      return( 0);

   self = (struct aex_metal_backend *) backend->data_;
   return( aex_metal_adapter_describe( self->adapter_,
                                       device_name,
                                       device_name_size,
                                       pdevice_type));
}


int   aex_metal_backend_probe_clear( struct aex_backend *backend,
                                     unsigned int width, unsigned int height,
                                     unsigned char r, unsigned char g,
                                     unsigned char b, unsigned char a)
{
   struct aex_metal_backend   *self;

   if( ! backend)
      return( 1);

   self = (struct aex_metal_backend *) backend->data_;
   return( aex_metal_adapter_probe_clear( self->adapter_,
                                          width, height,
                                          r, g, b, a));
}


int   aex_metal_backend_probe_triangle( struct aex_backend *backend,
                                        unsigned int width, unsigned int height,
                                        const float positions[ 6],
                                        unsigned char r, unsigned char g,
                                        unsigned char b, unsigned char a,
                                        unsigned char *rgba_out)
{
   struct aex_metal_backend   *self;

   if( ! backend)
      return( 1);

   self = (struct aex_metal_backend *) backend->data_;
   return( aex_metal_adapter_probe_triangle( self->adapter_,
                                             width, height,
                                             positions,
                                             r, g, b, a,
                                             rgba_out));
}

#else

struct aex_backend *aex_metal_backend_create( void)
{
   return( NULL);
}


void aex_metal_backend_destroy( struct aex_backend *backend)
{
   (void) backend;
}


int aex_metal_backend_describe( struct aex_backend *backend,
                                char *device_name, size_t device_name_size,
                                int *pdevice_type)
{
   (void) backend;
   (void) device_name;
   (void) device_name_size;
   (void) pdevice_type;
   return( 0);
}


int aex_metal_backend_probe_clear( struct aex_backend *backend,
                                   unsigned int width, unsigned int height,
                                   unsigned char r, unsigned char g,
                                   unsigned char b, unsigned char a)
{
   (void) backend;
   (void) width;
   (void) height;
   (void) r;
   (void) g;
   (void) b;
   (void) a;
   return( 1);
}


int aex_metal_backend_probe_triangle( struct aex_backend *backend,
                                      unsigned int width, unsigned int height,
                                      const float positions[ 6],
                                      unsigned char r, unsigned char g,
                                      unsigned char b, unsigned char a,
                                      unsigned char *rgba_out)
{
   (void) backend;
   (void) width;
   (void) height;
   (void) positions;
   (void) r;
   (void) g;
   (void) b;
   (void) a;
   (void) rgba_out;
   return( 1);
}

#endif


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

#import "aex_metal_adapter.h"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

#include "aex_draw_params.h"
#include "aex_backend.h"
#include "aex_msl_emitter.h"
#include "aex_uniform_pack.h"
#include "aex_attrib_fetch.h"
#include "primitive_assembly.h"
#include "attrib_set.h"
#include "sl_shader.h"
#include "sl_uniforms.h"
#include "sampler_2d.h"

/* The vertex stream is packed into one interleaved buffer just like the D3D11
 * backend does; this is the MTLVertexDescriptor layout index it is bound at.
 * Uniforms live at [[buffer(0)]] (see the MSL emitter), so the vertex data uses a
 * different index to avoid the shared buffer-argument namespace. */
#define AEX_METAL_VERTEX_BUFFER_INDEX 30


/* One compiled pipeline for a program: the Metal render pipeline state (shader
 * functions + vertex descriptor + fixed-function colour/blend state baked in) and
 * the blend signature it was built from. Keyed by the program's shader pointers. */
struct aex_metal_pipeline
{
   struct sl_shader            *vs_sh_;
   struct sl_shader            *fs_sh_;
   id< MTLRenderPipelineState > state;

   /* Signature of the fixed-function colour state, so a pipeline is rebuilt when
    * the bound blend/write-mask changes. */
   int                          rgb_eq_;
   int                          alpha_eq_;
   int                          src_rgb_;
   int                          src_alpha_;
   int                          dst_rgb_;
   int                          dst_alpha_;
   int                          mask_;
   int                          has_ds_; /* built for a pass with depth/stencil */
   int                          failed_; /* shaders could not compile to MSL */

   struct aex_metal_pipeline   *next_;
};


/* Cached depth-stencil state, rebuilt only when the depth/stencil draw params
 * change. */
struct aex_metal_ds_state
{
   int                            enable_depth_;
   int                            depth_func_;
   int                            depth_write_;
   int                            enable_stencil_;
   int                            cw_func_, cw_sfail_, cw_zfail_, cw_zpass_;
   int                            ccw_func_, ccw_sfail_, ccw_zfail_, ccw_zpass_;
   id< MTLDepthStencilState >     state;
   struct aex_metal_ds_state     *next_;
};


/* Cached uploaded texture + sampler state for a sampler_2d, keyed on the
 * sampler's identity and content revision so an unchanged texture (e.g. the
 * NanoVG font atlas) is uploaded once, not on every draw. The entry owns
 * tex_/samp_. */
struct aex_metal_sampler
{
   struct sampler_2d          *s2d_;
   const void                 *bitmap0_;
   uint32_t                    content_revision_;
   int                         width_;
   int                         height_;
   int                         num_maps_;
   int                         min_filter_;
   int                         mag_filter_;
   int                         wrap_s_;
   int                         wrap_t_;
   id< MTLTexture >            tex_;
   id< MTLSamplerState >       samp_;
   struct aex_metal_sampler   *next_;
};


struct aex_metal_adapter
{
   id< MTLDevice >              device;
   id< MTLCommandQueue >        queue;

   struct aex_metal_pipeline   *pipelines_;
   struct aex_metal_ds_state   *ds_states_;
   struct aex_metal_sampler    *samplers_;

   /* Persistent offscreen colour target, recreated only when the size changes. */
   id< MTLTexture >             target_;
   unsigned int                 target_width_;
   unsigned int                 target_height_;

   /* Persistent offscreen depth-stencil target (Depth32Float_Stencil8, private
    * storage: the device rejects shared depth/stencil textures). It is seeded
    * from and read back to the CPU zbuf/stencil_buf with blit encoders, see the
    * dense staging buffers below. */
   id< MTLTexture >             ds_;
   unsigned int                 ds_width_;
   unsigned int                 ds_height_;
   int                          ds_valid_; /* contents are defined (seeded or drawn) */

   /* Pending GPU depth/stencil clears from a full-screen glClear. The next
    * depth-stencil render pass applies them with MTLLoadActionClear instead of
    * re-converting the CPU depth/stencil buffers (seed_ds). Only valid while the
    * framebuffer generation still equals ds_clear_gen_; a software draw bumps it
    * and forces a CPU seed instead. */
   int                          ds_clear_pending_;
   int                          ds_clear_depth_;
   int                          ds_clear_stencil_;
   float                        ds_clear_depth_value_;
   unsigned int                 ds_clear_stencil_value_;
   unsigned long                ds_clear_gen_;

   /* Deferred-readback bookkeeping (mirrors aex_d3d11_backend). */
   int                          target_valid_;
   int                          dirty_;
   unsigned long                target_gen_;
   unsigned char               *rb_rgba_;
   size_t                       rb_rgba_stride_;
   unsigned char               *rb_zbuf_;
   size_t                       rb_zbuf_stride_;
   size_t                       rb_zbuf_step_;
   unsigned char               *rb_stencil_;
   size_t                       rb_stencil_stride_;
   size_t                       rb_stencil_step_;
   uint32_t                     rb_max_z_;
   int                          rb_have_ds_;
   int                          ds_stage_fresh_; /* staged ds readback not yet collected */
   unsigned int                 rb_width_;
   unsigned int                 rb_height_;

   /* Frame batching (mirrors the Vulkan backend): draws between flushes are
    * recorded into one command buffer with the render encoder held open, and
    * submitted/waited once in flush_. The vertex and uniform data of every draw
    * is bump-allocated from arena_ (256-byte aligned) so an in-flight draw is
    * never overwritten. */
   id< MTLCommandBuffer >        frame_cb_;
   id< MTLRenderCommandEncoder > frame_encoder_;
   int                           frame_encoder_ds_; /* depth-stencil attachment of the open encoder */
   id< MTLBuffer >               arena_;
   size_t                        arena_capacity_;
   size_t                        arena_used_;

   /* The depth and stencil staging buffers are dense (4 bytes / 1 byte per
    * texel) with 256-byte-aligned rows, used to blit the private depth-stencil
    * texture to and from the CPU. */
   id< MTLBuffer >              ds_depth_stage_;
   size_t                       ds_depth_stage_capacity_;
   id< MTLBuffer >              ds_stencil_stage_;
   size_t                       ds_stencil_stage_capacity_;
};


/* Enqueue the ds readback blits into an existing command buffer; the staging is
 * converted into the CPU zbuf/stencil by readback_ds_collect() once that command
 * buffer has completed. */
static int   readback_ds_encode( struct aex_metal_adapter *adapter,
                                 id< MTLCommandBuffer > commandBuffer);

/* Frame batching ----------------------------------------------------------- */

/* Open the frame's command buffer if none is open. Retained: the per-draw
 * autorelease pool would otherwise reclaim a borrowed handle. */
static int   frame_begin( struct aex_metal_adapter *adapter)
{
   if( adapter->frame_cb_)
      return( 0);

   adapter->frame_cb_ = [[adapter->queue commandBuffer] retain];
   return( adapter->frame_cb_ ? 0 : -1);
}


static void   frame_end_encoder( struct aex_metal_adapter *adapter)
{
   if( adapter->frame_encoder_)
   {
      [adapter->frame_encoder_ endEncoding];
      [adapter->frame_encoder_ release];
      adapter->frame_encoder_ = nil;
   }
}


/* Monotonic seconds, for the AEX_METAL_TIMING diagnostic in frame_commit. */
static double   metal_now_seconds( void)
{
   struct timespec   ts;

   clock_gettime( CLOCK_MONOTONIC, &ts);
   return( (double) ts.tv_sec + (double) ts.tv_nsec / 1000000000.0);
}


/* Submit and wait for the batched frame, then drop it. Safe with no frame open.
 * Always resets the arena so the next frame starts at offset 0. */
static int   frame_commit( struct aex_metal_adapter *adapter)
{
   int   ok = 1;

   frame_end_encoder( adapter);
   if( adapter->frame_cb_)
   {
      /* Fold the depth-stencil readback blits into this command buffer, so a
       * flush that follows a finish (or a read) needs no second GPU round-trip.
       * The staging is converted later by readback_ds_collect(). */
      if( adapter->dirty_ && adapter->rb_have_ds_ && adapter->ds_ &&
          (adapter->rb_zbuf_ || adapter->rb_stencil_))
         adapter->ds_stage_fresh_ = (readback_ds_encode( adapter, adapter->frame_cb_) == 0);
      else
         adapter->ds_stage_fresh_ = 0;

      [adapter->frame_cb_ commit];
      {
         /* AEX_METAL_TIMING=1 splits the per-frame cost: how long the host
          * blocks in waitUntilCompleted vs how long the GPU actually ran (the
          * command buffer's own GPUStartTime/GPUEndTime). Everything else is the
          * CPU-side draw encoding that happened before commit. */
         int   timing = getenv( "AEX_METAL_TIMING") != NULL;
         double   t0 = timing ? metal_now_seconds() : 0.0;

         [adapter->frame_cb_ waitUntilCompleted];
         if( timing)
         {
            double   t1 = metal_now_seconds();
            double   gpu = [adapter->frame_cb_ GPUEndTime] - [adapter->frame_cb_ GPUStartTime];
            double   kern = [adapter->frame_cb_ kernelEndTime] - [adapter->frame_cb_ kernelStartTime];

            fprintf( stderr, "metal-timing wait_ms=%.3f gpu_ms=%.3f kernel_ms=%.3f\n",
                     ( t1 - t0) * 1000.0, gpu * 1000.0, kern * 1000.0);
         }
      }
      if( [adapter->frame_cb_ status] != MTLCommandBufferStatusCompleted)
         ok = 0;
      [adapter->frame_cb_ release];
      adapter->frame_cb_ = nil;
   }
   adapter->arena_used_ = 0;
   return( ok ? 0 : -1);
}


/* Open (or reuse) the frame's render encoder for a pass that does or does not
 * carry the depth-stencil attachment. A differing depth-stencil state needs a
 * new encoder, since the attachment formats are baked into the render pass. */
static int   frame_begin_encoder( struct aex_metal_adapter *adapter, int use_ds)
{
   MTLRenderPassDescriptor   *pass;

   /* Reuse the open encoder only if it matches; a pending depth/stencil clear
    * needs a fresh render pass, since load actions are baked in at begin. */
   if( adapter->frame_encoder_ && adapter->frame_encoder_ds_ == use_ds &&
       !( use_ds && adapter->ds_clear_pending_))
      return( 0);

   frame_end_encoder( adapter);

   pass = [MTLRenderPassDescriptor renderPassDescriptor];
   pass.colorAttachments[ 0].texture     = adapter->target_;
   pass.colorAttachments[ 0].loadAction  = MTLLoadActionLoad;
   pass.colorAttachments[ 0].storeAction = MTLStoreActionStore;
   if( use_ds)
   {
      pass.depthAttachment.texture      = adapter->ds_;
      pass.depthAttachment.storeAction  = MTLStoreActionStore;
      pass.stencilAttachment.texture     = adapter->ds_;
      pass.stencilAttachment.storeAction = MTLStoreActionStore;

      /* A pending full-screen glClear is satisfied here on the GPU, so the CPU
       * depth/stencil buffers need not be re-uploaded by seed_ds. Attachments
       * the clear does not name keep their previous contents (Load). */
      if( adapter->ds_clear_pending_)
      {
         if( adapter->ds_clear_depth_)
         {
            pass.depthAttachment.loadAction = MTLLoadActionClear;
            pass.depthAttachment.clearDepth = (double) adapter->ds_clear_depth_value_;
         }
         else
            pass.depthAttachment.loadAction = MTLLoadActionLoad;
         if( adapter->ds_clear_stencil_)
         {
            pass.stencilAttachment.loadAction   = MTLLoadActionClear;
            pass.stencilAttachment.clearStencil = adapter->ds_clear_stencil_value_;
         }
         else
            pass.stencilAttachment.loadAction = MTLLoadActionLoad;
         adapter->ds_clear_pending_ = 0;
      }
      else
      {
         pass.depthAttachment.loadAction   = MTLLoadActionLoad;
         pass.stencilAttachment.loadAction = MTLLoadActionLoad;
      }
   }

   adapter->frame_encoder_ =
      [[adapter->frame_cb_ renderCommandEncoderWithDescriptor:pass] retain];
   adapter->frame_encoder_ds_ = use_ds;
   return( adapter->frame_encoder_ ? 0 : -1);
}


/* Grow the frame arena if needed, draining any in-flight batch first (its data
 * lives in the arena). Callers must recompute offsets afterwards, since a drain
 * resets arena_used_. */
static int   arena_reserve( struct aex_metal_adapter *adapter, size_t need)
{
   size_t          cap;
   id< MTLBuffer > buf;

   if( adapter->arena_ && adapter->arena_capacity_ >= need)
      return( 0);

   if( adapter->frame_cb_)
      frame_commit( adapter);

   cap = adapter->arena_capacity_ ? adapter->arena_capacity_ : (size_t) 4 * 1024 * 1024;
   while( cap < need)
      cap += cap;

   buf = [adapter->device newBufferWithLength:cap options:MTLResourceStorageModeShared];
   if( ! buf)
      return( -1);
   [adapter->arena_ release];
   adapter->arena_ = buf;
   adapter->arena_capacity_ = cap;
   return( 0);
}


struct aex_metal_adapter   *aex_metal_adapter_create( void)
{
   struct aex_metal_adapter   *adapter;
   id< MTLDevice >             device;
   id< MTLCommandQueue >       queue;

   @autoreleasepool
   {
      device = MTLCreateSystemDefaultDevice();
      if( ! device)
         return( NULL);

      queue = [device newCommandQueue];
      if( ! queue)
      {
         [device release];
         return( NULL);
      }

      adapter = (struct aex_metal_adapter *) calloc( 1, sizeof( *adapter));
      if( ! adapter)
      {
         [queue release];
         [device release];
         return( NULL);
      }

      adapter->device = device;
      adapter->queue  = queue;
   }

   return( adapter);
}


static void   release_pipelines( struct aex_metal_adapter *adapter)
{
   struct aex_metal_pipeline   *p = adapter->pipelines_;
   struct aex_metal_pipeline   *next;

   while( p)
   {
      next = p->next_;
      [p->state release];
      free( p);
      p = next;
   }
   adapter->pipelines_ = NULL;
}


void   aex_metal_adapter_destroy( struct aex_metal_adapter *adapter)
{
   if( ! adapter)
      return;

   @autoreleasepool
   {
      struct aex_metal_ds_state   *ds = adapter->ds_states_;

      /* Finish any open batch so nothing is left mid-flight. */
      frame_commit( adapter);
      struct aex_metal_ds_state   *ds_next;

      release_pipelines( adapter);
      {
         struct aex_metal_sampler   *s = adapter->samplers_;
         struct aex_metal_sampler   *snext;
         while( s)
         {
            snext = s->next_;
            [s->tex_ release];
            [s->samp_ release];
            free( s);
            s = snext;
         }
         adapter->samplers_ = NULL;
      }
      while( ds)
      {
         ds_next = ds->next_;
         [ds->state release];
         free( ds);
         ds = ds_next;
      }
      [adapter->frame_encoder_ release];
      [adapter->frame_cb_ release];
      [adapter->arena_ release];
      [adapter->ds_depth_stage_ release];
      [adapter->ds_stencil_stage_ release];
      [adapter->ds_ release];
      [adapter->target_ release];
      [adapter->queue release];
      [adapter->device release];
   }

   free( adapter);
}


int   aex_metal_adapter_describe( struct aex_metal_adapter *adapter,
                                  char *device_name,
                                  size_t device_name_size,
                                  int *pdevice_type)
{
   NSString   *name;
   NSUInteger  length;

   if( ! adapter || ! adapter->device)
      return( 0);

   @autoreleasepool
   {
      if( device_name && device_name_size)
      {
         name   = [adapter->device name];
         length = [name lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
         if( length >= device_name_size)
            length = device_name_size - 1;
         [name getBytes:device_name
              maxLength:length
             usedLength:&length
               encoding:NSUTF8StringEncoding
                options:0
                  range:NSMakeRange( 0, [name length])
         remainingRange:NULL];
         device_name[ length] = '\0';
      }

      if( pdevice_type)
      {
#if defined( MTLGPUFamilyApple1)
         *pdevice_type = [adapter->device supportsFamily:MTLGPUFamilyApple1] ? 1 : 2;
#else
         if( [adapter->device respondsToSelector:@selector( isLowPower)] &&
             [adapter->device isLowPower])
            *pdevice_type = 1;
         else
            *pdevice_type = 2;
#endif
      }
   }

   return( 1);
}


int   aex_metal_adapter_probe_clear( struct aex_metal_adapter *adapter,
                                     unsigned int width,
                                     unsigned int height,
                                     unsigned char r,
                                     unsigned char g,
                                     unsigned char b,
                                     unsigned char a)
{
   MTLTextureDescriptor      *desc;
   id< MTLTexture >           texture;
   MTLRenderPassDescriptor   *pass;
   id< MTLCommandBuffer >     commandBuffer;
   id< MTLRenderCommandEncoder > encoder;
   MTLRegion                  region;
   unsigned char              pixel[ 4];

   if( ! adapter || ! adapter->device || ! adapter->queue)
      return( 1);
   if( ! width || ! height)
      return( 1);

   @autoreleasepool
   {
      desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                width:width
                                                               height:height
                                                            mipmapped:NO];
      if( ! desc)
         return( 1);

      [desc setUsage:MTLTextureUsageRenderTarget];
      [desc setStorageMode:MTLStorageModeShared];

      texture = [adapter->device newTextureWithDescriptor:desc];
      if( ! texture)
         return( 1);

      pass = [MTLRenderPassDescriptor renderPassDescriptor];
      if( ! pass)
      {
         [texture release];
         return( 1);
      }

      pass.colorAttachments[ 0].texture     = texture;
      pass.colorAttachments[ 0].loadAction  = MTLLoadActionClear;
      pass.colorAttachments[ 0].storeAction = MTLStoreActionStore;
      pass.colorAttachments[ 0].clearColor  = MTLClearColorMake( (double) r / 255.0,
                                                                 (double) g / 255.0,
                                                                 (double) b / 255.0,
                                                                 (double) a / 255.0);

      commandBuffer = [adapter->queue commandBuffer];
      if( ! commandBuffer)
      {
         [texture release];
         return( 1);
      }

      encoder = [commandBuffer renderCommandEncoderWithDescriptor:pass];
      if( ! encoder)
      {
         [texture release];
         return( 1);
      }

      [encoder endEncoding];
      [commandBuffer commit];
      [commandBuffer waitUntilCompleted];

      if( [commandBuffer status] != MTLCommandBufferStatusCompleted)
      {
         [texture release];
         return( 1);
      }

      memset( pixel, 0, sizeof( pixel));
      region = MTLRegionMake2D( 0, 0, 1, 1);
      [texture getBytes:pixel
            bytesPerRow:4
             fromRegion:region
            mipmapLevel:0];

      [texture release];

      if( pixel[ 0] != r || pixel[ 1] != g || pixel[ 2] != b || pixel[ 3] != a)
         return( 1);
   }

   return( 0);
}


int   aex_metal_adapter_probe_triangle( struct aex_metal_adapter *adapter,
                                        unsigned int width,
                                        unsigned int height,
                                        const float positions[ 6],
                                        unsigned char r,
                                        unsigned char g,
                                        unsigned char b,
                                        unsigned char a,
                                        unsigned char *rgba_out)
{
   static NSString   *source =
      @"#include <metal_stdlib>\n"
       "using namespace metal;\n"
       "struct VSIn { float2 pos [[attribute(0)]]; };\n"
       "struct VSOut { float4 pos [[position]]; };\n"
       "vertex VSOut vs_main(VSIn in [[stage_in]]) {\n"
       "  VSOut o; o.pos = float4(in.pos, 0.0, 1.0); return o;\n"
       "}\n"
       "fragment float4 fs_main(VSOut in [[stage_in]], constant float4 &color [[buffer(0)]]) {\n"
       "  return color;\n"
       "}\n";

   MTLTextureDescriptor          *desc;
   id< MTLTexture >               texture;
   MTLRenderPassDescriptor       *pass;
   id< MTLLibrary >               library;
   id< MTLFunction >              vs;
   id< MTLFunction >              fs;
   MTLVertexDescriptor           *vdesc;
   MTLRenderPipelineDescriptor   *pdesc;
   id< MTLRenderPipelineState >   pipeline;
   id< MTLBuffer >                vbuf;
   id< MTLCommandBuffer >         commandBuffer;
   id< MTLRenderCommandEncoder >  encoder;
   NSError                       *error;
   MTLRegion                      region;
   float                          verts[ 6];
   float                          color[ 4];
   int                            i;

   if( ! adapter || ! adapter->device || ! adapter->queue || ! rgba_out || ! positions)
      return( 1);
   if( ! width || ! height)
      return( 1);

   @autoreleasepool
   {
      error   = nil;
      library = [adapter->device newLibraryWithSource:source options:nil error:&error];
      if( ! library)
      {
         if( error)
            NSLog( @"Metal library compile failed: %@", error);
         return( 1);
      }

      vs = [library newFunctionWithName:@"vs_main"];
      fs = [library newFunctionWithName:@"fs_main"];
      if( ! vs || ! fs)
      {
         [fs release];
         [vs release];
         [library release];
         return( 1);
      }

      vdesc = [MTLVertexDescriptor vertexDescriptor];
      vdesc.attributes[ 0].format      = MTLVertexFormatFloat2;
      vdesc.attributes[ 0].offset      = 0;
      vdesc.attributes[ 0].bufferIndex = 0;
      vdesc.layouts[ 0].stride         = sizeof( float) * 2;
      vdesc.layouts[ 0].stepFunction   = MTLVertexStepFunctionPerVertex;
      vdesc.layouts[ 0].stepRate       = 1;

      pdesc = [[MTLRenderPipelineDescriptor alloc] init];
      [pdesc setVertexFunction:vs];
      [pdesc setFragmentFunction:fs];
      [pdesc setVertexDescriptor:vdesc];
      pdesc.colorAttachments[ 0].pixelFormat = MTLPixelFormatRGBA8Unorm;

      pipeline = [adapter->device newRenderPipelineStateWithDescriptor:pdesc error:&error];
      [pdesc release];
      [fs release];
      [vs release];
      [library release];
      if( ! pipeline)
      {
         if( error)
            NSLog( @"Metal pipeline failed: %@", error);
         return( 1);
      }

      for( i = 0; i < 6; i++)
         verts[ i] = positions[ i];
      color[ 0] = (float) r / 255.0f;
      color[ 1] = (float) g / 255.0f;
      color[ 2] = (float) b / 255.0f;
      color[ 3] = (float) a / 255.0f;

      vbuf = [adapter->device newBufferWithBytes:verts
                                           length:sizeof( verts)
                                          options:MTLResourceStorageModeShared];
      if( ! vbuf)
      {
         [pipeline release];
         return( 1);
      }

      desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                width:width
                                                               height:height
                                                            mipmapped:NO];
      [desc setUsage:MTLTextureUsageRenderTarget];
      [desc setStorageMode:MTLStorageModeShared];
      texture = [adapter->device newTextureWithDescriptor:desc];
      if( ! texture)
      {
         [vbuf release];
         [pipeline release];
         return( 1);
      }

      pass = [MTLRenderPassDescriptor renderPassDescriptor];
      pass.colorAttachments[ 0].texture     = texture;
      pass.colorAttachments[ 0].loadAction  = MTLLoadActionClear;
      pass.colorAttachments[ 0].storeAction = MTLStoreActionStore;
      pass.colorAttachments[ 0].clearColor  = MTLClearColorMake( 0.0, 0.0, 0.0, 1.0);

      commandBuffer = [adapter->queue commandBuffer];
      encoder = [commandBuffer renderCommandEncoderWithDescriptor:pass];
      [encoder setRenderPipelineState:pipeline];
      [encoder setViewport:(MTLViewport){ 0.0, 0.0, (double) width, (double) height, 0.0, 1.0 }];
      [encoder setVertexBuffer:vbuf offset:0 atIndex:0];
      [encoder setFragmentBytes:color length:sizeof( color) atIndex:0];
      [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
      [encoder endEncoding];
      [commandBuffer commit];
      [commandBuffer waitUntilCompleted];

      if( [commandBuffer status] != MTLCommandBufferStatusCompleted)
      {
         [texture release];
         [vbuf release];
         [pipeline release];
         return( 1);
      }

      region = MTLRegionMake2D( 0, 0, width, height);
      [texture getBytes:rgba_out
            bytesPerRow:width * 4
             fromRegion:region
            mipmapLevel:0];

      [texture release];
      [vbuf release];
      [pipeline release];
   }

   return( 0);
}


/* ========================================================================
 * Draw path
 * ====================================================================== */

/* Declaration-order index of the vertex attribute whose first register is `reg`,
 * among the VS attributes (the MSL emitter numbers [[attribute(n)]] in that same
 * declaration order). Matching is by register, not name: the attrib set does not
 * carry names. Returns -1 if not found. */
static int   attr_decl_order( struct sl_shader *vs, int reg)
{
   struct sl_variable   *v;
   int                    n = 0;

   if( ! vs)
      return( -1);
   v = vs->cu_.global_frame_.variables_;
   if( ! v)
      return( -1);
   do
   {
      struct sl_type   *t = v->type_;
      int               q = 0;
      while( t && t->kind_ == sltk_qualifier) { q |= t->qualifiers_; t = t->derived_type_; }
      if(( q & SL_TYPE_QUALIFIER_ATTRIBUTE) && v->name_ && v->reg_alloc_.kind_ != slrak_void)
      {
         int   owned = 0;
         int   nregs = 1;
         switch( v->reg_alloc_.kind_)
         {
         case slrak_vec2: nregs = 2; break;
         case slrak_vec3: nregs = 3; break;
         case slrak_vec4: nregs = 4; break;
         case slrak_mat2: nregs = 4; break;
         case slrak_mat3: nregs = 9; break;
         case slrak_mat4: nregs = 16; break;
         default: nregs = 1; break;
         }
         if( nregs > 16) nregs = 16;
         {
            int   i;
            for( i = 0; i < nregs; i++)
               if( v->reg_alloc_.v_.regs_[ i] == reg) { owned = 1; break; }
         }
         if( owned)
            return( n);
         n++;
      }
      v = v->chain_;
   } while( v != vs->cu_.global_frame_.variables_);
   return( -1);
}


static MTLBlendFactor   blend_factor_metal( int f)
{
   switch( f)
   {
   case BF_ZERO: return MTLBlendFactorZero;
   case BF_ONE: return MTLBlendFactorOne;
   case BF_SRC_COLOR: return MTLBlendFactorSourceColor;
   case BF_ONE_MINUS_SRC_COLOR: return MTLBlendFactorOneMinusSourceColor;
   case BF_DST_COLOR: return MTLBlendFactorDestinationColor;
   case BF_ONE_MINUS_DST_COLOR: return MTLBlendFactorOneMinusDestinationColor;
   case BF_SRC_ALPHA: return MTLBlendFactorSourceAlpha;
   case BF_ONE_MINUS_SRC_ALPHA: return MTLBlendFactorOneMinusSourceAlpha;
   case BF_DST_ALPHA: return MTLBlendFactorDestinationAlpha;
   case BF_ONE_MINUS_DST_ALPHA: return MTLBlendFactorOneMinusDestinationAlpha;
   case BF_CONSTANT_COLOR: return MTLBlendFactorBlendColor;
   case BF_ONE_MINUS_CONSTANT_COLOR: return MTLBlendFactorOneMinusBlendColor;
   case BF_CONSTANT_ALPHA: return MTLBlendFactorBlendAlpha;
   case BF_ONE_MINUS_CONSTANT_ALPHA: return MTLBlendFactorOneMinusBlendAlpha;
   case BF_SRC_ALPHA_SATURATE: return MTLBlendFactorSourceAlphaSaturated;
   default: return MTLBlendFactorOne;
   }
}


static MTLBlendOperation   blend_op_metal( int e)
{
   switch( e)
   {
   case BEQ_FUNC_SUBTRACT: return MTLBlendOperationSubtract;
   case BEQ_FUNC_REVERSE_SUBTRACT: return MTLBlendOperationReverseSubtract;
   default: return MTLBlendOperationAdd;
   }
}


/* Build (or find) the pipeline for this program/draw colour state. Returns NULL to
 * decline (software renders). */
static struct aex_metal_pipeline   *get_pipeline( struct aex_metal_adapter *adapter,
                                                  struct aex_draw_params *params,
                                                  int has_ds)
{
   struct sl_shader            *vs_sh = params->vertex_shader_;
   struct sl_shader            *fs_sh = params->fragment_shader_;
   struct primitive_assembly   *pa = params->pa_;
   struct aex_metal_pipeline   *p;
   char                        *vs_msl = NULL;
   char                        *fs_msl = NULL;
   id< MTLLibrary >             vs_lib = nil;
   id< MTLLibrary >             fs_lib = nil;
   id< MTLFunction >            vs_fn = nil;
   id< MTLFunction >            fs_fn = nil;
   MTLVertexDescriptor         *vdesc = nil;
   MTLRenderPipelineDescriptor *pdesc = nil;
   id< MTLRenderPipelineState > state = nil;
   NSError                     *error = nil;
   int                          mask = 0;
   int                          ok = 0;

   mask = (params->enable_red_ ? 1 : 0) | (params->enable_green_ ? 2 : 0) |
          (params->enable_blue_ ? 4 : 0) | (params->enable_alpha_ ? 8 : 0);

   for( p = adapter->pipelines_; p; p = p->next_)
   {
      /* A remembered failure: decline without recompiling every draw. */
      if( p->failed_ && p->vs_sh_ == vs_sh && p->fs_sh_ == fs_sh)
         return( NULL);
      if( p->vs_sh_ == vs_sh && p->fs_sh_ == fs_sh &&
          p->rgb_eq_ == params->rgb_eq_ && p->alpha_eq_ == params->alpha_eq_ &&
          p->src_rgb_ == params->src_rgb_fn_ && p->src_alpha_ == params->src_alpha_fn_ &&
          p->dst_rgb_ == params->dst_rgb_fn_ && p->dst_alpha_ == params->dst_alpha_fn_ &&
          p->mask_ == mask && p->has_ds_ == has_ds)
         return( p);
   }

   if( aex_msl_translate_program_shader( vs_sh, 1, params->uniforms_, &vs_msl))
   {
      if( getenv( "AEX_METAL_DEBUG")) fprintf( stderr, "metal: MSL vertex translate failed\n");
      goto done;
   }
   if( aex_msl_translate_program_shader( fs_sh, 0, params->uniforms_, &fs_msl))
   {
      if( getenv( "AEX_METAL_DEBUG")) fprintf( stderr, "metal: MSL fragment translate failed\n");
      goto done;
   }

   @autoreleasepool
   {
      error  = nil;
      if( getenv( "AEX_METAL_DUMP"))
      {
         FILE *f = fopen( "/tmp/aex-vs.msl", "w");
         if( f) { fwrite( vs_msl, 1, strlen( vs_msl), f); fclose( f); }
         f = fopen( "/tmp/aex-fs.msl", "w");
         if( f) { fwrite( fs_msl, 1, strlen( fs_msl), f); fclose( f); }
      }
      vs_lib = [adapter->device newLibraryWithSource:[NSString stringWithUTF8String:vs_msl]
                                             options:nil
                                               error:&error];
      if( ! vs_lib)
      {
         NSLog( @"Metal vertex MSL compile failed: %@", error);
         if( getenv( "AEX_METAL_DUMP"))
         {
            FILE *f = fopen( "/tmp/aex-vs-fail.msl", "w");
            if( f) { fwrite( vs_msl, 1, strlen( vs_msl), f); fclose( f); }
         }
         goto done_pool;
      }
      fs_lib = [adapter->device newLibraryWithSource:[NSString stringWithUTF8String:fs_msl]
                                             options:nil
                                               error:&error];
      if( ! fs_lib)
      {
         NSLog( @"Metal fragment MSL compile failed: %@", error);
         if( getenv( "AEX_METAL_DUMP"))
         {
            FILE *f = fopen( "/tmp/aex-fs-fail.msl", "w");
            if( f) { fwrite( fs_msl, 1, strlen( fs_msl), f); fclose( f); }
         }
         goto done_pool;
      }

      vs_fn = [vs_lib newFunctionWithName:@"aex_vertex_main"];
      fs_fn = [fs_lib newFunctionWithName:@"aex_fragment_main"];
      if( ! vs_fn || ! fs_fn)
         goto done_pool;

      vdesc = [MTLVertexDescriptor vertexDescriptor];
      {
         size_t   num_cols = pa->num_cols_;
         size_t   u = 0;
         while( u < num_cols)
         {
            struct primitive_assembly_column_descriptor   *cd = pa->column_descriptors_ + u;
            int                                            attr_index = cd->attrib_index_;
            size_t                                         run = 1;
            int                                            order;
            while( u + run < num_cols &&
                   pa->column_descriptors_[ u + run].attrib_index_ == attr_index)
               run++;
            order = attr_decl_order( vs_sh, cd->register_);
            if( order < 0)
               order = 0;
            if( order < 31 && order >= 0)
            {
               vdesc.attributes[ order].format =
                  (run == 1) ? MTLVertexFormatFloat  :
                  (run == 2) ? MTLVertexFormatFloat2 :
                  (run == 3) ? MTLVertexFormatFloat3 : MTLVertexFormatFloat4;
               vdesc.attributes[ order].offset      = u * sizeof( float);
               vdesc.attributes[ order].bufferIndex = AEX_METAL_VERTEX_BUFFER_INDEX;
            }
            u += run;
         }
         vdesc.layouts[ AEX_METAL_VERTEX_BUFFER_INDEX].stride       = num_cols * sizeof( float);
         vdesc.layouts[ AEX_METAL_VERTEX_BUFFER_INDEX].stepFunction = MTLVertexStepFunctionPerVertex;
         vdesc.layouts[ AEX_METAL_VERTEX_BUFFER_INDEX].stepRate     = 1;
      }

      pdesc = [[MTLRenderPipelineDescriptor alloc] init];
      [pdesc setVertexFunction:vs_fn];
      [pdesc setFragmentFunction:fs_fn];
      [pdesc setVertexDescriptor:vdesc];
      pdesc.colorAttachments[ 0].pixelFormat = MTLPixelFormatRGBA8Unorm;
      pdesc.colorAttachments[ 0].writeMask = (MTLColorWriteMask) mask;
      /* The pipeline's depth/stencil attachment formats must match the render
       * pass, so a depth/stencil pass needs its own pipeline variant. */
      pdesc.depthAttachmentPixelFormat   = has_ds ? MTLPixelFormatDepth32Float_Stencil8
                                                  : MTLPixelFormatInvalid;
      pdesc.stencilAttachmentPixelFormat = has_ds ? MTLPixelFormatDepth32Float_Stencil8
                                                  : MTLPixelFormatInvalid;
      {
         MTLRenderPipelineColorAttachmentDescriptor   *ca = pdesc.colorAttachments[ 0];
         ca.blendingEnabled = YES;
         ca.rgbBlendOperation = blend_op_metal( params->rgb_eq_);
         ca.alphaBlendOperation = blend_op_metal( params->alpha_eq_);
         ca.sourceRGBBlendFactor = blend_factor_metal( params->src_rgb_fn_);
         ca.sourceAlphaBlendFactor = blend_factor_metal( params->src_alpha_fn_);
         ca.destinationRGBBlendFactor = blend_factor_metal( params->dst_rgb_fn_);
         ca.destinationAlphaBlendFactor = blend_factor_metal( params->dst_alpha_fn_);
      }

      error = nil;
      state = [adapter->device newRenderPipelineStateWithDescriptor:pdesc error:&error];
      if( ! state)
      {
         NSLog( @"Metal render pipeline failed: %@", error);
         goto done_pool;
      }

      p = (struct aex_metal_pipeline *) calloc( 1, sizeof( *p));
      if( ! p)
         goto done_pool;
      p->vs_sh_ = vs_sh;
      p->fs_sh_ = fs_sh;
      p->state = [state retain];
      p->rgb_eq_ = params->rgb_eq_;
      p->alpha_eq_ = params->alpha_eq_;
      p->src_rgb_ = params->src_rgb_fn_;
      p->src_alpha_ = params->src_alpha_fn_;
      p->dst_rgb_ = params->dst_rgb_fn_;
      p->dst_alpha_ = params->dst_alpha_fn_;
      p->mask_ = mask;
      p->has_ds_ = has_ds;
      p->next_ = adapter->pipelines_;
      adapter->pipelines_ = p;
      ok = 1;

done_pool:
      [state release];
      [pdesc release];
      [fs_fn release];
      [vs_fn release];
      [fs_lib release];
      [vs_lib release];
   }

done:
   free( vs_msl);
   free( fs_msl);
   if( ! ok)
   {
      /* Remember the failure so the next draw for this program declines at once
       * instead of paying the MSL compile cost again. */
      p = (struct aex_metal_pipeline *) calloc( 1, sizeof( *p));
      if( p)
      {
         p->vs_sh_ = vs_sh;
         p->fs_sh_ = fs_sh;
         p->failed_ = 1;
         p->next_ = adapter->pipelines_;
         adapter->pipelines_ = p;
      }
      return( NULL);
   }
   return( p);
}


static int   mode_to_primitive( primitive_assembly_mode_t mode, MTLPrimitiveType *pprim)
{
   switch( mode)
   {
   case PAM_POINTS: *pprim = MTLPrimitiveTypePoint; return( 1);
   case PAM_LINES: *pprim = MTLPrimitiveTypeLine; return( 1);
   case PAM_LINE_STRIP: *pprim = MTLPrimitiveTypeLineStrip; return( 1);
   case PAM_TRIANGLES: *pprim = MTLPrimitiveTypeTriangle; return( 1);
   case PAM_TRIANGLE_STRIP: *pprim = MTLPrimitiveTypeTriangleStrip; return( 1);
   case PAM_LINE_LOOP: /* no Metal equivalent */
   case PAM_TRIANGLE_FAN: /* no Metal equivalent */
   default: return( 0);
   }
}


/* Ensure the persistent colour and depth-stencil targets match the requested
 * size, recreating them only when the size changes. */
static int   ensure_target( struct aex_metal_adapter *adapter,
                            unsigned int width,
                            unsigned int height)
{
   MTLTextureDescriptor   *desc;
   id< MTLTexture >        texture;

   if( adapter->target_ && adapter->target_width_ == width && adapter->target_height_ == height)
      return( 0);

   [adapter->target_ release];
   adapter->target_ = nil;
   [adapter->ds_ release];
   adapter->ds_ = nil;
   adapter->ds_valid_ = 0;
   adapter->ds_clear_pending_ = 0;

   desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                             width:width
                                                            height:height
                                                         mipmapped:NO];
   [desc setUsage:MTLTextureUsageRenderTarget];
   [desc setStorageMode:MTLStorageModeShared];

   texture = [adapter->device newTextureWithDescriptor:desc];
   if( ! texture)
      return( -1);

   adapter->target_ = texture;
   adapter->target_width_ = width;
   adapter->target_height_ = height;
   adapter->target_valid_ = 0;
   adapter->dirty_ = 0;
   return( 0);
}


/* Ensure the persistent depth-stencil texture matches the size. Depth/stencil
 * textures cannot be allocated with shared storage (the device rejects it), so
 * this is private storage; it is seeded from and read back to the CPU with blit
 * encoders (see seed_ds / readback_ds). Returns 0 on success. */
static int   ensure_ds( struct aex_metal_adapter *adapter,
                        unsigned int width,
                        unsigned int height)
{
   MTLTextureDescriptor   *desc;
   id< MTLTexture >        texture;

   if( adapter->ds_ && adapter->ds_width_ == width && adapter->ds_height_ == height)
      return( 0);

   [adapter->ds_ release];
   adapter->ds_ = nil;
   adapter->ds_valid_ = 0;
   adapter->ds_clear_pending_ = 0;

   desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float_Stencil8
                                                             width:width
                                                            height:height
                                                         mipmapped:NO];
   [desc setUsage:MTLTextureUsageRenderTarget];
   [desc setStorageMode:MTLStorageModePrivate];

   texture = [adapter->device newTextureWithDescriptor:desc];
   if( ! texture)
      return( -1);

   adapter->ds_ = texture;
   adapter->ds_width_ = width;
   adapter->ds_height_ = height;
   return( 0);
}


/* 256-byte row alignment for texture<->buffer blits. */
static size_t   aex_align256( size_t n)
{
   return((n + 255u) & ~(size_t) 255u);
}


/* Grow a persistent shared staging buffer (depth or stencil) and return it, or
 * nil on failure. The buffer's contents are reinterpreted by the caller. */
static id< MTLBuffer >   ensure_stage( struct aex_metal_adapter *adapter,
                                       id< MTLBuffer > *slot,
                                       size_t *capacity,
                                       size_t need)
{
   id< MTLBuffer >   buf;

   if( *slot && *capacity >= need)
      return( *slot);

   buf = [adapter->device newBufferWithLength:need options:MTLResourceStorageModeShared];
   if( ! buf)
      return( nil);
   [*slot release];
   *slot = buf;
   *capacity = need;
   return( buf);
}


/* Seed the private depth-stencil texture from the CPU zbuf/stencil_buf with two
 * blits (depth and stencil are dense: 32-bit float and 8-bit respectively). The
 * zbuf holds depth as an integer in [0, max_z_]; Metal wants [0,1]. With no
 * depth or stencil attachment, depth starts at 1.0 and stencil at 0. Returns 0
 * on success. */
static int   seed_ds( struct aex_metal_adapter *adapter,
                      id< MTLCommandBuffer > commandBuffer,
                      struct aex_draw_params *params,
                      unsigned int width,
                      unsigned int height)
{
   size_t                        drow = aex_align256((size_t) width * 4);
   size_t                        srow = aex_align256((size_t) width * 1);
   id< MTLBuffer >               dbuf;
   id< MTLBuffer >               sbuf;
   id< MTLBlitCommandEncoder >   blit;
   float                         max_z = (float)( params->max_z_ ? params->max_z_ : 0xFFFFFFFFu);
   unsigned char                *ddata;
   unsigned char                *sdata;
   unsigned int                  y, x;

   dbuf = ensure_stage( adapter, &adapter->ds_depth_stage_,
                        &adapter->ds_depth_stage_capacity_, drow * height);
   sbuf = ensure_stage( adapter, &adapter->ds_stencil_stage_,
                        &adapter->ds_stencil_stage_capacity_, srow * height);
   if( ! dbuf || ! sbuf)
      return( -1);

   ddata = (unsigned char *) [dbuf contents];
   sdata = (unsigned char *) [sbuf contents];
   for( y = 0; y < height; y++)
   {
      uint32_t             *drow_out = (uint32_t *) (ddata + (size_t) y * drow);
      unsigned char        *srow_out = sdata + (size_t) y * srow;
      const unsigned char  *zrow = params->zbuf_
                                   ? params->zbuf_ + (size_t) y * params->zbuf_stride_ : NULL;
      const unsigned char  *strow = params->stencil_buf_
                                    ? params->stencil_buf_ + (size_t) y * params->stencil_stride_ : NULL;

      for( x = 0; x < width; x++)
      {
         union { float f; uint32_t u; } depth;

         depth.f = 1.0f;
         if( zrow && params->zbuf_step_)
         {
            const unsigned char   *zp = zrow + (size_t) x * params->zbuf_step_;
            uint32_t               zv = (params->zbuf_step_ == 2) ? *(const uint16_t *) zp
                                                                  : *(const uint32_t *) zp;
            depth.f = (float) zv / max_z;
         }
         drow_out[ x] = depth.u;
         srow_out[ x] = (strow && params->stencil_step_)
                        ? strow[(size_t) x * params->stencil_step_] : 0;
      }
   }

   blit = [commandBuffer blitCommandEncoder];
   if( ! blit)
      return( -1);
   [blit copyFromBuffer:dbuf sourceOffset:0 sourceBytesPerRow:drow sourceBytesPerImage:drow * height
             sourceSize:MTLSizeMake( width, height, 1)
              toTexture:adapter->ds_ destinationSlice:0 destinationLevel:0
        destinationOrigin:MTLOriginMake( 0, 0, 0)
                options:MTLBlitOptionDepthFromDepthStencil];
   [blit copyFromBuffer:sbuf sourceOffset:0 sourceBytesPerRow:srow sourceBytesPerImage:srow * height
             sourceSize:MTLSizeMake( width, height, 1)
              toTexture:adapter->ds_ destinationSlice:0 destinationLevel:0
        destinationOrigin:MTLOriginMake( 0, 0, 0)
                options:MTLBlitOptionStencilFromDepthStencil];
   [blit endEncoding];
   return( 0);
}


/* Enqueue the private depth-stencil readback blits into an existing command
 * buffer (the frame's, so the readback shares the frame's single commit+wait).
 * The staging buffers are filled once that command buffer completes; call
 * readback_ds_collect() then to turn them into the CPU zbuf/stencil. No-op when
 * no depth-stencil readback is wanted. Returns 0 on success (or nothing to do),
 * -1 on failure. */
static int   readback_ds_encode( struct aex_metal_adapter *adapter,
                                 id< MTLCommandBuffer > commandBuffer)
{
   size_t                        drow = aex_align256((size_t) adapter->rb_width_ * 4);
   size_t                        srow = aex_align256((size_t) adapter->rb_width_ * 1);
   id< MTLBlitCommandEncoder >   blit;

   if( ! adapter->ds_ || ! (adapter->rb_zbuf_ || adapter->rb_stencil_))
      return( 0);

   if( ! ensure_stage( adapter, &adapter->ds_depth_stage_,
                       &adapter->ds_depth_stage_capacity_, drow * adapter->rb_height_))
      return( -1);
   if( ! ensure_stage( adapter, &adapter->ds_stencil_stage_,
                       &adapter->ds_stencil_stage_capacity_, srow * adapter->rb_height_))
      return( -1);

   blit = [commandBuffer blitCommandEncoder];
   if( ! blit)
      return( -1);
   [blit copyFromTexture:adapter->ds_ sourceSlice:0 sourceLevel:0
           sourceOrigin:MTLOriginMake( 0, 0, 0)
             sourceSize:MTLSizeMake( adapter->rb_width_, adapter->rb_height_, 1)
               toBuffer:adapter->ds_depth_stage_ destinationOffset:0
   destinationBytesPerRow:drow destinationBytesPerImage:drow * adapter->rb_height_
                options:MTLBlitOptionDepthFromDepthStencil];
   [blit copyFromTexture:adapter->ds_ sourceSlice:0 sourceLevel:0
           sourceOrigin:MTLOriginMake( 0, 0, 0)
             sourceSize:MTLSizeMake( adapter->rb_width_, adapter->rb_height_, 1)
               toBuffer:adapter->ds_stencil_stage_ destinationOffset:0
   destinationBytesPerRow:srow destinationBytesPerImage:srow * adapter->rb_height_
                options:MTLBlitOptionStencilFromDepthStencil];
   [blit endEncoding];
   return( 0);
}


/* Convert the staged depth-stencil (filled by readback_ds_encode once its
 * command buffer has completed) into the CPU zbuf/stencil buffers. */
static void   readback_ds_collect( struct aex_metal_adapter *adapter)
{
   size_t                        drow = aex_align256((size_t) adapter->rb_width_ * 4);
   size_t                        srow = aex_align256((size_t) adapter->rb_width_ * 1);
   float                         max_z = (float)( adapter->rb_max_z_ ? adapter->rb_max_z_ : 0xFFFFFFFFu);
   unsigned char                *ddata;
   unsigned char                *sdata;
   unsigned int                  y, x;

   if( ! adapter->ds_ || ! (adapter->rb_zbuf_ || adapter->rb_stencil_))
      return;
   if( ! adapter->ds_depth_stage_ || ! adapter->ds_stencil_stage_)
      return;

   ddata = (unsigned char *) [adapter->ds_depth_stage_ contents];
   sdata = (unsigned char *) [adapter->ds_stencil_stage_ contents];
   for( y = 0; y < adapter->rb_height_; y++)
   {
      const uint32_t       *drow_in = (const uint32_t *) (ddata + (size_t) y * drow);
      const unsigned char  *srow_in = sdata + (size_t) y * srow;
      unsigned char        *zrow = adapter->rb_zbuf_
                                   ? adapter->rb_zbuf_ + (size_t) y * adapter->rb_zbuf_stride_ : NULL;
      unsigned char        *strow = adapter->rb_stencil_
                                    ? adapter->rb_stencil_ + (size_t) y * adapter->rb_stencil_stride_ : NULL;

      for( x = 0; x < adapter->rb_width_; x++)
      {
         if( zrow && adapter->rb_zbuf_step_)
         {
            union { uint32_t u; float f; } depth;
            uint32_t         zv;
            unsigned char   *zp = zrow + (size_t) x * adapter->rb_zbuf_step_;

            depth.u = drow_in[ x];
            if( depth.f < 0.0f) depth.f = 0.0f;
            if( depth.f > 1.0f) depth.f = 1.0f;
            zv = (uint32_t)( depth.f * max_z + 0.5f);
            if( adapter->rb_zbuf_step_ == 2) *(uint16_t *) zp = (uint16_t) zv;
            else *(uint32_t *) zp = zv;
         }
         if( strow && adapter->rb_stencil_step_)
            strow[(size_t) x * adapter->rb_stencil_step_] = srow_in[ x];
      }
   }
}


static MTLCompareFunction   compare_func_metal( int f)
{
   switch( f)
   {
   case PAZF_NEVER: return MTLCompareFunctionNever;
   case PAZF_LESS: return MTLCompareFunctionLess;
   case PAZF_EQUAL: return MTLCompareFunctionEqual;
   case PAZF_LEQUAL: return MTLCompareFunctionLessEqual;
   case PAZF_GREATER: return MTLCompareFunctionGreater;
   case PAZF_NOTEQUAL: return MTLCompareFunctionNotEqual;
   case PAZF_GEQUAL: return MTLCompareFunctionGreaterEqual;
   case PAZF_ALWAYS: return MTLCompareFunctionAlways;
   default: return MTLCompareFunctionAlways;
   }
}


static MTLStencilOperation   stencil_op_metal( int o)
{
   switch( o)
   {
   case PASO_ZERO: return MTLStencilOperationZero;
   case PASO_REPLACE: return MTLStencilOperationReplace;
   case PASO_INCR: return MTLStencilOperationIncrementClamp;
   case PASO_DECR: return MTLStencilOperationDecrementClamp;
   case PASO_INCR_WRAP: return MTLStencilOperationIncrementWrap;
   case PASO_DECR_WRAP: return MTLStencilOperationDecrementWrap;
   case PASO_INVERT: return MTLStencilOperationInvert;
   case PASO_KEEP: default: return MTLStencilOperationKeep;
   }
}


/* Stencil compare functions. The PASF_* enum has different numeric values than
 * the depth PAZF_* enum (PASF_EQUAL is 0, PAZF_EQUAL is 2), so it needs its own
 * mapping. */
static MTLCompareFunction   stencil_func_metal( int f)
{
   switch( f)
   {
   case PASF_NEVER: return MTLCompareFunctionNever;
   case PASF_LESS: return MTLCompareFunctionLess;
   case PASF_EQUAL: return MTLCompareFunctionEqual;
   case PASF_LEQUAL: return MTLCompareFunctionLessEqual;
   case PASF_GREATER: return MTLCompareFunctionGreater;
   case PASF_NOTEQUAL: return MTLCompareFunctionNotEqual;
   case PASF_GEQUAL: return MTLCompareFunctionGreaterEqual;
   case PASF_ALWAYS: default: return MTLCompareFunctionAlways;
   }
}


/* Find or build the depth-stencil state for this draw's depth/stencil params. */
static id< MTLDepthStencilState >   get_ds_state( struct aex_metal_adapter *adapter,
                                                  struct aex_draw_params *p)
{
   struct aex_metal_ds_state   *e;
   MTLDepthStencilDescriptor   *dd;
   MTLStencilDescriptor        *fs, *bs;
   id< MTLDepthStencilState >   state;

   for( e = adapter->ds_states_; e; e = e->next_)
   {
      if( e->enable_depth_ == p->enable_zbuf_test_ &&
          e->depth_func_ == (int) p->zbuf_func_ &&
          e->depth_write_ == p->enable_zbuf_write_ &&
          e->enable_stencil_ == p->enable_stencil_test_ &&
          e->cw_func_ == (int) p->stencil_cw_func_ && e->cw_sfail_ == (int) p->stencil_cw_sfail_ &&
          e->cw_zfail_ == (int) p->stencil_cw_zfail_ && e->cw_zpass_ == (int) p->stencil_cw_zpass_ &&
          e->ccw_func_ == (int) p->stencil_ccw_func_ && e->ccw_sfail_ == (int) p->stencil_ccw_sfail_ &&
          e->ccw_zfail_ == (int) p->stencil_ccw_zfail_ && e->ccw_zpass_ == (int) p->stencil_ccw_zpass_)
         return( e->state);
   }

   @autoreleasepool
   {
      dd = [[MTLDepthStencilDescriptor alloc] init];
      /* GL only updates depth when GL_DEPTH_TEST is enabled and the depth mask is
       * true; an attached depth texture must not be written otherwise. The depth
       * compare is irrelevant when the test is disabled (always passes). */
      dd.depthCompareFunction = p->enable_zbuf_test_ ? compare_func_metal( (int) p->zbuf_func_)
                                                     : MTLCompareFunctionAlways;
      dd.depthWriteEnabled = (p->enable_zbuf_test_ && p->enable_zbuf_write_) ? YES : NO;
      fs = [[MTLStencilDescriptor alloc] init];
      bs = [[MTLStencilDescriptor alloc] init];
      fs.stencilCompareFunction = stencil_func_metal( (int) p->stencil_cw_func_);
      fs.stencilFailureOperation = stencil_op_metal( (int) p->stencil_cw_sfail_);
      fs.depthFailureOperation = stencil_op_metal( (int) p->stencil_cw_zfail_);
      fs.depthStencilPassOperation = stencil_op_metal( (int) p->stencil_cw_zpass_);
      fs.readMask = (uint32_t) p->stencil_cw_func_mask_;
      fs.writeMask = (uint32_t) p->stencil_cw_mask_;
      bs.stencilCompareFunction = stencil_func_metal( (int) p->stencil_ccw_func_);
      bs.stencilFailureOperation = stencil_op_metal( (int) p->stencil_ccw_sfail_);
      bs.depthFailureOperation = stencil_op_metal( (int) p->stencil_ccw_zfail_);
      bs.depthStencilPassOperation = stencil_op_metal( (int) p->stencil_ccw_zpass_);
      bs.readMask = (uint32_t) p->stencil_ccw_func_mask_;
      bs.writeMask = (uint32_t) p->stencil_ccw_mask_;
      dd.frontFaceStencil = fs;
      dd.backFaceStencil = bs;
      state = [adapter->device newDepthStencilStateWithDescriptor:dd];
      [bs release];
      [fs release];
      [dd release];
      if( ! state)
         return( nil);

      e = (struct aex_metal_ds_state *) calloc( 1, sizeof( *e));
      if( ! e)
      {
         [state release];
         return( nil);
      }
      e->enable_depth_ = p->enable_zbuf_test_;
      e->depth_func_ = (int) p->zbuf_func_;
      e->depth_write_ = p->enable_zbuf_write_;
      e->enable_stencil_ = p->enable_stencil_test_;
      e->cw_func_ = (int) p->stencil_cw_func_;
      e->cw_sfail_ = (int) p->stencil_cw_sfail_;
      e->cw_zfail_ = (int) p->stencil_cw_zfail_;
      e->cw_zpass_ = (int) p->stencil_cw_zpass_;
      e->ccw_func_ = (int) p->stencil_ccw_func_;
      e->ccw_sfail_ = (int) p->stencil_ccw_sfail_;
      e->ccw_zfail_ = (int) p->stencil_ccw_zfail_;
      e->ccw_zpass_ = (int) p->stencil_ccw_zpass_;
      e->state = state;
      e->next_ = adapter->ds_states_;
      adapter->ds_states_ = e;
   }
   return( state);
}


/* Upload mipmap level 0 of a sampler_2d into a Metal texture (RGBA8) and build a
 * matching sampler state. GL texture space has its origin bottom-left, Metal's
 * top-left, so rows are flipped vertically on upload. Returns 0 and fills the
 * out-params (caller releases) or -1 on failure/incomplete. */
static int   upload_sampler_2d( struct aex_metal_adapter *adapter,
                                struct sampler_2d *s2d,
                                id< MTLTexture > *ptex,
                                id< MTLSamplerState > *psamp)
{
   struct sampler_2d_map      *m;
   MTLTextureDescriptor       *td;
   id< MTLTexture >            tex = nil;
   MTLSamplerDescriptor       *sd = nil;
   id< MTLSamplerState >       samp = nil;
   unsigned char              *rgba = NULL;
   MTLRegion                   region;
   int                         src_bpp;
   int                         x, y;

   *ptex = nil;
   *psamp = nil;
   if( ! s2d || ! s2d->num_maps_ || ! s2d->mipmaps_ || ! s2d->mipmaps_[ 0].bitmap_)
      return( -1);
   m = &s2d->mipmaps_[ 0];
   if( m->width_ <= 0 || m->height_ <= 0)
      return( -1);

   switch( m->components_)
   {
   case s2d_rgba: src_bpp = 4; break;
   case s2d_rgb: src_bpp = 3; break;
   case s2d_luminance_alpha: src_bpp = 2; break;
   case s2d_luminance: src_bpp = 1; break;
   case s2d_alpha: src_bpp = 1; break;
   default: return( -1);
   }

   @autoreleasepool
   {
      rgba = (unsigned char *) malloc((size_t) m->width_ * m->height_ * 4);
      if( ! rgba)
         return( -1);
      for( y = 0; y < m->height_; y++)
      {
         const unsigned char   *src = (const unsigned char *) m->bitmap_ +
                                      (size_t)( m->height_ - 1 - y) * m->num_bytes_per_bitmap_row_;
         unsigned char         *dst = rgba + (size_t) y * m->width_ * 4;
         for( x = 0; x < m->width_; x++)
         {
            const unsigned char   *s = src + (size_t) x * src_bpp;
            unsigned char         *o = dst + (size_t) x * 4;
            switch( m->read_components_)
            {
            case s2d_rgba: o[0] = s[0]; o[1] = s[1]; o[2] = s[2]; o[3] = s[3]; break;
            case s2d_rgb: o[0] = s[0]; o[1] = s[1]; o[2] = s[2]; o[3] = 255; break;
            case s2d_luminance_alpha: o[0] = s[0]; o[1] = s[0]; o[2] = s[0]; o[3] = s[1]; break;
            case s2d_luminance: o[0] = s[0]; o[1] = s[0]; o[2] = s[0]; o[3] = 255; break;
            case s2d_alpha: o[0] = 0; o[1] = 0; o[2] = 0; o[3] = s[0]; break;
            default: o[0] = 0; o[1] = 0; o[2] = 0; o[3] = 255; break;
            }
         }
      }

      td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                              width:(NSUInteger) m->width_
                                                             height:(NSUInteger) m->height_
                                                          mipmapped:NO];
      [td setUsage:MTLTextureUsageShaderRead];
      [td setStorageMode:MTLStorageModeShared];
      tex = [adapter->device newTextureWithDescriptor:td];
      if( ! tex)
      {
         free( rgba);
         return( -1);
      }
      region = MTLRegionMake2D( 0, 0, (NSUInteger) m->width_, (NSUInteger) m->height_);
      [tex replaceRegion:region mipmapLevel:0 withBytes:rgba bytesPerRow:(NSUInteger) m->width_ * 4];
      free( rgba);

      sd = [[MTLSamplerDescriptor alloc] init];
      sd.minFilter = (s2d->min_filter_ == s2d_linear) ? MTLSamplerMinMagFilterLinear
                                                      : MTLSamplerMinMagFilterNearest;
      sd.magFilter = (s2d->mag_filter_ == s2d_linear) ? MTLSamplerMinMagFilterLinear
                                                      : MTLSamplerMinMagFilterNearest;
      switch( s2d->wrap_s_)
      {
      case s2d_repeat: sd.sAddressMode = MTLSamplerAddressModeRepeat; break;
      case s2d_mirrored_repeat: sd.sAddressMode = MTLSamplerAddressModeMirrorRepeat; break;
      default: sd.sAddressMode = MTLSamplerAddressModeClampToEdge; break;
      }
      switch( s2d->wrap_t_)
      {
      case s2d_repeat: sd.tAddressMode = MTLSamplerAddressModeRepeat; break;
      case s2d_mirrored_repeat: sd.tAddressMode = MTLSamplerAddressModeMirrorRepeat; break;
      default: sd.tAddressMode = MTLSamplerAddressModeClampToEdge; break;
      }
      samp = [adapter->device newSamplerStateWithDescriptor:sd];
      [sd release];
      if( ! samp)
      {
         [tex release];
         return( -1);
      }
   }

   *ptex = tex;
   *psamp = samp;
   return( 0);
}


/* Return the cached Metal texture + sampler state for a sampler_2d, uploading it
 * only when its identity, size, content revision or filter/wrap changed. The
 * returned objects are owned by the cache. Returns 0 on success. */
static int   get_sampler_2d( struct aex_metal_adapter *adapter,
                             struct sampler_2d *s2d,
                             id< MTLTexture > *ptex,
                             id< MTLSamplerState > *psamp)
{
   struct aex_metal_sampler   *e;
   id< MTLTexture >            tex = nil;
   id< MTLSamplerState >       samp = nil;
   const void                 *bitmap0;
   int                         w, h, nm;
   int                         new_entry = 0;
   uint32_t                    rev;

   *ptex = nil;
   *psamp = nil;
   if( ! s2d || ! s2d->num_maps_ || ! s2d->mipmaps_ || ! s2d->mipmaps_[ 0].bitmap_)
      return( -1);

   bitmap0 = s2d->mipmaps_[ 0].bitmap_;
   w = s2d->mipmaps_[ 0].width_;
   h = s2d->mipmaps_[ 0].height_;
   nm = s2d->num_maps_;
   rev = s2d->content_revision_;

   for( e = adapter->samplers_; e; e = e->next_)
   {
      if( e->s2d_ == s2d && e->bitmap0_ == bitmap0 && e->width_ == w &&
          e->height_ == h && e->num_maps_ == nm && e->content_revision_ == rev &&
          e->min_filter_ == (int) s2d->min_filter_ && e->mag_filter_ == (int) s2d->mag_filter_ &&
          e->wrap_s_ == (int) s2d->wrap_s_ && e->wrap_t_ == (int) s2d->wrap_t_)
      {
         *ptex = e->tex_;
         *psamp = e->samp_;
         return( 0);
      }
   }

   /* Reuse this sampler's entry (unchanged fields are refreshed below), or make
    * a new one. It is only linked in once the upload succeeds. */
   for( e = adapter->samplers_; e; e = e->next_)
      if( e->s2d_ == s2d)
         break;
   if( ! e)
   {
      e = (struct aex_metal_sampler *) calloc( 1, sizeof( *e));
      if( ! e)
         return( -1);
      e->s2d_ = s2d;
      new_entry = 1;
   }

   if( upload_sampler_2d( adapter, s2d, &tex, &samp))
   {
      if( new_entry)
         free( e);
      return( -1);
   }

   [e->tex_ release];
   [e->samp_ release];
   e->tex_ = tex;
   e->samp_ = samp;
   e->bitmap0_ = bitmap0;
   e->width_ = w;
   e->height_ = h;
   e->num_maps_ = nm;
   e->content_revision_ = rev;
   e->min_filter_ = (int) s2d->min_filter_;
   e->mag_filter_ = (int) s2d->mag_filter_;
   e->wrap_s_ = (int) s2d->wrap_s_;
   e->wrap_t_ = (int) s2d->wrap_t_;
   if( new_entry)
   {
      e->next_ = adapter->samplers_;
      adapter->samplers_ = e;
   }

   *ptex = tex;
   *psamp = samp;
   return( 0);
}


int   aex_metal_adapter_draw( struct aex_metal_adapter *adapter,
                              struct aex_draw_params *params)
{
   struct primitive_assembly   *pa;
   struct attrib_set           *as;
   struct aex_metal_pipeline   *pipe;
   MTLPrimitiveType             prim;
   unsigned char               *cb_data = NULL;
   size_t                       cb_bytes = 0;
   float                       *verts = NULL;
   const uint32_t              *indices32 = NULL;
   uint32_t                    *own_indices = NULL;
   size_t                       num_vertices;
   size_t                       draw_count;
   size_t                      *seq = NULL;
   size_t                       num_cols;
   size_t                       stride;
   size_t                       u;
   unsigned int                 width, height;
   int                          rc = 0;
   id< MTLRenderCommandEncoder > encoder = nil;
   id< MTLBuffer >              vbuf = nil;
   id< MTLBuffer >              cbuf = nil;
   size_t                       v_off = 0;
   size_t                       c_off = 0;
   id< MTLTexture >             textures[ 16];
   id< MTLSamplerState >        samplers[ 16];
   int                          num_samplers = 0;
   int                          use_ds = 0;

   if( ! adapter || ! params)
      return( 0);

   if( getenv( "AEX_METAL_DEBUG"))
      fprintf( stderr, "metal: adapter_draw entry mode=%d\n", (int) params->mode_);

   memset( textures, 0, sizeof( textures));
   memset( samplers, 0, sizeof( samplers));

   pa = params->pa_;
   as = params->as_;
   if( ! params->vertex_shader_ || ! params->fragment_shader_ || ! pa || ! as)
   {
      if( getenv( "AEX_METAL_DEBUG")) fprintf( stderr, "metal: decline (no shaders/pa/as)\n");
      return( 0);
   }
   if( ! params->rgba_)
   {
      if( getenv( "AEX_METAL_DEBUG")) fprintf( stderr, "metal: decline (no rgba)\n");
      return( 0);
   }
   /* A depth and/or stencil pass needs the private depth-stencil attachment. */
   use_ds = (params->enable_zbuf_test_ || params->enable_stencil_test_) ? 1 : 0;

   num_cols = pa->num_cols_;
   num_vertices = params->num_elements_;
   if( ! num_cols || ! num_vertices)
   {
      if( getenv( "AEX_METAL_DEBUG")) fprintf( stderr, "metal: decline (cols=%zu verts=%zu)\n", num_cols, num_vertices);
      return( 0);
   }

   /* Metal has no triangle fan or line loop. Expand them on the CPU into a
    * triangle list / line strip. `seq` maps each output vertex to its source
    * element index; NULL means the identity mapping. */
   draw_count = num_vertices;
   if( ! mode_to_primitive( params->mode_, &prim))
   {
      if( params->mode_ == PAM_TRIANGLE_FAN)
      {
         size_t   i;
         if( num_vertices < 3)
            return( 0);
         draw_count = (num_vertices - 2) * 3;
         seq = (size_t *) malloc( draw_count * sizeof( size_t));
         if( ! seq)
            return( 0);
         for( i = 0; i + 2 < num_vertices; i++)
         {
            seq[ i * 3 + 0] = 0;
            seq[ i * 3 + 1] = i + 1;
            seq[ i * 3 + 2] = i + 2;
         }
         prim = MTLPrimitiveTypeTriangle;
      }
      else if( params->mode_ == PAM_LINE_LOOP)
      {
         size_t   i;
         draw_count = num_vertices + 1;
         seq = (size_t *) malloc( draw_count * sizeof( size_t));
         if( ! seq)
            return( 0);
         for( i = 0; i < num_vertices; i++)
            seq[ i] = i;
         seq[ num_vertices] = 0;
         prim = MTLPrimitiveTypeLineStrip;
      }
      else
      {
         if( getenv( "AEX_METAL_DEBUG")) fprintf( stderr, "metal: decline (mode %d)\n", (int) params->mode_);
         return( 0);
      }
   }

   if( params->indices_)
   {
      size_t   i;
      own_indices = (uint32_t *) malloc( num_vertices * sizeof( uint32_t));
      if( ! own_indices)
         return( 0);
      switch( params->index_type_)
      {
      case PAIT_UNSIGNED_BYTE:
      {
         const uint8_t   *src = (const uint8_t *) params->indices_;
         for( i = 0; i < num_vertices; i++) own_indices[ i] = src[ i];
         break;
      }
      case PAIT_UNSIGNED_SHORT:
      {
         const uint16_t   *src = (const uint16_t *) params->indices_;
         for( i = 0; i < num_vertices; i++) own_indices[ i] = src[ i];
         break;
      }
      case PAIT_UNSIGNED_INT:
         memcpy( own_indices, params->indices_, num_vertices * sizeof( uint32_t));
         break;
      default:
         free( own_indices);
         return( 0);
      }
      indices32 = own_indices;
   }

   pipe = get_pipeline( adapter, params, use_ds);
   if( ! pipe)
   {
      if( getenv( "AEX_METAL_DEBUG")) fprintf( stderr, "metal: decline (pipeline)\n");
      goto done;
   }

   /* Pack the vertex buffer: draw_count rows, each num_cols floats. `seq` maps an
    * output vertex to its source element for the fan/loop expansion. */
   stride = num_cols * sizeof( float);
   verts = (float *) malloc( draw_count * stride);
   if( ! verts)
      goto done;
   for( u = 0; u < draw_count; u++)
   {
      size_t   elem = seq ? seq[ u] : u;
      size_t   c;
      for( c = 0; c < num_cols; c++)
      {
         struct primitive_assembly_column_descriptor   *cd = pa->column_descriptors_ + c;
         float                                          val;
         if( cd->attrib_index_ >= 0 && (size_t) cd->attrib_index_ < as->num_attribs_)
            val = aex_attrib_fetch_component( as->attribs_ + cd->attrib_index_,
                                              cd->attrib_element_index_,
                                              indices32 ? indices32[ elem]
                                                        : elem + params->arrayed_starting_index_,
                                              indices32);
         else
            val = 0.0f;
         verts[ u * num_cols + c] = val;
      }
   }

   width = params->screen_width_;
   height = params->screen_height_;
   if( ! width || ! height)
      goto done;
   if( ensure_target( adapter, width, height))
      goto done;

   cb_data = aex_pack_uniform_block( params->uniforms_, &cb_bytes);

   @autoreleasepool
   {
      int   need_seed = 0;

      /* Seeding writes the colour target that an in-flight batch may still be
       * reading, so drain the batch first. Doing this before the arena bump
       * keeps offsets consistent with the reset frame_commit performs. */
      {
         int   can_skip_seed = adapter->target_valid_ &&
                               adapter->rb_rgba_ == params->rgba_ &&
                               adapter->rb_zbuf_ == params->zbuf_ &&
                               adapter->rb_stencil_ == params->stencil_buf_ &&
                               adapter->rb_width_ == width &&
                               adapter->rb_height_ == height &&
                               adapter->target_gen_ == params->framebuffer_generation_;
         need_seed = ! can_skip_seed;
         if( need_seed)
         {
            if( adapter->frame_cb_)
               frame_commit( adapter);
            {
               double   t0 = getenv( "AEX_METAL_TIMING") ? metal_now_seconds() : 0.0;

               [adapter->target_ replaceRegion:MTLRegionMake2D( 0, 0, width, height)
                                    mipmapLevel:0
                                      withBytes:params->rgba_
                                    bytesPerRow:params->rgba_stride_];
               if( t0)
                  fprintf( stderr, "metal-timing color_seed_ms=%.3f (%ux%u)\n",
                           ( metal_now_seconds() - t0) * 1000.0, width, height);
            }
         }
      }

      /* Bump-allocate this draw's vertex and uniform data from the frame arena,
       * 256-byte aligned so each can be bound with a buffer offset. Nothing is
       * overwritten until the frame is committed and the arena reset. */
      if( arena_reserve( adapter, adapter->arena_used_ +
                                 aex_align256( draw_count * stride) +
                                 aex_align256( cb_bytes ? cb_bytes : 16) + 256))
         goto pool_done;
      {
         unsigned char   *arena_base = (unsigned char *) [adapter->arena_ contents];
         size_t           c_len = cb_bytes ? cb_bytes : 16;

         v_off = aex_align256( adapter->arena_used_);
         c_off = aex_align256( v_off + draw_count * stride);
         memcpy( arena_base + v_off, verts, draw_count * stride);
         if( cb_data)
            memcpy( arena_base + c_off, cb_data, cb_bytes);
         else
            memset( arena_base + c_off, 0, 16);
         adapter->arena_used_ = c_off + c_len;
         vbuf = adapter->arena_;
         cbuf = adapter->arena_;
      }

      if( use_ds && ensure_ds( adapter, width, height))
         goto pool_done;

      if( frame_begin( adapter))
         goto pool_done;

      /* A deferred GPU depth/stencil clear is only valid while the CPU
       * depth/stencil has not changed; a software draw bumps the framebuffer
       * generation, so drop the pending clear and seed from the CPU instead. */
      if( adapter->ds_clear_pending_ &&
          adapter->ds_clear_gen_ != params->framebuffer_generation_)
      {
         adapter->ds_clear_pending_ = 0;
         adapter->ds_valid_ = 0;
      }

      /* Seed the private depth-stencil texture from the CPU buffers when its
       * contents are not current (new texture, generation change, software draw
       * or the first depth/stencil draw at this size). A pending GPU clear
       * (applied in frame_begin_encoder) supersedes the seed. The seed is a
       * blit, so any open render encoder has to be closed first. */
      if( use_ds && ! adapter->ds_clear_pending_ &&
          ( need_seed || ! adapter->ds_valid_))
      {
         double   t0 = getenv( "AEX_METAL_TIMING") ? metal_now_seconds() : 0.0;

         frame_end_encoder( adapter);
         if( seed_ds( adapter, adapter->frame_cb_, params, width, height))
            goto pool_done;
         adapter->ds_valid_ = 1;
         if( t0)
            fprintf( stderr, "metal-timing ds_seed_ms=%.3f (%ux%u)\n",
                     ( metal_now_seconds() - t0) * 1000.0, width, height);
      }

      if( frame_begin_encoder( adapter, use_ds))
         goto pool_done;
      encoder = adapter->frame_encoder_;

      [encoder setRenderPipelineState:pipe->state];

      if( params->enable_zbuf_test_ || params->enable_stencil_test_)
      {
         id< MTLDepthStencilState >   dsstate = get_ds_state( adapter, params);
         if( ! dsstate)
            goto pool_done;
         [encoder setDepthStencilState:dsstate];
         /* GLES2 has one stencil function for both faces; use its reference for
          * both (the combined setter applies to front and back). */
         [encoder setStencilReferenceValue:(uint32_t) params->stencil_cw_func_ref_];
      }

      /* Cull mode / winding, mirroring the D3D11 rasterizer state. */
      if( params->permitted_orientations_ == RASTERIZER_BOTH)
         [encoder setCullMode:MTLCullModeNone];
      else if( params->permitted_orientations_ & RASTERIZER_CLOCKWISE)
      {
         [encoder setCullMode:MTLCullModeBack];
         [encoder setFrontFacingWinding:MTLWindingClockwise];
      }
      else
      {
         [encoder setCullMode:MTLCullModeBack];
         [encoder setFrontFacingWinding:MTLWindingCounterClockwise];
      }

      [encoder setViewport:(MTLViewport){
         (double) params->vp_x_,
         (double)((int) height - params->vp_y_ - (int) params->vp_height_),
         (double) params->vp_width_,
         (double) params->vp_height_,
         0.0, 1.0 }];

      /* Scissor: GL gives it bottom-origin; Metal wants top-origin. */
      {
         MTLScissorRect   sr;
         int              top = (int) height - (params->scissor_bottom_counted_from_bottom_ +
                                                params->scissor_height_);
         int              left = params->scissor_left_;
         int              right = left + params->scissor_width_;
         int              bottom = top + params->scissor_height_;
         if( left < 0) left = 0;
         if( top < 0) top = 0;
         if( right > (int) width) right = (int) width;
         if( bottom > (int) height) bottom = (int) height;
         if( right < left) right = left;
         if( bottom < top) bottom = top;
         sr.x = (NSUInteger) left;
         sr.y = (NSUInteger) top;
         sr.width = (NSUInteger)( right - left);
         sr.height = (NSUInteger)( bottom - top);
         [encoder setScissorRect:sr];
      }

      {
         float   bfactor[ 4];
         bfactor[ 0] = params->constant_red_ / 255.0f;
         bfactor[ 1] = params->constant_grn_ / 255.0f;
         bfactor[ 2] = params->constant_blu_ / 255.0f;
         bfactor[ 3] = params->constant_alpha_ / 255.0f;
         [encoder setBlendColorRed:bfactor[ 0] green:bfactor[ 1] blue:bfactor[ 2] alpha:bfactor[ 3]];
      }

      [encoder setVertexBuffer:vbuf offset:v_off atIndex:AEX_METAL_VERTEX_BUFFER_INDEX];
      [encoder setVertexBuffer:cbuf offset:c_off atIndex:0];
      [encoder setFragmentBuffer:cbuf offset:c_off atIndex:0];

      /* Bind samplers in uniform-table location order, matching the emitter's
       * texture(n)/sampler(n) assignment. */
      if( params->uniforms_ && params->sampler_2d_units_)
      {
         size_t   num_locations = 0;
         size_t   loc;
         if( sl_uniform_table_num_locations( params->uniforms_, &num_locations))
            goto pool_done;
         for( loc = 0; loc < num_locations && num_samplers < 16; loc++)
         {
            void                 *slab = NULL;
            sl_reg_alloc_kind_t   kind = slrak_void;
            size_t                name_length = 0;
            char                  namebuf[ 256];
            uint32_t              unit;
            struct sampler_2d    *s2d;
            if( sl_uniform_get_location_info( params->uniforms_, loc, &slab, &kind,
                                              &name_length, namebuf, NULL, NULL))
               goto pool_done;
            if( kind != slrak_sampler2D)
               continue;
            if( ! slab)
               goto pool_done;
            unit = *(uint32_t *) slab;
            if( unit >= params->num_sampler_2d_units_)
               goto pool_done;
            s2d = (struct sampler_2d *) params->sampler_2d_units_[ unit];
            if( get_sampler_2d( adapter, s2d, &textures[ num_samplers],
                                &samplers[ num_samplers]))
               goto pool_done;
            [encoder setFragmentTexture:textures[ num_samplers] atIndex:num_samplers];
            [encoder setFragmentSamplerState:samplers[ num_samplers] atIndex:num_samplers];
            [encoder setVertexTexture:textures[ num_samplers] atIndex:num_samplers];
            [encoder setVertexSamplerState:samplers[ num_samplers] atIndex:num_samplers];
            num_samplers++;
         }
      }

      [encoder drawPrimitives:prim vertexStart:0 vertexCount:draw_count];
      /* The encoder stays open and the command buffer is committed once at
       * flush, not per draw. */

      /* Defer the CPU readback; remember the buffers for flush. */
      adapter->target_valid_ = 1;
      adapter->target_gen_ = params->framebuffer_generation_;
      adapter->dirty_ = 1;
      adapter->rb_rgba_ = params->rgba_;
      adapter->rb_rgba_stride_ = params->rgba_stride_;
      adapter->rb_zbuf_ = params->zbuf_;
      adapter->rb_zbuf_stride_ = params->zbuf_stride_;
      adapter->rb_zbuf_step_ = params->zbuf_step_;
      adapter->rb_stencil_ = params->stencil_buf_;
      adapter->rb_stencil_stride_ = params->stencil_stride_;
      adapter->rb_stencil_step_ = params->stencil_step_;
      adapter->rb_max_z_ = params->max_z_;
      adapter->rb_have_ds_ = use_ds;
      adapter->rb_width_ = width;
      adapter->rb_height_ = height;
      if( getenv( "AEX_METAL_DEBUG"))
         fprintf( stderr, "metal: handled draw verts=%zu cols=%zu ds=%d\n", draw_count, num_cols, use_ds);
      rc = 1;

pool_done:
      ;
   }

done:
   free( verts);
   free( seq);
   free( own_indices);
   free( cb_data);
   return( rc);
}


int   aex_metal_adapter_flush( struct aex_metal_adapter *adapter)
{
   if( ! adapter)
      return( 0);

   /* Submit the batched frame. The depth-stencil readback blits were folded into
    * this commit (or an earlier finish), so the whole flush is a single GPU
    * round-trip; the colour target is only readable once it has finished. */
   frame_commit( adapter);

   /* Convert the staged depth-stencil readback into the CPU zbuf/stencil now the
    * GPU is done (pure CPU work). */
   if( adapter->ds_stage_fresh_)
   {
      readback_ds_collect( adapter);
      adapter->ds_stage_fresh_ = 0;
   }

   if( ! adapter->dirty_)
      return( 1);
   if( ! adapter->target_ || ! adapter->rb_rgba_ || ! adapter->rb_width_ || ! adapter->rb_height_)
   {
      adapter->dirty_ = 0;
      return( 1);
   }

   @autoreleasepool
   {
      MTLRegion   region = MTLRegionMake2D( 0, 0, adapter->rb_width_, adapter->rb_height_);
      [adapter->target_ getBytes:adapter->rb_rgba_
                     bytesPerRow:adapter->rb_rgba_stride_
                      fromRegion:region
                     mipmapLevel:0];
   }

   adapter->dirty_ = 0;
   return( 1);
}


int   aex_metal_adapter_sync( struct aex_metal_adapter *adapter)
{
   if( ! adapter)
      return( 0);
   /* Submit and wait for the batched frame. */
   frame_commit( adapter);
   return( 1);
}


void   aex_metal_adapter_discard( struct aex_metal_adapter *adapter,
                                  void *rgba, size_t stride,
                                  unsigned int width, unsigned int height,
                                  unsigned int mask, float clear_depth,
                                  unsigned int clear_stencil,
                                  unsigned long generation)
{
   if( ! adapter)
      return;
   /* Drain any in-flight batch before the CPU buffer is reused wholesale. */
   frame_commit( adapter);
   /* The CPU buffer is about to be overwritten wholesale (a full clear). Drop any
    * deferred readback. */
   adapter->ds_stage_fresh_ = 0;
   adapter->dirty_ = 0;

   if( mask & aex_clear_color)
   {
      /* Colour is re-seeded from the CPU buffer at the next draw: it is exact
       * and already reflects the colour write masks. */
      adapter->target_valid_ = 0;
   }

   if( mask & ( aex_clear_depth | aex_clear_stencil))
   {
      /* Satisfy the clear on the GPU in the next depth-stencil render pass
       * (MTLLoadActionClear) instead of re-converting the whole CPU depth/
       * stencil with seed_ds. Only safe to skip the CPU seed when the aspect we
       * are NOT clearing is already defined; a fresh texture needs the seed. */
      int   clears_both = ( mask & aex_clear_depth) && ( mask & aex_clear_stencil);

      if( adapter->ds_valid_ || clears_both)
      {
         adapter->ds_clear_pending_ = 1;
         adapter->ds_clear_depth_   = ( mask & aex_clear_depth) != 0;
         adapter->ds_clear_stencil_ = ( mask & aex_clear_stencil) != 0;
         if( adapter->ds_clear_depth_)
            adapter->ds_clear_depth_value_ = clear_depth;
         if( adapter->ds_clear_stencil_)
            adapter->ds_clear_stencil_value_ = clear_stencil;
         adapter->ds_clear_gen_ = generation;
         adapter->ds_valid_ = 1;
      }
      else
      {
         /* Cannot GPU-clear a partially known texture: let the next draw seed
          * the whole depth/stencil from the (already cleared) CPU buffers. */
         adapter->ds_clear_pending_ = 0;
         adapter->ds_valid_ = 0;
      }
   }
   (void) rgba;
   (void) stride;
   (void) width;
   (void) height;
}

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

#ifndef aex_metal_adapter_h__
#define aex_metal_adapter_h__

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Private C-visible adapter for the Metal backend. The implementation lives in
 * aex_metal_adapter.m (Objective-C, manual retain/release) so the rest of the
 * library stays pure C. Only aex_metal_backend.c should call this. */

struct aex_metal_adapter;
struct aex_draw_params;

struct aex_metal_adapter *aex_metal_adapter_create(void);
void                      aex_metal_adapter_destroy(struct aex_metal_adapter *adapter);

int                       aex_metal_adapter_describe(struct aex_metal_adapter *adapter,
                                                     char *device_name,
                                                     size_t device_name_size,
                                                     int *pdevice_type);

int                       aex_metal_adapter_probe_clear(struct aex_metal_adapter *adapter,
                                                        unsigned int width,
                                                        unsigned int height,
                                                        unsigned char r,
                                                        unsigned char g,
                                                        unsigned char b,
                                                        unsigned char a);

int                       aex_metal_adapter_probe_triangle(struct aex_metal_adapter *adapter,
                                                           unsigned int width,
                                                           unsigned int height,
                                                           const float positions[ 6],
                                                           unsigned char r,
                                                           unsigned char g,
                                                           unsigned char b,
                                                           unsigned char a,
                                                           unsigned char *rgba_out);

/* Sieve for one draw. Returns 1 if the adapter rendered it, 0 to decline (the
 * caller falls back to the software rasterizer). Mirrors aex_backend::draw_. */
int                       aex_metal_adapter_draw(struct aex_metal_adapter *adapter,
                                                 struct aex_draw_params *params);

/* Copy the resident render target back into the CPU framebuffer buffers recorded
 * by the last draw. Returns 1 (buffers current) or 0 on error. */
int                       aex_metal_adapter_flush(struct aex_metal_adapter *adapter);

/* Wait for GPU completion (draws are currently synchronous, so this is a no-op
 * success). Returns 1 on success, 0 on error. */
int                       aex_metal_adapter_sync(struct aex_metal_adapter *adapter);

/* Drop deferred output for a target about to be overwritten wholesale. `mask`
 * names the cleared attachments (aex_clear_* bits); the depth/stencil bits may
 * be satisfied with a GPU clear in the next render pass. `generation` is the
 * framebuffer generation the next draw will carry. */
void                      aex_metal_adapter_discard(struct aex_metal_adapter *adapter,
                                                    void *rgba,
                                                    size_t stride,
                                                    unsigned int width,
                                                    unsigned int height,
                                                    unsigned int mask,
                                                    float clear_depth,
                                                    unsigned int clear_stencil,
                                                    unsigned long generation);

#ifdef __cplusplus
}
#endif

#endif /* aex_metal_adapter_h__ */

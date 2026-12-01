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

#ifndef aex_metal_backend_h__
#define aex_metal_backend_h__

#include <stddef.h>
#include <stdint.h>

#include "aex_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Export spec: same static/dynamic rules as MULLE__CONTAINER_GLOBAL.
 * building the library -> dllexport, consuming the DLL -> dllimport,
 * otherwise plain extern. */
#if defined( _WIN32) || defined( __CYGWIN__)
# if defined( MULLE__AEX__GL_BUILD)
#  define AEX_METAL_DECL_SPEC extern __declspec( dllexport)
# else
#  if defined( MULLE__AEX__GL_INCLUDE_DYNAMIC) || (defined MULLE_INCLUDE_DYNAMIC && ! defined MULLE__AEX__GL_INCLUDE_STATIC)
#   define AEX_METAL_DECL_SPEC extern __declspec( dllimport)
#  else
#   define AEX_METAL_DECL_SPEC extern
#  endif
# endif
#else
# define AEX_METAL_DECL_SPEC
#endif

/* The Metal backend is the Apple-side accelerator behind the seam in
 * aex_backend.h, the counterpart of the Vulkan (Linux) and D3D11 (Windows)
 * backends. This header and aex_metal_backend.c are pure C: they stay the seam
 * the rest of the library and the tests call, so nothing above aex_backend.h has
 * to know which language the backend is written in. The Metal device, command
 * queue and draw code live in src/backend/metal/aex_metal_adapter.m (Objective-C)
 * behind a C-visible adapter API, built as a small Apple-only static library and
 * linked into this one.
 *
 * It follows the same shape as the other two backends: one MTL device and command
 * queue for its lifetime, and the same flush_() readback discipline. GLSL ES 1.00
 * shaders are translated to Metal Shading Language by aex_msl_emitter (the
 * sibling of aex_hlsl_emitter.h and aex_spirv_emitter.h) and compiled to an
 * MTLLibrary once per program. A draw the backend cannot render declines (draw_
 * returns 0) and the software rasterizer renders that draw instead, so a decline
 * is always correct, only slower. On non-Apple builds aex_metal_backend_create()
 * returns NULL, which the context reads as "no GPU backend".
 *
 * Current slice: colour draws with uniforms (padded 16-byte slots, arrays),
 * texture samplers, blending, culling, scissor, triangle fans and line loops
 * (expanded to lists/strips), and the depth and stencil tests with all their GL
 * compare/op/ref/mask state. The private depth-stencil render target is seeded
 * from and read back to the CPU zbuf/stencil_buf with blit encoders, so the
 * software fallback and the GPU stay in sync. Multi-sample, cube samplers and
 * struct/array-of-struct uniforms decline to the software rasterizer.
 */

/* Create a backend with a fresh Metal device and command queue, or NULL if no
 * Metal device is available (or on non-Apple platforms). The caller owns the
 * result and must pass it to aex_metal_backend_destroy(). */
AEX_METAL_DECL_SPEC struct aex_backend *aex_metal_backend_create(void);

/* Release the device and free the backend. Safe on NULL. */
AEX_METAL_DECL_SPEC void aex_metal_backend_destroy(struct aex_backend *backend);

/* Describe the device the backend obtained, for diagnostics (which Metal device
 * and family). Fills device_name (truncated to size) and *pdevice_type with a
 * small enum mirroring aex_vulkan_backend_describe(): 0=other, 1=integrated,
 * 2=discrete, 3=virtual, 4=cpu. For Metal that is 1 for an Apple-silicon /
 * integrated Mac GPU and 2 for a discrete PCIe GPU. Returns 1 if a device is
 * present and the info was filled, 0 otherwise. */
AEX_METAL_DECL_SPEC int aex_metal_backend_describe(struct aex_backend *backend,
                                                   char *device_name, size_t device_name_size,
                                                   int *pdevice_type);

/* Device probe: clear an offscreen RGBA8 texture to (r, g, b, a) and read the
 * first pixel back -- the device/clear/readback loop that the D3D11 and Vulkan
 * backends prove before anything else, and the first thing to implement on the
 * Mac (see test/29-metal-probe). Until then aex_metal_backend_create() returns
 * NULL and no caller reaches this; a NULL backend returns non-zero. */
AEX_METAL_DECL_SPEC int aex_metal_backend_probe_clear(struct aex_backend *backend,
                                                      unsigned int width, unsigned int height,
                                                      unsigned char r, unsigned char g,
                                                      unsigned char b, unsigned char a);

/* Draw probe: render one triangle through the Metal pipeline and read it back.
 * Mirrors aex_d3d11_backend_probe_triangle(). Positions are 3 vertices, each
 * (x, y) in NDC. rgba_out is width*height*4 bytes in R,G,B,A order. Returns 0
 * on success, non-zero on failure. A NULL backend returns non-zero. */
AEX_METAL_DECL_SPEC int aex_metal_backend_probe_triangle(struct aex_backend *backend,
                                                         unsigned int width, unsigned int height,
                                                         const float positions[6],
                                                         unsigned char r, unsigned char g,
                                                         unsigned char b, unsigned char a,
                                                         unsigned char *rgba_out);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* aex_metal_backend_h__ */

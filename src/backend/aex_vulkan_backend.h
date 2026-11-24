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

#ifndef aex_vulkan_backend_h__
#define aex_vulkan_backend_h__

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
#  define AEX_VULKAN_DECL_SPEC extern __declspec( dllexport)
# else
#  if defined( MULLE__AEX__GL_INCLUDE_DYNAMIC) || (defined( MULLE_INCLUDE_DYNAMIC) && ! defined( MULLE__AEX__GL_INCLUDE_STATIC))
#   define AEX_VULKAN_DECL_SPEC extern __declspec( dllimport)
#  else
#   define AEX_VULKAN_DECL_SPEC extern
#  endif
# endif
#else
# define AEX_VULKAN_DECL_SPEC
#endif


/* The Vulkan backend is the second GPU accelerator behind the seam in
 * aex_backend.h, after D3D11. It shares everything above the seam with the
 * software rasterizer and the D3D11 backend: the same aex_draw_params, the same
 * flush_() deferred-readback discipline, and the same binding model (uniforms in
 * a block at set 0 binding 0, samplers at set 0 binding 1+location). Its shaders
 * are produced by the SPIR-V emitter (aex_spirv_emitter.h), since Vulkan takes
 * SPIR-V binary rather than source.
 *
 * This is compiled only when the Vulkan headers are available (Linux/BSD, or any
 * platform with a Vulkan SDK); elsewhere the entry points return NULL/decline
 * and the software rasterizer keeps rendering.
 */

/* Create a backend with a fresh Vulkan instance, physical device and logical
 * device. Returns a backend whose aex_backend base is ready to install into
 * gl_es2_context::backend_, or NULL if no usable Vulkan device was found (no
 * loader, no device, or a build without Vulkan headers). The caller owns the
 * result and must pass it to aex_vulkan_backend_destroy(). */
AEX_VULKAN_DECL_SPEC struct aex_backend *aex_vulkan_backend_create(void);

/* Release all Vulkan objects and free the backend. Safe on NULL. */
AEX_VULKAN_DECL_SPEC void aex_vulkan_backend_destroy(struct aex_backend *backend);

/* Describe the device the backend actually obtained, for diagnostics (which
 * physical device, whether it is a real GPU or a software ICD such as llvmpipe).
 * Fills device_name (truncated to size), *pdevice_type (a VkPhysicalDeviceType
 * value: 0=other,1=integrated,2=discrete,3=virtual,4=cpu), and *papi_version.
 * Returns 1 if a device is present and the info was filled, 0 otherwise. */
AEX_VULKAN_DECL_SPEC int aex_vulkan_backend_describe(struct aex_backend *backend,
                                                     char *device_name, size_t device_name_size,
                                                     int *pdevice_type, uint32_t *papi_version);

/* Device probe: clear an offscreen RGBA8 image to (r, g, b, a) and read the first
 * pixel back. Exercises instance/device creation, image + memory creation, a
 * command buffer recording a clear, a queue submit + wait, and a GPU->CPU
 * readback — the whole loop that must work before the backend is worth building
 * further. Returns 0 on success (and the pixel matches), non-zero on any failure.
 * A NULL backend returns non-zero. */
AEX_VULKAN_DECL_SPEC int aex_vulkan_backend_probe_clear(struct aex_backend *backend,
                                                        unsigned int width, unsigned int height,
                                                        unsigned char r, unsigned char g,
                                                        unsigned char b, unsigned char a);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* aex_vulkan_backend_h__ */

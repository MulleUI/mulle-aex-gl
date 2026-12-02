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

#ifndef AEX_D3D11_BACKEND_H
#define AEX_D3D11_BACKEND_H

#ifdef __cplusplus
extern "C" {
#endif

#include "aex_backend.h"

/* Export spec for the functions below. Same static/dynamic rules as
 * MULLE__CONTAINER_GLOBAL: building the library -> dllexport, consuming the
 * DLL (MULLE__AEX__GL_INCLUDE_DYNAMIC / MULLE_INCLUDE_DYNAMIC) -> dllimport,
 * otherwise plain extern (static or direct-source build). Mirrors
 * GL_ES2_DECL_SPEC in gl_es2_impl.h. */
#if defined( _WIN32) || defined( __CYGWIN__)
# if defined( MULLE__AEX__GL_BUILD)
#  define AEX_D3D11_DECL_SPEC extern __declspec( dllexport)
# else
#  if defined( MULLE__AEX__GL_INCLUDE_DYNAMIC) || (defined( MULLE_INCLUDE_DYNAMIC) && ! defined( MULLE__AEX__GL_INCLUDE_STATIC))
#   define AEX_D3D11_DECL_SPEC extern __declspec( dllimport)
#  else
#   define AEX_D3D11_DECL_SPEC extern
#  endif
# endif
#else
# define AEX_D3D11_DECL_SPEC
#endif

/* D3D11 GPU backend.
 *
 * This is the Windows-side accelerator behind the seam in aex_backend.h. It owns
 * one ID3D11Device and one immediate context for its lifetime, and it renders
 * draws itself: the context's GLSL ES 1.00 shaders are translated to HLSL
 * (aex_hlsl_emitter.h) and compiled with D3DCompile, with the pipeline state,
 * shaders and buffers cached per program. A draw it cannot render correctly --
 * unsupported program, out-of-subset state, resource failure -- declines (draw_
 * returns 0) and the software rasterizer renders that draw instead. Output is
 * read back lazily: the render target stays on the GPU until a flush_ or a
 * CPU-side read needs it.
 *
 * Only compiled and usable on Windows (mingw target, or Cygwin). On other
 * platforms aex_d3d11_backend_create() returns NULL.
 */

/* Create a backend with a fresh D3D11 device and immediate context.
 *
 * Returns a backend whose aex_backend base is ready to install into
 * gl_es2_context::backend_, or NULL if the device could not be created (no D3D11
 * runtime, feature level unsupported, or a non-Windows build). The returned
 * pointer is the aex_backend base; the D3D11-specific fields live behind it.
 *
 * The caller owns the result and must pass it to aex_d3d11_backend_destroy().
 */
AEX_D3D11_DECL_SPEC struct aex_backend *aex_d3d11_backend_create(void);

/* Release the device and free the backend. Safe on NULL. */
AEX_D3D11_DECL_SPEC void aex_d3d11_backend_destroy(struct aex_backend *backend);

/* Describe the device the backend actually obtained, for diagnostics (e.g. to
 * tell whether D3D11CreateDevice(HARDWARE) really got a GPU or fell back to
 * WARP / a software adapter under Wine). Fills:
 *   adapter_name: human-readable adapter description (truncated to size).
 *   *pdriver: D3D_DRIVER_TYPE value (1=HARDWARE, 5=WARP, ...) as reported by the
 *             adapter, or 0 if unknown.
 *   *pfeature_level: D3D_FEATURE_LEVEL value (e.g. 0xb000 for 11_0).
 * Returns 1 if a device is present and the info was filled, 0 otherwise. */
AEX_D3D11_DECL_SPEC int aex_d3d11_backend_describe(struct aex_backend *backend,
                                                   char *adapter_name, size_t adapter_name_size,
                                                   int *pdriver, int *pfeature_level);

/* Device probe: render a solid clear on the GPU and read it back.
 *
 * Creates an offscreen BGRA8 render target of width x height, clears it to
 * (r, g, b, a) with the given 8-bit components, copies it to a staging texture,
 * maps it and checks that the first pixel matches. This exercises device
 * creation, render-target creation, a clear, and a GPU->CPU readback — the whole
 * loop that must work under Wine before the backend is worth building further.
 *
 * Returns 0 on success, non-zero on failure (device or readback error, or the
 * pixel did not match). A NULL backend returns non-zero.
 */
AEX_D3D11_DECL_SPEC int aex_d3d11_backend_probe_clear(struct aex_backend *backend,
                                  unsigned int width, unsigned int height,
                                  unsigned char r, unsigned char g,
                                  unsigned char b, unsigned char a);

/* Draw probe: render one triangle through the whole GPU pipeline and read the
 * result back.
 *
 * This is the first real draw: it translates GLSL ES 1.00 vertex and fragment
 * source to HLSL with aex_hlsl_translate(), compiles both with D3DCompile, builds
 * an input layout and vertex buffer for the vertex attributes, sets the viewport,
 * clears an offscreen BGRA8 target, draws one triangle, and copies the target to a
 * staging texture so the caller can inspect the pixels.
 *
 * The vertex shader must take its position from a single vec2 attribute named
 * "aPos" and write gl_Position = vec4(aPos, 0.0, 1.0); the fragment shader must
 * write gl_FragColor from a vec4 uniform named "uColor". These are the shapes the
 * NanoVG shader pair takes, minus textures, and keep the probe to one attribute,
 * one uniform and no varyings so the first draw proves the pipeline, not the
 * binding machinery.
 *
 * positions: 3 vertices, each (x, y) in normalized device coordinates [-1, 1].
 * color: RGBA, 8-bit, the constant fragment color.
 * rgba_out: caller-provided buffer of width*height*4 bytes, filled with the
 *           read-back pixels in R,G,B,A byte order (not BGRA).
 *
 * Returns 0 on success, non-zero on any failure (device, shader compile, pipeline
 * creation, draw or readback). A NULL backend returns non-zero. On failure
 * rgba_out is left unspecified.
 */
AEX_D3D11_DECL_SPEC int aex_d3d11_backend_probe_triangle(struct aex_backend *backend,
                                  unsigned int width, unsigned int height,
                                  const float positions[6],
                                  unsigned char r, unsigned char g,
                                  unsigned char b, unsigned char a,
                                  unsigned char *rgba_out);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* AEX_D3D11_BACKEND_H */

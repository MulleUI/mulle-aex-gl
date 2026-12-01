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

#ifndef AEX_BACKEND_H
#define AEX_BACKEND_H

#ifndef STDDEF_H_INCLUDED
#define STDDEF_H_INCLUDED
#include <stddef.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#include "aex_draw_params.h"

/* Attachment bits for aex_backend::discard_. A value of 0 means no attachment
 * was cleared (the caller never does that; colour is always among them). */
enum {
  aex_clear_color   = 1u,
  aex_clear_depth   = 2u,
  aex_clear_stencil = 4u
};

/* The seam between GL state and a rasterizer.
 *
 * gl_es2_context holds one of these (backend_). When it is NULL the context uses
 * the software rasterizer directly, which is the reference path and the default.
 * A GPU backend installs itself here and receives every draw through draw_(),
 * getting the same normalized struct the software path would have received.
 *
 * The interface is deliberately one call. Everything a draw needs is already in
 * struct aex_draw_params; state that is not per-draw (bound textures, program,
 * buffer contents) is read from the context the backend was installed on. A
 * backend that needs the context is expected to store it when installed, so the
 * vtable stays context-free.
 *
 * draw_ returns 1 if the backend handled the draw, 0 if it declined it (unsupported
 * shader, out-of-subset state, resource failure). On 0 the caller falls back to the
 * software rasterizer for that draw, so a decline is always correct, only slower
 * for that one draw.
 */
struct aex_backend {
  /* Backend-private data (device, caches, context pointer). */
  void *data_;

  /* Perform (or decline) one draw. See the return contract above. */
  int (*draw_)(struct aex_backend *backend, struct aex_draw_params *params);

  /* Ensure the CPU-side framebuffer buffers (rgba_/zbuf_/stencil_buf_) reflect
   * everything the backend has drawn so far. A backend may keep its render
   * target resident and defer copying results back to the CPU; the context calls
   * flush_ before any operation that reads those buffers (ReadPixels, a partial
   * clear, or a draw the backend declines and the software path handles). May be NULL
   * for a backend that always leaves the CPU buffers current (e.g. one that
   * reads back on every draw). Returns 1 if the buffers are current, 0 on error
   * (in which case the caller should treat the framebuffer as unusable). */
  int (*flush_)(struct aex_backend *backend);

  /* Submit any deferred GPU work and wait for it to complete, without copying
   * the result back to the CPU. Used when the caller needs GPU-completion
   * timing (glFinish-style). May be NULL. Returns 1 on success, 0 on error. */
  int (*sync_)(struct aex_backend *backend);

  /* Discard any deferred GPU output that the CPU-side framebuffer is about to
   * overwrite wholesale (a full-screen clear). The next draw must treat its
   * resident target as stale. `rgba`/`stride`/dimensions identify the target
   * being cleared; a backend must preserve output for any other target.
   *
   * `mask` names the attachments the clear actually covers (aex_clear_* bits);
   * attachments not in it must keep their contents. For the depth/stencil bits
   * the backend may satisfy the clear on the GPU with `clear_depth`/
   * `clear_stencil` instead of re-uploading the CPU buffers. `generation` is the
   * framebuffer generation the next draw will carry, so a backend that defers
   * such a clear can tell whether the CPU depth/stencil changed in between (a
   * software draw bumps it) and fall back to a CPU seed. May be NULL; callers
   * then use flush_. */
  void (*discard_)(struct aex_backend *backend, void *rgba, size_t stride,
                   unsigned int width, unsigned int height,
                   unsigned int mask, float clear_depth,
                   unsigned int clear_stencil, unsigned long generation);
};

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* AEX_BACKEND_H */

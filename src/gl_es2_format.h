/* Copyright 2024 Kinglet B.V.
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

/* Modified by Nat: added the single format table that the texture storage,
 * copy, upload and readback paths all consult (2026). */

#ifndef GL_ES2_FORMAT_H
#define GL_ES2_FORMAT_H

#ifndef STDDEF_H_INCLUDED
#define STDDEF_H_INCLUDED
#include <stddef.h>
#endif

#ifndef GL_ES2_IMPL_H_INCLUDED
#define GL_ES2_IMPL_H_INCLUDED
#include "gl_es2_impl.h"
#endif

#ifndef BLITTER_H_INCLUDED
#define BLITTER_H_INCLUDED
#include "blitter.h"
#endif

#ifndef SAMPLER_2D_H_INCLUDED
#define SAMPLER_2D_H_INCLUDED
#include "sampler_2d.h"
#endif

#ifndef GL_ES2_CONTEXT_H_INCLUDED
#define GL_ES2_CONTEXT_H_INCLUDED
#include "gl_es2_context.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* One row per internalformat a texture can be stored in. The row ties the
 * things that must agree: how sampler_2d stores the texels (components_), how a
 * texel of the array reads as (read_components_), how the blitter packs them
 * (blit_format_), and how many bytes a texel occupies in storage. components_
 * and read_components_ differ for RGB, which is stored as RGBA but has no
 * alpha. */
struct gl_es2_format_row {
  gl_es2_enum internalformat_;
  enum s2d_tex_components components_;
  enum s2d_tex_components read_components_;
  enum blitter_format blit_format_;
  size_t bytes_per_pixel_;
};

/* One row per legal (format, type) pair for a texture upload or a readback.
 * bytes_per_pixel_ is the size of the *source* or *destination* texel as the
 * caller laid it out, not the size in texture storage. upload_ and readback_
 * are separate flags because the upload and readback paths accept different
 * sets of pairs. */
struct gl_es2_transfer_row {
  gl_es2_enum format_;
  gl_es2_enum type_;
  enum blitter_format blit_format_;
  size_t bytes_per_pixel_;
  int upload_;                  /* 1 if glTexImage2D/glTexSubImage2D accept it */
  int readback_;                /* 1 if glReadPixels accepts it */
};

/* One row per internalformat a renderbuffer can be stored in. */
struct gl_es2_renderbuffer_format_row {
  gl_es2_enum internalformat_;
  enum gl_es2_renderbuffer_format format_;
};

/* Lookups. Each returns NULL for an unknown value. The row pointers stay valid
 * for the lifetime of the process; the tables are static. */
GL_ES2_DECL_SPEC const struct gl_es2_format_row *gl_es2_format_for_internalformat(gl_es2_enum internalformat);
GL_ES2_DECL_SPEC const struct gl_es2_renderbuffer_format_row *gl_es2_format_for_renderbuffer(gl_es2_enum internalformat);
GL_ES2_DECL_SPEC const struct gl_es2_transfer_row *gl_es2_format_for_transfer(gl_es2_enum format, gl_es2_enum type);

/* Row iteration, so callers (and the format table test) can walk the table
 * without linking against its storage. Returns NULL once index is past the
 * last row. */
GL_ES2_DECL_SPEC size_t gl_es2_format_texture_row_count(void);
GL_ES2_DECL_SPEC const struct gl_es2_format_row *gl_es2_format_texture_row_at(size_t index);
GL_ES2_DECL_SPEC size_t gl_es2_format_transfer_row_count(void);
GL_ES2_DECL_SPEC const struct gl_es2_transfer_row *gl_es2_format_transfer_row_at(size_t index);
GL_ES2_DECL_SPEC size_t gl_es2_format_renderbuffer_row_count(void);
GL_ES2_DECL_SPEC const struct gl_es2_renderbuffer_format_row *gl_es2_format_renderbuffer_row_at(size_t index);

/* Returns GL_ES2_NO_ERROR if the pair may be used for a texture upload, or the
 * error the entry point should raise. Kept separate from the lookup so that the
 * error code (INVALID_ENUM vs INVALID_OPERATION) stays in one place. */
GL_ES2_DECL_SPEC gl_es2_enum gl_es2_format_transfer_error(gl_es2_enum format, gl_es2_enum type);

/* Returns GL_ES2_NO_ERROR if the pair may be used for glReadPixels. Readback
 * accepts a different set of pairs than uploads. */
GL_ES2_DECL_SPEC gl_es2_enum gl_es2_format_readback_error(gl_es2_enum format, gl_es2_enum type);

/* Storage layout of a sampler_2d components_ value. Returns blit_format_rgba
 * and 4 for an unknown value, matching the old switch fall-through. */
GL_ES2_DECL_SPEC enum blitter_format gl_es2_format_blit_for_components(enum s2d_tex_components components);
GL_ES2_DECL_SPEC size_t gl_es2_format_bytes_for_components(enum s2d_tex_components components);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* GL_ES2_FORMAT_H */

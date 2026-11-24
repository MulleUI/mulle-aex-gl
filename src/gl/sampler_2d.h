/* Copyright 2024 Kinglet B.V.
 *
 * Licensed under the Apache License, Version 2.0 (the "License", builtin_not_implemented_runtime, builtin_not_implemented_eval);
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
/* Modified by Nat: added a guarded <stddef.h> include for size_t; the
 * read_components_, specified_internal_format_ and specified_type_ fields that
 * let an RGB array read as opaque and let completeness compare what was
 * specified; num_chain_maps_, the levels mipmap selection may sample;
 * cube_map_faces_ for cube map completeness; the read_format argument of
 * sampler_2d_set_storage(); and sampler_2d_set_specified_format() (2026). */
#ifndef SAMPLER_2D_H
#define SAMPLER_2D_H

#ifndef STDDEF_H_INCLUDED
#define STDDEF_H_INCLUDED
#include <stddef.h>
#endif

#ifndef SL_EXECUTION_H_INCLUDED
#define SL_EXECUTION_H_INCLUDED
#include "sl_execution.h"
#endif

#ifndef BLITTER_H_INCLUDED
#define BLITTER_H_INCLUDED
#include "blitter.h"
#endif

#define SAMPLER_2D_MAX_NUM_MIPMAPS 32

#ifdef __cplusplus
extern "C" {
#endif

enum s2d_wrap {
  s2d_clamp_to_edge,
  s2d_repeat,
  s2d_mirrored_repeat
};

enum s2d_filter {
  s2d_nearest,
  s2d_linear,
  s2d_nearest_mipmap_nearest,
  s2d_nearest_mipmap_linear,
  s2d_linear_mipmap_nearest,
  s2d_linear_mipmap_linear
};

enum s2d_tex_components {
  s2d_alpha,
  s2d_luminance,
  s2d_luminance_alpha,
  s2d_rgb,
  s2d_rgba
};

struct sampler_2d_map {
  int width_;
  int height_;
  uint32_t repeat_mask_s_, repeat_mask_t_;
  /* How the texels are laid out in storage, which is what the row loaders index
   * by. */
  enum s2d_tex_components components_;
  /* The components a texel of this array reads as. It is normally the same as
   * components_; RGB is the one exception. gl_es2_format.c stores RGB as RGBA
   * so that the upload, copy and framebuffer paths all write the same layout,
   * but an RGB texel has no alpha and reads as (r,g,b,1) (ES 2.0 v2.0.25 3.8.2,
   * table 3.12), so the alpha byte in storage is ignored. Only the stages that
   * expand a texel to RGBA -- the filter stages here and the backend uploads --
   * consult this; the row loaders keep indexing the storage by components_. */
  enum s2d_tex_components read_components_;
  size_t num_bytes_per_bitmap_row_;
  void *bitmap_;

  /* The format the array was specified with, as the application asked for it.
   * Completeness wants every array of a texture to have been specified with the
   * same format, internal format and type (ES 2.0 v2.0.25 3.7.10), and RGB and
   * RGBA arrays are stored the same way (components_ == s2d_rgba), so an RGB
   * level next to an RGBA level can only be told apart by what was asked for.
   * glTexImage2D requires <internalformat> to equal <format>, so one GL enum
   * covers both. A 0 means the array's format was not specified through the GL
   * layer (glCopyTexImage2D takes its array from the framebuffer, which has no
   * <format> and <type> of its own) and then matches any other format. */
  uint32_t specified_internal_format_;
  uint32_t specified_type_;
};

struct sampler_2d {
  enum s2d_wrap wrap_s_, wrap_t_;           
  enum s2d_filter min_filter_;  /* any of s2d_filter */
  enum s2d_filter mag_filter_;  /* s2d_nearest, s2d_linear, no other */

  /* A sampler (texture) is complete if, when min_filter_
   * indicates mipmapping, all levels are filled and have the same components_
   * value (components_ maps directly onto opengl internalformat.)
   * Additionally, all mipmap levels should have bitmaps set, and appropriate
   * (positive) dimensions. 
   * If min_filter_ does not imply mip-mapping, then we should have a map
   * in mipmaps_[0] and it should be valid (positive dimensions, and have
   * bitmap_ specified.)
   * One of the six faces of a cube map is only complete when the cube map as a
   * whole is cube complete (all six faces agree on level zero), so for a face
   * this is a verdict about the whole texture.
   * See 3.7.10 Texture Completeness. */
  unsigned is_complete_:1;

  /* Indicates if the dimensions of level 0 (and by extension any other if
   * the texture is complete), if the dimensions of level 0 are a power of
   * 2. Need not be the same power (e.g. if width is 128 and height is 64,
   * this will be true.) */
  unsigned is_power_of_two_:1;

  /* Maximum number of mipmap levels available. This allows you to clamp
   * the number of mipmap levels while still mipmapping. Default is 1000,
   * models GL_TEXTURE_MAX_LEVEL and affects the "completeness" of a texture,
   * as well as how deep it will sample. */
  int max_mipmap_level_;

  int num_maps_;
  struct sampler_2d_map *mipmaps_;

  /* Number of mipmap levels, counted from level 0, that this sampler may
   * sample. Only the levels of the base mipmap chain take part in mipmap
   * selection: at most log2(max(width, height)) + 1 of them (ES 2.0 v2.0.25
   * 3.8.2). An application may specify images for levels above that without
   * the sampler being incomplete, and it may leave gaps between level 0 and
   * such an extra level, so num_maps_ is not a usable upper bound: the level
   * in the gap has no bitmap_.
   * 0 while the sampler is incomplete, 1 when the filter does not mipmap. */
  int num_chain_maps_;

  /* For a sampler that is one of the six faces of a cube map, the first of the
   * six face samplers of that cube map (all faces of a texture share one
   * array), NULL for a 2D sampler. A cube map is only usable when all six of
   * its faces together form a cube complete texture (ES 2.0 v2.0.25 3.7.10),
   * so a face cannot decide on its own whether it is complete. */
  struct sampler_2d *cube_map_faces_;

  /* Bumped whenever the pixel content of any mipmap level changes in place
   * (TexImage2D, TexSubImage2D, generate_mipmaps, ...). GPU backends that
   * cache an uploaded copy of the texture key their cache on this value so a
   * sub-image update (e.g. the NanoVG font atlas growing a glyph) re-uploads
   * instead of silently sampling stale pixels. */
  uint32_t content_revision_;

  /* list of all samplers part of the current evaluation, each sampler
   * contains the set of rows it is currently being evaluated by. */
  struct sampler_2d *runtime_active_sampler_chain_;
  uint32_t runtime_rows_;
  uint32_t last_row_;

  uint8_t tex_exec_[SL_EXEC_CHAIN_MAX_NUM_ROWS];
};

void sampler_2d_init(struct sampler_2d *s2d);
void sampler_2d_cleanup(struct sampler_2d *s2d);

int sampler_2d_set_storage(struct sampler_2d *s2d, int level, enum s2d_tex_components internal_format,
                           enum s2d_tex_components read_format, int width, int height);
int sampler_2d_set_specified_format(struct sampler_2d *s2d, int level, uint32_t internal_format, uint32_t type);
int sampler_2d_set_image(struct sampler_2d *s2d, int level, enum s2d_tex_components internal_format, int width, int height,
                         enum blitter_data_type src_datatype, void *src_data);
int sampler_2d_generate_mipmaps(struct sampler_2d *s2d);

void builtin_texture2D_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x);
void builtin_texture2D_bias_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x);
void builtin_texture2DProj_v3_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x);
void builtin_texture2DProj_v3_bias_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x);
void builtin_texture2DProj_v4_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x);
void builtin_texture2DProj_v4_bias_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x);
void builtin_texture2DLod_v2_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x);
void builtin_texture2DProjLod_v3_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x);
void builtin_texture2DProjLod_v4_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x);

void builtin_textureCube_v3_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x);
void builtin_textureCube_v3_bias_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x);
void builtin_textureCubeLod_v3_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x);

/* Call when the is_completeness_ flag might have changed (e.g. you changed something to a 
 * min/mag filter or a mipmap level or whatnot.) */
void sampler_2d_update_completeness(struct sampler_2d *s2d);

/* Call after changing wrap_s_/wrap_t_; the masks are applied unconditionally
 * at sample time, so a non-repeat wrap needs an all-ones mask. */
void sampler_2d_update_level_repetition_masks(struct sampler_2d *s2d);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SAMPLER_2D_H */

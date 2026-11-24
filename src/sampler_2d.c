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

/* Modified by Nat: reworked the sampler's completeness rules (the NPOT wrap and
 * filter requirements, the format/type each level was specified with, cube map
 * completeness across all six faces, and num_chain_maps_ so mipmap selection
 * ignores levels above the base chain); fixed REPEAT to wrap a negative
 * coordinate and MIRRORED_REPEAT to clamp; pinned a non-finite level of detail;
 * made an RGB array read as opaque through read_components_; took a cube map's
 * level of detail from the derivative of the interpolated direction; fixed the
 * finite difference that read past the coordinate column and the chain
 * continuation that masked away its own delta; added a vectorized RGBA8 REPEAT
 * fast path; zeroed new level storage and freed replaced storage;
 * AEX_SHOW_ORIGINAL_BUG reproduces the pre-fix wrap and chain behaviour (2026). */

#ifndef STDLIB_H_INCLUDED
#define STDLIB_H_INCLUDED
#include <stdlib.h>
#endif

#ifndef MATH_H_INCLUDED
#define MATH_H_INCLUDED
#include <math.h>
#endif

#ifndef STRING_H_INCLUDED
#define STRING_H_INCLUDED
#include <string.h>
#endif

#ifndef SL_DEFS_H_INCLUDED
#define SL_DEFS_H_INCLUDED
#include "sl_defs.h"
#endif

#ifndef SL_EXPR_H_INCLUDED
#define SL_EXPR_H_INCLUDED
#include "sl_expr.h"
#endif

#ifndef SL_EXECUTION_H_INCLUDED
#define SL_EXECUTION_H_INCLUDED
#include "sl_execution.h"
#endif

#ifndef SAMPLER_2D_H_INCLUDED
#define SAMPLER_2D_H_INCLUDED
#include "sampler_2d.h"
#endif

#ifndef BLITTER_H_INCLUDED
#define BLITTER_H_INCLUDED
#include "blitter.h"
#endif

#ifndef AEX_SIMD_SAMPLE_H_INCLUDED
#define AEX_SIMD_SAMPLE_H_INCLUDED
#include "aex_simd_sample.h"
#endif

/* Texel address. Rows are allocated 8-byte aligned, so the pitch is
 * num_bytes_per_bitmap_row_ and not always width_ * bpp. */
#define S2D_TEXEL(s2dm, bpp, s, t) \
  (((uint8_t * restrict)(s2dm)->bitmap_) + (s2dm)->num_bytes_per_bitmap_row_ * (size_t)(t) \
                                        + ((size_t)(bpp)) * (size_t)(s))

/* Continuation test for the 4-fragment sampler chain fast path. The mask must
 * apply only to the comparison, so that chain keeps the unmasked value of the
 * last processed row and its delta survives. Masking inside the assignment
 * zeroed the delta, which ended both the 4-fragment loop and the outer sampler
 * chain after two blocks (BUGREPORT-gradient-lut-stale-texel.md). */
#if ! defined( AEX_SHOW_ORIGINAL_BUG)
#define S2D_TEX_CHAIN_CONTINUE4( chain, row, column) \
   ((((chain) = *(uint32_t *)((column) + (row))) & 0xFFFFFF) == 0x010101)
#else
#define S2D_TEX_CHAIN_CONTINUE4( chain, row, column) \
   (((chain) = (*(uint32_t *)((column) + (row))) & 0xFFFFFF) == 0x010101)
#endif

void sampler_2d_init(struct sampler_2d *s2d) {
  /* Defaults as per ES 2.0 v2.0.25 3.7.12 Texture State (p.84) */
  s2d->wrap_s_ = s2d_repeat;
  s2d->wrap_t_ = s2d_repeat;
  s2d->min_filter_ = s2d_nearest_mipmap_linear;
  s2d->mag_filter_ = s2d_linear;
  s2d->max_mipmap_level_ = 1000;
  s2d->num_maps_ = 0;
  s2d->num_chain_maps_ = 0;
  s2d->cube_map_faces_ = NULL;
  s2d->mipmaps_ = NULL;
  s2d->is_complete_ = 0;
  s2d->is_power_of_two_ = 0;
  s2d->content_revision_ = 0;
  
  s2d->runtime_active_sampler_chain_ = NULL;
  s2d->runtime_rows_ = SL_EXEC_NO_CHAIN;
  s2d->last_row_ = SL_EXEC_NO_CHAIN;
}

void sampler_2d_cleanup(struct sampler_2d *s2d) {
  size_t n;
  for (n = 0; n < s2d->num_maps_; ++n) {
    struct sampler_2d_map *s2dm = s2d->mipmaps_ + n;
    free(s2dm->bitmap_);
  }
  if (s2d->mipmaps_) free(s2d->mipmaps_);
}

static int bitcount(uint32_t x) {
  int l0 = ((x & 0xAAAAAAAA) >> 1) + (x & 0x55555555);
  int l1 = ((l0 & 0xCCCCCCCC) >> 2) + (l0 & 0x33333333);
  int l2 = ((l1 & 0xF0F0F0F0) >> 4) + (l1 & 0x0F0F0F0F);
  int l3 = ((l2 & 0xFF00FF00) >> 8) + (l2 & 0x00FF00FF);
  int l4 = ((l3 & 0xFFFF0000) >> 16) + (l3 & 0x0000FFFF);
  return l4;
}

static int is_power_of_two(uint32_t x) {
  /* simple bitcount */
  return bitcount(x) == 1;
}

/* mersenne number is, for any n, the number (2**n)-1
 * not to be confused with mersenne primes which are a special case. */
static uint32_t next_greater_or_equal_mersenne_number(uint32_t x) {
  x |= x >> 1;
  x |= x >> 2;
  x |= x >> 4;
  x |= x >> 8;
  x |= x >> 16;
  return x;
}

static uint32_t isolate_msb(uint32_t x) {
  uint32_t y = next_greater_or_equal_mersenne_number(x);
  y = y & ~(y >> 1);
  return y;
}

void sampler_2d_update_level_repetition_masks(struct sampler_2d *s2d) {
  size_t n;
  
  for (n = 0; n < s2d->num_maps_; ++n) {
    if (s2d->wrap_s_ == s2d_repeat) {
      s2d->mipmaps_[n].repeat_mask_s_ = isolate_msb((uint32_t)s2d->mipmaps_[n].width_) - 1;
    }
    else {
      s2d->mipmaps_[n].repeat_mask_s_ = ~(uint32_t)0;
    }
    if (s2d->wrap_t_ == s2d_repeat) {
      s2d->mipmaps_[n].repeat_mask_t_ = isolate_msb((uint32_t)s2d->mipmaps_[n].height_) - 1;
    }
    else {
      s2d->mipmaps_[n].repeat_mask_t_ = ~(uint32_t)0;
    }
  }
}

/* True if both arrays were specified with the same format, internal format and
 * type, which is what completeness asks for (ES 2.0 v2.0.25 3.7.10). The
 * format and internal format are one and the same to glTexImage2D (it insists
 * <format> equals <internalformat>). A 0 in either array means it was not
 * specified through the GL layer -- glCopyTexImage2D takes its array from the
 * framebuffer and has no <format> and <type> of its own -- and matches. */
static int sampler_2d_specified_formats_match(const struct sampler_2d_map *a,
                                              const struct sampler_2d_map *b) {
  if (a->specified_internal_format_ && b->specified_internal_format_ &&
      (a->specified_internal_format_ != b->specified_internal_format_)) return 0;
  if (a->specified_type_ && b->specified_type_ &&
      (a->specified_type_ != b->specified_type_)) return 0;
  return 1;
}

/* ES 2.0 v2.0.25 3.7.10: a cube map is cube complete when the level zero arrays
 * of all six of its faces have identical, positive, square dimensions and were
 * specified with the same format, internal format and type. An incomplete cube
 * map is not sampled at all, on any of its faces, so each face has to consult
 * the other five before it can call itself complete. */
static int sampler_2d_cube_map_is_cube_complete(struct sampler_2d *s2d) {
  struct sampler_2d *faces = s2d->cube_map_faces_;
  const struct sampler_2d_map *face_0_l0 = NULL;
  int face;
  for (face = 0; face < 6; ++face) {
    struct sampler_2d *face_s2d = faces + face;
    const struct sampler_2d_map *l0;
    if (!face_s2d->num_maps_) return 0;
    l0 = face_s2d->mipmaps_;
    if ((l0->width_ <= 0) || (l0->width_ != l0->height_)) return 0;
    if (!face) {
      face_0_l0 = l0;
    }
    else if ((l0->width_ != face_0_l0->width_) ||
             !sampler_2d_specified_formats_match(l0, face_0_l0)) {
      return 0;
    }
  }
  return 1;
}

/* The number of mipmap levels this face may sample on its own account, or 0
 * when the face by itself is not complete (ES 2.0 v2.0.25 3.7.10). A cube map
 * face has to meet the cube map wide conditions on top of this, which is what
 * sampler_2d_update_completeness() adds. This deliberately consults no cached
 * completeness, so that it can be asked about another face of the cube map. */
static int sampler_2d_face_completeness(struct sampler_2d *s2d) {
  if (s2d->num_maps_ == 0) {
    return 0;
  }
  s2d->is_power_of_two_ = is_power_of_two((uint32_t)s2d->mipmaps_[0].width_) &&
                          is_power_of_two((uint32_t)s2d->mipmaps_[0].height_);

  /* ES 2.0 v2.0.25 3.8.2: a non-power-of-two texture is only complete with
   * CLAMP_TO_EDGE on both axes and a min filter that does not mipmap. The
   * repeat masks that sampler_2d_update_level_repetition_masks() derives are
   * Mersenne masks of the width, which are only meaningful for powers of two,
   * and ES 2.0 provides no way to specify the mip chain of an NPOT texture. */
  if (!s2d->is_power_of_two_) {
    if ((s2d->wrap_s_ != s2d_clamp_to_edge) ||
        (s2d->wrap_t_ != s2d_clamp_to_edge) ||
        ((s2d->min_filter_ != s2d_nearest) &&
         (s2d->min_filter_ != s2d_linear))) {
      return 0;
    }
  }

  if ((s2d->min_filter_ == s2d_nearest) ||
      (s2d->min_filter_ == s2d_linear)) {
    if ((s2d->mipmaps_[0].width_ > 0) &&
        (s2d->mipmaps_[0].height_ > 0) &&
        (s2d->mipmaps_[0].bitmap_ != NULL)) {
      /* A filter without mipmapping only ever samples level zero. */
      return 1;
    }
    return 0;
  }
  else if ((s2d->min_filter_ == s2d_nearest_mipmap_nearest) ||
           (s2d->min_filter_ == s2d_nearest_mipmap_linear) ||
           (s2d->min_filter_ == s2d_linear_mipmap_nearest) ||
           (s2d->min_filter_ == s2d_linear_mipmap_linear)) {
    size_t n;
    int current_width, current_height;
    current_width = s2d->mipmaps_[0].width_;
    current_height = s2d->mipmaps_[0].height_;
    if ((current_width <= 0) || (current_height <= 0) ||
        (s2d->mipmaps_[0].bitmap_ == NULL)) {
      return 0;
    }
    int maxwh = (current_width > current_height) ? current_width : current_height;
    float flg2_maxwh = floorf(log2f((float)maxwh));
    if (flg2_maxwh > (float)INT_MAX) {
      return 0;
    }
    int lg2_maxwh = (int)flg2_maxwh;
    int num_mipmaps_needed = lg2_maxwh + 1;

    if (num_mipmaps_needed > s2d->max_mipmap_level_) {
      num_mipmaps_needed = s2d->max_mipmap_level_ + 1;
    }

    if (num_mipmaps_needed > s2d->num_maps_) {
      return 0;
    }

    for (n = 1; n < num_mipmaps_needed; ++n) {
      current_width = (1 > current_width / 2) ? 1 : (current_width / 2);
      current_height = (1 > current_height / 2) ? 1 : (current_height / 2);
      if ((s2d->mipmaps_[n].width_ != current_width) ||
          (s2d->mipmaps_[n].height_ != current_height)) {
        return 0;
      }
      if (s2d->mipmaps_[n].components_ != s2d->mipmaps_[0].components_) {
        return 0;
      }
      if (!sampler_2d_specified_formats_match(s2d->mipmaps_ + n, s2d->mipmaps_)) {
        return 0;
      }
      if (s2d->mipmaps_[n].bitmap_ == NULL) {
        return 0;
      }
    }

    /* The levels that were just checked form the base mipmap chain and are the
     * only ones mipmap selection may sample. Levels at or above
     * num_mipmaps_needed are extras the application may have supplied; between
     * the chain and such an extra level there can be a level that was never
     * specified at all (dEQP's texture.completeness.cube.extra_level). */
    return num_mipmaps_needed;
  }

  /* Not a filter that can be used to sample at all. */
  return 0;
}

void sampler_2d_update_completeness(struct sampler_2d *s2d) {
  int num_chain_maps = sampler_2d_face_completeness(s2d);
  if (num_chain_maps && s2d->cube_map_faces_) {
    /* ES 2.0 v2.0.25 3.7.10: the cube map is usable when it is cube complete
     * and every one of its six faces is complete. An incomplete cube map is not
     * sampled on any of its faces, so each face has to look at the other five
     * to know whether it may be sampled. */
    int face;
    if (sampler_2d_cube_map_is_cube_complete(s2d)) {
      for (face = 0; face < 6; ++face) {
        if (!sampler_2d_face_completeness(s2d->cube_map_faces_ + face)) {
          num_chain_maps = 0;
          break;
        }
      }
    }
    else {
      num_chain_maps = 0;
    }
  }
  /* The levels of the base mipmap chain, see the field's comment in
   * sampler_2d.h. */
  s2d->num_chain_maps_ = num_chain_maps;
  s2d->is_complete_ = (num_chain_maps != 0);
}


/* Texel-space sample position in 8.8 fixed point for a coordinate that has
 * already been wrapped. A texel centre sits at u * size, so the half texel
 * offset puts the first and last sample half a texel inside the image
 * (ES 2.0 v2.0.25 3.7.7).
 *
 * A negative result is a position below the first texel centre. With wrap mode
 * REPEAT the image is periodic, so that position belongs to the last texel of
 * the row, one period further along in the image -- not to the first texel. The
 * repeat mask cannot recover this, because it is applied to the texel index and
 * not to the negative fixed point value, and converting the negative float to
 * an unsigned integer is undefined behaviour. CLAMP_TO_EDGE and MIRRORED_REPEAT
 * both clamp their coordinate inside the image, so the only negative that can
 * still appear there is a rounding artefact, and saturating it to the first
 * texel is what the clamp asks for. */
static uint32_t sampler_2d_texel_position_fp8(enum s2d_wrap wrap, float c, int size) {
  float fp8 = c * (float) size * 256.f - 128.f;

  if (fp8 < 0.f) {
    fp8 = (wrap == s2d_repeat) ? fp8 + (float) size * 256.f : 0.f;
  }
  return (uint32_t) fp8;
}

/* Mirrors a texture coordinate about the texel grid and clamps the result the
 * way CLAMP_TO_EDGE does, which is what ES 2.0 v2.0.25 3.7.6 prescribes for
 * wrap mode MIRRORED_REPEAT ("the mirrored coordinate is then clamped as
 * described above for wrap mode CLAMP_TO_EDGE"). The clamp is not optional: a
 * coordinate at or past the far edge of the texture mirrors onto exactly 1.0,
 * from which the texel index floor(c * size) comes out as size -- one past the
 * last texel of the row. The repeat mask cannot fold that back because it is
 * only a Mersenne mask for wrap mode REPEAT. */
static float sampler_2d_mirrored_coordinate(float c, int size) {
  float floared = floorf(c);
  float fract = c - floared;
  float min = 1.f / (2.f * (float) size);
  float max = 1.f - min;

  c = (1 & (int64_t) floared) ? (1.f - fract) : fract;
  return (c < min) ? min : ((c > max) ? max : c);
}

/* The highest mipmap level that may be sampled. Levels above the base mipmap
 * chain are ignored by mipmap selection even when they hold an image, and
 * num_maps_ - 1 can point at a level that was never specified at all when such
 * an extra level exists (see num_chain_maps_ in sampler_2d.h). */
static int sampler_2d_last_sampled_level(struct sampler_2d *s2d) {
  return (s2d->num_chain_maps_ > 0) ? s2d->num_chain_maps_ - 1 : 0;
}

static void texture2D(float *prgba, struct sampler_2d *s2d, float s, float t, float lg2) {
  if (!s2d->is_complete_ || !s2d->num_maps_) {
    prgba[0] = prgba[1] = prgba[2] = 0.f;
    prgba[3] = 1.f;
    return;
  }
  /* The level of detail is a per-quad derivative estimate, so it can come out
   * infinite or NaN when the texture coordinates are not finite or when the
   * neighbouring fragment data is unusable. The mipmap selection below turns it
   * into an int, which is undefined for those values and can index a mipmap
   * that does not exist, so pin it down to a finite level first. A detail of
   * zero or less means magnification (level 0) and an absurdly large one means
   * the coarsest level, which is what the two comparisons pick for the
   * infinities anyway. */
  if (!(lg2 > 0.f)) {
    lg2 = 0.f;
  }
  else if (lg2 > (float)SAMPLER_2D_MAX_NUM_MIPMAPS) {
    lg2 = (float)SAMPLER_2D_MAX_NUM_MIPMAPS;
  }
  /* c as meant in section 3.7.8 texture magnification (OpenGL ES 2.0 full spec v2.0.25 page 82) */
  float c;
  if ((s2d->mag_filter_ == s2d_linear) &&
      ((s2d->min_filter_ == s2d_nearest_mipmap_nearest) ||
       (s2d->min_filter_ == s2d_nearest_mipmap_linear))) {
    c = 0.5f;
  }
  else {
    c = 0.f;
  }

  enum s2d_filter filter;
  if (lg2 > c) {
    /* Minification filter */
    filter = s2d->min_filter_;
  }
  else {
    /* Magnification filter */
    filter = s2d->mag_filter_;
  }

  if ((filter == s2d_nearest) || 
      (filter == s2d_nearest_mipmap_nearest) || 
      (filter == s2d_nearest_mipmap_linear)) {
    int num_levels = 1;
    struct sampler_2d_map *s2dm_levels[2] = {NULL, NULL};
    struct sampler_2d_map *s2dm;
    uint32_t tau1_fract = 0;
    uint32_t tau2_fract = 0;
    uint64_t reds[2], greens[2], blues[2], alphas[2];
    if (filter == s2d_nearest) {
      s2dm_levels[0] = s2d->mipmaps_;
      num_levels = 1;
    }
    else if (filter == s2d_nearest_mipmap_nearest) {
      int last_mipmap = sampler_2d_last_sampled_level(s2d);
      int nearest_mipmap = (lg2 <= 0.5f) ? 0 : (lg2 > (0.5f + (float)last_mipmap)) ? last_mipmap : ((int)(ceilf(lg2 + 0.5f)) - 1);
      s2dm_levels[0] = s2d->mipmaps_ + nearest_mipmap;
      num_levels = 1;
    }
    else if (filter == s2d_nearest_mipmap_linear) {
      int last_mipmap = sampler_2d_last_sampled_level(s2d);
      float ffloor_lg2 = floorf(lg2);
      float ffract_lg2 = lg2 - ffloor_lg2;
      int floor_lg2 = (int)ffloor_lg2;
      int d1_mipmap = (floor_lg2 >= last_mipmap) ? last_mipmap : floor_lg2;
      int d2_mipmap = (floor_lg2 >= last_mipmap) ? last_mipmap : d1_mipmap + 1;
      struct sampler_2d_map *s2d1m = s2d->mipmaps_ + d1_mipmap;
      struct sampler_2d_map *s2d2m = s2d->mipmaps_ + d2_mipmap;
      tau2_fract = (uint32_t)(256.f * ffract_lg2);
      tau1_fract = 256 - tau2_fract;
      s2dm_levels[0] = s2d1m;
      s2dm_levels[1] = s2d2m;
      num_levels = 2;
    }
    int level;
    for (level = 0; level < num_levels; ++level) {
      s2dm = s2dm_levels[level];
      float sm = s, tm = t;
      switch (s2d->wrap_s_) {
        case s2d_clamp_to_edge: {
          float min_fs = 1 / (2.f * (float)(s2dm->width_));
          float max_fs = 1.f - min_fs;
          sm = (sm < min_fs) ? min_fs : ((sm > max_fs) ? max_fs : sm);
          break;
        }
        case s2d_repeat: {
#if ! defined( AEX_SHOW_ORIGINAL_BUG)
          /* Wrap negative values into [0,1) before converting to an unsigned
           * texel index. The mask only folds indices that are already
           * non-negative, and converting a negative float to uint32_t is
           * undefined behavior. */
          sm = sm - floorf( sm);
#else
          /* Pre-fix: leave as-is, the repeat mask "took care of it". */
#endif
          break;
        }
        case s2d_mirrored_repeat: {
          sm = sampler_2d_mirrored_coordinate(sm, s2dm->width_);
          break;
        }
      }
      uint32_t tex_s = (uint32_t)(sm * s2dm->width_) & s2dm->repeat_mask_s_;

      switch (s2d->wrap_t_) {
        case s2d_clamp_to_edge: {
          float min_ft = 1 / (2.f * (float)(s2dm->height_));
          float max_ft = 1.f - min_ft;
          tm = (tm < min_ft) ? min_ft : ((tm > max_ft) ? max_ft : tm);
          break;
        }
        case s2d_repeat: {
          tm = tm - floorf( tm);
          break;
        }
        case s2d_mirrored_repeat: {
          tm = sampler_2d_mirrored_coordinate(tm, s2dm->height_);
          break;
        }
      }
      /* Flip Y axis as we do this */
      uint32_t tex_t = s2dm->height_ - ((uint32_t)(tm * s2dm->height_) & s2dm->repeat_mask_t_) - 1;

      /* Load texel at tex_s and tex_t */
      switch (s2dm->components_) {
        case s2d_alpha:
          alphas[level] = *S2D_TEXEL(s2dm, 1, tex_s, tex_t);
          break;
          break;
        case s2d_luminance:
          reds[level] = *S2D_TEXEL(s2dm, 1, tex_s, tex_t);
          break;
        case s2d_luminance_alpha: {
          uint8_t *restrict ptexel = S2D_TEXEL(s2dm, 2, tex_s, tex_t);
          reds[level]   = ptexel[0];
          alphas[level] = ptexel[1];
          break;
        }
        case s2d_rgb: {
          uint8_t *restrict ptexel = S2D_TEXEL(s2dm, 3, tex_s, tex_t);
          reds[level]   = ptexel[0];
          greens[level] = ptexel[1];
          blues[level]  = ptexel[2];
          break;
        }
        case s2d_rgba: {
          uint8_t *restrict ptexel = S2D_TEXEL(s2dm, 4, tex_s, tex_t);
          reds[level]   = ptexel[0];
          greens[level] = ptexel[1];
          blues[level]  = ptexel[2];
          alphas[level] = ptexel[3];
          break;
        }
      }
    }
    if ((filter == s2d_nearest) ||
        (filter == s2d_nearest_mipmap_nearest)) {
      /* ES 2.0 table 3.12 (3.8.2): LUMINANCE expands to (L,L,L,1),
       * LUMINANCE_ALPHA to (L,L,L,A), ALPHA to (0,0,0,A). Same in the three
       * sibling switches below. The expansion follows the format the array
       * reads as, not the storage layout, so an RGB array ignores its stored
       * alpha. */
      switch (s2dm_levels[0]->read_components_) {
        case s2d_alpha:
          prgba[0] = 0.f;
          prgba[1] = 0.f;
          prgba[2] = 0.f;
          prgba[3] = ((float)alphas[0]) / 255.f;
          break;
        case s2d_luminance:
          prgba[0] = ((float)reds[0]) / 255.f;
          prgba[1] = prgba[2] = prgba[0];
          prgba[3] = 1.f;
          break;
        case s2d_luminance_alpha: {
          prgba[0] = ((float)reds[0]) / 255.f;
          prgba[1] = prgba[2] = prgba[0];
          prgba[3] = ((float)alphas[0]) / 255.f;
          break;
        }
        case s2d_rgb: {
          prgba[0] = ((float)reds[0]) / 255.f;
          prgba[1] = ((float)greens[0]) / 255.f;
          prgba[2] = ((float)blues[0]) / 255.f;
          prgba[3] = 1.f;
          break;
        }
        case s2d_rgba: {
          prgba[0] = ((float)reds[0]) / 255.f;
          prgba[1] = ((float)greens[0]) / 255.f;
          prgba[2] = ((float)blues[0]) / 255.f;
          prgba[3] = ((float)alphas[0]) / 255.f;
          break;
        }
      }
    }
    else if (filter == s2d_nearest_mipmap_linear) {
      switch (s2dm_levels[0]->read_components_) {
        case s2d_alpha:
          prgba[0] = 0.f;
          prgba[1] = 0.f;
          prgba[2] = 0.f;
          prgba[3] = ((float)(alphas[0] * tau1_fract + alphas[1] * tau2_fract)) / (256.f * 255.f);
          break;
        case s2d_luminance:
          prgba[0] = ((float)(reds[0] * tau1_fract + reds[1] * tau2_fract)) / (256.f * 255.f);
          prgba[1] = prgba[2] = prgba[0];
          prgba[3] = 1.f;
          break;
        case s2d_luminance_alpha: {
          prgba[0] = ((float)(reds[0] * tau1_fract + reds[1] * tau2_fract)) / (256.f * 255.f);
          prgba[1] = prgba[2] = prgba[0];
          prgba[3] = ((float)(alphas[0] * tau1_fract + alphas[1] * tau2_fract)) / (256.f * 255.f);
          break;
        }
        case s2d_rgb: {
          prgba[0] = ((float)(reds[0] * tau1_fract + reds[1] * tau2_fract)) / (256.f * 255.f);
          prgba[1] = ((float)(greens[0] * tau1_fract + greens[1] * tau2_fract)) / (256.f * 255.f);
          prgba[2] = ((float)(blues[0] * tau1_fract + blues[1] * tau2_fract)) / (256.f * 255.f);
          prgba[3] = 1.f;
          break;
        }
        case s2d_rgba: {
          prgba[0] = ((float)(reds[0] * tau1_fract + reds[1] * tau2_fract)) / (256.f * 255.f);
          prgba[1] = ((float)(greens[0] * tau1_fract + greens[1] * tau2_fract)) / (256.f * 255.f);
          prgba[2] = ((float)(blues[0] * tau1_fract + blues[1] * tau2_fract)) / (256.f * 255.f);
          prgba[3] = ((float)(alphas[0] * tau1_fract + alphas[1] * tau2_fract)) / (256.f * 255.f);
          break;
        }
      }
    }
  }
  else if ((filter == s2d_linear) || 
           (filter == s2d_linear_mipmap_nearest) ||
           (filter == s2d_linear_mipmap_linear)) {
    int num_levels = 1;
    struct sampler_2d_map *s2dm_levels[2] = {NULL, NULL};
    struct sampler_2d_map *s2dm;
    uint32_t tau1_fract = 0;
    uint32_t tau2_fract = 0;
    uint64_t reds[2], greens[2], blues[2], alphas[2];
    if (filter == s2d_linear) {
      s2dm_levels[0] = s2d->mipmaps_;
      num_levels = 1;
    }
    if (filter == s2d_linear_mipmap_nearest) {
      int last_mipmap = sampler_2d_last_sampled_level(s2d);
      int nearest_mipmap = (lg2 <= 0.5f) ? 0 : (lg2 > (0.5f + (float)last_mipmap)) ? last_mipmap : ((int)(ceilf(lg2 + 0.5f)) - 1);
      s2dm_levels[0] = s2d->mipmaps_ + nearest_mipmap;
      num_levels = 1;
    }
    else if (filter == s2d_linear_mipmap_linear) {
      int last_mipmap = sampler_2d_last_sampled_level(s2d);
      float ffloor_lg2 = floorf(lg2);
      float ffract_lg2 = lg2 - ffloor_lg2;
      int floor_lg2 = (int)ffloor_lg2;
      int d1_mipmap = (floor_lg2 >= last_mipmap) ? last_mipmap : floor_lg2;
      int d2_mipmap = (floor_lg2 >= last_mipmap) ? last_mipmap : d1_mipmap + 1;
      struct sampler_2d_map *s2d1m = s2d->mipmaps_ + d1_mipmap;
      struct sampler_2d_map *s2d2m = s2d->mipmaps_ + d2_mipmap;
      tau2_fract = (uint32_t)(256.f * ffract_lg2);
      tau1_fract = 256 - tau2_fract;
      s2dm_levels[0] = s2d1m;
      s2dm_levels[1] = s2d2m;
      num_levels = 2;
    }


    int level;
    for (level = 0; level < num_levels; ++level) {
      s2dm = s2dm_levels[level];
      float sm = s, tm = t;

      switch (s2d->wrap_s_) {
        case s2d_clamp_to_edge: {
          float min_fs = 1 / (2.f * (float)(s2dm->width_));
          float max_fs = 1.f - min_fs;
          sm = (sm < min_fs) ? min_fs : ((sm > max_fs) ? max_fs : sm);
          break;
        }
        case s2d_repeat: {
          /* Wrap negative values into [0,1) before the fp8 conversion. The
           * repeat mask is applied afterwards and only folds non-negative
           * indices, and converting a negative float to an unsigned integer is
           * undefined behaviour. */
          sm = sm - floorf( sm);
          break;
        }
        case s2d_mirrored_repeat: {
          sm = sampler_2d_mirrored_coordinate(sm, s2dm->width_);
          break;
        }
      }
      /* Note the -128: we have the texel center at (0.5, 0.5) but need
       * to offset it to (0,0) so we can range the linear interpolation from
       * 0 to 1 in terms of sub-texel coordinates; this is not the case for
       * the nearest filter, only linear. Same for t coordinate. */
      uint32_t tex_s_fp8 = sampler_2d_texel_position_fp8(s2d->wrap_s_, sm, s2dm->width_);
      uint32_t tex_s0 = (tex_s_fp8 >> 8) & s2dm->repeat_mask_s_;
      uint32_t tex_s1 = (tex_s0 + 1) & s2dm->repeat_mask_s_;
      uint32_t tex_s1_fract = tex_s_fp8 & 255;
      uint32_t tex_s0_fract = 256 - tex_s1_fract;

      switch (s2d->wrap_t_) {
        case s2d_clamp_to_edge: {
          float min_ft = 1 / (2.f * (float)(s2dm->height_));
          float max_ft = 1.f - min_ft;
          tm = (tm < min_ft) ? min_ft : ((tm > max_ft) ? max_ft : tm);
          break;
        }
        case s2d_repeat: {
#if ! defined( AEX_SHOW_ORIGINAL_BUG)
          /* The linear filter flips T into 1 - tm before addressing the
           * texel, so wrap here rather than relying on the repeat mask.
           * Otherwise negative t values clamp to the first row. */
          tm = tm - floorf( tm);
#else
          /* Pre-fix: leave as-is, the repeat mask "took care of it". */
#endif
          break;
        }
        case s2d_mirrored_repeat: {
          tm = sampler_2d_mirrored_coordinate(tm, s2dm->height_);
          break;
        }
      }

      /* Flip Y axis as we do this */
      uint32_t tex_t_fp8 = sampler_2d_texel_position_fp8(s2d->wrap_t_, 1.f - tm, s2dm->height_);
      uint32_t tex_t0 = (tex_t_fp8 >> 8) & s2dm->repeat_mask_t_;
      uint32_t tex_t1 = (tex_t0 + 1) & s2dm->repeat_mask_t_;
      uint32_t tex_t1_fract = tex_t_fp8 & 255;
      uint32_t tex_t0_fract = 256 - tex_t1_fract;

      /* Prepare for bilinear filtering
       * range tex_st_XX_fract is 0..65536,
       * tex_st_00_fract + tex_st_01_fract + tex_st_10_fract + tex_st_11_fract = 65536
       */
      uint32_t tex_st_00_fract = tex_s0_fract * tex_t0_fract;
      uint32_t tex_st_01_fract = tex_s0_fract * tex_t1_fract;
      uint32_t tex_st_10_fract = tex_s1_fract * tex_t0_fract;
      uint32_t tex_st_11_fract = tex_s1_fract * tex_t1_fract;

      /* Load texel at tex_s and tex_t */
      switch (s2dm_levels[0]->components_) {
        case s2d_alpha: {
          uint32_t tex = *S2D_TEXEL(s2dm, 1, tex_s0, tex_t0) * tex_st_00_fract
                       + *S2D_TEXEL(s2dm, 1, tex_s0, tex_t1) * tex_st_01_fract
                       + *S2D_TEXEL(s2dm, 1, tex_s1, tex_t0) * tex_st_10_fract
                       + *S2D_TEXEL(s2dm, 1, tex_s1, tex_t1) * tex_st_11_fract;
          alphas[level] = tex;
          break;
        }
        case s2d_luminance: {
          uint32_t tex = *S2D_TEXEL(s2dm, 1, tex_s0, tex_t0) * tex_st_00_fract
                       + *S2D_TEXEL(s2dm, 1, tex_s0, tex_t1) * tex_st_01_fract
                       + *S2D_TEXEL(s2dm, 1, tex_s1, tex_t0) * tex_st_10_fract
                       + *S2D_TEXEL(s2dm, 1, tex_s1, tex_t1) * tex_st_11_fract;
          reds[level] = tex;
          break;
        }
        case s2d_luminance_alpha: {
          uint8_t * restrict ptex00 = S2D_TEXEL(s2dm, 2, tex_s0, tex_t0);
          uint8_t * restrict ptex01 = S2D_TEXEL(s2dm, 2, tex_s0, tex_t1);
          uint8_t * restrict ptex10 = S2D_TEXEL(s2dm, 2, tex_s1, tex_t0);
          uint8_t * restrict ptex11 = S2D_TEXEL(s2dm, 2, tex_s1, tex_t1);

          uint32_t lum_tex = ptex00[0] * tex_st_00_fract
                           + ptex01[0] * tex_st_01_fract
                           + ptex10[0] * tex_st_10_fract
                           + ptex11[0] * tex_st_11_fract;

          uint32_t alpha_tex = ptex00[1] * tex_st_00_fract
                             + ptex01[1] * tex_st_01_fract
                             + ptex10[1] * tex_st_10_fract
                             + ptex11[1] * tex_st_11_fract;

          reds[level] = lum_tex;
          alphas[level] = alpha_tex;
          break;
        }
        case s2d_rgb: {
          uint8_t *restrict ptex00 = S2D_TEXEL(s2dm, 3, tex_s0, tex_t0);
          uint8_t *restrict ptex01 = S2D_TEXEL(s2dm, 3, tex_s0, tex_t1);
          uint8_t *restrict ptex10 = S2D_TEXEL(s2dm, 3, tex_s1, tex_t0);
          uint8_t *restrict ptex11 = S2D_TEXEL(s2dm, 3, tex_s1, tex_t1);

          uint32_t red_tex = ptex00[0] * tex_st_00_fract
                           + ptex01[0] * tex_st_01_fract
                           + ptex10[0] * tex_st_10_fract
                           + ptex11[0] * tex_st_11_fract;

          uint32_t green_tex = ptex00[1] * tex_st_00_fract
                             + ptex01[1] * tex_st_01_fract
                             + ptex10[1] * tex_st_10_fract
                             + ptex11[1] * tex_st_11_fract;

          uint32_t blue_tex = ptex00[2] * tex_st_00_fract
                            + ptex01[2] * tex_st_01_fract
                            + ptex10[2] * tex_st_10_fract
                            + ptex11[2] * tex_st_11_fract;

          reds[level] = red_tex;
          greens[level] = green_tex;
          blues[level] = blue_tex;
          break;
        }
        case s2d_rgba: {
          uint8_t *restrict ptex00 = S2D_TEXEL(s2dm, 4, tex_s0, tex_t0);
          uint8_t *restrict ptex01 = S2D_TEXEL(s2dm, 4, tex_s0, tex_t1);
          uint8_t *restrict ptex10 = S2D_TEXEL(s2dm, 4, tex_s1, tex_t0);
          uint8_t *restrict ptex11 = S2D_TEXEL(s2dm, 4, tex_s1, tex_t1);

          uint32_t red_tex = ptex00[0] * tex_st_00_fract
                           + ptex01[0] * tex_st_01_fract
                           + ptex10[0] * tex_st_10_fract
                           + ptex11[0] * tex_st_11_fract;

          uint32_t green_tex = ptex00[1] * tex_st_00_fract
                             + ptex01[1] * tex_st_01_fract
                             + ptex10[1] * tex_st_10_fract
                             + ptex11[1] * tex_st_11_fract;

          uint32_t blue_tex = ptex00[2] * tex_st_00_fract
                            + ptex01[2] * tex_st_01_fract
                            + ptex10[2] * tex_st_10_fract
                            + ptex11[2] * tex_st_11_fract;

          uint32_t alpha_tex = ptex00[3] * tex_st_00_fract
                             + ptex01[3] * tex_st_01_fract
                             + ptex10[3] * tex_st_10_fract
                             + ptex11[3] * tex_st_11_fract;

          reds[level] = red_tex;
          greens[level] = green_tex;
          blues[level] = blue_tex;
          alphas[level] = alpha_tex;
          break;
        }
      }
    }
    if ((filter == s2d_linear) ||
        (filter == s2d_linear_mipmap_nearest)) {
      /* bilinear mixing means the magnitude is 65536 (see comment above) more */
      switch (s2dm_levels[0]->read_components_) {
        case s2d_alpha:
          prgba[0] = 0.f;
          prgba[1] = 0.f;
          prgba[2] = 0.f;
          prgba[3] = ((float)alphas[0]) / (65536.f * 255.f);
          break;
        case s2d_luminance:
          prgba[0] = ((float)reds[0]) / (65536.f * 255.f);
          prgba[1] = prgba[2] = prgba[0];
          prgba[3] = 1.f;
          break;
        case s2d_luminance_alpha: {
          prgba[0] = ((float)reds[0]) / (65536.f * 255.f);
          prgba[1] = prgba[2] = prgba[0];
          prgba[3] = ((float)alphas[0]) / (65536.f * 255.f);
          break;
        }
        case s2d_rgb: {
          prgba[0] = ((float)reds[0]) / (65536.f * 255.f);
          prgba[1] = ((float)greens[0]) / (65536.f * 255.f);
          prgba[2] = ((float)blues[0]) / (65536.f * 255.f);
          prgba[3] = 1.f;
          break;
        }
        case s2d_rgba: {
          prgba[0] = ((float)reds[0]) / (65536.f * 255.f);
          prgba[1] = ((float)greens[0]) / (65536.f * 255.f);
          prgba[2] = ((float)blues[0]) / (65536.f * 255.f);
          prgba[3] = ((float)alphas[0]) / (65536.f * 255.f);
          break;
        }
      }
    }
    else if (filter == s2d_linear_mipmap_linear) {
      /* trilinear mixing means the magnitude is 65336 x 256 = 16777216. */
      switch (s2dm_levels[0]->read_components_) {
        case s2d_alpha:
          prgba[0] = 0.f;
          prgba[1] = 0.f;
          prgba[2] = 0.f;
          prgba[3] = ((float)(alphas[0] * tau1_fract + alphas[1] * tau2_fract)) / (16777216.f * 255.f);
          break;
        case s2d_luminance:
          prgba[0] = ((float)(reds[0] * tau1_fract + reds[1] * tau2_fract)) / (16777216.f * 255.f);
          prgba[1] = prgba[2] = prgba[0];
          prgba[3] = 1.f;
          break;
        case s2d_luminance_alpha: {
          prgba[0] = ((float)(reds[0] * tau1_fract + reds[1] * tau2_fract)) / (16777216.f * 255.f);
          prgba[1] = prgba[2] = prgba[0];
          prgba[3] = ((float)(alphas[0] * tau1_fract + alphas[1] * tau2_fract)) / (16777216.f * 255.f);
          break;
        }
        case s2d_rgb: {
          prgba[0] = ((float)(reds[0] * tau1_fract + reds[1] * tau2_fract)) / (16777216.f * 255.f);
          prgba[1] = ((float)(greens[0] * tau1_fract + greens[1] * tau2_fract)) / (16777216.f * 255.f);
          prgba[2] = ((float)(blues[0] * tau1_fract + blues[1] * tau2_fract)) / (16777216.f * 255.f);
          prgba[3] = 1.f;
          break;
        }
        case s2d_rgba: {
          prgba[0] = ((float)(reds[0] * tau1_fract + reds[1] * tau2_fract)) / (16777216.f * 255.f);
          prgba[1] = ((float)(greens[0] * tau1_fract + greens[1] * tau2_fract)) / (16777216.f * 255.f);
          prgba[2] = ((float)(blues[0] * tau1_fract + blues[1] * tau2_fract)) / (16777216.f * 255.f);
          prgba[3] = ((float)(alphas[0] * tau1_fract + alphas[1] * tau2_fract)) / (16777216.f * 255.f);
          break;
        }
      }
    }
  }
}

struct sampler_2d *split_execution_chains_to_cubemap_sampler_tex_chains(struct sl_execution *exec, int exec_chain, 
                                                                        void *restrict *restrict cubemap_sampler_column,
                                                                        float *restrict coord_column_s,
                                                                        float *restrict coord_column_t,
                                                                        float *restrict coord_column_r,
                                                                        float *restrict flat_s_column,
                                                                        float *restrict flat_t_column,
                                                                        float *restrict lod_column) {
  uint8_t *restrict chain_column = exec->exec_chain_reg_;
  uint32_t row = exec_chain;
  struct sampler_2d *samplers = NULL;

  /* Split the rows to each sampler, we want to evaluate all rows such that the sampler is held
   * constant. */
  uint8_t delta;
  do {
    delta = chain_column[row];

    /* Each pointer in the cubemap_sampler_column points to the first element of an array of 6
     * sampler_2d's, one for each face of the cube. */
    struct sampler_2d *s2d = cubemap_sampler_column[row];

    float s, t, r;
    float abs_s, abs_t, abs_r;
    s = coord_column_s[row];
    t = coord_column_t[row];
    r = coord_column_r[row];
    abs_s = fabsf(s);
    abs_t = fabsf(t);
    abs_r = fabsf(r);
    float sc, tc, ma;
    /* Find dominant, prefer X over Y, Y over Z in case of equality */
    if (abs_s >= abs_t) {
      if (abs_s >= abs_r) {
        /* s (X) dominant */
        if (s >= 0.f) {
          /* +x */
          s2d = s2d + 0;
          sc = -r;
          tc = -t;
          ma = s;
        }
        else {
          /* -x */
          s2d = s2d + 1;
          sc = r;
          tc = -t;
          ma = -s;
        }
      }
      else {
        /* r (Z) dominant */
        if (r >= 0.f) {
          /* +z */
          s2d = s2d + 4;
          sc = s;
          tc = -t;
          ma = r;
        }
        else {
          /* -z */
          s2d = s2d + 5;
          sc = -s;
          tc = -t;
          ma = -r;
        }
      }
    }
    else if (abs_t >= abs_r) {
      /* t (Y) dominant */
      if (t >= 0.f) {
        /* +y */
        s2d = s2d + 2;
        sc = s;
        tc = r;
        ma = t;
      }
      else {
        /* -y */
        s2d = s2d + 3;
        sc = s;
        tc = -r;
        ma = -t;
      }
    }
    else {
      /* r (Z) dominant */
      if (r >= 0.f) {
        /* +z */
        s2d = s2d + 4;
        sc = s;
        tc = -t;
        ma = r;
      }
      else {
        /* -z */
        s2d = s2d + 5;
        sc = -s;
        tc = -t;
        ma = -r;
      }
    }
    if (ma) {
      flat_s_column[row] = .5f * (sc/ma + 1.f);
      flat_t_column[row] = .5f * (tc/ma + 1.f);
    }

    /* Mipmap level of detail for the cube map.
     *
     * The face coordinates that go into flat_s/flat_t are the projected
     * (sc/ma, tc/ma), and those are not differentiable across a change of
     * face. A face that is smaller than the viewport has its interpolated
     * direction overhang +-1 by half a pixel at the outer ring, which puts
     * the outermost fragments half a pixel into the neighbouring face -- and
     * into the same 2x2 fragment block as fragments that are not. A finite
     * difference of the projected coordinates across such a block jumps by
     * about a whole face and drives the level of detail to the coarsest
     * mipmap, which is how dEQP-GLES2 texture.size.cube.*_mipmap and
     * texture.mipmap.cube.* fail on the outer ring of every face.
     *
     * The derivative of the interpolated direction has no such
     * discontinuity: over the quad it is the same affine function of the
     * screen position, face changes included. So take the level from there
     * and apply the derivative of the face projection analytically -- the
     * quotient rule of ES 2.0 v2.0.25 3.7.8, which is what the dEQP
     * reference does in computeCubeLodFromDerivates. The second and third
     * fragment of the block are read for the derivative even when they are
     * masked; they are still the extrapolated direction, which is exactly
     * what the derivative of the interpolated direction is there.
     *
     * sc/ma is 2 * flat_s - 1, so this differentiates the same quantity the
     * lookup would, only with the projection kept outside the finite
     * difference where it belongs. */
    /* Only a complete face has a level zero to take the size from, and only a
     * complete face's level is ever looked at (texture_2D_lookup_impl() samples
     * cube_lod_column only under is_complete_); an incomplete cube map is
     * sampled as the incomplete texture, (0,0,0,1), whatever face the
     * direction lands on. dEQP's texture.completeness.cube.missing_level_1_pos_y
     * leaves one face's level 1 unspecified, which makes the whole cube map
     * incomplete and used to segfault here on that face's absent level 0. */
    if (lod_column && s2d->is_complete_) {
      int face_ndx = (int) (s2d - (struct sampler_2d *) cubemap_sampler_column[row]);
      int ma_ndx, s_ndx, t_ndx;
      uint32_t block = row & ~3u;
      const float *dir[3];
      float sc_cur, tc_cur, ma_cur;
      float sc_dx, tc_dx, ma_dx;
      float sc_dy, tc_dy, ma_dy;

      /* Which direction component is the major one, and which two are the
       * face's s and t, as in the cube map table of ES 2.0 v2.0.25 3.7.8.
       * The face index is the index into the array of six sampler_2d in the
       * order of gl_es2_texture_cube_map_positive_x .. _negative_z, so the
       * two x faces are 0 and 1, the y faces 2 and 3, the z faces 4 and 5.
       * Signs do not matter: sc and its derivative share one, and the
       * quotient rule's result is squared. */
      switch (face_ndx) {
        case 0: case 1: ma_ndx = 0; s_ndx = 2; t_ndx = 1; break;
        case 2: case 3: ma_ndx = 1; s_ndx = 0; t_ndx = 2; break;
        default:        ma_ndx = 2; s_ndx = 0; t_ndx = 1; break;
      }

      dir[0] = coord_column_s;
      dir[1] = coord_column_t;
      dir[2] = coord_column_r;

      ma_cur = fabsf( dir[ma_ndx][row]);
      sc_cur = dir[s_ndx][row];
      tc_cur = dir[t_ndx][row];
      sc_dx = dir[s_ndx][block + 1] - dir[s_ndx][block];
      tc_dx = dir[t_ndx][block + 1] - dir[t_ndx][block];
      ma_dx = fabsf( dir[ma_ndx][block + 1] - dir[ma_ndx][block]);
      sc_dy = dir[s_ndx][block + 2] - dir[s_ndx][block];
      tc_dy = dir[t_ndx][block + 2] - dir[t_ndx][block];
      ma_dy = fabsf( dir[ma_ndx][block + 2] - dir[ma_ndx][block]);

      if (ma_cur > 0.f) {
        float k = 0.5f * (float) s2d->mipmaps_[0].width_ / (ma_cur * ma_cur);
        float dudx = k * (sc_dx * ma_cur - sc_cur * ma_dx);
        float dvdx = k * (tc_dx * ma_cur - tc_cur * ma_dx);
        float dudy = k * (sc_dy * ma_cur - sc_cur * ma_dy);
        float dvdy = k * (tc_dy * ma_cur - tc_cur * ma_dy);
        float dsq_x = dudx * dudx + dvdx * dvdx;
        float dsq_y = dudy * dudy + dvdy * dvdy;

        lod_column[row] = 0.5f * log2f( dsq_x > dsq_y ? dsq_x : dsq_y);
      }
      else {
        lod_column[row] = 0.f;
      }
    }

    if (s2d) {
      uint8_t *restrict tex_chain_column = s2d->tex_exec_;

      if (s2d->last_row_ != SL_EXEC_NO_CHAIN) {
        tex_chain_column[s2d->last_row_] = row - s2d->last_row_;
        s2d->last_row_ = row;
      }
      else {
        s2d->runtime_rows_ = row;
        s2d->last_row_ = row;
        if (samplers) {
          s2d->runtime_active_sampler_chain_ = samplers->runtime_active_sampler_chain_;
          samplers->runtime_active_sampler_chain_ = s2d;
        }
        else {
          s2d->runtime_active_sampler_chain_ = s2d;
        }
        samplers = s2d;
      }
    }

    row += delta;
  } while (delta);

  return samplers;
}

struct sampler_2d *split_execution_chains_to_sampler_tex_chains(struct sl_execution *exec, int exec_chain, void ** sampler_column) {
  uint8_t *restrict chain_column = exec->exec_chain_reg_;
  uint32_t row = exec_chain;
  struct sampler_2d *samplers = NULL;

  /* Split the rows to each sampler, we want to evaluate all rows such that the sampler is held
   * constant. */
  uint8_t delta;
  do {
    delta = chain_column[row];

    struct sampler_2d *s2d = sampler_column[row];

    if (s2d) {
      uint8_t *restrict tex_chain_column = s2d->tex_exec_;

      if (s2d->last_row_ != SL_EXEC_NO_CHAIN) {
        tex_chain_column[s2d->last_row_] = row - s2d->last_row_;
        s2d->last_row_ = row;
      }
      else {
        s2d->runtime_rows_ = row;
        s2d->last_row_ = row;
        if (samplers) {
          s2d->runtime_active_sampler_chain_ = samplers->runtime_active_sampler_chain_;
          samplers->runtime_active_sampler_chain_ = s2d;
        }
        else {
          s2d->runtime_active_sampler_chain_ = s2d;
        }
        samplers = s2d;
      }
    }

    row += delta;
  } while (delta);

  return samplers;
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static void texture_2D_lookup_impl(struct sampler_2d *sampler_chain,
                                   float * restrict red_column,
                                   float * restrict green_column,
                                   float * restrict blue_column,
                                   float * restrict alpha_column,
                                   float * restrict coord_column_s,
                                   float * restrict coord_column_t,
                                   float * restrict cube_lod_column) {
  uint32_t row;
  struct sampler_2d *s2d;
  s2d = sampler_chain;
  if (s2d) {
    do {
      s2d = s2d->runtime_active_sampler_chain_;

      uint8_t *restrict tex_chain_column = s2d->tex_exec_;

      /* terminate each sampler's row chain (strictly speaking we could check for arriving at last_row_ but
       * this makes it consistent with the rest of the code. */
      tex_chain_column[s2d->last_row_] = 0;

      if (s2d->is_complete_) {
        /* Check if we need to find mipmaps.. */
        int locate_log2_mipmaps = 0;
        switch (s2d->min_filter_) {
          case   s2d_nearest:                
          case   s2d_linear:
            /* Switch-over between filtering minification and magnification requires distinguishing between
             * the two */
            locate_log2_mipmaps = s2d->mag_filter_ != s2d->min_filter_; break;
          case   s2d_nearest_mipmap_nearest: locate_log2_mipmaps = 1; break;
          case   s2d_nearest_mipmap_linear:  locate_log2_mipmaps = 1; break;
          case   s2d_linear_mipmap_nearest:  locate_log2_mipmaps = 1; break;
          case   s2d_linear_mipmap_linear:   locate_log2_mipmaps = 1; break;
        }

        if (locate_log2_mipmaps) {
          /* A cube map face hands in a level of detail that was computed from
           * the derivative of the interpolated direction rather than from the
           * finite difference of the projected coordinates below (see
           * split_execution_chains_to_cubemap_sampler_tex_chains). The projected
           * coordinates are not differentiable across a change of face, and the
           * outer ring of a face that is smaller than its viewport does cross
           * into the neighbouring face inside the same 2x2 fragment block, which
           * the finite difference reads as a jump of a whole face. */
          if (cube_lod_column) {
            row = s2d->runtime_rows_;
            for (;;) {
              float rgba[4];
              uint8_t cube_delta;

              texture2D(rgba, s2d, coord_column_s[ row], coord_column_t[ row], cube_lod_column[ row]);
              red_column[ row] = rgba[0];
              green_column[ row] = rgba[1];
              blue_column[ row] = rgba[2];
              alpha_column[ row] = rgba[3];

              cube_delta = tex_chain_column[ row];
              if (!cube_delta)
                break;
              row += cube_delta;
            }
            s2d->runtime_rows_ = SL_EXEC_NO_CHAIN;
            s2d->last_row_ = SL_EXEC_NO_CHAIN;
            continue;
          }
          /* Fragment rows are ordered per square of 4 fragments, repeating 
           * every 4 fragments. Top-Left %00, Top-Right %01, Bottom-Left %10, Bottom-Right %11
           * Fragments outside the primitive (triangle) to be generated but inside a square
           * with at least one other fragment that is inside the triangle, *ARE* still generated
           * (a separate masking register is generated to ensure these fragments do not generate
           * output down the line.)
           * Because fragments are always generated in fours, we can reach across the rows using
           * the bit pattern above to find the differentials based on the appropriate neighbouring
           * pixels. */
          row = s2d->runtime_rows_;
          float l0_width = (float)s2d->mipmaps_[0].width_;
          float l0_height = (float)s2d->mipmaps_[0].height_;
          for (;;) {
            uint64_t chain;
            uint8_t delta;
            if (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;

                /* Top-Left dsdx = Top-Right dsdx = Top-Right S - Top-Left S
                  * 01 45
                  * 23 67 */
                float fdsdx01 = (r_s[1] - r_s[0]) * l0_width;
                /* Bottom-Left dsdx = Bottom-Right dsdx = Bottom-Right S - Bottom-Left S */
                float fdsdx23 = (r_s[3] - r_s[2]) * l0_width;

                /* Follow the same pattern for the next 4 fragments .. */
                float fdsdx45 = (r_s[5] - r_s[4]) * l0_width;
                float fdsdx67 = (r_s[7] - r_s[6]) * l0_width;

                /* Follow the same pattern for T */
                float fdtdx01 = (r_t[1] - r_t[0]) * l0_height;
                float fdtdx23 = (r_t[3] - r_t[2]) * l0_height;
                float fdtdx45 = (r_t[5] - r_t[4]) * l0_height;
                float fdtdx67 = (r_t[7] - r_t[6]) * l0_height;

                /* Follow the same pattern for S and T over dy
                  * 01 45
                  * 23 67 */
                float fdsdy02 = (r_s[2] - r_s[0]) * l0_width;
                float fdsdy13 = (r_s[3] - r_s[1]) * l0_width;
                float fdsdy46 = (r_s[6] - r_s[4]) * l0_width;
                float fdsdy57 = (r_s[7] - r_s[5]) * l0_width;

                float fdtdy02 = (r_t[2] - r_t[0]) * l0_height;
                float fdtdy13 = (r_t[3] - r_t[1]) * l0_height;
                float fdtdy46 = (r_t[6] - r_t[4]) * l0_height;
                float fdtdy57 = (r_t[7] - r_t[5]) * l0_height;

                float dstdx_squared_len_01 = fdsdx01 * fdsdx01 + fdtdx01 * fdtdx01;
                float dstdx_squared_len_23 = fdsdx23 * fdsdx23 + fdtdx23 * fdtdx23;
                float dstdx_squared_len_45 = fdsdx45 * fdsdx45 + fdtdx45 * fdtdx45;
                float dstdx_squared_len_67 = fdsdx67 * fdsdx67 + fdtdx67 * fdtdx67;

                float dstdy_squared_len_02 = fdsdy02 * fdsdy02 + fdtdy02 * fdtdy02;
                float dstdy_squared_len_13 = fdsdy13 * fdsdy13 + fdtdy13 * fdtdy13;
                float dstdy_squared_len_46 = fdsdy46 * fdsdy46 + fdtdy46 * fdtdy46;
                float dstdy_squared_len_57 = fdsdy57 * fdsdy57 + fdtdy57 * fdtdy57;

  #define S2D_DMS_MAX(a,b) (((a)>=(b)) ? (a) : (b))
                float dmax_squared_len_0 = S2D_DMS_MAX(dstdx_squared_len_01, dstdy_squared_len_02);
                float dmax_squared_len_1 = S2D_DMS_MAX(dstdx_squared_len_01, dstdy_squared_len_13);
                float dmax_squared_len_2 = S2D_DMS_MAX(dstdx_squared_len_23, dstdy_squared_len_02);
                float dmax_squared_len_3 = S2D_DMS_MAX(dstdx_squared_len_23, dstdy_squared_len_13);
                float dmax_squared_len_4 = S2D_DMS_MAX(dstdx_squared_len_45, dstdy_squared_len_46);
                float dmax_squared_len_5 = S2D_DMS_MAX(dstdx_squared_len_45, dstdy_squared_len_57);
                float dmax_squared_len_6 = S2D_DMS_MAX(dstdx_squared_len_67, dstdy_squared_len_46);
                float dmax_squared_len_7 = S2D_DMS_MAX(dstdx_squared_len_67, dstdy_squared_len_57);
  #undef S2D_DMS_MAX

                /* Divide the log2 by 2 so we effectively square-root the 
                 * dmax_squared prior to taking the log2. (e.g. log2(sqrt()) == 0.5 * log2()) */
                float l2[] = {
                  log2f(dmax_squared_len_0) * 0.5f,
                  log2f(dmax_squared_len_1) * 0.5f,
                  log2f(dmax_squared_len_2) * 0.5f,
                  log2f(dmax_squared_len_3) * 0.5f,
                  log2f(dmax_squared_len_4) * 0.5f,
                  log2f(dmax_squared_len_5) * 0.5f,
                  log2f(dmax_squared_len_6) * 0.5f,
                  log2f(dmax_squared_len_7) * 0.5f
                };

                int frag_idx;
                for (frag_idx = 0; frag_idx < (sizeof(l2)/sizeof(*l2)); ++frag_idx) {
                  float rgba[4];
                  texture2D(rgba, s2d, r_s[frag_idx], r_t[frag_idx], l2[frag_idx]);
                  red_column[row + frag_idx] = rgba[0];
                  green_column[row + frag_idx] = rgba[1];
                  blue_column[row + frag_idx] = rgba[2];
                  alpha_column[row + frag_idx] = rgba[3];
                }

                delta = (chain & 0xFF00000000000000) >> 56;

                if (!delta) break;
                row += 7 + delta;
              } while (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
            }
            else if (!(row & 3) && (((chain = *(uint32_t *)(tex_chain_column + row)) & 0xFFFFFF) == 0x010101)) {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;

                /* Top-Left dsdx = Top-Right dsdx = Top-Right S - Top-Left S
                 * 01 
                 * 23 */
                float fdsdx01 = (r_s[1] - r_s[0]) * l0_width;
                /* Bottom-Left dsdx = Bottom-Right dsdx = Bottom-Right S - Bottom-Left S */
                float fdsdx23 = (r_s[3] - r_s[2]) * l0_width;

                /* Follow the same pattern for T */
                float fdtdx01 = (r_t[1] - r_t[0]) * l0_height;
                float fdtdx23 = (r_t[3] - r_t[2]) * l0_height;

                /* Follow the same pattern for S and T over dy
                 * 01 
                 * 23 */
                float fdsdy02 = (r_s[2] - r_s[0]) * l0_width;
                float fdsdy13 = (r_s[3] - r_s[1]) * l0_width;

                float fdtdy02 = (r_t[2] - r_t[0]) * l0_height;
                float fdtdy13 = (r_t[3] - r_t[1]) * l0_height;

                float dstdx_squared_len_01 = fdsdx01 * fdsdx01 + fdtdx01 * fdtdx01;
                float dstdx_squared_len_23 = fdsdx23 * fdsdx23 + fdtdx23 * fdtdx23;

                float dstdy_squared_len_02 = fdsdy02 * fdsdy02 + fdtdy02 * fdtdy02;
                float dstdy_squared_len_13 = fdsdy13 * fdsdy13 + fdtdy13 * fdtdy13;

  #define S2D_DMS_MAX(a,b) (((a)>=(b)) ? (a) : (b))
                float dmax_squared_len_0 = S2D_DMS_MAX(dstdx_squared_len_01, dstdy_squared_len_02);
                float dmax_squared_len_1 = S2D_DMS_MAX(dstdx_squared_len_01, dstdy_squared_len_13);
                float dmax_squared_len_2 = S2D_DMS_MAX(dstdx_squared_len_23, dstdy_squared_len_02);
                float dmax_squared_len_3 = S2D_DMS_MAX(dstdx_squared_len_23, dstdy_squared_len_13);
  #undef S2D_DMS_MAX

                /* Divide the log2 by 2 so we effectively square-root the
                 * dmax_squared prior to taking the log2. (e.g. log2(sqrt()) == 0.5 * log2()) */
                float l2[] = {
                  log2f(dmax_squared_len_0) * 0.5f,
                  log2f(dmax_squared_len_1) * 0.5f,
                  log2f(dmax_squared_len_2) * 0.5f,
                  log2f(dmax_squared_len_3) * 0.5f,
                };

                int frag_idx;
                for (frag_idx = 0; frag_idx < (sizeof(l2)/sizeof(*l2)); ++frag_idx) {
                  float rgba[4];
                  texture2D(rgba, s2d, r_s[frag_idx], r_t[frag_idx], l2[frag_idx]);
                  red_column[row + frag_idx] = rgba[0];
                  green_column[row + frag_idx] = rgba[1];
                  blue_column[row + frag_idx] = rgba[2];
                  alpha_column[row + frag_idx] = rgba[3];
                }

                delta = (chain & 0xFF000000) >> 24;
                if (!delta) break;
                row += 3 + delta;
              } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, tex_chain_column));
            }
            else {
              do {
                /* Stubbornly persist in reaching across rows, even if the square of fragmens is not
                 * in the same execution chain (e.g. there is some stippling or such going on in the
                 * fragment shader) - so even if that's the case, the interpolation of S and T is
                 * still very likely a good basis for mip-mapping. Note that the GLSL spec is 
                 * "undefined" as to what happens here; just try and do something reasonable. */
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;
                /* r_s and r_t are already advanced to this row, so the
                 * neighbouring fragments are at the relative offsets 1 (dx) and
                 * 2 (dy). Indexing them with the absolute row again read far
                 * past the column and turned the derivative estimate into an
                 * infinity. */
                float fdsdx = (r_s[1] - r_s[0]) * l0_width;
                float fdtdx = (r_t[1] - r_t[0]) * l0_height;
                float fdsdy = (r_s[2] - r_s[0]) * l0_width;
                float fdtdy = (r_t[2] - r_t[0]) * l0_height;
                float fdstdx_squared_len = fdsdx * fdsdx + fdtdx * fdtdx;
                float fdstdy_squared_len = fdsdy * fdsdy + fdtdy * fdtdy;
                float dmax_squared_len = (fdstdx_squared_len > fdstdy_squared_len) ? fdstdx_squared_len : fdstdy_squared_len;
                float lg2 = log2f(dmax_squared_len) * 0.5f;

                float rgba[4];
                texture2D(rgba, s2d, r_s[0], r_t[0], lg2);
                red_column[row] = rgba[0];
                green_column[row] = rgba[1];
                blue_column[row] = rgba[2];
                alpha_column[row] = rgba[3];

                delta = tex_chain_column[row];
                if (!delta) break;
                row += delta;
              } while (row & 3);
            }
            if (!delta) break;
          }
        } /* end of if (locate_log2_mipmaps) */
        else /* if lg2 not needed */ {
          row = s2d->runtime_rows_;

          /* Fast path for the 8-wide contiguous block: REPEAT on both axes +
           * RGBA8 on a single level, with nearest or linear filtering. Here
           * lg2 is not needed, so min and mag filters agree and are not
           * mipmapped; the fast path applies when that common filter is
           * nearest or linear. Matches texture2D() exactly, sampling all eight
           * fragments with one vectorized index pass. The vectorized samplers
           * copy four bytes per texel, so the array has to read as RGBA, not
           * merely be stored that way: an RGB array is stored as RGBA but reads
           * as (r,g,b,1), and keying on components_ handed it the stored alpha.
           * Such an array takes the texture2D() loop instead, which knows the
           * read format. */
          int fastpath_mode = 0;
          if ((s2d->wrap_s_ == s2d_repeat) &&
              (s2d->wrap_t_ == s2d_repeat) &&
              (s2d->mipmaps_[0].read_components_ == s2d_rgba)) {
            if (s2d->min_filter_ == s2d_nearest)
              fastpath_mode = 1;
            else if (s2d->min_filter_ == s2d_linear)
              fastpath_mode = 2;
          }
          for (;;) {
            uint64_t chain;
            uint8_t delta;
            if (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;

                int frag_idx;
                if (fastpath_mode) {
                  float sampled[ 32];
                  struct sampler_2d_map *l0 = &s2d->mipmaps_[ 0];
                  if (fastpath_mode == 1)
                    aex_simd_sample_nearest_rgba8( sampled, r_s, r_t,
                                                   l0->width_, l0->height_,
                                                   l0->repeat_mask_s_, l0->repeat_mask_t_,
                                                   l0->num_bytes_per_bitmap_row_,
                                                   (const uint8_t *) l0->bitmap_);
                  else
                    aex_simd_sample_bilinear_rgba8( sampled, r_s, r_t,
                                                    l0->width_, l0->height_,
                                                    l0->repeat_mask_s_, l0->repeat_mask_t_,
                                                    l0->num_bytes_per_bitmap_row_,
                                                    (const uint8_t *) l0->bitmap_);
                  for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
                    red_column[row + frag_idx]   = sampled[frag_idx * 4 + 0];
                    green_column[row + frag_idx] = sampled[frag_idx * 4 + 1];
                    blue_column[row + frag_idx]  = sampled[frag_idx * 4 + 2];
                    alpha_column[row + frag_idx] = sampled[frag_idx * 4 + 3];
                  }
                }
                else
                for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
                  float rgba[4];
                  texture2D(rgba, s2d, r_s[frag_idx], r_t[frag_idx], 0.f);
                  red_column[row + frag_idx] = rgba[0];
                  green_column[row + frag_idx] = rgba[1];
                  blue_column[row + frag_idx] = rgba[2];
                  alpha_column[row + frag_idx] = rgba[3];
                }

                delta = (chain & 0xFF00000000000000) >> 56;

                if (!delta) break;
                row += 7 + delta;
              } while (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
            }
            else if (!(row & 3) && (((chain = *(uint32_t *)(tex_chain_column + row)) & 0xFFFFFF) == 0x010101)) {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;

                int frag_idx;
                for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
                  float rgba[4];
                  texture2D(rgba, s2d, r_s[frag_idx], r_t[frag_idx], 0.f);
                  red_column[row + frag_idx] = rgba[0];
                  green_column[row + frag_idx] = rgba[1];
                  blue_column[row + frag_idx] = rgba[2];
                  alpha_column[row + frag_idx] = rgba[3];
                }

                delta = (chain & 0xFF000000) >> 24;
                if (!delta) break;
                row += 3 + delta;
              } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, tex_chain_column));
            }
            else {
              do {
                /* Stubbornly persist in reaching across rows, even if the square of fragmens is not
                 * in the same execution chain (e.g. there is some stippling or such going on in the
                 * fragment shader) - so even if that's the case, the interpolation of S and T is
                 * still very likely a good basis for mip-mapping. Note that the GLSL spec is
                 * "undefined" as to what happens here; just try and do something reasonable. */
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;

                float rgba[4];
                texture2D(rgba, s2d, r_s[0], r_t[0], 0.f);
                red_column[row] = rgba[0];
                green_column[row] = rgba[1];
                blue_column[row] = rgba[2];
                alpha_column[row] = rgba[3];

                delta = tex_chain_column[row];
                if (!delta) break;
                row += delta;
              } while (row & 3);
            }
            if (!delta) break;
          }
        }
      }
      else {
        /* Texture is not complete, function must return (0,0,0,1) */
        row = s2d->runtime_rows_;
        for (;;) {
          uint64_t chain;
          uint8_t delta;
          if (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
            do {
              int frag_idx;
              for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
                red_column[row + frag_idx] = 0.f;
                green_column[row + frag_idx] = 0.f;
                blue_column[row + frag_idx] = 0.f;
                alpha_column[row + frag_idx] = 1.f;
              }

              delta = (chain & 0xFF00000000000000) >> 56;

              if (!delta) break;
              row += 7 + delta;
            } while (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
          }
          else if (!(row & 3) && (((chain = *(uint32_t *)(tex_chain_column + row)) & 0xFFFFFF) == 0x010101)) {
            do {
              int frag_idx;
              for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
                red_column[row + frag_idx] = 0.f;
                green_column[row + frag_idx] = 0.f;
                blue_column[row + frag_idx] = 0.f;
                alpha_column[row + frag_idx] = 1.f;
              }

              delta = (chain & 0xFF000000) >> 24;
              if (!delta) break;
              row += 3 + delta;
            } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, tex_chain_column));
          }
          else {
            do {
              red_column[row] = 0.f;
              green_column[row] = 0.f;
              blue_column[row] = 0.f;
              alpha_column[row] = 1.f;

              delta = tex_chain_column[row];
              if (!delta) break;
              row += delta;
            } while (row & 3);
          }
          if (!delta) break;
        }
      }

      s2d->runtime_rows_ = SL_EXEC_NO_CHAIN;
      s2d->last_row_ = SL_EXEC_NO_CHAIN;
    } while (s2d != sampler_chain);
  }
}


static void texture_2D_bias_lookup_impl(struct sampler_2d *sampler_chain,
                                        float * restrict red_column,
                                        float * restrict green_column,
                                        float * restrict blue_column,
                                        float * restrict alpha_column,
                                        float * restrict coord_column_s,
                                        float * restrict coord_column_t,
                                        float * restrict bias_column,
                                        float * restrict cube_lod_column) {
  uint32_t row;
  struct sampler_2d *s2d;
  s2d = sampler_chain;
  if (s2d) {
    do {
      s2d = s2d->runtime_active_sampler_chain_;

      uint8_t *restrict tex_chain_column = s2d->tex_exec_;

      /* terminate each sampler's row chain (strictly speaking we could check for arriving at last_row_ but
       * this makes it consistent with the rest of the code. */
      tex_chain_column[s2d->last_row_] = 0;

      if (s2d->is_complete_) {
        /* Check if we need to find mipmaps.. */
        int locate_log2_mipmaps = 0;
        switch (s2d->min_filter_) {
          case   s2d_nearest:                
          case   s2d_linear:
            /* Switch-over between filtering minification and magnification requires distinguishing between
             * the two */
            locate_log2_mipmaps = s2d->mag_filter_ != s2d->min_filter_; break;
          case   s2d_nearest_mipmap_nearest: locate_log2_mipmaps = 1; break;
          case   s2d_nearest_mipmap_linear:  locate_log2_mipmaps = 1; break;
          case   s2d_linear_mipmap_nearest:  locate_log2_mipmaps = 1; break;
          case   s2d_linear_mipmap_linear:   locate_log2_mipmaps = 1; break;
        }

        if (locate_log2_mipmaps) {
          /* A cube map face hands in a level of detail that was computed from
           * the derivative of the interpolated direction rather than from the
           * finite difference of the projected coordinates below (see
           * split_execution_chains_to_cubemap_sampler_tex_chains). The projected
           * coordinates are not differentiable across a change of face, and the
           * outer ring of a face that is smaller than its viewport does cross
           * into the neighbouring face inside the same 2x2 fragment block, which
           * the finite difference reads as a jump of a whole face. */
          if (cube_lod_column) {
            row = s2d->runtime_rows_;
            for (;;) {
              float rgba[4];
              uint8_t cube_delta;

              texture2D(rgba, s2d, coord_column_s[ row], coord_column_t[ row], cube_lod_column[ row] + bias_column[row]);
              red_column[ row] = rgba[0];
              green_column[ row] = rgba[1];
              blue_column[ row] = rgba[2];
              alpha_column[ row] = rgba[3];

              cube_delta = tex_chain_column[ row];
              if (!cube_delta)
                break;
              row += cube_delta;
            }
            s2d->runtime_rows_ = SL_EXEC_NO_CHAIN;
            s2d->last_row_ = SL_EXEC_NO_CHAIN;
            continue;
          }
          /* Fragment rows are ordered per square of 4 fragments, repeating 
           * every 4 fragments. Top-Left %00, Top-Right %01, Bottom-Left %10, Bottom-Right %11
           * Fragments outside the primitive (triangle) to be generated but inside a square
           * with at least one other fragment that is inside the triangle, *ARE* still generated
           * (a separate masking register is generated to ensure these fragments do not generate
           * output down the line.)
           * Because fragments are always generated in fours, we can reach across the rows using
           * the bit pattern above to find the differentials based on the appropriate neighbouring
           * pixels. */
          row = s2d->runtime_rows_;
          float l0_width = (float)s2d->mipmaps_[0].width_;
          float l0_height = (float)s2d->mipmaps_[0].height_;
          for (;;) {
            uint64_t chain;
            uint8_t delta;
            if (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;
                const float *restrict r_bias = bias_column + row;

                /* Top-Left dsdx = Top-Right dsdx = Top-Right S - Top-Left S
                  * 01 45
                  * 23 67 */
                float fdsdx01 = (r_s[1] - r_s[0]) * l0_width;
                /* Bottom-Left dsdx = Bottom-Right dsdx = Bottom-Right S - Bottom-Left S */
                float fdsdx23 = (r_s[3] - r_s[2]) * l0_width;

                /* Follow the same pattern for the next 4 fragments .. */
                float fdsdx45 = (r_s[5] - r_s[4]) * l0_width;
                float fdsdx67 = (r_s[7] - r_s[6]) * l0_width;

                /* Follow the same pattern for T */
                float fdtdx01 = (r_t[1] - r_t[0]) * l0_height;
                float fdtdx23 = (r_t[3] - r_t[2]) * l0_height;
                float fdtdx45 = (r_t[5] - r_t[4]) * l0_height;
                float fdtdx67 = (r_t[7] - r_t[6]) * l0_height;

                /* Follow the same pattern for S and T over dy
                  * 01 45
                  * 23 67 */
                float fdsdy02 = (r_s[2] - r_s[0]) * l0_width;
                float fdsdy13 = (r_s[3] - r_s[1]) * l0_width;
                float fdsdy46 = (r_s[6] - r_s[4]) * l0_width;
                float fdsdy57 = (r_s[7] - r_s[5]) * l0_width;

                float fdtdy02 = (r_t[2] - r_t[0]) * l0_height;
                float fdtdy13 = (r_t[3] - r_t[1]) * l0_height;
                float fdtdy46 = (r_t[6] - r_t[4]) * l0_height;
                float fdtdy57 = (r_t[7] - r_t[5]) * l0_height;

                float dstdx_squared_len_01 = fdsdx01 * fdsdx01 + fdtdx01 * fdtdx01;
                float dstdx_squared_len_23 = fdsdx23 * fdsdx23 + fdtdx23 * fdtdx23;
                float dstdx_squared_len_45 = fdsdx45 * fdsdx45 + fdtdx45 * fdtdx45;
                float dstdx_squared_len_67 = fdsdx67 * fdsdx67 + fdtdx67 * fdtdx67;

                float dstdy_squared_len_02 = fdsdy02 * fdsdy02 + fdtdy02 * fdtdy02;
                float dstdy_squared_len_13 = fdsdy13 * fdsdy13 + fdtdy13 * fdtdy13;
                float dstdy_squared_len_46 = fdsdy46 * fdsdy46 + fdtdy46 * fdtdy46;
                float dstdy_squared_len_57 = fdsdy57 * fdsdy57 + fdtdy57 * fdtdy57;

  #define S2D_DMS_MAX(a,b) (((a)>=(b)) ? (a) : (b))
                float dmax_squared_len_0 = S2D_DMS_MAX(dstdx_squared_len_01, dstdy_squared_len_02);
                float dmax_squared_len_1 = S2D_DMS_MAX(dstdx_squared_len_01, dstdy_squared_len_13);
                float dmax_squared_len_2 = S2D_DMS_MAX(dstdx_squared_len_23, dstdy_squared_len_02);
                float dmax_squared_len_3 = S2D_DMS_MAX(dstdx_squared_len_23, dstdy_squared_len_13);
                float dmax_squared_len_4 = S2D_DMS_MAX(dstdx_squared_len_45, dstdy_squared_len_46);
                float dmax_squared_len_5 = S2D_DMS_MAX(dstdx_squared_len_45, dstdy_squared_len_57);
                float dmax_squared_len_6 = S2D_DMS_MAX(dstdx_squared_len_67, dstdy_squared_len_46);
                float dmax_squared_len_7 = S2D_DMS_MAX(dstdx_squared_len_67, dstdy_squared_len_57);
  #undef S2D_DMS_MAX

                /* Divide the log2 by 2 so we effectively square-root the 
                 * dmax_squared prior to taking the log2. (e.g. log2(sqrt()) == 0.5 * log2()) */
                float l2[] = {
                  log2f(dmax_squared_len_0) * 0.5f + r_bias[0],
                  log2f(dmax_squared_len_1) * 0.5f + r_bias[1],
                  log2f(dmax_squared_len_2) * 0.5f + r_bias[2],
                  log2f(dmax_squared_len_3) * 0.5f + r_bias[3],
                  log2f(dmax_squared_len_4) * 0.5f + r_bias[4],
                  log2f(dmax_squared_len_5) * 0.5f + r_bias[5],
                  log2f(dmax_squared_len_6) * 0.5f + r_bias[6],
                  log2f(dmax_squared_len_7) * 0.5f + r_bias[7]
                };

                int frag_idx;
                for (frag_idx = 0; frag_idx < (sizeof(l2)/sizeof(*l2)); ++frag_idx) {
                  float rgba[4];
                  texture2D(rgba, s2d, r_s[frag_idx], r_t[frag_idx], l2[frag_idx]);
                  red_column[row + frag_idx] = rgba[0];
                  green_column[row + frag_idx] = rgba[1];
                  blue_column[row + frag_idx] = rgba[2];
                  alpha_column[row + frag_idx] = rgba[3];
                }

                delta = (chain & 0xFF00000000000000) >> 56;

                if (!delta) break;
                row += 7 + delta;
              } while (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
            }
            else if (!(row & 3) && (((chain = *(uint32_t *)(tex_chain_column + row)) & 0xFFFFFF) == 0x010101)) {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;
                const float *restrict r_bias = bias_column + row;

                /* Top-Left dsdx = Top-Right dsdx = Top-Right S - Top-Left S
                 * 01 
                 * 23 */
                float fdsdx01 = (r_s[1] - r_s[0]) * l0_width;
                /* Bottom-Left dsdx = Bottom-Right dsdx = Bottom-Right S - Bottom-Left S */
                float fdsdx23 = (r_s[3] - r_s[2]) * l0_width;

                /* Follow the same pattern for T */
                float fdtdx01 = (r_t[1] - r_t[0]) * l0_height;
                float fdtdx23 = (r_t[3] - r_t[2]) * l0_height;

                /* Follow the same pattern for S and T over dy
                 * 01 
                 * 23 */
                float fdsdy02 = (r_s[2] - r_s[0]) * l0_width;
                float fdsdy13 = (r_s[3] - r_s[1]) * l0_width;

                float fdtdy02 = (r_t[2] - r_t[0]) * l0_height;
                float fdtdy13 = (r_t[3] - r_t[1]) * l0_height;

                float dstdx_squared_len_01 = fdsdx01 * fdsdx01 + fdtdx01 * fdtdx01;
                float dstdx_squared_len_23 = fdsdx23 * fdsdx23 + fdtdx23 * fdtdx23;

                float dstdy_squared_len_02 = fdsdy02 * fdsdy02 + fdtdy02 * fdtdy02;
                float dstdy_squared_len_13 = fdsdy13 * fdsdy13 + fdtdy13 * fdtdy13;

  #define S2D_DMS_MAX(a,b) (((a)>=(b)) ? (a) : (b))
                float dmax_squared_len_0 = S2D_DMS_MAX(dstdx_squared_len_01, dstdy_squared_len_02);
                float dmax_squared_len_1 = S2D_DMS_MAX(dstdx_squared_len_01, dstdy_squared_len_13);
                float dmax_squared_len_2 = S2D_DMS_MAX(dstdx_squared_len_23, dstdy_squared_len_02);
                float dmax_squared_len_3 = S2D_DMS_MAX(dstdx_squared_len_23, dstdy_squared_len_13);
  #undef S2D_DMS_MAX

                /* Divide the log2 by 2 so we effectively square-root the
                 * dmax_squared prior to taking the log2. (e.g. log2(sqrt()) == 0.5 * log2()) */
                float l2[] = {
                  log2f(dmax_squared_len_0) * 0.5f + r_bias[0],
                  log2f(dmax_squared_len_1) * 0.5f + r_bias[1],
                  log2f(dmax_squared_len_2) * 0.5f + r_bias[2],
                  log2f(dmax_squared_len_3) * 0.5f + r_bias[3],
                };

                int frag_idx;
                for (frag_idx = 0; frag_idx < (sizeof(l2)/sizeof(*l2)); ++frag_idx) {
                  float rgba[4];
                  texture2D(rgba, s2d, r_s[frag_idx], r_t[frag_idx], l2[frag_idx]);
                  red_column[row + frag_idx] = rgba[0];
                  green_column[row + frag_idx] = rgba[1];
                  blue_column[row + frag_idx] = rgba[2];
                  alpha_column[row + frag_idx] = rgba[3];
                }

                delta = (chain & 0xFF000000) >> 24;
                if (!delta) break;
                row += 3 + delta;
              } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, tex_chain_column));
            }
            else {
              do {
                /* Stubbornly persist in reaching across rows, even if the square of fragmens is not
                 * in the same execution chain (e.g. there is some stippling or such going on in the
                 * fragment shader) - so even if that's the case, the interpolation of S and T is
                 * still very likely a good basis for mip-mapping. Note that the GLSL spec is 
                 * "undefined" as to what happens here; just try and do something reasonable. */
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;
                const float *restrict r_bias = bias_column + row;
                /* As above: these pointers are relative to row, so the
                 * neighbouring fragments are at the offsets 1 and 2. */
                float fdsdx = (r_s[1] - r_s[0]) * l0_width;
                float fdtdx = (r_t[1] - r_t[0]) * l0_height;
                float fdsdy = (r_s[2] - r_s[0]) * l0_width;
                float fdtdy = (r_t[2] - r_t[0]) * l0_height;
                float fdstdx_squared_len = fdsdx * fdsdx + fdtdx * fdtdx;
                float fdstdy_squared_len = fdsdy * fdsdy + fdtdy * fdtdy;
                float dmax_squared_len = (fdstdx_squared_len > fdstdy_squared_len) ? fdstdx_squared_len : fdstdy_squared_len;
                float lg2 = log2f(dmax_squared_len) * 0.5f + r_bias[row];

                float rgba[4];
                texture2D(rgba, s2d, r_s[0], r_t[0], lg2);
                red_column[row] = rgba[0];
                green_column[row] = rgba[1];
                blue_column[row] = rgba[2];
                alpha_column[row] = rgba[3];

                delta = tex_chain_column[row];
                if (!delta) break;
                row += delta;
              } while (row & 3);
            }
            if (!delta) break;
          }
        } /* end of if (locate_log2_mipmaps) */
        else /* if lg2 not needed */ {
          row = s2d->runtime_rows_;
          for (;;) {
            uint64_t chain;
            uint8_t delta;
            if (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;

                int frag_idx;
                for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
                  float rgba[4];
                  texture2D(rgba, s2d, r_s[frag_idx], r_t[frag_idx], 0.f);
                  red_column[row + frag_idx] = rgba[0];
                  green_column[row + frag_idx] = rgba[1];
                  blue_column[row + frag_idx] = rgba[2];
                  alpha_column[row + frag_idx] = rgba[3];
                }

                delta = (chain & 0xFF00000000000000) >> 56;

                if (!delta) break;
                row += 7 + delta;
              } while (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
            }
            else if (!(row & 3) && (((chain = *(uint32_t *)(tex_chain_column + row)) & 0xFFFFFF) == 0x010101)) {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;

                int frag_idx;
                for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
                  float rgba[4];
                  texture2D(rgba, s2d, r_s[frag_idx], r_t[frag_idx], 0.f);
                  red_column[row + frag_idx] = rgba[0];
                  green_column[row + frag_idx] = rgba[1];
                  blue_column[row + frag_idx] = rgba[2];
                  alpha_column[row + frag_idx] = rgba[3];
                }

                delta = (chain & 0xFF000000) >> 24;
                if (!delta) break;
                row += 3 + delta;
              } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, tex_chain_column));
            }
            else {
              do {
                /* Stubbornly persist in reaching across rows, even if the square of fragmens is not
                 * in the same execution chain (e.g. there is some stippling or such going on in the
                 * fragment shader) - so even if that's the case, the interpolation of S and T is
                 * still very likely a good basis for mip-mapping. Note that the GLSL spec is
                 * "undefined" as to what happens here; just try and do something reasonable. */
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;

                float rgba[4];
                texture2D(rgba, s2d, r_s[0], r_t[0], 0.f);
                red_column[row] = rgba[0];
                green_column[row] = rgba[1];
                blue_column[row] = rgba[2];
                alpha_column[row] = rgba[3];

                delta = tex_chain_column[row];
                if (!delta) break;
                row += delta;
              } while (row & 3);
            }
            if (!delta) break;
          }
        }
      }
      else {
        /* Texture is not complete, function must return (0,0,0,1) */
        row = s2d->runtime_rows_;
        for (;;) {
          uint64_t chain;
          uint8_t delta;
          if (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
            do {
              int frag_idx;
              for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
                red_column[row + frag_idx] = 0.f;
                green_column[row + frag_idx] = 0.f;
                blue_column[row + frag_idx] = 0.f;
                alpha_column[row + frag_idx] = 1.f;
              }

              delta = (chain & 0xFF00000000000000) >> 56;

              if (!delta) break;
              row += 7 + delta;
            } while (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
          }
          else if (!(row & 3) && (((chain = *(uint32_t *)(tex_chain_column + row)) & 0xFFFFFF) == 0x010101)) {
            do {
              int frag_idx;
              for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
                red_column[row + frag_idx] = 0.f;
                green_column[row + frag_idx] = 0.f;
                blue_column[row + frag_idx] = 0.f;
                alpha_column[row + frag_idx] = 1.f;
              }

              delta = (chain & 0xFF000000) >> 24;
              if (!delta) break;
              row += 3 + delta;
            } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, tex_chain_column));
          }
          else {
            do {
              red_column[row] = 0.f;
              green_column[row] = 0.f;
              blue_column[row] = 0.f;
              alpha_column[row] = 1.f;

              delta = tex_chain_column[row];
              if (!delta) break;
              row += delta;
            } while (row & 3);
          }
          if (!delta) break;
        }
      }

      s2d->runtime_rows_ = SL_EXEC_NO_CHAIN;
      s2d->last_row_ = SL_EXEC_NO_CHAIN;
    } while (s2d != sampler_chain);
  }
}

static void texture_2D_lod_lookup_impl(struct sampler_2d *sampler_chain,
                                       float * restrict red_column,
                                       float * restrict green_column,
                                       float * restrict blue_column,
                                       float * restrict alpha_column,
                                       float * restrict coord_column_s,
                                       float * restrict coord_column_t,
                                       float * restrict lod_column) {
  uint32_t row;
  struct sampler_2d *s2d;
  s2d = sampler_chain;
  if (s2d) {
    do {
      s2d = s2d->runtime_active_sampler_chain_;

      uint8_t *restrict tex_chain_column = s2d->tex_exec_;

      /* terminate each sampler's row chain (strictly speaking we could check for arriving at last_row_ but
       * this makes it consistent with the rest of the code. */
      tex_chain_column[s2d->last_row_] = 0;

      if (s2d->is_complete_) {
        /* Check if we need to find mipmaps.. */
        int locate_log2_mipmaps = 0;
        switch (s2d->min_filter_) {
          case   s2d_nearest:                
          case   s2d_linear:
            /* Switch-over between filtering minification and magnification requires distinguishing between
             * the two */
            locate_log2_mipmaps = s2d->mag_filter_ != s2d->min_filter_; break;
          case   s2d_nearest_mipmap_nearest: locate_log2_mipmaps = 1; break;
          case   s2d_nearest_mipmap_linear:  locate_log2_mipmaps = 1; break;
          case   s2d_linear_mipmap_nearest:  locate_log2_mipmaps = 1; break;
          case   s2d_linear_mipmap_linear:   locate_log2_mipmaps = 1; break;
        }

        if (locate_log2_mipmaps) {
          /* Fragment rows are ordered per square of 4 fragments, repeating 
           * every 4 fragments. Top-Left %00, Top-Right %01, Bottom-Left %10, Bottom-Right %11
           * Fragments outside the primitive (triangle) to be generated but inside a square
           * with at least one other fragment that is inside the triangle, *ARE* still generated
           * (a separate masking register is generated to ensure these fragments do not generate
           * output down the line.)
           * Because fragments are always generated in fours, we can reach across the rows using
           * the bit pattern above to find the differentials based on the appropriate neighbouring
           * pixels. */
          row = s2d->runtime_rows_;
          for (;;) {
            uint64_t chain;
            uint8_t delta;
            if (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;
                const float *restrict r_lod = lod_column + row;

                int frag_idx;
                for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
                  float rgba[4];
                  texture2D(rgba, s2d, r_s[frag_idx], r_t[frag_idx], r_lod[frag_idx]);
                  red_column[row + frag_idx] = rgba[0];
                  green_column[row + frag_idx] = rgba[1];
                  blue_column[row + frag_idx] = rgba[2];
                  alpha_column[row + frag_idx] = rgba[3];
                }

                delta = (chain & 0xFF00000000000000) >> 56;

                if (!delta) break;
                row += 7 + delta;
              } while (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
            }
            else if (!(row & 3) && (((chain = *(uint32_t *)(tex_chain_column + row)) & 0xFFFFFF) == 0x010101)) {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;
                const float *restrict r_lod = lod_column + row;

                int frag_idx;
                for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
                  float rgba[4];
                  texture2D(rgba, s2d, r_s[frag_idx], r_t[frag_idx], r_lod[frag_idx]);
                  red_column[row + frag_idx] = rgba[0];
                  green_column[row + frag_idx] = rgba[1];
                  blue_column[row + frag_idx] = rgba[2];
                  alpha_column[row + frag_idx] = rgba[3];
                }

                delta = (chain & 0xFF000000) >> 24;
                if (!delta) break;
                row += 3 + delta;
              } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, tex_chain_column));
            }
            else {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;
                const float *restrict r_lod = lod_column + row;

                float rgba[4];
                texture2D(rgba, s2d, r_s[0], r_t[0], r_lod[0]);
                red_column[row] = rgba[0];
                green_column[row] = rgba[1];
                blue_column[row] = rgba[2];
                alpha_column[row] = rgba[3];

                delta = tex_chain_column[row];
                if (!delta) break;
                row += delta;
              } while (row & 3);
            }
            if (!delta) break;
          }
        } /* end of if (locate_log2_mipmaps) */
        else /* if lg2 not needed */ {
          row = s2d->runtime_rows_;
          for (;;) {
            uint64_t chain;
            uint8_t delta;
            if (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;

                int frag_idx;
                for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
                  float rgba[4];
                  texture2D(rgba, s2d, r_s[frag_idx], r_t[frag_idx], 0.f);
                  red_column[row + frag_idx] = rgba[0];
                  green_column[row + frag_idx] = rgba[1];
                  blue_column[row + frag_idx] = rgba[2];
                  alpha_column[row + frag_idx] = rgba[3];
                }

                delta = (chain & 0xFF00000000000000) >> 56;

                if (!delta) break;
                row += 7 + delta;
              } while (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
            }
            else if (!(row & 3) && (((chain = *(uint32_t *)(tex_chain_column + row)) & 0xFFFFFF) == 0x010101)) {
              do {
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;

                int frag_idx;
                for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
                  float rgba[4];
                  texture2D(rgba, s2d, r_s[frag_idx], r_t[frag_idx], 0.f);
                  red_column[row + frag_idx] = rgba[0];
                  green_column[row + frag_idx] = rgba[1];
                  blue_column[row + frag_idx] = rgba[2];
                  alpha_column[row + frag_idx] = rgba[3];
                }

                delta = (chain & 0xFF000000) >> 24;
                if (!delta) break;
                row += 3 + delta;
              } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, tex_chain_column));
            }
            else {
              do {
                /* Stubbornly persist in reaching across rows, even if the square of fragmens is not
                 * in the same execution chain (e.g. there is some stippling or such going on in the
                 * fragment shader) - so even if that's the case, the interpolation of S and T is
                 * still very likely a good basis for mip-mapping. Note that the GLSL spec is
                 * "undefined" as to what happens here; just try and do something reasonable. */
                const float *restrict r_s = coord_column_s + row;
                const float *restrict r_t = coord_column_t + row;

                float rgba[4];
                texture2D(rgba, s2d, r_s[0], r_t[0], 0.f);
                red_column[row] = rgba[0];
                green_column[row] = rgba[1];
                blue_column[row] = rgba[2];
                alpha_column[row] = rgba[3];

                delta = tex_chain_column[row];
                if (!delta) break;
                row += delta;
              } while (row & 3);
            }
            if (!delta) break;
          }
        }
      }
      else {
        /* Texture is not complete, function must return (0,0,0,1) */
        row = s2d->runtime_rows_;
        for (;;) {
          uint64_t chain;
          uint8_t delta;
          if (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
            do {
              int frag_idx;
              for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
                red_column[row + frag_idx] = 0.f;
                green_column[row + frag_idx] = 0.f;
                blue_column[row + frag_idx] = 0.f;
                alpha_column[row + frag_idx] = 1.f;
              }

              delta = (chain & 0xFF00000000000000) >> 56;

              if (!delta) break;
              row += 7 + delta;
            } while (!(row & 7) && (((chain = *(uint64_t *)(tex_chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
          }
          else if (!(row & 3) && (((chain = *(uint32_t *)(tex_chain_column + row)) & 0xFFFFFF) == 0x010101)) {
            do {
              int frag_idx;
              for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
                red_column[row + frag_idx] = 0.f;
                green_column[row + frag_idx] = 0.f;
                blue_column[row + frag_idx] = 0.f;
                alpha_column[row + frag_idx] = 1.f;
              }

              delta = (chain & 0xFF000000) >> 24;
              if (!delta) break;
              row += 3 + delta;
            } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, tex_chain_column));
          }
          else {
            do {
              red_column[row] = 0.f;
              green_column[row] = 0.f;
              blue_column[row] = 0.f;
              alpha_column[row] = 1.f;

              delta = tex_chain_column[row];
              if (!delta) break;
              row += delta;
            } while (row & 3);
          }
          if (!delta) break;
        }
      }

      s2d->runtime_rows_ = SL_EXEC_NO_CHAIN;
      s2d->last_row_ = SL_EXEC_NO_CHAIN;
    } while (s2d != sampler_chain);
  }
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void builtin_texture2D_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x) {
  float *restrict red_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 0);
  float *restrict green_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 1);
  float *restrict blue_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 2);
  float *restrict alpha_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 3);
  float *restrict coord_column_s = FLOAT_REG_PTR(x->children_[1], 0);
  float *restrict coord_column_t = FLOAT_REG_PTR(x->children_[1], 1);

  struct sampler_2d *samplers;
  samplers = split_execution_chains_to_sampler_tex_chains(exec, exec_chain, SAMPLER_2D_REG_PTR(x->children_[0], 0));

  texture_2D_lookup_impl(samplers, red_column, green_column, blue_column, alpha_column, coord_column_s, coord_column_t, NULL);
}

void builtin_texture2D_bias_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x) {
  float *restrict red_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 0);
  float *restrict green_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 1);
  float *restrict blue_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 2);
  float *restrict alpha_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 3);
  float *restrict coord_column_s = FLOAT_REG_PTR(x->children_[1], 0);
  float *restrict coord_column_t = FLOAT_REG_PTR(x->children_[1], 1);
  float *restrict bias_column = FLOAT_REG_PTR(x->children_[2], 0);

  struct sampler_2d *samplers;
  samplers = split_execution_chains_to_sampler_tex_chains(exec, exec_chain, SAMPLER_2D_REG_PTR(x->children_[0], 0));

  texture_2D_bias_lookup_impl(samplers, red_column, green_column, blue_column, alpha_column, coord_column_s, coord_column_t, bias_column, NULL);
}

void builtin_texture2DProj_v3_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x) {
  uint8_t *restrict chain_column = exec->exec_chain_reg_;
  float *restrict red_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 0);
  float *restrict green_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 1);
  float *restrict blue_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 2);
  float *restrict alpha_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 3);
  float *restrict coord_column_s = FLOAT_REG_PTR(x->children_[1], 0);
  float *restrict coord_column_t = FLOAT_REG_PTR(x->children_[1], 1);
  float *restrict proj_column = FLOAT_REG_PTR(x->children_[1], 2);
  float *restrict projected_s = exec->sampler_2d_projected_s_;
  float *restrict projected_t = exec->sampler_2d_projected_t_;

  uint32_t row = exec_chain;
  for (;;) {
    uint64_t chain;
    uint8_t delta;
    if (!(row & 7) && (((chain = *(uint64_t *)(chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
      do {
        int frag_idx;
        for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
          projected_s[row + frag_idx] = coord_column_s[row + frag_idx] / proj_column[row + frag_idx];
          projected_t[row + frag_idx] = coord_column_t[row + frag_idx] / proj_column[row + frag_idx];
        }

        delta = (chain & 0xFF00000000000000) >> 56;

        if (!delta) break;
        row += 7 + delta;
      } while (!(row & 7) && (((chain = *(uint64_t *)(chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
    }
    else if (!(row & 3) && (((chain = *(uint32_t *)(chain_column + row)) & 0xFFFFFF) == 0x010101)) {
      do {
        int frag_idx;
        for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
          projected_s[row + frag_idx] = coord_column_s[row + frag_idx] / proj_column[row + frag_idx];
          projected_t[row + frag_idx] = coord_column_t[row + frag_idx] / proj_column[row + frag_idx];
        }

        delta = (chain & 0xFF000000) >> 24;
        if (!delta) break;
        row += 3 + delta;
      } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, chain_column));
    }
    else {
      do {
        projected_s[row] = coord_column_s[row] / proj_column[row];
        projected_t[row] = coord_column_t[row] / proj_column[row];

        delta = chain_column[row];
        if (!delta) break;
        row += delta;
      } while (row & 3);
    }
    if (!delta) break;
  }


  struct sampler_2d *samplers;
  samplers = split_execution_chains_to_sampler_tex_chains(exec, exec_chain, SAMPLER_2D_REG_PTR(x->children_[0], 0));

  texture_2D_lookup_impl(samplers, red_column, green_column, blue_column, alpha_column, projected_s, projected_t, NULL);
}

void builtin_texture2DProj_v3_bias_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x) {
  uint8_t *restrict chain_column = exec->exec_chain_reg_;
  float *restrict red_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 0);
  float *restrict green_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 1);
  float *restrict blue_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 2);
  float *restrict alpha_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 3);
  float *restrict coord_column_s = FLOAT_REG_PTR(x->children_[1], 0);
  float *restrict coord_column_t = FLOAT_REG_PTR(x->children_[1], 1);
  float *restrict proj_column = FLOAT_REG_PTR(x->children_[1], 2);
  float *restrict bias_column = FLOAT_REG_PTR(x->children_[2], 0);
  float *restrict projected_s = exec->sampler_2d_projected_s_;
  float *restrict projected_t = exec->sampler_2d_projected_t_;

  uint32_t row = exec_chain;
  for (;;) {
    uint64_t chain;
    uint8_t delta;
    if (!(row & 7) && (((chain = *(uint64_t *)(chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
      do {
        int frag_idx;
        for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
          projected_s[row + frag_idx] = coord_column_s[row + frag_idx] / proj_column[row + frag_idx];
          projected_t[row + frag_idx] = coord_column_t[row + frag_idx] / proj_column[row + frag_idx];
        }

        delta = (chain & 0xFF00000000000000) >> 56;

        if (!delta) break;
        row += 7 + delta;
      } while (!(row & 7) && (((chain = *(uint64_t *)(chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
    }
    else if (!(row & 3) && (((chain = *(uint32_t *)(chain_column + row)) & 0xFFFFFF) == 0x010101)) {
      do {
        int frag_idx;
        for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
          projected_s[row + frag_idx] = coord_column_s[row + frag_idx] / proj_column[row + frag_idx];
          projected_t[row + frag_idx] = coord_column_t[row + frag_idx] / proj_column[row + frag_idx];
        }

        delta = (chain & 0xFF000000) >> 24;
        if (!delta) break;
        row += 3 + delta;
      } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, chain_column));
    }
    else {
      do {
        projected_s[row] = coord_column_s[row] / proj_column[row];
        projected_t[row] = coord_column_t[row] / proj_column[row];

        delta = chain_column[row];
        if (!delta) break;
        row += delta;
      } while (row & 3);
    }
    if (!delta) break;
  }


  struct sampler_2d *samplers;
  samplers = split_execution_chains_to_sampler_tex_chains(exec, exec_chain, SAMPLER_2D_REG_PTR(x->children_[0], 0));

  texture_2D_bias_lookup_impl(samplers, red_column, green_column, blue_column, alpha_column, projected_s, projected_t, bias_column, NULL);
}

void builtin_texture2DProj_v4_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x) {
  uint8_t *restrict chain_column = exec->exec_chain_reg_;
  float *restrict red_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 0);
  float *restrict green_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 1);
  float *restrict blue_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 2);
  float *restrict alpha_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 3); 
  float *restrict coord_column_s = FLOAT_REG_PTR(x->children_[1], 0);
  float *restrict coord_column_t = FLOAT_REG_PTR(x->children_[1], 1);
  float *restrict proj_column = FLOAT_REG_PTR(x->children_[1], 3);
  float *restrict projected_s = exec->sampler_2d_projected_s_;
  float *restrict projected_t = exec->sampler_2d_projected_t_;

  uint32_t row = exec_chain;
  for (;;) {
    uint64_t chain;
    uint8_t delta;
    if (!(row & 7) && (((chain = *(uint64_t *)(chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
      do {
        int frag_idx;
        for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
          projected_s[row + frag_idx] = coord_column_s[row + frag_idx] / proj_column[row + frag_idx];
          projected_t[row + frag_idx] = coord_column_t[row + frag_idx] / proj_column[row + frag_idx];
        }

        delta = (chain & 0xFF00000000000000) >> 56;

        if (!delta) break;
        row += 7 + delta;
      } while (!(row & 7) && (((chain = *(uint64_t *)(chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
    }
    else if (!(row & 3) && (((chain = *(uint32_t *)(chain_column + row)) & 0xFFFFFF) == 0x010101)) {
      do {
        int frag_idx;
        for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
          projected_s[row + frag_idx] = coord_column_s[row + frag_idx] / proj_column[row + frag_idx];
          projected_t[row + frag_idx] = coord_column_t[row + frag_idx] / proj_column[row + frag_idx];
        }

        delta = (chain & 0xFF000000) >> 24;
        if (!delta) break;
        row += 3 + delta;
      } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, chain_column));
    }
    else {
      do {
        projected_s[row] = coord_column_s[row] / proj_column[row];
        projected_t[row] = coord_column_t[row] / proj_column[row];

        delta = chain_column[row];
        if (!delta) break;
        row += delta;
      } while (row & 3);
    }
    if (!delta) break;
  }


  struct sampler_2d *samplers;
  samplers = split_execution_chains_to_sampler_tex_chains(exec, exec_chain, SAMPLER_2D_REG_PTR(x->children_[0], 0));

  texture_2D_lookup_impl(samplers, red_column, green_column, blue_column, alpha_column, projected_s, projected_t, NULL);
}

void builtin_texture2DProj_v4_bias_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x) {
  uint8_t *restrict chain_column = exec->exec_chain_reg_;
  float *restrict red_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 0);
  float *restrict green_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 1);
  float *restrict blue_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 2);
  float *restrict alpha_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 3);
  float *restrict coord_column_s = FLOAT_REG_PTR(x->children_[1], 0);
  float *restrict coord_column_t = FLOAT_REG_PTR(x->children_[1], 1);
  float *restrict proj_column = FLOAT_REG_PTR(x->children_[1], 3);
  float *restrict bias_column = FLOAT_REG_PTR(x->children_[2], 0);
  float *restrict projected_s = exec->sampler_2d_projected_s_;
  float *restrict projected_t = exec->sampler_2d_projected_t_;

  uint32_t row = exec_chain;
  for (;;) {
    uint64_t chain;
    uint8_t delta;
    if (!(row & 7) && (((chain = *(uint64_t *)(chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
      do {
        int frag_idx;
        for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
          projected_s[row + frag_idx] = coord_column_s[row + frag_idx] / proj_column[row + frag_idx];
          projected_t[row + frag_idx] = coord_column_t[row + frag_idx] / proj_column[row + frag_idx];
        }

        delta = (chain & 0xFF00000000000000) >> 56;

        if (!delta) break;
        row += 7 + delta;
      } while (!(row & 7) && (((chain = *(uint64_t *)(chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
    }
    else if (!(row & 3) && (((chain = *(uint32_t *)(chain_column + row)) & 0xFFFFFF) == 0x010101)) {
      do {
        int frag_idx;
        for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
          projected_s[row + frag_idx] = coord_column_s[row + frag_idx] / proj_column[row + frag_idx];
          projected_t[row + frag_idx] = coord_column_t[row + frag_idx] / proj_column[row + frag_idx];
        }

        delta = (chain & 0xFF000000) >> 24;
        if (!delta) break;
        row += 3 + delta;
      } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, chain_column));
    }
    else {
      do {
        projected_s[row] = coord_column_s[row] / proj_column[row];
        projected_t[row] = coord_column_t[row] / proj_column[row];

        delta = chain_column[row];
        if (!delta) break;
        row += delta;
      } while (row & 3);
    }
    if (!delta) break;
  }


  struct sampler_2d *samplers;
  samplers = split_execution_chains_to_sampler_tex_chains(exec, exec_chain, SAMPLER_2D_REG_PTR(x->children_[0], 0));

  texture_2D_bias_lookup_impl(samplers, red_column, green_column, blue_column, alpha_column, projected_s, projected_t, bias_column, NULL);
}

void builtin_texture2DLod_v2_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x) {
  float *restrict red_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 0);
  float *restrict green_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 1);
  float *restrict blue_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 2);
  float *restrict alpha_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 3);
  float *restrict coord_column_s = FLOAT_REG_PTR(x->children_[1], 0);
  float *restrict coord_column_t = FLOAT_REG_PTR(x->children_[1], 1);
  float *restrict lod_column = FLOAT_REG_PTR(x->children_[2], 0);

  struct sampler_2d *samplers;
  samplers = split_execution_chains_to_sampler_tex_chains(exec, exec_chain, SAMPLER_2D_REG_PTR(x->children_[0], 0));

  texture_2D_lod_lookup_impl(samplers, red_column, green_column, blue_column, alpha_column, coord_column_s, coord_column_t, lod_column);
}

void builtin_texture2DProjLod_v3_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x) {
  uint8_t *restrict chain_column = exec->exec_chain_reg_;
  float *restrict red_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 0);
  float *restrict green_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 1);
  float *restrict blue_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 2);
  float *restrict alpha_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 3);
  float *restrict coord_column_s = FLOAT_REG_PTR(x->children_[1], 0);
  float *restrict coord_column_t = FLOAT_REG_PTR(x->children_[1], 1);
  float *restrict proj_column = FLOAT_REG_PTR(x->children_[1], 2);
  float *restrict lod_column = FLOAT_REG_PTR(x->children_[2], 0);
  float *restrict projected_s = exec->sampler_2d_projected_s_;
  float *restrict projected_t = exec->sampler_2d_projected_t_;

  uint32_t row = exec_chain;
  for (;;) {
    uint64_t chain;
    uint8_t delta;
    if (!(row & 7) && (((chain = *(uint64_t *)(chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
      do {
        int frag_idx;
        for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
          projected_s[row + frag_idx] = coord_column_s[row + frag_idx] / proj_column[row + frag_idx];
          projected_t[row + frag_idx] = coord_column_t[row + frag_idx] / proj_column[row + frag_idx];
        }

        delta = (chain & 0xFF00000000000000) >> 56;

        if (!delta) break;
        row += 7 + delta;
      } while (!(row & 7) && (((chain = *(uint64_t *)(chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
    }
    else if (!(row & 3) && (((chain = *(uint32_t *)(chain_column + row)) & 0xFFFFFF) == 0x010101)) {
      do {
        int frag_idx;
        for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
          projected_s[row + frag_idx] = coord_column_s[row + frag_idx] / proj_column[row + frag_idx];
          projected_t[row + frag_idx] = coord_column_t[row + frag_idx] / proj_column[row + frag_idx];
        }

        delta = (chain & 0xFF000000) >> 24;
        if (!delta) break;
        row += 3 + delta;
      } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, chain_column));
    }
    else {
      do {
        projected_s[row] = coord_column_s[row] / proj_column[row];
        projected_t[row] = coord_column_t[row] / proj_column[row];

        delta = chain_column[row];
        if (!delta) break;
        row += delta;
      } while (row & 3);
    }
    if (!delta) break;
  }


  struct sampler_2d *samplers;
  samplers = split_execution_chains_to_sampler_tex_chains(exec, exec_chain, SAMPLER_2D_REG_PTR(x->children_[0], 0));

  texture_2D_lod_lookup_impl(samplers, red_column, green_column, blue_column, alpha_column, projected_s, projected_t, lod_column);
}

void builtin_texture2DProjLod_v4_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x) {
  uint8_t *restrict chain_column = exec->exec_chain_reg_;
  float *restrict red_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 0);
  float *restrict green_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 1);
  float *restrict blue_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 2);
  float *restrict alpha_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 3);
  float *restrict coord_column_s = FLOAT_REG_PTR(x->children_[1], 0);
  float *restrict coord_column_t = FLOAT_REG_PTR(x->children_[1], 1);
  float *restrict proj_column = FLOAT_REG_PTR(x->children_[1], 3);
  float *restrict lod_column = FLOAT_REG_PTR(x->children_[2], 0);
  float *restrict projected_s = exec->sampler_2d_projected_s_;
  float *restrict projected_t = exec->sampler_2d_projected_t_;

  uint32_t row = exec_chain;
  for (;;) {
    uint64_t chain;
    uint8_t delta;
    if (!(row & 7) && (((chain = *(uint64_t *)(chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101)) {
      do {
        int frag_idx;
        for (frag_idx = 0; frag_idx < 8; ++frag_idx) {
          projected_s[row + frag_idx] = coord_column_s[row + frag_idx] / proj_column[row + frag_idx];
          projected_t[row + frag_idx] = coord_column_t[row + frag_idx] / proj_column[row + frag_idx];
        }

        delta = (chain & 0xFF00000000000000) >> 56;

        if (!delta) break;
        row += 7 + delta;
      } while (!(row & 7) && (((chain = *(uint64_t *)(chain_column + row)) & 0xFFFFFFFFFFFFFFULL) == 0x01010101010101));
    }
    else if (!(row & 3) && (((chain = *(uint32_t *)(chain_column + row)) & 0xFFFFFF) == 0x010101)) {
      do {
        int frag_idx;
        for (frag_idx = 0; frag_idx < 4; ++frag_idx) {
          projected_s[row + frag_idx] = coord_column_s[row + frag_idx] / proj_column[row + frag_idx];
          projected_t[row + frag_idx] = coord_column_t[row + frag_idx] / proj_column[row + frag_idx];
        }

        delta = (chain & 0xFF000000) >> 24;
        if (!delta) break;
        row += 3 + delta;
      } while (!(row & 3) && S2D_TEX_CHAIN_CONTINUE4( chain, row, chain_column));
    }
    else {
      do {
        projected_s[row] = coord_column_s[row] / proj_column[row];
        projected_t[row] = coord_column_t[row] / proj_column[row];

        delta = chain_column[row];
        if (!delta) break;
        row += delta;
      } while (row & 3);
    }
    if (!delta) break;
  }


  struct sampler_2d *samplers;
  samplers = split_execution_chains_to_sampler_tex_chains(exec, exec_chain, SAMPLER_2D_REG_PTR(x->children_[0], 0));

  texture_2D_lod_lookup_impl(samplers, red_column, green_column, blue_column, alpha_column, projected_s, projected_t, lod_column);
}


void builtin_textureCube_v3_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x) {
  float *restrict red_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 0);
  float *restrict green_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 1);
  float *restrict blue_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 2);
  float *restrict alpha_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 3);
  float *restrict coord_column_s = FLOAT_REG_PTR(x->children_[1], 0);
  float *restrict coord_column_t = FLOAT_REG_PTR(x->children_[1], 1);
  float *restrict coord_column_r = FLOAT_REG_PTR(x->children_[1], 2);
  float *restrict projected_s = exec->sampler_2d_projected_s_;
  float *restrict projected_t = exec->sampler_2d_projected_t_;
  float *restrict cube_lod = exec->sampler_2d_cube_lod_;

  struct sampler_2d *samplers;
  samplers = split_execution_chains_to_cubemap_sampler_tex_chains(exec, exec_chain,
                                                                  SAMPLER_CUBE_REG_PTR(x->children_[0], 0),
                                                                  coord_column_s, coord_column_t, coord_column_r,
                                                                  projected_s, projected_t, cube_lod);

  texture_2D_lookup_impl(samplers, red_column, green_column, blue_column, alpha_column, projected_s, projected_t, cube_lod);
}

void builtin_textureCube_v3_bias_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x) {
  float *restrict red_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 0);
  float *restrict green_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 1);
  float *restrict blue_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 2);
  float *restrict alpha_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 3);
  float *restrict coord_column_s = FLOAT_REG_PTR(x->children_[1], 0);
  float *restrict coord_column_t = FLOAT_REG_PTR(x->children_[1], 1);
  float *restrict coord_column_r = FLOAT_REG_PTR(x->children_[1], 2);
  float *restrict bias_column = FLOAT_REG_PTR(x->children_[2], 0);
  float *restrict projected_s = exec->sampler_2d_projected_s_;
  float *restrict projected_t = exec->sampler_2d_projected_t_;
  float *restrict cube_lod = exec->sampler_2d_cube_lod_;

  struct sampler_2d *samplers;
  samplers = split_execution_chains_to_cubemap_sampler_tex_chains(exec, exec_chain,
                                                                  SAMPLER_CUBE_REG_PTR(x->children_[0], 0),
                                                                  coord_column_s, coord_column_t, coord_column_r,
                                                                  projected_s, projected_t, cube_lod);

  texture_2D_bias_lookup_impl(samplers, red_column, green_column, blue_column, alpha_column, projected_s, projected_t, bias_column, cube_lod);
}

void builtin_textureCubeLod_v3_runtime(struct sl_execution *exec, int exec_chain, struct sl_expr *x) {
  float *restrict red_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 0);
  float *restrict green_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 1);
  float *restrict blue_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 2);
  float *restrict alpha_column = FLOAT_REG_PTR_NRV(&x->base_regs_, 3);
  float *restrict coord_column_s = FLOAT_REG_PTR(x->children_[1], 0);
  float *restrict coord_column_t = FLOAT_REG_PTR(x->children_[1], 1);
  float *restrict coord_column_r = FLOAT_REG_PTR(x->children_[1], 2);
  float *restrict lod_column = FLOAT_REG_PTR(x->children_[2], 0);
  float *restrict projected_s = exec->sampler_2d_projected_s_;
  float *restrict projected_t = exec->sampler_2d_projected_t_;

  struct sampler_2d *samplers;
  samplers = split_execution_chains_to_cubemap_sampler_tex_chains(exec, exec_chain,
                                                                  SAMPLER_CUBE_REG_PTR(x->children_[0], 0),
                                                                  coord_column_s, coord_column_t, coord_column_r,
                                                                  projected_s, projected_t, NULL);

  texture_2D_lod_lookup_impl(samplers, red_column, green_column, blue_column, alpha_column, projected_s, projected_t, lod_column);
}

int sampler_2d_set_storage(struct sampler_2d *s2d, int level, enum s2d_tex_components internal_format,
                           enum s2d_tex_components read_format, int width, int height) {
  if (s2d->num_maps_ <= level) {
    /* Resize to fit level, within reason for level */
    if (level >= SAMPLER_2D_MAX_NUM_MIPMAPS) return SL_ERR_INVALID_ARG;
    struct sampler_2d_map *s2dm = (struct sampler_2d_map *)realloc(s2d->mipmaps_, (level + 1) * sizeof(struct sampler_2d_map));
    if (!s2dm) return SL_ERR_NO_MEM;
    size_t n;
    for (n = s2d->num_maps_; n <= (size_t)level; ++n) {
      s2dm[n].width_ = 0;
      s2dm[n].height_ = 0;
      s2dm[n].repeat_mask_s_ = 0;
      s2dm[n].repeat_mask_t_ = 0;
      s2dm[n].components_ = s2d_rgb;
      s2dm[n].read_components_ = s2d_rgb;
      s2dm[n].num_bytes_per_bitmap_row_ = 0;
      s2dm[n].bitmap_ = NULL;
      s2dm[n].specified_internal_format_ = 0;
      s2dm[n].specified_type_ = 0;
    }
    s2d->mipmaps_ = s2dm;
    s2d->num_maps_ = level + 1;
  }

  struct sampler_2d_map *lvl = s2d->mipmaps_ + level;
  size_t num_bytes_per_pixel = 0;
  switch (internal_format) {
    case s2d_alpha:
    case s2d_luminance:
      num_bytes_per_pixel = 1;
      break;
    case s2d_luminance_alpha:
      num_bytes_per_pixel = 2;
      break;
    case s2d_rgb:
      num_bytes_per_pixel = 3;
      break;
    case s2d_rgba:
      num_bytes_per_pixel = 4;
      break;
  }
  /* One spare texel each way: bilinear filtering addresses (s+1, t+1), which at
   * the far edge is one past the last texel. Its weight there is zero, but the
   * address is still formed, and the repeat mask only folds it back in range
   * when the dimension is a power of two. */
  size_t num_bytes_per_row_nonaligned = num_bytes_per_pixel * ((size_t)width + 1);
  size_t num_bytes_per_row_8B_aligned = (num_bytes_per_row_nonaligned + 7) & ~(size_t)7;
  /* oversize the height to accommodate for 2x2 pixel fragment processing for the case
   * where this texture is used as a framebuffer - if the height is odd, we'll need an 
   * extra row of scratch memory allocated such that an even line follows the last (odd) 
   * line. */
  size_t alloc_height = (((size_t)height + 1) + 1) & ~(size_t)1;

  void *new_bitmap = malloc(num_bytes_per_row_8B_aligned * (size_t)alloc_height);
  if (!new_bitmap) return SL_ERR_NO_MEM;
  /* Re-specifying a level (a second TexImage2D on the same level) replaces its
   * storage; the old bitmap would otherwise be unreachable. Callers flush the
   * backend first, so no pending GPU readback still points at it. */
  free(lvl->bitmap_);
  /* Zero the whole allocation. The blitter fills only the used texels; the
   * spare edge texel and the row padding are read by the bilinear filter and
   * by mipmap generation, so they must not be uninitialised. */
  memset(new_bitmap, 0, num_bytes_per_row_8B_aligned * (size_t)alloc_height);
  lvl->bitmap_ = new_bitmap;
  lvl->components_ = internal_format;
  lvl->read_components_ = read_format;
  lvl->width_ = width;
  lvl->height_ = height;
  lvl->num_bytes_per_bitmap_row_ = num_bytes_per_row_8B_aligned;
  sampler_2d_update_level_repetition_masks(s2d);
  sampler_2d_update_completeness(s2d);

  return SL_ERR_OK;
}

/* Records the format, internal format and type an array was specified with.
 * Completeness asks for the same three in every array of a texture, and the
 * storage cannot tell an RGB array from an RGBA one, so the storage components
 * are not enough to compare (ES 2.0 v2.0.25 3.7.10). <type> is 0 for an array
 * that glCopyTexImage2D took from the framebuffer. */
int sampler_2d_set_specified_format(struct sampler_2d *s2d, int level, uint32_t internal_format, uint32_t type) {
  if ((level < 0) || ((size_t) level >= (size_t) s2d->num_maps_)) return SL_ERR_INVALID_ARG;
  s2d->mipmaps_[level].specified_internal_format_ = internal_format;
  s2d->mipmaps_[level].specified_type_ = type;
  sampler_2d_update_completeness(s2d);
  return SL_ERR_OK;
}

int sampler_2d_set_image(struct sampler_2d *s2d, int level, enum s2d_tex_components internal_format, int width, int height,
                         enum blitter_data_type src_datatype, void *src_data) {
  int r;
  r = sampler_2d_set_storage(s2d, level, internal_format, internal_format, width, height);
  if (r) return r;

  struct sampler_2d_map *lvl = s2d->mipmaps_ + level;
  
  size_t num_bytes_per_src_pixel = 0;
  switch (src_datatype) {
    case blit_unsigned_byte:
      switch (lvl->components_) {
        case s2d_alpha:
        case s2d_luminance:
          num_bytes_per_src_pixel = 1;
          break;
        case s2d_luminance_alpha:
          num_bytes_per_src_pixel = 2;
          break;
        case s2d_rgb:
          num_bytes_per_src_pixel = 3;
          break;
        case s2d_rgba:
          num_bytes_per_src_pixel = 4;
          break;
      }
      break;
    case blit_unsigned_short_565:
    case blit_unsigned_short_4444:
    case blit_unsigned_short_5551:
      num_bytes_per_src_pixel = 2;
      break;
  }
  size_t num_bytes_per_src_row = num_bytes_per_src_pixel * width;

  blitter_blit(lvl->bitmap_, src_data, lvl->num_bytes_per_bitmap_row_, num_bytes_per_src_row, 
               (size_t)width, (size_t)height, (enum blitter_components) lvl->components_, src_datatype);

  sampler_2d_update_completeness(s2d);
  sampler_2d_update_level_repetition_masks(s2d);

  return SL_ERR_OK;
}

int sampler_2d_generate_mipmaps(struct sampler_2d *s2d) {
  if (s2d->num_maps_ == 0) {
    return SL_ERR_INVALID_ARG;
  }
  s2d->is_complete_ = 0;
  /* Reset the number of mipmaps to 1 (keep the level 0 mipmap),
   * and then generate each as we go */
  size_t n;
  for (n = 1; n < s2d->num_maps_; ++n) {
    struct sampler_2d_map *s2dm = s2d->mipmaps_ + n;
    free(s2dm->bitmap_);
  }
  s2d->num_maps_ = 1;

  int lvl_width, lvl_height;
  lvl_width = s2d->mipmaps_[0].width_;
  lvl_height = s2d->mipmaps_[0].height_;
  int level = 1;
  int r;
  while ((lvl_width > 1) || (lvl_height > 1)) {
    lvl_width = lvl_width / 2;
    if (lvl_width == 0) lvl_width = 1;
    lvl_height = lvl_height / 2;
    if (lvl_height == 0) lvl_height = 1;

    r = sampler_2d_set_storage(s2d, level, s2d->mipmaps_[level-1].components_,
                               s2d->mipmaps_[level-1].read_components_, lvl_width, lvl_height);
    if (r) return r;

    /* The derived arrays have the same format, internal format and type as the
     * level zero array (ES 2.0 v2.0.25 3.7.11), otherwise generating mipmaps
     * for a texture would make it incomplete. */
    sampler_2d_set_specified_format(s2d, level, s2d->mipmaps_[0].specified_internal_format_,
                                    s2d->mipmaps_[0].specified_type_);

    size_t bytes_per_pixel = 0;
    switch (s2d->mipmaps_[level].components_) {
      case s2d_alpha:
      case s2d_luminance:
        bytes_per_pixel = 1;
        break;
      case s2d_luminance_alpha:
        bytes_per_pixel = 2;
        break;
      case s2d_rgb:
        bytes_per_pixel = 3;
        break;
      case s2d_rgba:
        bytes_per_pixel = 4;
        break;
    }

    size_t child_stride = s2d->mipmaps_[level].num_bytes_per_bitmap_row_;
    size_t parent_stride = s2d->mipmaps_[level-1].num_bytes_per_bitmap_row_;
    int row, col;
    uint8_t * restrict child_ptr;
    uint8_t * restrict parent_ptr;
    uint8_t * restrict child_row_ptr;
    uint8_t * restrict parent_row_ptr;
    child_row_ptr = (uint8_t * restrict)s2d->mipmaps_[level].bitmap_;
    parent_row_ptr = (uint8_t * restrict)s2d->mipmaps_[level - 1].bitmap_;
    int is_vertically_flat = s2d->mipmaps_[level-1].height_ == 1;
    int is_horizontally_flat = s2d->mipmaps_[level-1].width_ == 1;
    for (row = 0; row < lvl_height; ++row) {
      child_ptr = child_row_ptr;
      parent_ptr = parent_row_ptr;
      child_row_ptr += child_stride;
      parent_row_ptr += parent_stride + parent_stride;
      for (col = 0; col < lvl_width; ++col) {
        uint16_t val;
        size_t k;
        for (k = 0; k < bytes_per_pixel; ++k) {
          if (!is_vertically_flat) {
            if (!is_horizontally_flat) {
              val = parent_ptr[0];
              val += parent_ptr[bytes_per_pixel];
              val += parent_ptr[parent_stride];
              val += parent_ptr[parent_stride + bytes_per_pixel];
              val /= 4;
            }
            else {
              val = parent_ptr[0];
              val += parent_ptr[parent_stride];
              val /= 2;
            }
          }
          else {
            if (!is_horizontally_flat) {
              val = parent_ptr[0];
              val += parent_ptr[bytes_per_pixel];
              val /= 2;
            }
            else {
              val = parent_ptr[0];
            }
          }
          *child_ptr++ = (uint8_t)val;
          parent_ptr++;
        }
        parent_ptr += bytes_per_pixel;
      }
    }

    level++;
  }

  sampler_2d_update_completeness(s2d);

  return SL_ERR_OK;
}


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

#ifndef AEX_DRAW_PARAMS_H
#define AEX_DRAW_PARAMS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>

#include "primitive_assembly.h" /* brings blend.h and rasterizer.h, forward-declares
                                 * sl_shader, attrib_set, attrib_routing,
                                 * clipping_stage and defines the enums below. */

struct primitive_assembly;
struct fragment_buffer;
struct sl_uniform_table;

/* One normalized draw.
 *
 * This is the single value that crosses the seam in perform_draw(): the software
 * renderer (primitive_assembly_draw_elements) and any GPU backend consume the
 * same struct, so the GL state -> draw projection is written once and cannot
 * drift between the two paths.
 *
 * The fields mirror the parameters of primitive_assembly_draw_elements()
 * (primitive_assembly.h:178) one for one, in the same order and with the same
 * types, so a backend can hand the struct straight back to the software
 * rasterizer when it declines a draw. The only additions are the three objects a
 * backend needs that the software call derives internally: the program's uniform
 * table is reached through the shaders, and the raw pointers below are exactly
 * the ones the software call receives.
 *
 * The pointers (attachment bitmaps, indices, objects) are valid only for the
 * duration of the draw; a backend must not retain them across frames (trap 11).
 */
struct aex_draw_params {
  /* Objects (primitive_assembly_draw_elements params 1-8) */
  struct primitive_assembly *pa_;
  struct attrib_set *as_;
  struct sl_shader *vertex_shader_;
  struct attrib_routing *ar_;
  struct clipping_stage *cs_;
  struct rasterizer *ras_;
  struct fragment_buffer *fragbuf_;
  struct sl_shader *fragment_shader_;

  /* The bound program's uniform table. The uniform data lives on the program,
   * not the shaders, so a GPU backend needs it to pack the constant buffer the
   * same way glUniform* wrote it (by location). May be NULL if the program has no
   * uniforms; a backend treats NULL as "no uniform data". */
  struct sl_uniform_table *uniforms_;

  /* Sampler texture units: sampler_2d_units_[unit] is the struct sampler_2d *
   * bound to that texture unit (or NULL). A sampler2D uniform's texture unit is
   * the integer written by glUniform1i into the uniform slab; a backend reads it
   * and looks the unit up here to find the image to sample. The array has
   * num_sampler_2d_units_ entries. Both may be NULL/0 when the program uses no
   * samplers. */
  void **sampler_2d_units_;
  size_t num_sampler_2d_units_;

  /* Viewport and depth range */
  int32_t vp_x_;
  int32_t vp_y_;
  uint32_t vp_width_;
  uint32_t vp_height_;
  float depth_range_near_;
  float depth_range_far_;

  /* Screen (framebuffer) dimensions */
  uint32_t screen_width_;
  uint32_t screen_height_;

  /* Bumped whenever the framebuffer contents change outside a draw (glClear).
   * A backend that caches its render target across draws uses this to detect
   * that its cached copy is stale and must be re-seeded from the CPU buffers. */
  unsigned long framebuffer_generation_;

  /* Scissor, counted from the bottom as GLES2 does */
  int32_t scissor_left_;
  int32_t scissor_bottom_counted_from_bottom_;
  int32_t scissor_width_;
  int32_t scissor_height_;

  /* Depth buffer resolution */
  uint32_t max_z_;

  /* Color attachment (rgba) */
  uint8_t *rgba_;
  size_t rgba_stride_;

  /* Depth attachment (zbuf) */
  uint8_t *zbuf_;
  size_t zbuf_stride_;
  size_t zbuf_step_;

  /* Stencil attachment (stencil_buf) */
  uint8_t *stencil_buf_;
  size_t stencil_stride_;
  size_t stencil_step_;

  /* Culling: a mask of RASTERIZER_CLOCKWISE / RASTERIZER_COUNTERCLOCKWISE */
  int permitted_orientations_;

  /* Which winding (RASTERIZER_CLOCKWISE / RASTERIZER_COUNTERCLOCKWISE) counts as
   * front-facing, from glFrontFace(). The software rasterizer reports the
   * winding of each triangle it processes; gl_FrontFacing is that comparison. */
  int front_facing_orientation_;

  /* Stencil test */
  int enable_stencil_test_;
  uint32_t stencil_cw_mask_;
  primitive_assembly_stencil_func_t stencil_cw_func_;
  uint32_t stencil_cw_func_ref_;
  uint32_t stencil_cw_func_mask_;
  primitive_assembly_stencil_op_t stencil_cw_sfail_;
  primitive_assembly_stencil_op_t stencil_cw_zfail_;
  primitive_assembly_stencil_op_t stencil_cw_zpass_;
  uint32_t stencil_ccw_mask_;
  primitive_assembly_stencil_func_t stencil_ccw_func_;
  uint32_t stencil_ccw_func_ref_;
  uint32_t stencil_ccw_func_mask_;
  primitive_assembly_stencil_op_t stencil_ccw_sfail_;
  primitive_assembly_stencil_op_t stencil_ccw_zfail_;
  primitive_assembly_stencil_op_t stencil_ccw_zpass_;

  /* Depth test */
  int enable_zbuf_test_;
  primitive_assembly_zbuf_func_t zbuf_func_;
  int enable_zbuf_write_;

  /* Color write mask */
  int enable_red_;
  int enable_green_;
  int enable_blue_;
  int enable_alpha_;

  /* Blending (already normalized: a disabled blend is FUNC_ADD with ONE/ZERO) */
  blend_eq_t rgb_eq_;
  blend_eq_t alpha_eq_;
  blend_func_t src_rgb_fn_;
  blend_func_t src_alpha_fn_;
  blend_func_t dst_rgb_fn_;
  blend_func_t dst_alpha_fn_;
  uint8_t constant_red_;
  uint8_t constant_grn_;
  uint8_t constant_blu_;
  uint8_t constant_alpha_;

  /* Polygon offset */
  float offset_factor_;
  float offset_units_;

  /* Primitive */
  primitive_assembly_mode_t mode_;
  size_t num_elements_;
  primitive_assembly_index_type_t index_type_;
  size_t arrayed_starting_index_;
  const void *indices_;
};

/* Fill every field of dst from the fields of src, so that passing src through the
 * seam and then handing dst to primitive_assembly_draw_elements() is equivalent to
 * the direct call. Kept as a function (not a memcpy) so a field added to one side
 * is a compile error, not silent corruption. */
void aex_draw_params_assign(struct aex_draw_params *dst, const struct aex_draw_params *src);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* AEX_DRAW_PARAMS_H */

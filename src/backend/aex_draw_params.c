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

#include "aex_draw_params.h"

/* Field-by-field copy. A plain memcpy would be correct today, but a field added
 * to the struct later would then be copied by accident (if it happened to be
 * between existing fields) or silently skipped (if appended and the size was
 * hardcoded). Writing every field out makes such a change a compile error here. */
void aex_draw_params_assign(struct aex_draw_params *dst, const struct aex_draw_params *src) {
  dst->pa_ = src->pa_;
  dst->as_ = src->as_;
  dst->vertex_shader_ = src->vertex_shader_;
  dst->ar_ = src->ar_;
  dst->cs_ = src->cs_;
  dst->ras_ = src->ras_;
  dst->fragbuf_ = src->fragbuf_;
  dst->fragment_shader_ = src->fragment_shader_;
  dst->uniforms_ = src->uniforms_;
  dst->sampler_2d_units_ = src->sampler_2d_units_;
  dst->num_sampler_2d_units_ = src->num_sampler_2d_units_;

  dst->vp_x_ = src->vp_x_;
  dst->vp_y_ = src->vp_y_;
  dst->vp_width_ = src->vp_width_;
  dst->vp_height_ = src->vp_height_;
  dst->depth_range_near_ = src->depth_range_near_;
  dst->depth_range_far_ = src->depth_range_far_;

  dst->screen_width_ = src->screen_width_;
  dst->screen_height_ = src->screen_height_;

  dst->scissor_left_ = src->scissor_left_;
  dst->scissor_bottom_counted_from_bottom_ = src->scissor_bottom_counted_from_bottom_;
  dst->scissor_width_ = src->scissor_width_;
  dst->scissor_height_ = src->scissor_height_;

  dst->max_z_ = src->max_z_;

  dst->rgba_ = src->rgba_;
  dst->rgba_stride_ = src->rgba_stride_;

  dst->zbuf_ = src->zbuf_;
  dst->zbuf_stride_ = src->zbuf_stride_;
  dst->zbuf_step_ = src->zbuf_step_;

  dst->stencil_buf_ = src->stencil_buf_;
  dst->stencil_stride_ = src->stencil_stride_;
  dst->stencil_step_ = src->stencil_step_;

  dst->permitted_orientations_ = src->permitted_orientations_;
  dst->front_facing_orientation_ = src->front_facing_orientation_;

  dst->enable_stencil_test_ = src->enable_stencil_test_;
  dst->stencil_cw_mask_ = src->stencil_cw_mask_;
  dst->stencil_cw_func_ = src->stencil_cw_func_;
  dst->stencil_cw_func_ref_ = src->stencil_cw_func_ref_;
  dst->stencil_cw_func_mask_ = src->stencil_cw_func_mask_;
  dst->stencil_cw_sfail_ = src->stencil_cw_sfail_;
  dst->stencil_cw_zfail_ = src->stencil_cw_zfail_;
  dst->stencil_cw_zpass_ = src->stencil_cw_zpass_;
  dst->stencil_ccw_mask_ = src->stencil_ccw_mask_;
  dst->stencil_ccw_func_ = src->stencil_ccw_func_;
  dst->stencil_ccw_func_ref_ = src->stencil_ccw_func_ref_;
  dst->stencil_ccw_func_mask_ = src->stencil_ccw_func_mask_;
  dst->stencil_ccw_sfail_ = src->stencil_ccw_sfail_;
  dst->stencil_ccw_zfail_ = src->stencil_ccw_zfail_;
  dst->stencil_ccw_zpass_ = src->stencil_ccw_zpass_;

  dst->enable_zbuf_test_ = src->enable_zbuf_test_;
  dst->zbuf_func_ = src->zbuf_func_;
  dst->enable_zbuf_write_ = src->enable_zbuf_write_;

  dst->enable_red_ = src->enable_red_;
  dst->enable_green_ = src->enable_green_;
  dst->enable_blue_ = src->enable_blue_;
  dst->enable_alpha_ = src->enable_alpha_;

  dst->rgb_eq_ = src->rgb_eq_;
  dst->alpha_eq_ = src->alpha_eq_;
  dst->src_rgb_fn_ = src->src_rgb_fn_;
  dst->src_alpha_fn_ = src->src_alpha_fn_;
  dst->dst_rgb_fn_ = src->dst_rgb_fn_;
  dst->dst_alpha_fn_ = src->dst_alpha_fn_;
  dst->constant_red_ = src->constant_red_;
  dst->constant_grn_ = src->constant_grn_;
  dst->constant_blu_ = src->constant_blu_;
  dst->constant_alpha_ = src->constant_alpha_;

  dst->offset_factor_ = src->offset_factor_;
  dst->offset_units_ = src->offset_units_;

  dst->mode_ = src->mode_;
  dst->num_elements_ = src->num_elements_;
  dst->index_type_ = src->index_type_;
  dst->arrayed_starting_index_ = src->arrayed_starting_index_;
  dst->indices_ = src->indices_;
}

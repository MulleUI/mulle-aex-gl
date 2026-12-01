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

/* Modified by Nat: added linked-shader fields to programs and a linked-program counter to shaders for safe glDetachShader handling; documented and exported the context lifetime API and added a guarded <stddef.h> include; replaced the thread_mutex wrapper with mulle_thread_mutex_t directly; added a debug-only lock-owner field so gl_es2_ctx_dont_lock() can assert the lock is held by the calling thread (2026). */

#ifndef GL_ES2_CONTEXT_H
#define GL_ES2_CONTEXT_H

#ifndef STDINT_H_INCLUDED
#define STDINT_H_INCLUDED
#include <stdint.h>
#endif

#ifndef MULLE_CORE_H_INCLUDED
#define MULLE_CORE_H_INCLUDED
#include <mulle-core/mulle-core.h>
#endif

#ifndef STDDEF_H_INCLUDED
#define STDDEF_H_INCLUDED
#include <stddef.h>
#endif

#ifndef REF_RANGE_ALLOCATOR_H_INCLUDED
#define REF_RANGE_ALLOCATOR_H_INCLUDED
#include "ref_range_allocator.h"
#endif

#ifndef NAMED_OBJECT_TABLE_H_INCLUDED
#define NAMED_OBJECT_TABLE_H_INCLUDED
#include "named_object_table.h"
#endif

#ifndef GL_ES2_IMPL_TYPES_H_INCLUDED
#define GL_ES2_IMPL_TYPES_H_INCLUDED
#include "gl_es2_impl_types.h"
#endif

#ifndef SL_PROGRAM_H_INCLUDED
#define SL_PROGRAM_H_INCLUDED
#include "sl_program.h"
#endif

#ifndef DATA_BUFFER_H_INCLUDED
#define DATA_BUFFER_H_INCLUDED
#include "data_buffer.h"
#endif

#ifndef SAMPLER_2D_H_INCLUDED
#define SAMPLER_2D_H_INCLUDED
#include "sampler_2d.h"
#endif

#ifndef SL_SHADER_H_INCLUDED
#define SL_SHADER_H_INCLUDED
#include "sl_shader.h"
#endif

#ifndef ATTRIB_SET_H_INCLUDED
#define ATTRIB_SET_H_INCLUDED
#include "attrib_set.h"
#endif

#ifndef RASTERIZER_H_INCLUDED
#define RASTERIZER_H_INCLUDED
#include "rasterizer.h"
#endif

#ifndef AEX_BACKEND_H_INCLUDED
#define AEX_BACKEND_H_INCLUDED
#include "aex_backend.h"
#endif

/* glGet(GL_MAX_TEXTURE_IMAGE_UNITS)
 * glGet(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS)
 * glGet(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS)
 * There is one unit table, so the fragment, vertex and combined counts are the
 * same number; vertex texture fetch is not implemented. */
#define GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS 64

/* glGet(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS); vertex texture fetch is not
 * implemented. */
#define GL_ES2_IMPL_MAX_VERTEX_TEXTURE_IMAGE_UNITS 0

/* glGet(GL_MAX_VERTEX_ATTRIBS) */
#define GL_ES2_IMPL_MAX_NUM_VERTEX_ATTRIBS 1024

/* glGet(GL_MAX_DRAW_BUFFERS); the one color attachment is always draw buffer 0. */
#define GL_ES2_IMPL_MAX_DRAW_BUFFERS 1

/* The largest width or height, in pixels, of a viewport, a texture, a cube-map
 * face or a renderbuffer. One number for all four because they share the same
 * 2D bitmap and the same 32-bit dimension arithmetic, as per the design
 * document "Bits of precision needed to determine area of 2D triangle.docx".
 * Reported as GL_MAX_VIEWPORT_DIMS, GL_MAX_TEXTURE_SIZE,
 * GL_MAX_CUBE_MAP_TEXTURE_SIZE and GL_MAX_RENDERBUFFER_SIZE. */
#define GL_ES2_IMPL_MAX_DIMENSION (4194304-1)
#define GL_ES2_IMPL_MAX_VIEWPORT_DIMS         GL_ES2_IMPL_MAX_DIMENSION
#define GL_ES2_IMPL_MAX_TEXTURE_SIZE          GL_ES2_IMPL_MAX_DIMENSION
#define GL_ES2_IMPL_MAX_CUBE_MAP_TEXTURE_SIZE GL_ES2_IMPL_MAX_DIMENSION
#define GL_ES2_IMPL_MAX_RENDERBUFFER_SIZE     GL_ES2_IMPL_MAX_DIMENSION

/* The highest mipmap level a texture image can be specified for:
 * floor(log2(GL_ES2_IMPL_MAX_DIMENSION)), which is 21. glTexImage2D() and the
 * other image specification entry points generate GL_INVALID_VALUE for a level
 * greater than log2(GL_MAX_TEXTURE_SIZE), and that is the same number for a
 * cube map face, as both sizes are the one dimension above. */
#define GL_ES2_IMPL_MAX_TEXTURE_LEVEL 21

/* glGet(GL_ALIASED_LINE_WIDTH_RANGE); can pick any line width you want, as long as it is 1 */
#define GL_ES2_IMPL_MIN_LINE_WIDTH 1
#define GL_ES2_IMPL_MAX_LINE_WIDTH 1

/* glGet(GL_ALIASED_POINT_SIZE_RANGE). GLES2 6.20 requires the range to be
 * (1, max) at minimum; a lower bound of 0 is rejected by conformant
 * implementations' tests. */
#define GL_ES2_IMPL_MIN_POINT_SIZE 1
#define GL_ES2_IMPL_MAX_POINT_SIZE 1024

/* glGet(GL_MAX_VERTEX_UNIFORM_VECTORS), glGet(GL_MAX_FRAGMENT_UNIFORM_VECTORS)
 * and glGet(GL_MAX_VARYING_VECTORS). The shader backend bounds a shader by its
 * total number of register rows (SL_EXEC_CHAIN_MAX_NUM_ROWS), not by a
 * per-stage vector count, so there is no single real limit to report. The ES
 * 2.0 minimums are reported instead: under-reporting only makes a consumer more
 * conservative, while over-reporting would promise a shader the register file
 * may not be able to hold. */
#define GL_ES2_IMPL_MAX_VERTEX_UNIFORM_VECTORS   128
#define GL_ES2_IMPL_MAX_FRAGMENT_UNIFORM_VECTORS 16
#define GL_ES2_IMPL_MAX_VARYING_VECTORS          8

#ifdef __cplusplus
extern "C" {
#endif

enum gl_es2_framebuffer_attachment_object_type {
  gl_es2_faot_none,         /* GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE of GL_NONE */
  gl_es2_faot_renderbuffer, /* GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE of GL_RENDERBUFFER */
  gl_es2_faot_texture       /* GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE of GL_TEXTURE */
};

enum gl_es2_cube_map_face {
  gl_es2_cube_map_positive_x,
  gl_es2_cube_map_negative_x,
  gl_es2_cube_map_positive_y,
  gl_es2_cube_map_negative_y,
  gl_es2_cube_map_positive_z,
  gl_es2_cube_map_negative_z
};

enum gl_es2_texture_kind {
  gl_es2_texture_invalid,
  gl_es2_texture_2d,
  gl_es2_texture_cube_map
};

enum gl_es2_framebuffer_completeness {
  gl_es2_framebuffer_complete,
  gl_es2_framebuffer_incomplete_attachment,
  gl_es2_framebuffer_incomplete_dimensions,
  gl_es2_framebuffer_incomplete_missing_attachment,
  gl_es2_framebuffer_incomplete_unsupported
};

enum gl_es2_renderbuffer_format {
  gl_es2_renderbuffer_format_none,
  gl_es2_renderbuffer_format_rgba32,
  gl_es2_renderbuffer_format_depth16,
  gl_es2_renderbuffer_format_depth32,
  gl_es2_renderbuffer_format_stencil16,
  gl_es2_renderbuffer_format_stencil8
};

enum gl_es2_cull_face {
  gl_es2_cull_face_front,
  gl_es2_cull_face_back,
  gl_es2_cull_face_front_and_back /* both sides rejected, but lines and points still pass */
};

enum gl_es2_front_face {
  gl_es2_front_face_clockwise,
  gl_es2_front_face_counterclockwise
};

struct gl_es2_framebuffer_attachment {
  enum gl_es2_framebuffer_attachment_object_type kind_;

  /* Pointer to renderbuffer or texture that is attached to the framebuffer */
  union {
    struct gl_es2_renderbuffer *rb_;
    struct gl_es2_texture *tex_;
  } v_;
    
  /* The following fields are for kind_ == gl_es2_faot_texture only */
  gl_es2_int level_;                        /* GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL */
  enum gl_es2_cube_map_face cube_map_face_; /* GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_CUBE_MAP_FACE */

  /* Next and previous attachment for the framebuffer
   * attachments that share this same renderbuffer or 
   * texture. */
  struct gl_es2_framebuffer_attachment *next_, *prev_;
  
  /* Convenience backpointer to the framebuffer of which this gl_es2_framebuffer_attachment is a field */
  struct gl_es2_framebuffer *fb_;
};

struct gl_es2_program_shader_attachment {
  /* Pointer to the attached shader; NULL if no shader is attached */
  struct gl_es2_shader *shader_;

  /* Next and previous attachment for other programs sharing this same shader */
  struct gl_es2_program_shader_attachment *next_, *prev_;

  /* Convenience backpointer to the program of which this gl_es2_program_shader_attachment is a field */
  struct gl_es2_program *program_;
};

struct gl_es2_framebuffer {
  struct named_object no_;

  struct gl_es2_framebuffer_attachment color_attachment0_;
  struct gl_es2_framebuffer_attachment depth_attachment_;
  struct gl_es2_framebuffer_attachment stencil_attachment_;

  /* Bumped whenever the framebuffer's contents change outside a draw (e.g.
   * glClear). A GPU backend that caches its render target across draws uses this
   * to know when its cached copy is stale and the target must be re-seeded from
   * the CPU-side attachment buffers. */
  unsigned long content_generation_;
};

struct gl_es2_renderbuffer {
  struct named_object no_;

  enum gl_es2_renderbuffer_format format_;

  /* The internal format the application asked for in glRenderbufferStorage(),
   * which glGetRenderbufferParameteriv() reports back. The storage format_
   * above is the fixed internal representation it is backed by, and the two can
   * differ (e.g. GL_RGBA4 is stored as RGBA8). Defaults to GL_RGBA4, the
   * initial value required by the GLES2 spec. */
  gl_es2_enum internal_format_;

  struct gl_es2_framebuffer_attachment *first_framebuffer_attached_to_;

  /* Set when glDeleteRenderbuffers() removed the renderbuffer while it was
   * still attached to a framebuffer that was not the currently bound one.
   * GLES2 only detaches a deleted renderbuffer's image from the *currently
   * bound* framebuffer, so attachments on other framebuffers keep referring to
   * it and the object survives until its last attachment goes away. Its name is
   * released immediately, though (see gl_es2_renderbuffer_delete), so this
   * object lives on unnamed and reachable only through the attachment pointer;
   * a name that is generated again later names a fresh object. */
  unsigned flagged_for_deletion_:1;

  int width_, height_;
  size_t num_bytes_per_bitmap_row_;
  void *bitmap_;
};

enum gl_es2_texture_cube_map {
  gl_es2_texture_cube_map_positive_x = 0,
  gl_es2_texture_cube_map_negative_x = 1,
  gl_es2_texture_cube_map_positive_y = 2,
  gl_es2_texture_cube_map_negative_y = 3,
  gl_es2_texture_cube_map_positive_z = 4,
  gl_es2_texture_cube_map_negative_z = 5
};

struct gl_es2_texture {
  struct named_object no_;

  enum gl_es2_texture_kind kind_;

  struct gl_es2_framebuffer_attachment *first_framebuffer_attached_to_;

  /* Set when glDeleteTextures() removed the texture's name while it was still
   * attached to a framebuffer that was not the currently bound one; see the
   * matching field on struct gl_es2_renderbuffer. */
  unsigned flagged_for_deletion_:1;

  struct sampler_2d texture_2d_;
  struct sampler_2d texture_cube_maps_[6];
};

struct gl_es2_texture_unit {
  struct gl_es2_texture *texture_2d_;       /* glBindTexture() target == GL_TEXTURE_2D */
  struct gl_es2_texture *texture_cube_map_; /* glBindTexture() target == GL_TEXTURE_CUBE_MAP */

  /* Default textures, set at the initial state and can be set again by binding to 0.
   * The default texture is unique to the texture unit. */
  struct gl_es2_texture default_texture_2d_; /* glBindTexture() target == GL_TEXTURE_2D, name == 0 */
  struct gl_es2_texture default_cube_map_;   /* glBindTexture() target == GL_TEXTURE_CUBE_MAP, name == 0 */
};

struct gl_es2_buffer {
  struct named_object no_;
  
  /* glGetBufferParameteriv(GL_BUFFER_USAGE)
   * GL_ES2_STREAM_DRAW, GL_ES2_STATIC_DRAW or GL_ES2_DYNAMIC_DRAW */
  gl_es2_enum usage_;

  struct data_buffer buf_;
};

struct gl_es2_program {
  struct named_object no_;

  /* glGetProgramiv(GL_DELETE_STATUS) */
  unsigned flagged_for_deletion_:1;

  struct gl_es2_program_shader_attachment vertex_shader_;
  struct gl_es2_program_shader_attachment fragment_shader_;
  struct gl_es2_program_shader_attachment debug_shader_;

  /* Shaders referenced by the linked executable. Unlike the attachments above,
   * these survive glDetachShader and are released when the program is deleted
   * or relinked. */
  struct gl_es2_shader *linked_vertex_shader_;
  struct gl_es2_shader *linked_fragment_shader_;
  struct gl_es2_shader *linked_debug_shader_;

  struct sl_program program_;
};

struct gl_es2_shader {
  struct named_object no_;

  /* GL_ES2_VERTEX_SHADER or GL_ES2_FRAGMENT_SHADER
   * (or for internal purposes AEX_GL_DEBUG_SHADER) */
  gl_es2_enum type_;

  struct gl_es2_program_shader_attachment *first_program_attached_to_;

  /* glGetShaderiv(GL_DELETE_STATUS) */
  unsigned flagged_for_deletion_:1;

  /* Number of programs whose linked executable still references this shader. */
  int num_programs_linked_;

  /* glGetShaderiv(GL_COMPILE_STATUS) */
  unsigned compilation_status_:1;

  struct sl_shader shader_;
};

/* Log and debug sinks. gl_es2_log.c writes one line per GL call to the API log;
 * a host that wants those lines without redirecting a FILE* installs a callback
 * instead. The callback receives complete, newline-terminated text: the log
 * writer composes some lines in several pieces and buffers them until the line
 * is complete. The callback runs with the context lock held, so it must not call
 * back into GL. */
typedef void (*gl_es2_log_callback)(void *user_data, const char *text);

struct gl_es2_context {
  /* Serializes GL calls on this context: gl_es2_ctx() takes it and
   * gl_es2_ctx_release() gives it back. See the context lifetime API below. */
  mulle_thread_mutex_t lock_;

  /* The thread id that last took lock_ through gl_es2_ctx(), or 0 when the
   * lock is not held. gl_es2_ctx_dont_lock() checks it, so that a caller
   * reaching for the context without the lock (and thereby outside the
   * locked GL entry-point discipline) aborts instead of racing. Only
   * maintained and checked in non-NDEBUG builds; the field itself is always
   * present so the struct layout does not depend on the build type. */
  mulle_thread_id_t lock_owner_;

  /* Optional GPU backend. NULL means the software rasterizer is used directly,
   * which is the reference path and the default. A backend that installs itself
   * here receives every draw through aex_backend::draw_ with the same normalized
   * struct the software path would have used. */
  struct aex_backend *backend_;

  /* If non-zero, you can rely on this gl_es2_context to be a gl_es2_ctx_ field in a struct aex_gl_context. */
  unsigned is_egl_context_:1;

  /* If non-zero, the current frame should dump the drawing in great detail to disk. Debug flag. */
  unsigned is_detailed_debug_frame_:1;
  int debug_frame_ordinal_; /* screenshot number of the debug frame */
  int debug_frame_op_;      /* draw operation number of the debug frame */

  /* If non-NULL, the output file for the log */
  FILE *log_file_;

  /* Optional log sink. When set it takes precedence over log_file_: every
   * complete API log line goes to log_callback_ instead of the file. See
   * gl_es2_ctx_set_log_callback(). */
  gl_es2_log_callback log_callback_;
  void *log_callback_user_data_;

  /* Optional debug sink for GL errors. Receives one newline-terminated line per
   * error the context records. See gl_es2_ctx_set_debug_callback(). */
  gl_es2_log_callback debug_callback_;
  void *debug_callback_user_data_;

  /* Pending text for the log callback: the log writer composes some lines in
   * several pieces, so pieces are accumulated until a newline completes the
   * line. Empty when no callback is set. */
  char *log_line_;
  size_t log_line_length_;
  size_t log_line_capacity_;

  gl_es2_enum current_error_;

  /* If non-zero, then internals become accessible:
   * - glBindAttribLocation on attributes that start with "gl_".
   * - glGetUniformLocation on uniforms that start with "gl_".
   *
   * default is 0.
   */
  unsigned allow_internals_:1;

  struct ref_range_allocator framebuffer_rra_;
  struct named_object_table framebuffer_not_;

  struct ref_range_allocator renderbuffer_rra_;
  struct named_object_table renderbuffer_not_;

  struct ref_range_allocator texture_rra_;
  struct named_object_table texture_not_;

  struct ref_range_allocator buffer_rra_;
  struct named_object_table buffer_not_;

  /* Programs and shaders draw their names from one pool, as Mesa does: a name
   * handed out by glCreateProgram() or glCreateShader() names exactly one
   * object, and passing it to the other namespace is "not a program object" /
   * "not a shader object" - GL_INVALID_OPERATION - rather than a second,
   * unrelated object that happens to share the number. The two tables below
   * are still separate; only the name pool is shared (see
   * gl_es2_context_get_program() and gl_es2_context_get_shader()). */
  struct ref_range_allocator program_shader_rra_;
  struct named_object_table program_not_;

  struct named_object_table shader_not_;

  struct attrib_set attribs_;

  struct rasterizer ras_;

  struct gl_es2_renderbuffer default_color_attachment_;
  struct gl_es2_renderbuffer default_depth_attachment_;
  struct gl_es2_renderbuffer default_stencil_attachment_;

  /* currently bound targets */

  /* glBindFramebuffer(GL_FRAMEBUFFER) */
  struct gl_es2_framebuffer *framebuffer_;

  /* glBindRenderbuffer(GL_RENDERBUFFER) */
  struct gl_es2_renderbuffer *renderbuffer_;

  /* Number of active texture units; currently always GL_ES2_MAX_NUM_TEXTURE_UNITS */
  size_t num_active_texture_units_;

  /* Currently active texture unit, starts out as 0 */
  size_t current_active_texture_unit_;
  struct gl_es2_texture_unit active_texture_units_[GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS];
  void *sampler_2D_uniform_loading_table_[GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS];
  void *sampler_Cube_uniform_loading_table_[GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS];

  /* glBindBuffer(GL_ARRAY_BUFFER); NULL means use client memory */
  struct gl_es2_buffer *array_buffer_;

  /* glBindBuffer(GL_ELEMENT_ARRAY_BUFFER); NULL means use client memory */
  struct gl_es2_buffer *element_array_buffer_;

  /* glUseProgram() - Currently used program */
  struct gl_es2_program *current_program_;

  /* is depth testing enabled ? - glEnable/glDisable(GL_DEPTH_TEST) */
  unsigned is_depth_test_enabled_:1;

  /* glDepthFunc() - glGet(GL_DEPTH_FUNC) */
  primitive_assembly_zbuf_func_t zbuf_func_;

  /* near and far clipping planes, glDepthRangef(), glGet(GL_DEPTH_RANGE) */
  float near_plane_, far_plane_;

  /* viewport, glViewport(), glGet(GL_VIEWPORT) and related glGet(GL_MAX_VIEWPORT_DIMS) */
  int32_t vp_x_, vp_y_, vp_width_, vp_height_;

  /* is culling enabled ? - glEnable/glDisable(GL_CULL_FACE) */
  unsigned is_culling_enabled_:1;

  /* glCullFace() - glGet(GL_CULL_FACE_MODE) */
  enum gl_es2_cull_face cull_face_mode_;

  /* glFrontFace() - glGet(GL_FRONT_FACE) */
  enum gl_es2_front_face front_face_;

  /* glStencilMask()/glStencilMaskSeparate() - glGet(GL_STENCIL_BACK_WRITEMASK), glGet(GL_STENCIL_WRITEMASK) */
  uint32_t stencil_back_writemask_, stencil_writemask_;

  /* glStencilFunc()/glStencilFuncSeparate() - glGet(GL_STENCIL_FUNC/GL_STENCIL_VALUE_MASK/GL_STENCIL_REF/ ..
   * .. GL_STENCIL_BACK_FUNC/GL_STENCIL_BACK_VALUE_MASK/GL_STENCIL_BACK_REF) */
  primitive_assembly_stencil_func_t stencil_func_;
  uint32_t stencil_func_ref_;
  uint32_t stencil_func_mask_;

  primitive_assembly_stencil_func_t stencil_back_func_;
  uint32_t stencil_back_func_ref_;
  uint32_t stencil_back_func_mask_;

  primitive_assembly_stencil_op_t stencil_sfail_;
  primitive_assembly_stencil_op_t stencil_zfail_;
  primitive_assembly_stencil_op_t stencil_zpass_;

  primitive_assembly_stencil_op_t stencil_back_sfail_;
  primitive_assembly_stencil_op_t stencil_back_zfail_;
  primitive_assembly_stencil_op_t stencil_back_zpass_;


  /* glEnable(GL_SCISSOR_TEST), glDisable(GL_SCISSOR_TEST), glIsEnabled(GL_SCISSOR_TEST) */
  unsigned is_scissor_test_enabled_:1;

  /* glScissor() - glGet(GL_SCISSOR_BOX) */
  int32_t scissor_left_, scissor_bottom_counted_from_bottom_;
  int32_t scissor_width_, scissor_height_;

  /* glDepthMask(f) - glGet(GL_DEPTH_WRITEMASK) */
  unsigned depth_mask_:1;

  /* glColorMask(r,g,b,a) - glGet(GL_COLOR_WRITEMASK) */
  unsigned red_mask_:1, green_mask_:1, blue_mask_:1, alpha_mask_:1;

  /* glClearColor(r,g,b,a) - glGet(GL_COLOR_CLEAR_VALUE). Stored as the clamped
   * float the application supplied; the 8-bit value the blitter wants is
   * derived at glClear() time. */
  float clear_color_red_;
  float clear_color_grn_;
  float clear_color_blu_;
  float clear_color_alpha_;

  /* glClearDepth(depth) - glGet(GL_DEPTH_CLEAR_VALUE) */
  float clear_depth_;

  /* glClearStencil(stencil) - glGet(GL_STENCIL_CLEAR_VALUE) */
  uint16_t clear_stencil_;

  /* is blending enabled? glEnable/glDisable(GL_BLEND) */
  unsigned is_blend_enabled_:1;

  /* glBlendEquation & glGet(GL_BLEND_EQUATION_RGB) & glGet(GL_BLEND_EQUATION_ALPHA) */
  blend_eq_t blend_rgb_eq_;
  blend_eq_t blend_alpha_eq_;

  /* glBlendFunc/glBlendFuncSeparate & glGet(GL_BLEND_SRC_RGB) & glGet(GL_BLEND_SRC_ALPHA) & 
   * glGet(GL_BLEND_DST_RGB) & glGet(GL_BLEND_DST_ALPHA) */
  blend_func_t blend_src_rgb_fn_;
  blend_func_t blend_src_alpha_fn_;
  blend_func_t blend_dst_rgb_fn_;
  blend_func_t blend_dst_alpha_fn_;

  /* glBlendColor() & glGet(GL_BLEND_COLOR) */
  uint8_t blend_color_red_;
  uint8_t blend_color_grn_;
  uint8_t blend_color_blu_;
  uint8_t blend_color_alpha_;

  /* glPolygonOffset(), glGet(GL_POLYGON_OFFSET_FACTOR/GL_POLYGON_OFFSET_UNITS) */
  float polygon_offset_factor_;
  float polygon_offset_units_;

  /* glLineWidth(), glGet(GL_LINE_WIDTH), glGet(GL_ALIASED_LINE_WIDTH_RANGE) */
  float line_width_;

  /* glSampleCoverage(), glGet(GL_SAMPLE_COVERAGE_VALUE), glGet(GL_SAMPLE_COVERAGE_INVERT) */
  float sample_coverage_value_;
  unsigned sample_coverage_invert_:1;

  /* Pack and unpack alignment. glPixelStorei(), glGet(GL_ES2_PACK_ALIGNMENT), glGet(GL_ES2_UNPACK_ALIGNMENT) */
  int pack_alignment_;
  int unpack_alignment_;

  /* glPixelStorei(GL_UNPACK_PREMULTIPLY_ALPHA_WEBGL) */
  unsigned unpack_premultiply_alpha_:1;

  /* glHint(GL_GENERATE_MIPMAP_HINT) - glGet(GL_GENERATE_MIPMAP_HINT) */
  gl_es2_enum generate_mipmap_hint_;

  /* Is stencil testing and writing enabled? glEnable/glDisable(GL_STENCIL_TEST) */
  unsigned is_stencil_test_enabled_:1;

  /* Is polygon offset enabled? glPolygonOffset(), glEnable/glDisable(GL_POLYGON_OFFSET_FILL) */
  unsigned is_polygon_offset_fill_enabled_:1;

  /* is dithering enabled? - glEnable/glDisable(GL_DITHER)
   * (not supported) */
  unsigned is_dither_enabled_:1;

  /* Is sample alpha to coverage enabled? - glEnable/glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE)
   * (not supported) */
  unsigned is_sample_alpha_to_coverage_enabled_:1;

  /* Is sample coverage enabled? - glEnable/glDisable(GL_SAMPLE_COVERAGE)
   * (not supported) */
  unsigned is_sample_coverage_enabled_:1;
};

/* ---------------------------------------------------------------------------
 * Context lifetime API (advanced embedding)
 *
 * A struct gl_es2_context is the complete state of one GLES2 context: its
 * default framebuffer, object tables, rasterizer and GL state. The "current"
 * context is a thread local slot (see thread_context.h); when a thread has
 * bound none, GL calls fall back to one process wide default context, which is
 * what gl_es2_ctx() returns and what the plain GLES2 entry points use.
 *
 * These functions are the supported way to create and bind contexts of your
 * own. They are exported from the library on every platform, including the
 * Windows DLL. Initialization is split in two steps so that a failed
 * allocation cannot leave a half-initialized context behind:
 *
 *   gl_es2_ctx_init( c)                     never fails, always safe to clean up
 *   gl_es2_ctx_complete_initialization( c)  allocates; may fail
 *   gl_es2_ctx_cleanup( c)                  always safe after gl_es2_ctx_init()
 *
 * Typical use:
 *
 *   struct gl_es2_context *c = calloc( 1, sizeof( *c));
 *   gl_es2_ctx_init( c);
 *   if( gl_es2_ctx_complete_initialization( c)) { ... }
 *   tc_set_context( c);                          // bind for this thread
 *   aex_gl_es2_context_init( 32, 0, 0, width, height);
 *   ... GL calls ...
 *   tc_set_context( NULL);                       // unbind
 *   gl_es2_ctx_cleanup( c);
 *   free( c);
 *
 * calloc() is used above because gl_es2_ctx_init() initializes the fields it
 * knows about but does not zero the whole struct; memory that starts out zeroed
 * is the safe starting point. gl_es2_ctx_cleanup() empties the context but does
 * not free the struct itself, so the owner still frees it.
 *
 * The same context may be bound on more than one thread; each GL call takes the
 * context's own lock, so calls on a shared context serialize. Do not call
 * gl_es2_ctx_cleanup() while another thread may still be using the context.
 * ------------------------------------------------------------------------- */

GL_ES2_DECL_SPEC void gl_es2_ctx_init(struct gl_es2_context *c);
GL_ES2_DECL_SPEC void gl_es2_ctx_cleanup(struct gl_es2_context *c);

/* Completes initialization of a context, this requires allocating / pre-reserving
 * some names and buffers. Hence, this may fail. gl_es2_ctx_init() will always succeed
 * and leave things safe for gl_es2_ctx_cleanup() to always complete execution, and
 * gl_es2_ctx_complete_initialization() will complete the initialization so it can be
 * used (but if it fails, a gl_es2_ctx_cleanup() is still required.) */
GL_ES2_DECL_SPEC int gl_es2_ctx_complete_initialization(struct gl_es2_context *c);

/* Returns the global context. If one has not been initialized, initialize it and
 * return it. If the initialization fails (no memory), set the error to the context
 * and return it anyway (so here, unlike gl_es2_initialize_context(), we will always
 * end up with a context returned no matter what, even if it is a failed context.)
 * Note that the gl_es2_context is returned in a *locked* state, and that gl_es2_ctx
 * may block waiting to get this lock.
 * Caller must call gl_es2_ctx_release(c) where c is the returned context.
 */
GL_ES2_DECL_SPEC struct gl_es2_context *gl_es2_ctx(void);

/* Like gl_es2_ctx() but the context is not locked. Useful for cases where we can
 * safely assume a caller or ancestor caller has already locked the context. */
GL_ES2_DECL_SPEC struct gl_es2_context *gl_es2_ctx_dont_lock(void);

/* Release the gl_es2_context::lock_ lock (typically as acquired inside gl_es2_ctx()). */
GL_ES2_DECL_SPEC void gl_es2_ctx_release(struct gl_es2_context *c);

GL_ES2_DECL_SPEC void gl_es2_ctx_get_normalized_scissor_rect(struct gl_es2_context *c, uint32_t *left, uint32_t *top, uint32_t *right, uint32_t *bottom);

/* ---------------------------------------------------------------------------
 * Log and debug callbacks
 *
 * The API log is a line per GL call, written to gl_es2_context::log_file_ when
 * that is set. A host that wants the log without owning a FILE* installs a
 * callback: every complete line is then handed to the callback instead. The
 * callback takes precedence over log_file_. A NULL callback removes the sink.
 *
 * The debug callback receives one line per GL error the context records, so a
 * host can surface errors without polling glGetError(). It is independent of the
 * API log: either, both or neither sink may be installed.
 *
 * Both callbacks run with the context lock held. Do not call GL functions from
 * them; copy the text out if you need to process it elsewhere. Set or clear the
 * callbacks while no other thread is using the context.
 * ------------------------------------------------------------------------- */
GL_ES2_DECL_SPEC void gl_es2_ctx_set_log_callback(struct gl_es2_context *c, gl_es2_log_callback callback, void *user_data);
GL_ES2_DECL_SPEC void gl_es2_ctx_set_debug_callback(struct gl_es2_context *c, gl_es2_log_callback callback, void *user_data);

void gl_es2_framebuffer_attachment_init(struct gl_es2_framebuffer *fb, struct gl_es2_framebuffer_attachment *fa);
void gl_es2_framebuffer_attachment_cleanup(struct gl_es2_framebuffer_attachment *fa);
void gl_es2_framebuffer_attachment_detach(struct gl_es2_framebuffer_attachment *fa);
void gl_es2_framebuffer_attachment_attach_texture(struct gl_es2_framebuffer_attachment *fa, struct gl_es2_texture *tex);
void gl_es2_framebuffer_attachment_attach_renderbuffer(struct gl_es2_framebuffer_attachment *fa, struct gl_es2_renderbuffer *rb);
void gl_es2_framebuffer_attachment_raw_ptr(struct gl_es2_framebuffer_attachment *fa, void **prawptr, size_t *pstride);
struct sampler_2d *gl_es2_framebuffer_attachment_get_texture_sampler_2d(struct gl_es2_framebuffer_attachment *fa);
int gl_es2_framebuffer_attachment_color_has_alpha(struct gl_es2_framebuffer_attachment *fa);

void gl_es2_program_shader_attachment_init(struct gl_es2_program *prog, struct gl_es2_program_shader_attachment *psa);
void gl_es2_program_shader_attachment_cleanup(struct gl_es2_program_shader_attachment *psa);
void gl_es2_program_shader_attachment_detach(struct gl_es2_program_shader_attachment *psa);
void gl_es2_program_shader_attachment_attach(struct gl_es2_program_shader_attachment *psa, struct gl_es2_shader *shad);

/* Looks a name up in the program namespace; NULL if the name is not (or no
 * longer) a program object. */
struct gl_es2_program *gl_es2_context_get_program(struct gl_es2_context *c, gl_es2_uint name);

/* Looks a name up in the shader namespace; NULL if the name is not (or no
 * longer) a shader object. */
struct gl_es2_shader *gl_es2_context_get_shader(struct gl_es2_context *c, gl_es2_uint name);

void gl_es2_framebuffer_init(struct gl_es2_framebuffer *fb);
void gl_es2_framebuffer_cleanup(struct gl_es2_framebuffer *fb);
int gl_es2_framebuffer_get_dims(struct gl_es2_framebuffer *fb, int *pwidth, int *pheight);
int gl_es2_framebuffer_get_bitmap_row_num(struct gl_es2_framebuffer *fa, int y);
enum gl_es2_framebuffer_completeness gl_es2_framebuffer_check_completeness(struct gl_es2_framebuffer *fb);

void gl_es2_renderbuffer_init(struct gl_es2_renderbuffer *rb);
void gl_es2_renderbuffer_cleanup(struct gl_es2_renderbuffer *rb);
void gl_es2_renderbuffer_delete(struct gl_es2_renderbuffer *rb);
void gl_es2_renderbuffer_delete_if_unreferenced(struct gl_es2_renderbuffer *rb);
int gl_es2_renderbuffer_storage(struct gl_es2_renderbuffer *rb, enum gl_es2_renderbuffer_format format, uint32_t width, uint32_t height);

void gl_es2_texture_init(struct gl_es2_texture *tex);
void gl_es2_texture_update_completeness(struct gl_es2_texture *tex);
void gl_es2_texture_cleanup(struct gl_es2_texture *tex);
void gl_es2_texture_delete(struct gl_es2_texture *tex);
void gl_es2_texture_delete_if_unreferenced(struct gl_es2_texture *tex);
struct sampler_2d *gl_es2_texture_get_sampler_2d_for_cube_map_face(struct gl_es2_texture *tex, enum gl_es2_cube_map_face cube_map_face);

void gl_es2_buffer_init(struct gl_es2_buffer *buf);
void gl_es2_buffer_cleanup(struct gl_es2_buffer *buf);

void gl_es2_program_init(struct gl_es2_program *prog);
void gl_es2_program_cleanup(struct gl_es2_program *prog);

void gl_es2_shader_init(struct gl_es2_shader *shad);
void gl_es2_shader_cleanup(struct gl_es2_shader *shad);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* GL_ES2_CONTEXT_H */

/* Copyright 2023-2024 Kinglet B.V.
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

/* Modified by Nat: kept linked shaders alive after detach, fixed the 32-bit
 * depth clear scaling, made the stencil clear test the stencil attachment,
 * removed duplicate main() validation, and made debug frame dumps honour
 * AEX_DRAW_DUMP; mapped the clear colour as float onto the framebuffer's 8-bit
 * channels and discarded instead of reading back a full-screen clear, added
 * the 8-bit stencil clear, and tracked a framebuffer content generation;
 * moved the texture, renderbuffer and transfer format tables into
 * gl_es2_format and the fixed limits, version strings and extension set into
 * gl_es2_caps, and answered the glGet* capability and state queries from them
 * (including the *_BINDING queries, the depth and stencil bit counts, the
 * blend and stencil enum mappings and the fixed-point conversions), with
 * GL_INVALID_ENUM for an unknown pname; routed every program and shader lookup
 * through gl_es2_context_get_program / gl_es2_context_get_shader and made both
 * kinds share one name pool, so a name of the wrong kind reports
 * GL_INVALID_OPERATION and a name never handed out GL_INVALID_VALUE, and
 * reported every error to an installed debug callback; normalised each draw
 * into aex_draw_params and added the backend seam (discard, flush and sync for
 * clear, readback, finish and flush, with the software rasterizer as the
 * fallback), setting gl_DepthRange from glDepthRangef and checking framebuffer
 * completeness before the current program; enforced the document limits on
 * texture size, mipmap level, non-power-of-two mip levels, renderbuffer size,
 * line width and the Clear mask, the GenerateMipmap power-of-two and
 * cube-complete rules, the level bound of glFramebufferTexture2D and the
 * base-format match of glTexImage2D; fixed the name lengths and counts of
 * GetAttachedShaders, GetActiveAttrib, GetActiveUniform and
 * GL_SHADER_SOURCE_LENGTH, the reported attribute stride and the active
 * attribute and uniform numbers; reused a renderbuffer or texture name that is
 * bound again, kept an attached renderbuffer or texture alive when its name is
 * deleted, implemented ValidateProgram and GL_VALIDATE_STATUS, and flushed a
 * texture's framebuffer before its storage is re-specified; gated the GPU clear
 * on the depth and stencil write masks being full and passed the
 * cleared-attachment mask, the depth and stencil clear values and the
 * framebuffer generation to the backend's discard_, bumping the generation
 * before the backend runs so a deferred clear can be tagged, and skipped a
 * zero-element draw so it does not force a flush (2026). */

#ifndef STDLIB_H_INCLUDED
#define STDLIB_H_INCLUDED
#include <stdlib.h>
#endif

#ifndef STRING_H_INCLUDED
#define STRING_H_INCLUDED
#include <string.h>
#endif

#ifndef MATH_H_INCLUDED
#define MATH_H_INCLUDED
#include <math.h>
#endif

#ifndef LIMITS_H_INCLUDED
#define LIMITS_H_INCLUDED
#include <limits.h>
#endif

#ifndef FLOAT_H_INCLUDED
#define FLOAT_H_INCLUDED
#include <float.h>
#endif

#ifndef GL_ES2_IMPL_H_INCLUDED
#define GL_ES2_IMPL_H_INCLUDED
#include "gl_es2_impl.h"
#endif

#ifndef GL_ES2_CONTEXT_H_INCLUDED
#define GL_ES2_CONTEXT_H_INCLUDED
#include "gl_es2_context.h"

#include "aex_draw_params.h"
#endif

#ifndef GL_ES2_FORMAT_H_INCLUDED
#define GL_ES2_FORMAT_H_INCLUDED
#include "gl_es2_format.h"
#endif

#ifndef GL_ES2_CAPS_H_INCLUDED
#define GL_ES2_CAPS_H_INCLUDED
#include "gl_es2_caps.h"
#endif

#ifndef SL_DEFS_H_INCLUDED
#define SL_DEFS_H_INCLUDED
#include "sl_defs.h"
#endif

#ifndef DEBUG_DUMP_H_INCLUDED
#define DEBUG_DUMP_H_INCLUDED
#include "debug_dump.h"
#endif

#ifndef GL_ES2_LOG_H_INCLUDED
#define GL_ES2_LOG_H_INCLUDED
#include "gl_es2_log.h"
#endif

#ifndef AEX_SIMD_ALPHA_H_INCLUDED
#define AEX_SIMD_ALPHA_H_INCLUDED
#include "aex_simd_alpha.h"
#endif

/* If UNPACK_PREMULTIPLY_ALPHA_WEBGL is on and the source has an alpha channel
 * in 8-bit unorm form, return a malloc'd copy of the source image with every
 * row premultiplied, laid out with the same src_stride. Otherwise return NULL
 * and the caller keeps using the original pixels.
 *
 * The scratch is owned by the caller, which must free() it. Premultiply is a
 * source transform, so doing it here and leaving blitter_blit_format untouched
 * keeps the format-conversion table exactly as it was. */
static void *premultiply_alpha_source(const struct gl_es2_context *c,
                                      const void *pixels,
                                      enum blitter_format src_format,
                                      size_t src_stride,
                                      size_t width, size_t height) {
  size_t pixels_per_row;
  size_t y;
  unsigned char *scratch;

  if (!c->unpack_premultiply_alpha_ || !pixels) return NULL;

  /* Only formats that actually carry an alpha byte: RGBA (4) and
   * luminance-alpha (2). RGB, alpha-only, luminance and the packed 16-bit
   * formats are left alone. */
  if (src_format == blit_format_rgba) {
    pixels_per_row = width;
  }
  else if (src_format == blit_format_luminance_alpha) {
    pixels_per_row = width;
  }
  else {
    return NULL;
  }

  scratch = malloc(src_stride * height);
  if (!scratch) return NULL;

  if (src_format == blit_format_rgba) {
    for (y = 0; y < height; ++y) {
      aex_simd_premultiply_alpha(scratch + y * src_stride,
                                 ((const unsigned char *)pixels) + y * src_stride,
                                 pixels_per_row);
    }
  }
  else {
    /* luminance-alpha: (l,a) -> (l*a/255, a); premultiply with the RGBA kernel
     * on a per-pixel basis would need a different layout, so do it scalar. */
    for (y = 0; y < height; ++y) {
      const unsigned char *s = ((const unsigned char *)pixels) + y * src_stride;
      unsigned char *d = scratch + y * src_stride;
      size_t x;
      for (x = 0; x < pixels_per_row; ++x) {
        unsigned a = s[x * 2 + 1];
        d[x * 2 + 0] = (unsigned char)(((unsigned)s[x * 2 + 0] * a + 128) >> 8);
        d[x * 2 + 1] = (unsigned char)a;
      }
    }
  }

  return scratch;
}

static void set_gl_err(gl_es2_enum error_code) {
  struct gl_es2_context *c = gl_es2_ctx_dont_lock();
  if (c->current_error_ == GL_ES2_NO_ERROR) {
    c->current_error_ = error_code;
    /* Surface the error to a host that installed a debug callback. */
    gl_es2_log_error_event(c, error_code);
  }
}

/* Records the error for a name handed to a gl entry point that expects a
 * program object. A name that does name an object, but a shader, is "not a
 * program object" - GL_INVALID_OPERATION; a name that names nothing, or nothing
 * any more, was never generated by OpenGL - GL_INVALID_VALUE. Programs and
 * shaders share one name pool, so looking the name up in the shader table tells
 * the two apart. */
static void set_bad_program_error(struct gl_es2_context *c, gl_es2_uint program) {
  if (gl_es2_context_get_shader(c, program)) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
  }
  else {
    set_gl_err(GL_ES2_INVALID_VALUE);
  }
}

/* The mirror of set_bad_program_error() for a name handed to a gl entry point
 * that expects a shader object. */
static void set_bad_shader_error(struct gl_es2_context *c, gl_es2_uint shader) {
  if (gl_es2_context_get_program(c, shader)) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
  }
  else {
    set_gl_err(GL_ES2_INVALID_VALUE);
  }
}

static void generic_name_gen(struct ref_range_allocator *rra, gl_es2_sizei n, gl_es2_uint *names) {
  int r;
  if (n < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    return;
  }
  if (!n) return;

  /* We further guarantee that the allocated renderbuffers are consecutive, makes implementation
   * easier, spec doesn't need it. */
  uintptr_t alloc_range_at = 0;
  r = ref_range_alloc(rra, (uintptr_t)n, &alloc_range_at);
  if (r) {
    set_gl_err(GL_ES2_OUT_OF_MEMORY);
    return;
  }
  gl_es2_sizei k;
  for (k = 0; k < n; ++k) {
    uintptr_t slot = alloc_range_at + k;
    if (slot < alloc_range_at) {
      /* overflow */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      return;
    }
    gl_es2_uint slot_uint = (gl_es2_uint)slot;
    if (slot != (uintptr_t)slot_uint) {
      /* overflow because type too narrow */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      return;
    }
    names[k] = slot_uint;
  }
}

static void delete_shader_if_unreferenced(struct gl_es2_shader *shad) {
  struct gl_es2_context *c = gl_es2_ctx_dont_lock();
  if (shad->flagged_for_deletion_ &&
      !shad->first_program_attached_to_ &&
      !shad->num_programs_linked_) {
    ref_range_mark_range_free(&c->program_shader_rra_, shad->no_.name_, shad->no_.name_ + 1);
    not_remove(&c->shader_not_, &shad->no_);
    gl_es2_shader_cleanup(shad);
    free(shad);
  }
}

static void detach_program_shader_with_cascaded_delete(struct gl_es2_program_shader_attachment *psa) {
  struct gl_es2_shader *shad;
  shad = psa->shader_;
  if (!shad) {
    return;
  }
  gl_es2_program_shader_attachment_detach(psa);
  delete_shader_if_unreferenced(shad);
}

static void release_linked_shader(struct gl_es2_shader *shad) {
  if (!shad) {
    return;
  }
  if (shad->num_programs_linked_) {
    --shad->num_programs_linked_;
  }
  delete_shader_if_unreferenced(shad);
}

static void release_program_linked_shaders(struct gl_es2_program *prog) {
  struct gl_es2_shader *shad;
  shad = prog->linked_vertex_shader_;
  prog->linked_vertex_shader_ = NULL;
  release_linked_shader(shad);
  shad = prog->linked_fragment_shader_;
  prog->linked_fragment_shader_ = NULL;
  release_linked_shader(shad);
  shad = prog->linked_debug_shader_;
  prog->linked_debug_shader_ = NULL;
  release_linked_shader(shad);
}

static void acquire_program_linked_shaders(struct gl_es2_program *prog) {
  prog->linked_vertex_shader_ = prog->vertex_shader_.shader_;
  prog->linked_fragment_shader_ = prog->fragment_shader_.shader_;
  prog->linked_debug_shader_ = prog->debug_shader_.shader_;
#if defined( AEX_SHOW_ORIGINAL_BUG)
  /* Pre-fix: the linked executable did not keep its shaders alive, so deleting a
   * detached shader left the program with a dangling pointer. The regressions
   * demo re-execs each check, so the resulting crash stays contained. */
#else
  if (prog->linked_vertex_shader_) {
    ++prog->linked_vertex_shader_->num_programs_linked_;
  }
  if (prog->linked_fragment_shader_) {
    ++prog->linked_fragment_shader_->num_programs_linked_;
  }
  if (prog->linked_debug_shader_) {
    ++prog->linked_debug_shader_->num_programs_linked_;
  }
#endif
}

static void delete_program_shaders(struct gl_es2_program *prog) {
  release_program_linked_shaders(prog);
  detach_program_shader_with_cascaded_delete(&prog->vertex_shader_);
  detach_program_shader_with_cascaded_delete(&prog->fragment_shader_);
  detach_program_shader_with_cascaded_delete(&prog->debug_shader_);
}

static void check_old_program_for_deletion(struct gl_es2_program *old_prog) {
  struct gl_es2_context *c = gl_es2_ctx_dont_lock();
  if (old_prog && old_prog->flagged_for_deletion_) {
    delete_program_shaders(old_prog);
    ref_range_mark_range_free(&c->program_shader_rra_, old_prog->no_.name_, old_prog->no_.name_ + 1);
    not_remove(&c->program_not_, &old_prog->no_);
    gl_es2_program_cleanup(old_prog);
    free(old_prog);
  }
}

static gl_es2_enum stencil_func_pasf_to_gl(primitive_assembly_stencil_func_t pasf) {
  switch (pasf) {
    case PASF_EQUAL: return GL_ES2_EQUAL;
    case PASF_NOTEQUAL: return GL_ES2_NOTEQUAL;
    case PASF_LESS: return GL_ES2_LESS;
    case PASF_GREATER: return GL_ES2_GREATER;
    case PASF_LEQUAL: return GL_ES2_LEQUAL;
    case PASF_GEQUAL: return GL_ES2_GEQUAL;
    case PASF_ALWAYS: return GL_ES2_ALWAYS;
    case PASF_NEVER: return GL_ES2_NEVER;
  }
  return 0;
}

static gl_es2_enum stencil_op_paso_to_gl(primitive_assembly_stencil_op_t paso) {
  switch (paso) {
    case PASO_ZERO:      return GL_ES2_ZERO;
    case PASO_REPLACE:   return GL_ES2_REPLACE;
    case PASO_INCR:      return GL_ES2_INCR;
    case PASO_DECR:      return GL_ES2_DECR;
    case PASO_INCR_WRAP: return GL_ES2_INCR_WRAP;
    case PASO_DECR_WRAP: return GL_ES2_DECR_WRAP;
    case PASO_KEEP:      return GL_ES2_KEEP;
    case PASO_INVERT:    return GL_ES2_INVERT;
  }
  return 0;
}

static int stencil_op_gl_to_paso(gl_es2_enum gl_op, primitive_assembly_stencil_op_t *ppaso) {
  switch (gl_op) {
    case GL_ES2_ZERO: *ppaso = PASO_ZERO; break;
    case GL_ES2_REPLACE: *ppaso = PASO_REPLACE; break;
    case GL_ES2_INCR: *ppaso = PASO_INCR; break;
    case GL_ES2_DECR: *ppaso = PASO_DECR; break;
    case GL_ES2_INCR_WRAP: *ppaso = PASO_INCR_WRAP; break;
    case GL_ES2_DECR_WRAP: *ppaso = PASO_DECR_WRAP; break;
    case GL_ES2_KEEP: *ppaso = PASO_KEEP; break;
    case GL_ES2_INVERT: *ppaso = PASO_INVERT; break;
    default:
      return 0;
  }
  return 1;
}

static gl_es2_enum zbuf_func_to_gl(primitive_assembly_zbuf_func_t zbuf_func) {
  switch (zbuf_func) {
    case PAZF_NEVER:    return GL_ES2_NEVER;
    case PAZF_LESS:     return GL_ES2_LESS;
    case PAZF_EQUAL:    return GL_ES2_EQUAL;
    case PAZF_LEQUAL:   return GL_ES2_LEQUAL;
    case PAZF_GREATER:  return GL_ES2_GREATER;
    case PAZF_NOTEQUAL: return GL_ES2_NOTEQUAL;
    case PAZF_GEQUAL:   return GL_ES2_GEQUAL;
    case PAZF_ALWAYS:   return GL_ES2_ALWAYS;
  }
  return 0;
}

/* Number of stencil bits the current framebuffer's stencil attachment holds,
 * or 0 when there is none. GL_STENCIL_INDEX8 is stored 8 bits wide and the
 * library's own stencil index format is 16 bits wide. */
static int framebuffer_stencil_bits(const struct gl_es2_framebuffer *fb) {
  if (!fb || fb->stencil_attachment_.kind_ != gl_es2_faot_renderbuffer) {
    return 0;
  }
  switch (fb->stencil_attachment_.v_.rb_->format_) {
    case gl_es2_renderbuffer_format_stencil8:  return 8;
    case gl_es2_renderbuffer_format_stencil16: return 16;
    default:                                   return 0;
  }
}

static gl_es2_enum blend_eq_to_gl(blend_eq_t eq) {
  switch (eq) {
    case BEQ_FUNC_ADD:              return GL_ES2_FUNC_ADD;
    case BEQ_FUNC_SUBTRACT:         return GL_ES2_FUNC_SUBTRACT;
    case BEQ_FUNC_REVERSE_SUBTRACT: return GL_ES2_FUNC_REVERSE_SUBTRACT;
  }
  return 0;
}

static gl_es2_enum blend_func_to_gl(blend_func_t fn) {
  switch (fn) {
    case BF_ZERO:                      return GL_ES2_ZERO;
    case BF_ONE:                       return GL_ES2_ONE;
    case BF_SRC_COLOR:                 return GL_ES2_SRC_COLOR;
    case BF_ONE_MINUS_SRC_COLOR:       return GL_ES2_ONE_MINUS_SRC_COLOR;
    case BF_DST_COLOR:                 return GL_ES2_DST_COLOR;
    case BF_ONE_MINUS_DST_COLOR:       return GL_ES2_ONE_MINUS_DST_COLOR;
    case BF_SRC_ALPHA:                 return GL_ES2_SRC_ALPHA;
    case BF_ONE_MINUS_SRC_ALPHA:       return GL_ES2_ONE_MINUS_SRC_ALPHA;
    case BF_DST_ALPHA:                 return GL_ES2_DST_ALPHA;
    case BF_ONE_MINUS_DST_ALPHA:       return GL_ES2_ONE_MINUS_DST_ALPHA;
    case BF_CONSTANT_COLOR:            return GL_ES2_CONSTANT_COLOR;
    case BF_ONE_MINUS_CONSTANT_COLOR:  return GL_ES2_ONE_MINUS_CONSTANT_COLOR;
    case BF_CONSTANT_ALPHA:            return GL_ES2_CONSTANT_ALPHA;
    case BF_ONE_MINUS_CONSTANT_ALPHA:  return GL_ES2_ONE_MINUS_CONSTANT_ALPHA;
    case BF_SRC_ALPHA_SATURATE:        return GL_ES2_SRC_ALPHA_SATURATE;
  }
  return 0;
}

/* glGetIntegerv reports floating-point state as fixed point. GL_DEPTH_RANGE,
 * GL_DEPTH_CLEAR_VALUE and GL_COLOR_CLEAR_VALUE are reported through the
 * "expanded" mapping, [-1,1] -> INT_MIN..INT_MAX, while GL_LINE_WIDTH,
 * GL_POLYGON_OFFSET_* and GL_SAMPLE_COVERAGE_VALUE are reported as the value
 * rounded to the nearest integer. dEQP's GetIntegerVerifier checks both. */
static gl_es2_int gl_float_to_expanded_int(float f) {
  return (gl_es2_int)(f * 2147483647.0);
}

static gl_es2_int gl_float_to_rounded_int(float f) {
  return (gl_es2_int)(f < 0.f ? ceilf(f - 0.5f) : floorf(f + 0.5f));
}

static int get_tex_target(gl_es2_enum target, struct gl_es2_texture *tex, struct sampler_2d **ps2d) {
  struct sampler_2d *s2d = NULL;
  switch (target) {
    case GL_ES2_TEXTURE_2D:
      if (tex->kind_ != gl_es2_texture_2d) break;
      s2d = &tex->texture_2d_;
      break;
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X:
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X:
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y:
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y:
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z:
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z:
      if (tex->kind_ != gl_es2_texture_cube_map) break;
      switch (target) {
        case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X: s2d = &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_x]; break;
        case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X: s2d = &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_x]; break;
        case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y: s2d = &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_y]; break;
        case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y: s2d = &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_y]; break;
        case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z: s2d = &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_z]; break;
        case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z: s2d = &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_z]; break;
      }
      break;
    default:
      /* target is invalid */
      set_gl_err(GL_ES2_INVALID_ENUM);
      return 0;
  }
  if (!s2d) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    return 0;
  }
  *ps2d = s2d;
  return 1;
}

static int get_active_tex_target(gl_es2_enum target, struct gl_es2_texture **ptex, struct sampler_2d **ps2d) {
  int r = 0;
  struct gl_es2_context *c = gl_es2_ctx_dont_lock();
  struct gl_es2_texture_unit *tu = &c->active_texture_units_[c->current_active_texture_unit_];
  struct gl_es2_texture *tex = NULL;
  switch (target) {
    case GL_ES2_TEXTURE_2D:
      tex = tu->texture_2d_;
      r = get_tex_target(target, tex, ps2d);
      break;
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X:
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X:
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y:
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y:
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z:
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z:
      tex = tu->texture_cube_map_;
      if (tex->kind_ != gl_es2_texture_cube_map) break;
      r = get_tex_target(target, tex, ps2d);
      break;
    default:
      /* target is invalid */
      set_gl_err(GL_ES2_INVALID_ENUM);
      return 0;
  }
  if (r) *ptex = tex;

  return r;
}


static enum gl_es2_cube_map_face tex_target_gl_to_cubemap_face(gl_es2_enum textarget) {
  switch (textarget) {
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X: return gl_es2_cube_map_positive_x;
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X: return gl_es2_cube_map_negative_x;
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y: return gl_es2_cube_map_positive_y;
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y: return gl_es2_cube_map_negative_y;
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z: return gl_es2_cube_map_positive_z;
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z: return gl_es2_cube_map_negative_z;
  }
  return gl_es2_cube_map_positive_x;
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(ActiveTexture)(gl_es2_enum texture) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_ActiveTexture(c, texture);

  size_t texture_unit_index = (size_t)texture - GL_ES2_TEXTURE0;
  if (texture_unit_index >= c->num_active_texture_units_) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  c->current_active_texture_unit_ = texture_unit_index;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(AttachShader)(gl_es2_uint program, gl_es2_uint shader) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_AttachShader(c, program, shader);
  struct gl_es2_shader *shad = gl_es2_context_get_shader(c, shader);
  if (!shad) {
    set_bad_shader_error(c, shader);
    gl_es2_ctx_release(c);
    return;
  }
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_ctx_release(c);
    return;
  }
  struct gl_es2_program_shader_attachment *psa = NULL;
  switch (shad->type_) {
    case GL_ES2_VERTEX_SHADER:
      psa = &prog->vertex_shader_;
      break;
    case GL_ES2_FRAGMENT_SHADER:
      psa = &prog->fragment_shader_;
      break;
    case AEX_GL_DEBUG_SHADER:
      psa = &prog->debug_shader_;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
  }
  if (psa->shader_) {
    /* shader already attached to program, or another shader object of the same type is already attached to program */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  gl_es2_program_shader_attachment_attach(psa, shad);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(BindAttribLocation)(gl_es2_uint program, gl_es2_uint index, const gl_es2_char *name) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_BindAttribLocation(c, program, index, name);
  if (!name) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (!c->allow_internals_ && !strncmp(name, "gl_", 3)) {
    /* The reserved "gl_" prefix is an operation error, not a value error
     * (ES 2.0 v2.0.25 2.10.3 glBindAttribLocation). */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (index >= GL_ES2_IMPL_MAX_NUM_VERTEX_ATTRIBS) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  r = sl_program_set_attrib_binding_index(&prog->program_, name, index);
  switch (r) {
    case SL_ERR_NO_MEM:
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_INTERNAL:
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_OK:
      /* yay */
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(BindBuffer)(gl_es2_enum target, gl_es2_uint buffer) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_BindBuffer(c, target, buffer);
  if ((target != GL_ES2_ARRAY_BUFFER) && (target != GL_ES2_ELEMENT_ARRAY_BUFFER)) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }

  uintptr_t buf_name = (uintptr_t)buffer;
  if (buf_name == UINTPTR_MAX) {
    /* invalid number because we cannot make a range buf_name to buf_name+1. */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (buf_name == 0) {
    /* There is no "default" buffer at name 0, instead it should use client memory,
     * this means setting the corresponding target to NULL */
    switch (target) {
      case GL_ES2_ARRAY_BUFFER:
        c->array_buffer_ = NULL;
        break;
      case GL_ES2_ELEMENT_ARRAY_BUFFER:
        c->element_array_buffer_ = NULL;
        break;
    }
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  int is_allocated = ref_range_get_ref_at(&c->buffer_rra_, buf_name);
  if (!is_allocated) {
    /* Caller hasn't reserved this but is just taking the name */
    r = ref_range_mark_range_allocated(&c->buffer_rra_, buf_name, buf_name + 1);
    if (r) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
  }
  struct gl_es2_buffer *buf = NULL;
  r = not_find_or_insert(&c->buffer_not_, buf_name, sizeof(struct gl_es2_buffer), (struct named_object **)&buf);
  if (r == NOT_NOMEM) {
    set_gl_err(GL_ES2_OUT_OF_MEMORY);
    gl_es2_ctx_release(c);
    return;
  }
  else if (r == NOT_DUPLICATE) {
    /* Common path if is_allocated, strange path we'll run with if not */
  }
  else if (r == NOT_OK) {
    /* Newly created buffer */
    gl_es2_buffer_init(buf);
  }
  switch (target) {
    case GL_ES2_ARRAY_BUFFER:
      c->array_buffer_ = buf;
      break;
    case GL_ES2_ELEMENT_ARRAY_BUFFER:
      c->element_array_buffer_ = buf;
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(BindFramebuffer)(gl_es2_enum target, gl_es2_uint framebuffer) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_BindFramebuffer(c, target, framebuffer);
  if (target != GL_ES2_FRAMEBUFFER) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  uintptr_t fb_name = (uintptr_t)framebuffer;
  if (fb_name == UINTPTR_MAX) {
    /* invalid number because we cannot make a range fb_name to fb_name+1. */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  /* Note that framebuffer 0, the default, is an actual framebuffer with name 0 */
  int r;
  int is_allocated = ref_range_get_ref_at(&c->framebuffer_rra_, fb_name);
  if (!is_allocated) {
    /* Caller hasn't reserved this but is just taking the name, which is fine, allocate it */
    r = ref_range_mark_range_allocated(&c->framebuffer_rra_, fb_name, fb_name + 1);
    if (r) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
  }
  struct gl_es2_framebuffer *fb = NULL;
  r = not_find_or_insert(&c->framebuffer_not_, fb_name, sizeof(struct gl_es2_framebuffer), (struct named_object **)&fb);
  if (r == NOT_NOMEM) {
    set_gl_err(GL_ES2_OUT_OF_MEMORY);
    gl_es2_ctx_release(c);
    return;
  }
  else if (r == NOT_DUPLICATE) {
    /* Common path if is_allocated, strange path we'll just run with if not */
    c->framebuffer_ = fb;
  }
  else if (r == NOT_OK) {
    /* Newly created framebuffer */
    gl_es2_framebuffer_init(fb);
    c->framebuffer_ = fb;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(BindRenderbuffer)(gl_es2_enum target, gl_es2_uint renderbuffer) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_BindRenderbuffer(c, target, renderbuffer);

  if (target != GL_ES2_RENDERBUFFER) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  uintptr_t rb_name = (uintptr_t)renderbuffer;
  if (!rb_name) {
    c->renderbuffer_ = NULL;
    gl_es2_ctx_release(c);
    return;
  }
  if (rb_name == UINTPTR_MAX) {
    /* invalid number because we cannot make a range rb_name to rb_name+1. */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  int is_allocated = ref_range_get_ref_at(&c->renderbuffer_rra_, rb_name);
  if (!is_allocated) {
    /* Caller hasn't reserved this but is just taking the name, which is fine, allocate it */
    r = ref_range_mark_range_allocated(&c->renderbuffer_rra_, rb_name, rb_name + 1);
    if (r) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
  }
  struct gl_es2_renderbuffer *rb = NULL;
  r = not_find_or_insert(&c->renderbuffer_not_, rb_name, sizeof(struct gl_es2_renderbuffer), (struct named_object **)&rb);
  if (r == NOT_NOMEM) {
    set_gl_err(GL_ES2_OUT_OF_MEMORY);
    gl_es2_ctx_release(c);
    return;
  }
  else if (r == NOT_DUPLICATE) {
    /* Already bound or created under this name: reuse the existing object. A
     * deleted-but-still-attached renderbuffer is no longer in the table, so
     * this name now names a fresh object rather than reviving the old one. */
    rb->flagged_for_deletion_ = 0;
    c->renderbuffer_ = rb;
  }
  else if (r == NOT_OK) {
    /* Newly created renderbuffer */
    gl_es2_renderbuffer_init(rb);
    c->renderbuffer_ = rb;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(BindTexture)(gl_es2_enum target, gl_es2_uint texture) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_BindTexture(c, target, texture);
  if ((target != GL_ES2_TEXTURE_2D) && (target != GL_ES2_TEXTURE_CUBE_MAP)) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }

  uintptr_t tex_name = (uintptr_t)texture;
  if (tex_name == UINTPTR_MAX) {
    /* invalid number because we cannot make a range tex_name to tex_name+1. */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  struct gl_es2_texture *tex = NULL;
  if (!tex_name) {
    /* Bind to default texture */
    switch (target) {
      case GL_ES2_TEXTURE_2D:
        tex = &c->active_texture_units_[c->current_active_texture_unit_].default_texture_2d_;
        break;
      case GL_ES2_TEXTURE_CUBE_MAP:
        tex = &c->active_texture_units_[c->current_active_texture_unit_].default_cube_map_;
        break;
    }
  }
  else {
    int r;
    int is_allocated = ref_range_get_ref_at(&c->texture_rra_, tex_name);
    if (!is_allocated) {
      /* Caller hasn't reserved this but is just taking the name, which is fine, allocate it */
      r = ref_range_mark_range_allocated(&c->texture_rra_, tex_name, tex_name + 1);
      if (r) {
        set_gl_err(GL_ES2_OUT_OF_MEMORY);
        gl_es2_ctx_release(c);
        return;
      }
    }
    r = not_find_or_insert(&c->texture_not_, tex_name, sizeof(struct gl_es2_texture), (struct named_object **)&tex);
    if (r == NOT_NOMEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == NOT_DUPLICATE) {
      /* Already bound or created under this name: reuse the existing object.
       * A deleted-but-still-attached texture is no longer in the table, so this
       * name now refers to a fresh object rather than reviving the old one. */
      tex->flagged_for_deletion_ = 0;
    }
    else if (r == NOT_OK) {
      /* Newly created texture */
      gl_es2_texture_init(tex);
      switch (target) {
        case GL_ES2_TEXTURE_2D:
          tex->kind_ = gl_es2_texture_2d;
          break;
        case GL_ES2_TEXTURE_CUBE_MAP:
          tex->kind_ = gl_es2_texture_cube_map;
          break;
      }
    }
  }
  switch (target) {
    case GL_ES2_TEXTURE_2D:
      if (tex->kind_ != gl_es2_texture_2d) {
        /* Texture previously created with a target kind that doesn't match target */
        set_gl_err(GL_ES2_INVALID_OPERATION);
        gl_es2_ctx_release(c);
        return;
      }
      c->active_texture_units_[c->current_active_texture_unit_].texture_2d_ = tex;
      break;
    case GL_ES2_TEXTURE_CUBE_MAP:
      if (tex->kind_ != gl_es2_texture_cube_map) {
        /* Texture previously created with a target kind that doesn't match target */
        set_gl_err(GL_ES2_INVALID_OPERATION);
        gl_es2_ctx_release(c);
        return;
      }
      c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_ = tex;
      break;
    default:
      /* other cases already ruled out (see check at entry) */
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(BlendColor)(gl_es2_float red, gl_es2_float green, gl_es2_float blue, gl_es2_float alpha) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_BlendColor(c, red, green, blue, alpha);
  if (red < 0.f) red = 0.f;
  if (red > 1.f) red = 1.f;
  if (green < 0.f) green = 0.f;
  if (green > 1.f) green = 1.f;
  if (blue < 0.f) blue = 0.f;
  if (blue > 1.f) blue = 1.f;
  if (alpha < 0.f) alpha = 0.f;
  if (alpha > 1.f) alpha = 1.f;
  uint32_t ured = (uint32_t)floorf(256.f * red);
  uint32_t ugreen = (uint32_t)floorf(256.f * green);
  uint32_t ublue = (uint32_t)floorf(256.f * blue);
  uint32_t ualpha = (uint32_t)floorf(256.f * alpha);
  /* Clamp integer to range 0..255 as it could be 0..256
   * 256 occurs when the input is exactly 1.f, in which case 
   * floorf doesn't floor down. Note that variations where we
   * multiply by 255 are wrong because that mis-assigns the
   * range where we would hit maximum brightness (255) for only
   * the case where the value is *exactly* 1, rather than a range
   * sized 1/256.
   * Code below casts to 8 bits, if the input is 256, that value
   * is 0x00 (because 256==0x100). To ensure a value of 256 becomes
   * 255, we take the input value u, shift right 8 bits, and arrive
   * at a bit that will only be 1 if the value is 256. We subtract
   * that bit from the previous result. The previous result will be
   * 0x00 for an input of 0x100, resulting in the desired 0xFF.
   */
  c->blend_color_red_ = ((uint8_t)ured) - (uint8_t)(ured >> 8);
  c->blend_color_grn_ = ((uint8_t)ugreen) - (uint8_t)(ugreen >> 8);
  c->blend_color_blu_ = ((uint8_t)ublue) - (uint8_t)(ublue >> 8);
  c->blend_color_alpha_ = ((uint8_t)ualpha) - (uint8_t)(ualpha >> 8);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(BlendEquation)(gl_es2_enum mode) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_BlendEquation(c, mode);
  switch (mode) {
    case GL_ES2_FUNC_ADD:
      c->blend_rgb_eq_ = BEQ_FUNC_ADD;
      c->blend_alpha_eq_ = BEQ_FUNC_ADD;
      break;
    case GL_ES2_FUNC_SUBTRACT:
      c->blend_rgb_eq_ = BEQ_FUNC_SUBTRACT;
      c->blend_alpha_eq_ = BEQ_FUNC_SUBTRACT;
      break;
    case GL_ES2_FUNC_REVERSE_SUBTRACT:
      c->blend_rgb_eq_ = BEQ_FUNC_REVERSE_SUBTRACT;
      c->blend_alpha_eq_ = BEQ_FUNC_REVERSE_SUBTRACT;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(BlendEquationSeparate)(gl_es2_enum modeRGB, gl_es2_enum modeAlpha) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_BlendEquationSeparate(c, modeRGB, modeAlpha);

  switch (modeRGB) {
    case GL_ES2_FUNC_ADD:
    case GL_ES2_FUNC_SUBTRACT:
    case GL_ES2_FUNC_REVERSE_SUBTRACT:
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  switch (modeAlpha) {
    case GL_ES2_FUNC_ADD:
    case GL_ES2_FUNC_SUBTRACT:
    case GL_ES2_FUNC_REVERSE_SUBTRACT:
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }

  switch (modeRGB) {
    case GL_ES2_FUNC_ADD:
      c->blend_rgb_eq_ = BEQ_FUNC_ADD;
      break;
    case GL_ES2_FUNC_SUBTRACT:
      c->blend_rgb_eq_ = BEQ_FUNC_SUBTRACT;
      break;
    case GL_ES2_FUNC_REVERSE_SUBTRACT:
      c->blend_rgb_eq_ = BEQ_FUNC_REVERSE_SUBTRACT;
      break;
  }

  switch (modeAlpha) {
    case GL_ES2_FUNC_ADD:
      c->blend_alpha_eq_ = BEQ_FUNC_ADD;
      break;
    case GL_ES2_FUNC_SUBTRACT:
      c->blend_alpha_eq_ = BEQ_FUNC_SUBTRACT;
      break;
    case GL_ES2_FUNC_REVERSE_SUBTRACT:
      c->blend_alpha_eq_ = BEQ_FUNC_REVERSE_SUBTRACT;
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(BlendFunc)(gl_es2_enum sfactor, gl_es2_enum dfactor) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_BlendFunc(c, sfactor, dfactor);

  switch (sfactor) {
    case GL_ES2_ZERO:
    case GL_ES2_ONE:
    case GL_ES2_SRC_COLOR:
    case GL_ES2_ONE_MINUS_SRC_COLOR:
    case GL_ES2_DST_COLOR:
    case GL_ES2_ONE_MINUS_DST_COLOR:
    case GL_ES2_SRC_ALPHA:
    case GL_ES2_ONE_MINUS_SRC_ALPHA:
    case GL_ES2_DST_ALPHA:
    case GL_ES2_ONE_MINUS_DST_ALPHA:
    case GL_ES2_CONSTANT_COLOR:
    case GL_ES2_ONE_MINUS_CONSTANT_COLOR:
    case GL_ES2_CONSTANT_ALPHA:
    case GL_ES2_ONE_MINUS_CONSTANT_ALPHA:
    case GL_ES2_SRC_ALPHA_SATURATE:
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }

  switch (dfactor) {
    case GL_ES2_ZERO:
    case GL_ES2_ONE:
    case GL_ES2_SRC_COLOR:
    case GL_ES2_ONE_MINUS_SRC_COLOR:
    case GL_ES2_DST_COLOR:
    case GL_ES2_ONE_MINUS_DST_COLOR:
    case GL_ES2_SRC_ALPHA:
    case GL_ES2_ONE_MINUS_SRC_ALPHA:
    case GL_ES2_DST_ALPHA:
    case GL_ES2_ONE_MINUS_DST_ALPHA:
    case GL_ES2_CONSTANT_COLOR:
    case GL_ES2_ONE_MINUS_CONSTANT_COLOR:
    case GL_ES2_CONSTANT_ALPHA:
    case GL_ES2_ONE_MINUS_CONSTANT_ALPHA:
    case GL_ES2_SRC_ALPHA_SATURATE:
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }

  switch (sfactor) {
    case GL_ES2_ZERO:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_ZERO;
      break;
    case GL_ES2_ONE:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_ONE;
      break;
    case GL_ES2_SRC_COLOR:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_SRC_COLOR;
      break;
    case GL_ES2_ONE_MINUS_SRC_COLOR:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_ONE_MINUS_SRC_COLOR;
      break;
    case GL_ES2_DST_COLOR:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_DST_COLOR;
      break;
    case GL_ES2_ONE_MINUS_DST_COLOR:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_ONE_MINUS_DST_COLOR;
      break;
    case GL_ES2_SRC_ALPHA:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_SRC_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_SRC_ALPHA:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_ONE_MINUS_SRC_ALPHA;
      break;
    case GL_ES2_DST_ALPHA:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_DST_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_DST_ALPHA:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_ONE_MINUS_DST_ALPHA;
      break;
    case GL_ES2_CONSTANT_COLOR:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_CONSTANT_COLOR;
      break;
    case GL_ES2_ONE_MINUS_CONSTANT_COLOR:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_ONE_MINUS_CONSTANT_COLOR;
      break;
    case GL_ES2_CONSTANT_ALPHA:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_CONSTANT_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_CONSTANT_ALPHA:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_ONE_MINUS_CONSTANT_ALPHA;
      break;
    case GL_ES2_SRC_ALPHA_SATURATE:
      c->blend_src_rgb_fn_ = c->blend_src_alpha_fn_ = BF_SRC_ALPHA_SATURATE;
      break;
  }

  switch (dfactor) {
    case GL_ES2_ZERO:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_ZERO;
      break;
    case GL_ES2_ONE:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_ONE;
      break;
    case GL_ES2_SRC_COLOR:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_SRC_COLOR;
      break;
    case GL_ES2_ONE_MINUS_SRC_COLOR:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_ONE_MINUS_SRC_COLOR;
      break;
    case GL_ES2_DST_COLOR:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_DST_COLOR;
      break;
    case GL_ES2_ONE_MINUS_DST_COLOR:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_ONE_MINUS_DST_COLOR;
      break;
    case GL_ES2_SRC_ALPHA:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_SRC_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_SRC_ALPHA:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_ONE_MINUS_SRC_ALPHA;
      break;
    case GL_ES2_DST_ALPHA:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_DST_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_DST_ALPHA:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_ONE_MINUS_DST_ALPHA;
      break;
    case GL_ES2_CONSTANT_COLOR:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_CONSTANT_COLOR;
      break;
    case GL_ES2_ONE_MINUS_CONSTANT_COLOR:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_ONE_MINUS_CONSTANT_COLOR;
      break;
    case GL_ES2_CONSTANT_ALPHA:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_CONSTANT_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_CONSTANT_ALPHA:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_ONE_MINUS_CONSTANT_ALPHA;
      break;
    case GL_ES2_SRC_ALPHA_SATURATE:
      c->blend_dst_rgb_fn_ = c->blend_dst_alpha_fn_ = BF_SRC_ALPHA_SATURATE;
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(BlendFuncSeparate)(gl_es2_enum sfactorRGB, gl_es2_enum dfactorRGB, gl_es2_enum sfactorAlpha, gl_es2_enum dfactorAlpha) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_BlendFuncSeparate(c, sfactorRGB, dfactorRGB, sfactorAlpha, dfactorAlpha);

  switch (sfactorRGB) {
    case GL_ES2_ZERO:
    case GL_ES2_ONE:
    case GL_ES2_SRC_COLOR:
    case GL_ES2_ONE_MINUS_SRC_COLOR:
    case GL_ES2_DST_COLOR:
    case GL_ES2_ONE_MINUS_DST_COLOR:
    case GL_ES2_SRC_ALPHA:
    case GL_ES2_ONE_MINUS_SRC_ALPHA:
    case GL_ES2_DST_ALPHA:
    case GL_ES2_ONE_MINUS_DST_ALPHA:
    case GL_ES2_CONSTANT_COLOR:
    case GL_ES2_ONE_MINUS_CONSTANT_COLOR:
    case GL_ES2_CONSTANT_ALPHA:
    case GL_ES2_ONE_MINUS_CONSTANT_ALPHA:
    case GL_ES2_SRC_ALPHA_SATURATE:
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }

  switch (dfactorRGB) {
    case GL_ES2_ZERO:
    case GL_ES2_ONE:
    case GL_ES2_SRC_COLOR:
    case GL_ES2_ONE_MINUS_SRC_COLOR:
    case GL_ES2_DST_COLOR:
    case GL_ES2_ONE_MINUS_DST_COLOR:
    case GL_ES2_SRC_ALPHA:
    case GL_ES2_ONE_MINUS_SRC_ALPHA:
    case GL_ES2_DST_ALPHA:
    case GL_ES2_ONE_MINUS_DST_ALPHA:
    case GL_ES2_CONSTANT_COLOR:
    case GL_ES2_ONE_MINUS_CONSTANT_COLOR:
    case GL_ES2_CONSTANT_ALPHA:
    case GL_ES2_ONE_MINUS_CONSTANT_ALPHA:
    case GL_ES2_SRC_ALPHA_SATURATE:
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }

  switch (sfactorAlpha) {
    case GL_ES2_ZERO:
    case GL_ES2_ONE:
    case GL_ES2_SRC_COLOR:
    case GL_ES2_ONE_MINUS_SRC_COLOR:
    case GL_ES2_DST_COLOR:
    case GL_ES2_ONE_MINUS_DST_COLOR:
    case GL_ES2_SRC_ALPHA:
    case GL_ES2_ONE_MINUS_SRC_ALPHA:
    case GL_ES2_DST_ALPHA:
    case GL_ES2_ONE_MINUS_DST_ALPHA:
    case GL_ES2_CONSTANT_COLOR:
    case GL_ES2_ONE_MINUS_CONSTANT_COLOR:
    case GL_ES2_CONSTANT_ALPHA:
    case GL_ES2_ONE_MINUS_CONSTANT_ALPHA:
    case GL_ES2_SRC_ALPHA_SATURATE:
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }

  switch (dfactorAlpha) {
    case GL_ES2_ZERO:
    case GL_ES2_ONE:
    case GL_ES2_SRC_COLOR:
    case GL_ES2_ONE_MINUS_SRC_COLOR:
    case GL_ES2_DST_COLOR:
    case GL_ES2_ONE_MINUS_DST_COLOR:
    case GL_ES2_SRC_ALPHA:
    case GL_ES2_ONE_MINUS_SRC_ALPHA:
    case GL_ES2_DST_ALPHA:
    case GL_ES2_ONE_MINUS_DST_ALPHA:
    case GL_ES2_CONSTANT_COLOR:
    case GL_ES2_ONE_MINUS_CONSTANT_COLOR:
    case GL_ES2_CONSTANT_ALPHA:
    case GL_ES2_ONE_MINUS_CONSTANT_ALPHA:
    case GL_ES2_SRC_ALPHA_SATURATE:
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }

  switch (sfactorRGB) {
    case GL_ES2_ZERO:
      c->blend_src_rgb_fn_ = BF_ZERO;
      break;
    case GL_ES2_ONE:
      c->blend_src_rgb_fn_ = BF_ONE;
      break;
    case GL_ES2_SRC_COLOR:
      c->blend_src_rgb_fn_ = BF_SRC_COLOR;
      break;
    case GL_ES2_ONE_MINUS_SRC_COLOR:
      c->blend_src_rgb_fn_ = BF_ONE_MINUS_SRC_COLOR;
      break;
    case GL_ES2_DST_COLOR:
      c->blend_src_rgb_fn_ = BF_DST_COLOR;
      break;
    case GL_ES2_ONE_MINUS_DST_COLOR:
      c->blend_src_rgb_fn_ = BF_ONE_MINUS_DST_COLOR;
      break;
    case GL_ES2_SRC_ALPHA:
      c->blend_src_rgb_fn_ = BF_SRC_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_SRC_ALPHA:
      c->blend_src_rgb_fn_ = BF_ONE_MINUS_SRC_ALPHA;
      break;
    case GL_ES2_DST_ALPHA:
      c->blend_src_rgb_fn_ = BF_DST_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_DST_ALPHA:
      c->blend_src_rgb_fn_ = BF_ONE_MINUS_DST_ALPHA;
      break;
    case GL_ES2_CONSTANT_COLOR:
      c->blend_src_rgb_fn_ = BF_CONSTANT_COLOR;
      break;
    case GL_ES2_ONE_MINUS_CONSTANT_COLOR:
      c->blend_src_rgb_fn_ = BF_ONE_MINUS_CONSTANT_COLOR;
      break;
    case GL_ES2_CONSTANT_ALPHA:
      c->blend_src_rgb_fn_ = BF_CONSTANT_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_CONSTANT_ALPHA:
      c->blend_src_rgb_fn_ = BF_ONE_MINUS_CONSTANT_ALPHA;
      break;
    case GL_ES2_SRC_ALPHA_SATURATE:
      c->blend_src_rgb_fn_ = BF_SRC_ALPHA_SATURATE;
      break;
  }

  switch (sfactorAlpha) {
    case GL_ES2_ZERO:
      c->blend_src_alpha_fn_ = BF_ZERO;
      break;
    case GL_ES2_ONE:
      c->blend_src_alpha_fn_ = BF_ONE;
      break;
    case GL_ES2_SRC_COLOR:
      c->blend_src_alpha_fn_ = BF_SRC_COLOR;
      break;
    case GL_ES2_ONE_MINUS_SRC_COLOR:
      c->blend_src_alpha_fn_ = BF_ONE_MINUS_SRC_COLOR;
      break;
    case GL_ES2_DST_COLOR:
      c->blend_src_alpha_fn_ = BF_DST_COLOR;
      break;
    case GL_ES2_ONE_MINUS_DST_COLOR:
      c->blend_src_alpha_fn_ = BF_ONE_MINUS_DST_COLOR;
      break;
    case GL_ES2_SRC_ALPHA:
      c->blend_src_alpha_fn_ = BF_SRC_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_SRC_ALPHA:
      c->blend_src_alpha_fn_ = BF_ONE_MINUS_SRC_ALPHA;
      break;
    case GL_ES2_DST_ALPHA:
      c->blend_src_alpha_fn_ = BF_DST_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_DST_ALPHA:
      c->blend_src_alpha_fn_ = BF_ONE_MINUS_DST_ALPHA;
      break;
    case GL_ES2_CONSTANT_COLOR:
      c->blend_src_alpha_fn_ = BF_CONSTANT_COLOR;
      break;
    case GL_ES2_ONE_MINUS_CONSTANT_COLOR:
      c->blend_src_alpha_fn_ = BF_ONE_MINUS_CONSTANT_COLOR;
      break;
    case GL_ES2_CONSTANT_ALPHA:
      c->blend_src_alpha_fn_ = BF_CONSTANT_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_CONSTANT_ALPHA:
      c->blend_src_alpha_fn_ = BF_ONE_MINUS_CONSTANT_ALPHA;
      break;
    case GL_ES2_SRC_ALPHA_SATURATE:
      c->blend_src_alpha_fn_ = BF_SRC_ALPHA_SATURATE;
      break;
  }

  switch (dfactorRGB) {
    case GL_ES2_ZERO:
      c->blend_dst_rgb_fn_ = BF_ZERO;
      break;
    case GL_ES2_ONE:
      c->blend_dst_rgb_fn_ = BF_ONE;
      break;
    case GL_ES2_SRC_COLOR:
      c->blend_dst_rgb_fn_ = BF_SRC_COLOR;
      break;
    case GL_ES2_ONE_MINUS_SRC_COLOR:
      c->blend_dst_rgb_fn_ = BF_ONE_MINUS_SRC_COLOR;
      break;
    case GL_ES2_DST_COLOR:
      c->blend_dst_rgb_fn_ = BF_DST_COLOR;
      break;
    case GL_ES2_ONE_MINUS_DST_COLOR:
      c->blend_dst_rgb_fn_ = BF_ONE_MINUS_DST_COLOR;
      break;
    case GL_ES2_SRC_ALPHA:
      c->blend_dst_rgb_fn_ = BF_SRC_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_SRC_ALPHA:
      c->blend_dst_rgb_fn_ = BF_ONE_MINUS_SRC_ALPHA;
      break;
    case GL_ES2_DST_ALPHA:
      c->blend_dst_rgb_fn_ = BF_DST_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_DST_ALPHA:
      c->blend_dst_rgb_fn_ = BF_ONE_MINUS_DST_ALPHA;
      break;
    case GL_ES2_CONSTANT_COLOR:
      c->blend_dst_rgb_fn_ = BF_CONSTANT_COLOR;
      break;
    case GL_ES2_ONE_MINUS_CONSTANT_COLOR:
      c->blend_dst_rgb_fn_ = BF_ONE_MINUS_CONSTANT_COLOR;
      break;
    case GL_ES2_CONSTANT_ALPHA:
      c->blend_dst_rgb_fn_ = BF_CONSTANT_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_CONSTANT_ALPHA:
      c->blend_dst_rgb_fn_ = BF_ONE_MINUS_CONSTANT_ALPHA;
      break;
    case GL_ES2_SRC_ALPHA_SATURATE:
      c->blend_dst_rgb_fn_ = BF_SRC_ALPHA_SATURATE;
      break;
  }

  switch (dfactorAlpha) {
    case GL_ES2_ZERO:
      c->blend_dst_alpha_fn_ = BF_ZERO;
      break;
    case GL_ES2_ONE:
      c->blend_dst_alpha_fn_ = BF_ONE;
      break;
    case GL_ES2_SRC_COLOR:
      c->blend_dst_alpha_fn_ = BF_SRC_COLOR;
      break;
    case GL_ES2_ONE_MINUS_SRC_COLOR:
      c->blend_dst_alpha_fn_ = BF_ONE_MINUS_SRC_COLOR;
      break;
    case GL_ES2_DST_COLOR:
      c->blend_dst_alpha_fn_ = BF_DST_COLOR;
      break;
    case GL_ES2_ONE_MINUS_DST_COLOR:
      c->blend_dst_alpha_fn_ = BF_ONE_MINUS_DST_COLOR;
      break;
    case GL_ES2_SRC_ALPHA:
      c->blend_dst_alpha_fn_ = BF_SRC_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_SRC_ALPHA:
      c->blend_dst_alpha_fn_ = BF_ONE_MINUS_SRC_ALPHA;
      break;
    case GL_ES2_DST_ALPHA:
      c->blend_dst_alpha_fn_ = BF_DST_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_DST_ALPHA:
      c->blend_dst_alpha_fn_ = BF_ONE_MINUS_DST_ALPHA;
      break;
    case GL_ES2_CONSTANT_COLOR:
      c->blend_dst_alpha_fn_ = BF_CONSTANT_COLOR;
      break;
    case GL_ES2_ONE_MINUS_CONSTANT_COLOR:
      c->blend_dst_alpha_fn_ = BF_ONE_MINUS_CONSTANT_COLOR;
      break;
    case GL_ES2_CONSTANT_ALPHA:
      c->blend_dst_alpha_fn_ = BF_CONSTANT_ALPHA;
      break;
    case GL_ES2_ONE_MINUS_CONSTANT_ALPHA:
      c->blend_dst_alpha_fn_ = BF_ONE_MINUS_CONSTANT_ALPHA;
      break;
    case GL_ES2_SRC_ALPHA_SATURATE:
      c->blend_dst_alpha_fn_ = BF_SRC_ALPHA_SATURATE;
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(BufferData)(gl_es2_enum target, gl_es2_sizeiptr size, const void *data, gl_es2_enum usage) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_BufferData(c, target, size, data, usage);
  struct gl_es2_buffer *buf = NULL;
  switch (target) {
    case GL_ES2_ARRAY_BUFFER:
      buf = c->array_buffer_;
      break;
    case GL_ES2_ELEMENT_ARRAY_BUFFER:
      buf = c->element_array_buffer_;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  if (!buf) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  switch (usage) {
    case GL_ES2_STREAM_DRAW:
    case GL_ES2_STATIC_DRAW:
    case GL_ES2_DYNAMIC_DRAW:
      /* this is fine */
      break;
    default:
      /* this is not */
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  if (size < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (data_buffer_set_data(&buf->buf_, size, data)) {
    /* no memory */
    set_gl_err(GL_ES2_OUT_OF_MEMORY);
    gl_es2_ctx_release(c);
    return;
  }
  buf->usage_ = usage;

  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(BufferSubData)(gl_es2_enum target, gl_es2_intptr offset, gl_es2_sizeiptr size, const void *data) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_BufferSubData(c, target, offset, size, data);

  struct gl_es2_buffer *buf = NULL;
  switch (target) {
    case GL_ES2_ARRAY_BUFFER:
      buf = c->array_buffer_;
      break;
    case GL_ES2_ELEMENT_ARRAY_BUFFER:
      buf = c->element_array_buffer_;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  if (!buf) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if ((offset < 0) || (size < 0)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  uintptr_t end_of_range = offset + size;
  if (end_of_range < (uintptr_t)offset) {
    /* overflow */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (((size_t)offset) > buf->buf_.size_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (((size_t)end_of_range) > buf->buf_.size_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (!data) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  data_buffer_copy_data(&buf->buf_, (size_t)offset, (size_t)size, data);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC gl_es2_enum GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(CheckFramebufferStatus)(gl_es2_enum target) {
  struct gl_es2_context *c = gl_es2_ctx();
  if (target != GL_ES2_FRAMEBUFFER) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_log_CheckFramebufferStatus(c, target, 0);
    gl_es2_ctx_release(c);
    return 0;
  }

  if (!c->framebuffer_) {
    /* Initialization failure, should always have a framebuffer set, the default window-system-provided framebuffer
     * of "0" is an actual framebuffer that should have been initialized. framebuffer_ should therefore never be NULL */
    set_gl_err(GL_ES2_INVALID_FRAMEBUFFER_OPERATION);
    gl_es2_log_CheckFramebufferStatus(c, target, 0);
    gl_es2_ctx_release(c);
    return 0;
  }

  enum gl_es2_framebuffer_completeness fbcomp = gl_es2_framebuffer_check_completeness(c->framebuffer_);
  gl_es2_enum r;
  switch (fbcomp) {
    case gl_es2_framebuffer_complete:
      r = GL_ES2_FRAMEBUFFER_COMPLETE;
      break;
    case gl_es2_framebuffer_incomplete_attachment:
      r = GL_ES2_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
      break;
    case gl_es2_framebuffer_incomplete_dimensions:
      r = GL_ES2_FRAMEBUFFER_INCOMPLETE_DIMENSIONS;
      break;
    case gl_es2_framebuffer_incomplete_missing_attachment:
      r = GL_ES2_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT;
      break;
    case gl_es2_framebuffer_incomplete_unsupported:
      r = GL_ES2_FRAMEBUFFER_UNSUPPORTED;
      break;
    default:
      r = 0;
      break;
  }

  gl_es2_log_CheckFramebufferStatus(c, target, r);
  gl_es2_ctx_release(c);
  return r;
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Clear)(gl_es2_bitfield mask) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Clear(c, mask);
  if (mask & ~(gl_es2_bitfield)(GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT)) {
    /* ES 2.0 v2.0.25 4.2.3: any bit other than the three defined ones is an
     * error, not something to ignore (0x0200 GL_ACCUM_BUFFER_BIT and friends
     * are desktop GL history that the shim never had). */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (gl_es2_framebuffer_complete != gl_es2_framebuffer_check_completeness(c->framebuffer_)) {
    set_gl_err(GL_ES2_INVALID_FRAMEBUFFER_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  uint32_t clear_rect_left;
  uint32_t clear_rect_top;
  uint32_t clear_rect_right;
  uint32_t clear_rect_bottom;
  gl_es2_ctx_get_normalized_scissor_rect(c, &clear_rect_left, &clear_rect_top, &clear_rect_right, &clear_rect_bottom);
  uint32_t clear_rect_width = clear_rect_right - clear_rect_left;
  uint32_t clear_rect_height = clear_rect_bottom - clear_rect_top;

  /* The clear color is stored as float; the blitter writes 8-bit channels. */
  uint32_t ured = (uint32_t)floorf(256.f * c->clear_color_red_);
  uint32_t ugreen = (uint32_t)floorf(256.f * c->clear_color_grn_);
  uint32_t ublue = (uint32_t)floorf(256.f * c->clear_color_blu_);
  uint32_t ualpha = (uint32_t)floorf(256.f * c->clear_color_alpha_);
  uint8_t clear_red = ((uint8_t)ured) - (uint8_t)(ured >> 8);
  uint8_t clear_grn = ((uint8_t)ugreen) - (uint8_t)(ugreen >> 8);
  uint8_t clear_blu = ((uint8_t)ublue) - (uint8_t)(ublue >> 8);
  uint8_t clear_alpha = ((uint8_t)ualpha) - (uint8_t)(ualpha >> 8);

  /* A full-screen clear that covers every attachment still in use discards all
   * deferred GPU output, so there is nothing to read back first. Flushing here
   * would copy the whole framebuffer back just to overwrite it. */
  int clear_covers_all = 1;
  int fb_width = 0;
  int fb_height = 0;
  void *clear_color_ptr = NULL;
  size_t clear_color_stride = 0;
  if (mask & GL_ES2_COLOR_BUFFER_BIT) {
    gl_es2_framebuffer_attachment_raw_ptr(&c->framebuffer_->color_attachment0_,
                                          &clear_color_ptr, &clear_color_stride);
  }
  if (!gl_es2_framebuffer_get_dims(c->framebuffer_, &fb_width, &fb_height) ||
      clear_rect_left != 0 || clear_rect_top != 0 ||
      clear_rect_width != (uint32_t) fb_width || clear_rect_height != (uint32_t) fb_height ||
      !(mask & GL_ES2_COLOR_BUFFER_BIT) || !clear_color_ptr) {
    clear_covers_all = 0;
  }
  if (c->is_depth_test_enabled_ &&
      c->framebuffer_->depth_attachment_.kind_ != gl_es2_faot_none &&
      !(mask & GL_ES2_DEPTH_BUFFER_BIT)) {
    clear_covers_all = 0;
  }
  if (c->is_stencil_test_enabled_ &&
      c->framebuffer_->stencil_attachment_.kind_ != gl_es2_faot_none &&
      !(mask & GL_ES2_STENCIL_BUFFER_BIT)) {
    clear_covers_all = 0;
  }

  /* A plain GPU clear ignores the write masks, so the depth/stencil attachments
   * can only be cleared that way when their masks are full. Otherwise the
   * software clear (which honours them) is needed. Colour is re-seeded from the
   * CPU buffer either way, so its masks do not matter here. The depth-stencil
   * texture is stencil8, so a full stencil mask is 0xFF. */
  int clear_gpu_safe = 1;
  if ((mask & GL_ES2_DEPTH_BUFFER_BIT) && !c->depth_mask_) {
    clear_gpu_safe = 0;
  }
  if ((mask & GL_ES2_STENCIL_BUFFER_BIT) &&
      ((uint8_t) c->stencil_writemask_) != 0xFF) {
    clear_gpu_safe = 0;
  }

  /* Bump the generation before the backend runs, so a backend that defers a
   * clear can tag it with the generation the next draw will carry. */
  c->framebuffer_->content_generation_++;
  if (c->backend_) {
    if (clear_covers_all && clear_gpu_safe && c->backend_->discard_) {
      unsigned int clear_mask = aex_clear_color; /* clear_covers_all implies colour */
      if (mask & GL_ES2_DEPTH_BUFFER_BIT)
        clear_mask |= aex_clear_depth;
      if (mask & GL_ES2_STENCIL_BUFFER_BIT)
        clear_mask |= aex_clear_stencil;
      c->backend_->discard_(c->backend_, clear_color_ptr, clear_color_stride,
                            (unsigned int) fb_width, (unsigned int) fb_height,
                            clear_mask, c->clear_depth_,
                            (unsigned int) c->clear_stencil_,
                            c->framebuffer_->content_generation_);
    } else if (c->backend_->flush_) {
      c->backend_->flush_(c->backend_);
    }
  }

  if (mask & GL_ES2_COLOR_BUFFER_BIT) {
    void *bitmap;
    size_t stride;
    gl_es2_framebuffer_attachment_raw_ptr(&c->framebuffer_->color_attachment0_, &bitmap, &stride);
    if (bitmap) {
      if (c->framebuffer_->color_attachment0_.kind_ == gl_es2_faot_renderbuffer) {
        struct gl_es2_renderbuffer *rb = c->framebuffer_->color_attachment0_.v_.rb_;
        switch (rb->format_) {
          case gl_es2_renderbuffer_format_rgba32:
            blitter_blit_apply_mask4x8(bitmap, stride, 
                                       c->red_mask_ ? 0xFF : 0x00, 
                                       c->green_mask_ ? 0xFF : 0x00,
                                       c->blue_mask_ ? 0xFF : 0x00,
                                       c->alpha_mask_ ? 0xFF : 0x00,
                                       clear_red,
                                       clear_grn,
                                       clear_blu,
                                       clear_alpha,
                                       clear_rect_left, clear_rect_top, 
                                       clear_rect_width, clear_rect_height);
            break;
          default: break;
        }
      }
      else if (c->framebuffer_->color_attachment0_.kind_ == gl_es2_faot_texture) {
        struct sampler_2d *s2d = gl_es2_framebuffer_attachment_get_texture_sampler_2d(&c->framebuffer_->color_attachment0_);
        int level = c->framebuffer_->color_attachment0_.level_;
        if (!s2d || !s2d->num_maps_ || (unsigned) level >= (unsigned) s2d->num_maps_) {
          set_gl_err(GL_ES2_INVALID_FRAMEBUFFER_OPERATION);
          gl_es2_ctx_release(c);
          return;
        }
        switch (s2d->mipmaps_[level].components_) {
          case s2d_rgb:
            blitter_blit_apply_mask3x8(bitmap, stride, 
                                       c->red_mask_ ? 0xFF : 0x00, 
                                       c->green_mask_ ? 0xFF : 0x00,
                                       c->blue_mask_ ? 0xFF : 0x00,
                                       clear_red,
                                       clear_grn,
                                       clear_blu,
                                       clear_rect_left, clear_rect_top, 
                                       clear_rect_width, clear_rect_height);
            break;
          case s2d_rgba:
            blitter_blit_apply_mask4x8(bitmap, stride, 
                                       c->red_mask_ ? 0xFF : 0x00, 
                                       c->green_mask_ ? 0xFF : 0x00,
                                       c->blue_mask_ ? 0xFF : 0x00,
                                       c->alpha_mask_ ? 0xFF : 0x00,
                                       clear_red,
                                       clear_grn,
                                       clear_blu,
                                       clear_alpha,
                                       clear_rect_left, clear_rect_top, 
                                       clear_rect_width, clear_rect_height);
            break;
          default: break;
        }
      }
      else {
        /* Not sure how we got a bitmap yet still got here */
        set_gl_err(GL_ES2_INVALID_FRAMEBUFFER_OPERATION);
        gl_es2_ctx_release(c);
        return;
      }
    }
  }
  if (mask & GL_ES2_DEPTH_BUFFER_BIT) {
    void *bitmap;
    size_t stride;
    gl_es2_framebuffer_attachment_raw_ptr(&c->framebuffer_->depth_attachment_, &bitmap, &stride);
    if (bitmap) {
      float clear_depth_f = c->clear_depth_;
      if (clear_depth_f < 0.f) clear_depth_f = 0.f;
      if (clear_depth_f > 1.f) clear_depth_f = 1.f;

      if (c->framebuffer_->depth_attachment_.kind_ == gl_es2_faot_renderbuffer) {
        struct gl_es2_renderbuffer *rb = c->framebuffer_->depth_attachment_.v_.rb_;
        switch (rb->format_) {
          case gl_es2_renderbuffer_format_depth16: {
            uint16_t clear_depth16;
            uint32_t cd = (uint32_t)floorf(clear_depth_f * 0x10000);
            clear_depth16 = ((uint16_t)cd) - (uint16_t)(cd >> 16);
            blitter_blit_apply_mask16(bitmap, stride, c->depth_mask_ ? 0xFFFF : 0x0000, clear_depth16,
                                      clear_rect_left, clear_rect_top, 
                                      clear_rect_width, clear_rect_height);
                                      
            break;
          }
          case gl_es2_renderbuffer_format_depth32: {
            uint32_t clear_depth32;
#if defined( AEX_SHOW_ORIGINAL_BUG)
            /* Pre-fix: used the 16-bit scale, leaving the upper depth word unset. */
            uint64_t cd = (uint64_t)floorf(clear_depth_f * 0x10000);
#else
            uint64_t cd = (uint64_t)floorf(clear_depth_f * 4294967296.0f);
#endif
            clear_depth32 = ((uint32_t)cd) - (uint32_t)(cd >> 32);

            blitter_blit_apply_mask32(bitmap, stride, c->depth_mask_ ? 0xFFFFFFFF : 0x00000000, clear_depth32,
                                      clear_rect_left, clear_rect_top, 
                                      clear_rect_width, clear_rect_height);
            break;
          }
          default: break;
        }
      }
      else if (c->framebuffer_->depth_attachment_.kind_ == gl_es2_faot_texture) {
        /* Not sure how we got a depth texture given we don't support it yet?
         * (Would expect framebuffer to be incomplete and not get here.) */
        set_gl_err(GL_ES2_INVALID_FRAMEBUFFER_OPERATION);
        gl_es2_ctx_release(c);
        return;
      }
      else {
        /* Not sure how we got a bitmap yet still got here */
        set_gl_err(GL_ES2_INVALID_FRAMEBUFFER_OPERATION);
        gl_es2_ctx_release(c);
        return;
      }
    }
  }

  if (mask & GL_ES2_STENCIL_BUFFER_BIT) {
    void *bitmap;
    size_t stride;
    gl_es2_framebuffer_attachment_raw_ptr(&c->framebuffer_->stencil_attachment_, &bitmap, &stride);
    if (bitmap) {
#if defined( AEX_SHOW_ORIGINAL_BUG)
      /* Pre-fix: consulted the depth attachment instead of the stencil one, so a
       * stencil-only framebuffer never got cleared. */
      if (c->framebuffer_->depth_attachment_.kind_ == gl_es2_faot_renderbuffer) {
#else
      if (c->framebuffer_->stencil_attachment_.kind_ == gl_es2_faot_renderbuffer) {
#endif
        struct gl_es2_renderbuffer *rb = c->framebuffer_->stencil_attachment_.v_.rb_;
        switch (rb->format_) {
          case gl_es2_renderbuffer_format_stencil8: {
            blitter_blit_apply_mask8(bitmap, stride, (uint8_t)c->stencil_writemask_, (uint8_t)c->clear_stencil_,
                                     clear_rect_left, clear_rect_top,
                                     clear_rect_width, clear_rect_height);

            break;
          }
          case gl_es2_renderbuffer_format_stencil16: {
            blitter_blit_apply_mask16(bitmap, stride, (uint16_t)c->stencil_writemask_, c->clear_stencil_,
                                      clear_rect_left, clear_rect_top,
                                      clear_rect_width, clear_rect_height);

            break;
          }
          default: break;
        }
      }
#if defined( AEX_SHOW_ORIGINAL_BUG)
      else if (c->framebuffer_->depth_attachment_.kind_ == gl_es2_faot_texture) {
#else
      else if (c->framebuffer_->stencil_attachment_.kind_ == gl_es2_faot_texture) {
#endif
        /* Not sure how we got a stencil texture given we don't support it yet?
         * (Would expect framebuffer to be incomplete and not get here.) */
        set_gl_err(GL_ES2_INVALID_FRAMEBUFFER_OPERATION);
        gl_es2_ctx_release(c);
        return;
      }
      else {
        /* Not sure how we got a bitmap yet still got here */
        set_gl_err(GL_ES2_INVALID_FRAMEBUFFER_OPERATION);
        gl_es2_ctx_release(c);
        return;
      }
    }
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(ClearColor)(gl_es2_float red, gl_es2_float green, gl_es2_float blue, gl_es2_float alpha) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_ClearColor(c, red, green, blue, alpha);
  if (red < 0.f) red = 0.f;
  if (red > 1.f) red = 1.f;
  if (green < 0.f) green = 0.f;
  if (green > 1.f) green = 1.f;
  if (blue < 0.f) blue = 0.f;
  if (blue > 1.f) blue = 1.f;
  if (alpha < 0.f) alpha = 0.f;
  if (alpha > 1.f) alpha = 1.f;
  c->clear_color_red_ = red;
  c->clear_color_grn_ = green;
  c->clear_color_blu_ = blue;
  c->clear_color_alpha_ = alpha;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(ClearDepthf)(gl_es2_float d) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_ClearDepthf(c, d);
  /* Clamping occurs inside glClear() */
  c->clear_depth_ = d;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(ClearStencil)(gl_es2_int s) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_ClearStencil(c, s);
  c->clear_stencil_ = (uint16_t)s;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(ColorMask)(gl_es2_boolean red, gl_es2_boolean green, gl_es2_boolean blue, gl_es2_boolean alpha) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_ColorMask(c, red, green, blue, alpha);
  c->red_mask_ = !!red;
  c->green_mask_ = !!green;
  c->blue_mask_ = !!blue;
  c->alpha_mask_ = !!alpha;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(CompileShader)(gl_es2_uint shader) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_CompileShader(c, shader);

  struct gl_es2_shader *shad = gl_es2_context_get_shader(c, shader);
  if (!shad) {
    set_bad_shader_error(c, shader);
    gl_es2_ctx_release(c);
    return;
  }

  shad->compilation_status_ = 0;

  int r;
  r = sl_shader_compile(&shad->shader_);
  switch (r) {
    case SL_ERR_INVALID_ARG:
    case SL_ERR_INTERNAL:
      dx_error(&shad->shader_.gl_info_log_.dx_, "An internal error occurred\n");
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_NO_MEM:
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_HAD_ERRORS:
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_OK:
      break;
  }

  shad->compilation_status_ = 1;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(CompressedTexImage2D)(gl_es2_enum target, gl_es2_int level, gl_es2_enum internalformat, gl_es2_sizei width, gl_es2_sizei height, gl_es2_int border, gl_es2_sizei imageSize, const void *data) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_CompressedTexImage2D(c, target, level, internalformat, width, height, border, imageSize, data);
  /* Don't support compressed textures */
  set_gl_err(GL_ES2_INVALID_ENUM);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(CompressedTexSubImage2D)(gl_es2_enum target, gl_es2_int level, gl_es2_int xoffset, gl_es2_int yoffset, gl_es2_sizei width, gl_es2_sizei height, gl_es2_enum format, gl_es2_sizei imageSize, const void *data) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_CompressedTexSubImage2D(c, target, level, xoffset, yoffset, width, height, format, imageSize, data);
  /* Don't support compressed textures */
  set_gl_err(GL_ES2_INVALID_ENUM);
  gl_es2_ctx_release(c);
}

/* A mipmap level's width or height is only usable for mipmap generation when
 * it is a power of two; 0 means the level has no image at all. Also the
 * power of two test of ES 2.0 v2.0.25 3.7.1 for image arrays above level zero. */
static int is_power_of_two_dimension(int dimension) {
  return (dimension > 0) && ((dimension & (dimension - 1)) == 0);
}

/* A GPU backend keeps a raw pointer to the framebuffer's colour bitmap and
 * copies its results back into that bitmap when it flushes. Re-specifying the
 * storage of a texture that is attached to a framebuffer frees that bitmap, so
 * flush first: a pending write-back must not land in memory that is about to be
 * freed. The texture's contents are discarded by the re-specification anyway
 * (GLES2 3.7.1), so the pixels copied back are thrown away with the old bitmap. */
static void gl_es2_flush_before_texture_respecify(struct gl_es2_context *c, struct gl_es2_texture *tex) {
  if (!tex || !tex->first_framebuffer_attached_to_) return;
  if (c->backend_ && c->backend_->flush_) {
    c->backend_->flush_(c->backend_);
  }
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(CopyTexImage2D)(gl_es2_enum target, gl_es2_int level, gl_es2_enum internalformat, gl_es2_int x, gl_es2_int y, gl_es2_sizei width, gl_es2_sizei height, gl_es2_int border) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_CopyTexImage2D(c, target, level, internalformat, x, y, width, height, border);
  struct gl_es2_texture *tex = NULL;
  struct sampler_2d *s2d = NULL;;
  if ((level < 0) || (level > GL_ES2_IMPL_MAX_TEXTURE_LEVEL)) {
    /* ES 2.0 v2.0.25 3.7.2: level is greater than log_2( maxtexturesize) */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (level > 0) {
    /* ES 2.0 v2.0.25 3.7.2: CopyTexImage2D defines a texture array in exactly
     * the manner of TexImage2D, and the constraints on width and height are
     * exactly those of the equivalent TexImage2D arguments, so the
     * non-power-of-two mipmap level rule of 3.7.1 applies here too. */
    if (!is_power_of_two_dimension(width) || !is_power_of_two_dimension(height)) {
      set_gl_err(GL_ES2_INVALID_VALUE);
      gl_es2_ctx_release(c);
      return;
    }
  }
  if (border) {
    /* border is not 0 */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (!get_active_tex_target(target, &tex, &s2d)) {
    gl_es2_ctx_release(c);
    return;
  }
  if ((tex->kind_ == gl_es2_texture_cube_map) && (width != height)) {
    /* target is one of the six cube map 2D image targets and the width and height parameters are not equal. */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  if (gl_es2_framebuffer_check_completeness(c->framebuffer_) != gl_es2_framebuffer_complete) {
    set_gl_err(GL_ES2_INVALID_FRAMEBUFFER_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  enum blitter_format src_format;

  if (c->framebuffer_->color_attachment0_.kind_ == gl_es2_faot_none) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  else if (c->framebuffer_->color_attachment0_.kind_ == gl_es2_faot_renderbuffer) {
    struct gl_es2_renderbuffer *rb = c->framebuffer_->color_attachment0_.v_.rb_;
    if (rb->format_ == gl_es2_renderbuffer_format_rgba32) {
      src_format = blit_format_rgba;
    }
    else {
      /* invalid renderbuffer framebuffer attachment */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  else if (c->framebuffer_->color_attachment0_.kind_ == gl_es2_faot_texture) {
    struct gl_es2_texture *tex = c->framebuffer_->color_attachment0_.v_.tex_;
    struct sampler_2d *src = NULL;
    if (tex->kind_ == gl_es2_texture_2d) {
      src = &tex->texture_2d_;
    }
    else if (tex->kind_ == gl_es2_texture_cube_map) {
      switch (c->framebuffer_->color_attachment0_.cube_map_face_) {
        case gl_es2_cube_map_positive_x: src = &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_x]; break;
        case gl_es2_cube_map_negative_x: src = &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_x]; break;
        case gl_es2_cube_map_positive_y: src = &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_y]; break;
        case gl_es2_cube_map_negative_y: src = &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_y]; break;
        case gl_es2_cube_map_positive_z: src = &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_z]; break;
        case gl_es2_cube_map_negative_z: src = &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_z]; break;
      }
    }
    if (!src) {
      /* invalid texture framebuffer attachment */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    int src_level = c->framebuffer_->color_attachment0_.level_;
    if ((unsigned) src_level >= (unsigned) src->num_maps_) {
      /* attachment level has no defined image */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    src_format = gl_es2_format_blit_for_components(src->mipmaps_[src_level].components_);
  }
  else {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  const struct gl_es2_format_row *format_row;
  format_row = gl_es2_format_for_internalformat(internalformat);
  if (!format_row) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  enum s2d_tex_components s2d_format = format_row->components_;
  enum s2d_tex_components s2d_read_format = format_row->read_components_;
  enum blitter_format dst_format = format_row->blit_format_;

  if ((width < 0) || (height < 0)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  if ((width > GL_ES2_IMPL_MAX_TEXTURE_SIZE) || (height > GL_ES2_IMPL_MAX_TEXTURE_SIZE)) {
    /* ES 2.0 v2.0.25 3.7.2: width or height is greater than maxtexturesize.
     * This is checked before anything is allocated or respecified. */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  gl_es2_flush_before_texture_respecify(c, tex);
  r = sampler_2d_set_storage(s2d, level, s2d_format, s2d_read_format, width, height);
  if (r == SL_ERR_NO_MEM) {
    set_gl_err(GL_ES2_OUT_OF_MEMORY);
    gl_es2_ctx_release(c);
    return;
  }
  else if (r == SL_ERR_INVALID_ARG) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  /* The array comes out of the framebuffer, so it has no <format> and <type> of
   * its own; they are recorded as 0, which matches any type (3.7.10). */
  sampler_2d_set_specified_format(s2d, level, (uint32_t) internalformat, 0);
  gl_es2_texture_update_completeness(tex);
  void *src_ptr;
  size_t src_stride;

  int fbwidth = 0, fbheight = 0;
  if (!gl_es2_framebuffer_get_dims(c->framebuffer_, &fbwidth, &fbheight)) {
    return;
  }

  int xoffset = 0, yoffset = 0;

  /* clamp rectangle to framebuffer dimensions before we go on */
  if (x < 0) {
    int dist = -x;
    if (width <= dist) return;
    x = 0;
    xoffset += dist;
    width -= dist;
  }
  if (y < 0) {
    int dist = -y;
    if (height <= dist) return;
    y = 0;
    yoffset += dist;
    height -= dist;
  }
  if ((x + width) > fbwidth) {
    int dist = (x + width) - fbwidth;
    if (width <= dist) return;
    width -= dist;
  }
  if ((y + height) > fbheight) {
    int dist = (y + height) - fbheight;
    if (height <= dist) return;
    height -= dist;
  }
  /* Now convert from bottom-left y upwards to top-left y downwards coordinate scheme */
  size_t fb_row_num = fbheight - (y + height);
  /* same for texture */
  size_t tex_row_num = s2d->mipmaps_[level].height_ - (yoffset + height);

  gl_es2_framebuffer_attachment_raw_ptr(&c->framebuffer_->color_attachment0_, &src_ptr, &src_stride);
  blitter_blit_format(s2d->mipmaps_[level].bitmap_, dst_format, src_ptr, src_format,
                      s2d->mipmaps_[level].num_bytes_per_bitmap_row_, xoffset, tex_row_num,
                      src_stride, x, fb_row_num, width, height);

  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(CopyTexSubImage2D)(gl_es2_enum target, gl_es2_int level, gl_es2_int xoffset, gl_es2_int yoffset, gl_es2_int x, gl_es2_int y, gl_es2_sizei width, gl_es2_sizei height) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_CopyTexSubImage2D(c, target, level, xoffset, yoffset, x, y, width, height);
  struct gl_es2_texture *tex = NULL;
  struct sampler_2d *s2d = NULL;;
  struct gl_es2_texture_unit *tu = &c->active_texture_units_[c->current_active_texture_unit_];
  if ((level < 0) || (level > GL_ES2_IMPL_MAX_TEXTURE_LEVEL)) {
    /* ES 2.0 v2.0.25 3.7.5: level is greater than log_2( maxtexturesize) */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  switch (target) {
    case GL_ES2_TEXTURE_2D:
      tex = tu->texture_2d_;
      if (tex->kind_ != gl_es2_texture_2d) break;
      s2d = &tex->texture_2d_;
      break;
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X:
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X:
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y:
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y:
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z:
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z:
      tex = tu->texture_cube_map_;
      if (tex->kind_ != gl_es2_texture_cube_map) break;
      /* No width == height test here. Unlike CopyTexImage2D, whose width and
       * height define a whole new cube face and must be equal (3.7.2),
       * CopyTexSubImage2D only respecifies a subregion of an existing array:
       * the sole constraints on its rectangle are x >= 0, y >= 0,
       * x + width <= wt and y + height <= ht (3.7.5). The squareness of the
       * face was enforced when it was created. */
      switch (target) {
        case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X: s2d = &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_x]; break;
        case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X: s2d = &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_x]; break;
        case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y: s2d = &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_y]; break;
        case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y: s2d = &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_y]; break;
        case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z: s2d = &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_z]; break;
        case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z: s2d = &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_z]; break;
      }
      break;
    default:
      /* target is invalid */
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  if (!s2d) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (level >= s2d->num_maps_) {
    /* texture array not yet created by glTexImage2D().. or CopyTexImage2D().. */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (gl_es2_framebuffer_check_completeness(c->framebuffer_) != gl_es2_framebuffer_complete) {
    set_gl_err(GL_ES2_INVALID_FRAMEBUFFER_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  enum blitter_format src_format;
  if (c->framebuffer_->color_attachment0_.kind_ == gl_es2_faot_none) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  else if (c->framebuffer_->color_attachment0_.kind_ == gl_es2_faot_renderbuffer) {
    struct gl_es2_renderbuffer *rb = c->framebuffer_->color_attachment0_.v_.rb_;
    if (rb->format_ == gl_es2_renderbuffer_format_rgba32) {
      src_format = blit_format_rgba;
    }
    else {
      /* invalid renderbuffer framebuffer attachment */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  else if (c->framebuffer_->color_attachment0_.kind_ == gl_es2_faot_texture) {
    struct gl_es2_texture *tex = c->framebuffer_->color_attachment0_.v_.tex_;
    struct sampler_2d *src = NULL;
    if (tex->kind_ == gl_es2_texture_2d) {
      src = &tex->texture_2d_;
    }
    else if (tex->kind_ == gl_es2_texture_cube_map) {
      switch (c->framebuffer_->color_attachment0_.cube_map_face_) {
        case gl_es2_cube_map_positive_x: src = &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_x]; break;
        case gl_es2_cube_map_negative_x: src = &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_x]; break;
        case gl_es2_cube_map_positive_y: src = &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_y]; break;
        case gl_es2_cube_map_negative_y: src = &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_y]; break;
        case gl_es2_cube_map_positive_z: src = &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_z]; break;
        case gl_es2_cube_map_negative_z: src = &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_z]; break;
      }
    }
    if (!src) {
      /* invalid texture framebuffer attachment */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    int src_level = c->framebuffer_->color_attachment0_.level_;
    if ((unsigned) src_level >= (unsigned) src->num_maps_) {
      /* attachment level has no defined image */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    src_format = gl_es2_format_blit_for_components(src->mipmaps_[src_level].components_);
  }
  else {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  enum blitter_format dst_format = gl_es2_format_blit_for_components(s2d->mipmaps_[level].components_);

  if ((xoffset < 0) || (yoffset < 0)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  if ((width < 0) || (height < 0)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  if (((xoffset + width) > s2d->mipmaps_[level].width_) ||
      ((yoffset + height) > s2d->mipmaps_[level].height_)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  void *src_ptr;
  size_t src_stride;

  int fbwidth = 0, fbheight = 0;
  if (!gl_es2_framebuffer_get_dims(c->framebuffer_, &fbwidth, &fbheight)) {
    return;
  }
  /* clamp rectangle to framebuffer dimensions before we go on */
  if (x < 0) {
    int dist = -x;
    if (width <= dist) return;
    x = 0;
    xoffset += dist;
    width -= dist;
  }
  if (y < 0) {
    int dist = -y;
    if (height <= dist) return;
    y = 0;
    yoffset += dist;
    height -= dist;
  }
  if ((x + width) > fbwidth) {
    int dist = (x + width) - fbwidth;
    if (width <= dist) return;
    width -= dist;
  }
  if ((y + height) > fbheight) {
    int dist = (y + height) - fbheight;
    if (height <= dist) return;
    height -= dist;
  }
  /* Now convert from bottom-left y upwards to top-left y downwards coordinate scheme */
  size_t fb_row_num = fbheight - (y + height);
  /* same for texture */
  size_t tex_row_num = s2d->mipmaps_[level].height_ - (yoffset + height);

  gl_es2_framebuffer_attachment_raw_ptr(&c->framebuffer_->color_attachment0_, &src_ptr, &src_stride);
  blitter_blit_format(s2d->mipmaps_[level].bitmap_, dst_format, src_ptr, src_format,
                      s2d->mipmaps_[level].num_bytes_per_bitmap_row_, xoffset, tex_row_num,
                      src_stride, x, fb_row_num, width, height);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC gl_es2_uint GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(CreateProgram)(void) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_uint prog_name = 0;
  /* See CreateShader: one pool for programs and shaders. */
  generic_name_gen(&c->program_shader_rra_, 1, &prog_name);
  if (!prog_name) {
    gl_es2_log_CreateProgram(c, 0);
    gl_es2_ctx_release(c);
    return 0;
  }

  struct gl_es2_program *prog = NULL;
  int r;
  r = not_find_or_insert(&c->program_not_, prog_name, sizeof(struct gl_es2_program), (struct named_object **)&prog);
  if (r == NOT_NOMEM) {
    set_gl_err(GL_ES2_OUT_OF_MEMORY);
    gl_es2_log_CreateProgram(c, 0);
    gl_es2_ctx_release(c);
    return 0;
  }
  else if (r == NOT_DUPLICATE) {
    /* Should never be returned as we just allocated the program anew */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_CreateProgram(c, 0);
    gl_es2_ctx_release(c);
    return 0;
  }
  /* else not_ok */
  gl_es2_program_init(prog);
  gl_es2_log_CreateProgram(c, prog_name);

  gl_es2_ctx_release(c);
  return prog_name;
}

GL_ES2_DECL_SPEC gl_es2_uint GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(CreateShader)(gl_es2_enum type) {
  struct gl_es2_context *c = gl_es2_ctx();

  if ((type != GL_ES2_VERTEX_SHADER) && (type != GL_ES2_FRAGMENT_SHADER) && (type != AEX_GL_DEBUG_SHADER)) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_log_CreateShader(c, type, 0);
    gl_es2_ctx_release(c);
    return 0;
  }
  gl_es2_uint shad_name = 0;
  /* Shaders and programs share one name pool, so a name never refers to two
   * objects at once (see gl_es2_context::program_shader_rra_). */
  generic_name_gen(&c->program_shader_rra_, 1, &shad_name);
  if (!shad_name) {
    gl_es2_log_CreateShader(c, type, 0);
    gl_es2_ctx_release(c);
    return 0;
  }

  struct gl_es2_shader *shad = NULL;
  int r;
  r = not_find_or_insert(&c->shader_not_, shad_name, sizeof(struct gl_es2_shader), (struct named_object **)&shad);
  if (r == NOT_NOMEM) {
    set_gl_err(GL_ES2_OUT_OF_MEMORY);
    gl_es2_log_CreateShader(c, type, 0);
    gl_es2_ctx_release(c);
    return 0;
  }
  else if (r == NOT_DUPLICATE) {
    /* Should never be returned as we just allocated the program anew */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_CreateShader(c, type, 0);
    gl_es2_ctx_release(c);
    return 0;
  }
  /* else not_ok */
  gl_es2_shader_init(shad);
  shad->type_ = type;

  switch (type) {
    case GL_ES2_VERTEX_SHADER:
      sl_shader_set_type(&shad->shader_, SLST_VERTEX_SHADER);
      break;
    case GL_ES2_FRAGMENT_SHADER:
      sl_shader_set_type(&shad->shader_, SLST_FRAGMENT_SHADER);
      break;
    case AEX_GL_DEBUG_SHADER:
      sl_shader_set_type(&shad->shader_, SLST_DEBUG_SHADER);
      break;
  }

  gl_es2_log_CreateShader(c, type, shad_name);
  gl_es2_ctx_release(c);
  return shad_name;
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(CullFace)(gl_es2_enum mode) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_CullFace(c, mode);
  switch (mode) {
    case GL_ES2_FRONT:
      c->cull_face_mode_ = gl_es2_cull_face_front;
      break;
    case GL_ES2_BACK:
      c->cull_face_mode_ = gl_es2_cull_face_back;
      break;
    case GL_ES2_FRONT_AND_BACK:
      c->cull_face_mode_ = gl_es2_cull_face_front_and_back;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DeleteBuffers)(gl_es2_sizei n, const gl_es2_uint *buffers) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DeleteBuffers(c, n, buffers);
  if (n < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (!n) {
    gl_es2_ctx_release(c);
    return;
  }

  size_t k;
  for (k = 0; k < n; ++k) {
    uintptr_t buf_name = buffers[k];
    if (buf_name) {
      int is_allocated = ref_range_get_ref_at(&c->buffer_rra_, buf_name);
      if (is_allocated) {
        struct gl_es2_buffer *buf = NULL;
        buf = (struct gl_es2_buffer *)not_find(&c->buffer_not_, buf_name);
        if (buf) {
          /* buffer was bound and created before; release & free it */
          if (buf == c->array_buffer_) {
            c->array_buffer_ = NULL;
          }
          if (buf == c->element_array_buffer_) {
            c->element_array_buffer_ = NULL;
          }
          not_remove(&c->buffer_not_, &buf->no_);
          gl_es2_buffer_cleanup(buf);
          free(buf);
        }
        else {
          /* buffer name was allocated, but never bound */
        }
        ref_range_mark_range_free(&c->buffer_rra_, buf_name, buf_name + 1);
      }
    }
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DeleteFramebuffers)(gl_es2_sizei n, const gl_es2_uint *framebuffers) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DeleteFramebuffers(c, n, framebuffers);
  if (n < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (!n) {
    gl_es2_ctx_release(c);
    return;
  }

  size_t k;
  for (k = 0; k < n; ++k) {
    uintptr_t fb_name = framebuffers[k];
    /* silently ignore 0's */
    if (fb_name) {
      int is_allocated = ref_range_get_ref_at(&c->framebuffer_rra_, fb_name);
      if (is_allocated) {
        struct gl_es2_framebuffer *fb = NULL;
        fb = (struct gl_es2_framebuffer *)not_find(&c->framebuffer_not_, fb_name);
        if (fb) {
          /* framebuffer was bound & created before; release and free it */
          if (fb == c->framebuffer_) {
            c->framebuffer_ = (struct gl_es2_framebuffer *)not_find(&c->framebuffer_not_, 0);
          }
          not_remove(&c->framebuffer_not_, &fb->no_);
          gl_es2_framebuffer_cleanup(fb);
          free(fb);
        }
        else {
          /* framebuffer was allocated (refcount is not 0), but never bound and so the 
           * framebuffer object itself was never created (despite being allocated). This
           * is valid, e.g. glGenFramebuffers without a corresponding glBindFramebuffer
           * will put us in this state. */
        }
        ref_range_mark_range_free(&c->framebuffer_rra_, fb_name, fb_name + 1);
      }
    }
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DeleteProgram)(gl_es2_uint program) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DeleteProgram(c, program);
  if (!program) {
    /* 0 is the reserved "no object" name; deleting it is silently ignored. */
    gl_es2_ctx_release(c);
    return;
  }
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    /* A name that glCreateProgram() never handed out - or that was already
     * deleted - was not generated by OpenGL: GL_INVALID_VALUE. A name that is
     * a shader names an object of the wrong type: GL_INVALID_OPERATION, and
     * the object is left untouched. (Verified against Mesa llvmpipe, which
     * reports this and keeps isShader()==GL_TRUE.) */
    set_bad_program_error(c, program);
    gl_es2_ctx_release(c);
    return;
  }
  if (c->current_program_ == prog) {
    prog->flagged_for_deletion_ = 1;
  }
  else {
    delete_program_shaders(prog);
    ref_range_mark_range_free(&c->program_shader_rra_, prog->no_.name_, prog->no_.name_ + 1);
    not_remove(&c->program_not_, &prog->no_);
    gl_es2_program_cleanup(prog);
    free(prog);
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DeleteRenderbuffers)(gl_es2_sizei n, const gl_es2_uint *renderbuffers) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DeleteRenderbuffers(c, n, renderbuffers);
  if (n < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (!n) {
    gl_es2_ctx_release(c);
    return;
  }

  size_t k;
  for (k = 0; k < n; ++k) {
    uintptr_t rb_name = renderbuffers[k];
    /* silently ignore 0's */
    if (rb_name) {
      int is_allocated = ref_range_get_ref_at(&c->renderbuffer_rra_, rb_name);
      if (is_allocated) {
        struct gl_es2_renderbuffer *rb = NULL;
        rb = (struct gl_es2_renderbuffer *)not_find(&c->renderbuffer_not_, rb_name);
        if (rb) {
          /* renderbuffer was bound & created before. Binding reverts to "no
           * renderbuffer" (name 0), which for renderbuffers is a NULL pointer,
           * matching BindRenderbuffer(0). The name is released now and the
           * object is freed unless a framebuffer other than the currently bound
           * one still refers to it (see gl_es2_renderbuffer_delete). Only free
           * the name ourselves when there was no object. */
          if (rb == c->renderbuffer_) {
            c->renderbuffer_ = NULL;
          }
          gl_es2_renderbuffer_delete(rb);
        }
        else {
          ref_range_mark_range_free(&c->renderbuffer_rra_, rb_name, rb_name + 1);
        }
      }
    }
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DeleteShader)(gl_es2_uint shader) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DeleteShader(c, shader);
  if (!shader) {
    /* 0 is the reserved "no object" name; deleting it is silently ignored. */
    gl_es2_ctx_release(c);
    return;
  }
  struct gl_es2_shader *shad = gl_es2_context_get_shader(c, shader);
  if (!shad) {
    /* Never generated, or already deleted: GL_INVALID_VALUE. A name that is a
     * program names an object of the wrong type: GL_INVALID_OPERATION, and the
     * program is left untouched. (Verified against Mesa llvmpipe: it reports
     * GL_INVALID_OPERATION here and keeps isProgram()==GL_TRUE.) */
    set_bad_shader_error(c, shader);
    gl_es2_ctx_release(c);
    return;
  }
  if (shad->first_program_attached_to_ || shad->num_programs_linked_) {
    shad->flagged_for_deletion_ = 1;
  }
  else {
    ref_range_mark_range_free(&c->program_shader_rra_, shad->no_.name_, shad->no_.name_ + 1);
    not_remove(&c->shader_not_, &shad->no_);
    gl_es2_shader_cleanup(shad);
    free(shad);
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DeleteTextures)(gl_es2_sizei n, const gl_es2_uint *textures) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DeleteTextures(c, n, textures);
  if (n < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (!n) {
    gl_es2_ctx_release(c);
    return;
  }

  size_t k;
  for (k = 0; k < n; ++k) {
    uintptr_t tex_name = textures[k];
    /* silently ignore 0's */
    if (tex_name) {
      int is_allocated = ref_range_get_ref_at(&c->texture_rra_, tex_name);
      if (is_allocated) {
        struct gl_es2_texture *tex = NULL;
        tex = (struct gl_es2_texture *)not_find(&c->texture_not_, tex_name);
        if (tex) {
          /* texture was bound & created before. A unit that had this texture
           * bound reverts to its own default (name 0) texture, which is a
           * per-unit field and not in texture_not_. The name is released now and
           * the object is freed unless a framebuffer other than the currently
           * bound one still refers to it (see gl_es2_texture_delete). Only free
           * the name ourselves when there was no object. */
          gl_es2_texture_delete(tex);
        }
        else {
          ref_range_mark_range_free(&c->texture_rra_, tex_name, tex_name + 1);
        }
      }
    }
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DepthFunc)(gl_es2_enum func) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DepthFunc(c, func);
  primitive_assembly_zbuf_func_t zbuf_func;
  switch (func) {
    case GL_ES2_NEVER:    zbuf_func = PAZF_NEVER; break;
    case GL_ES2_LESS:     zbuf_func = PAZF_LESS; break;
    case GL_ES2_EQUAL:    zbuf_func = PAZF_EQUAL; break;
    case GL_ES2_LEQUAL:   zbuf_func = PAZF_LEQUAL; break;
    case GL_ES2_GREATER:  zbuf_func = PAZF_GREATER; break;
    case GL_ES2_NOTEQUAL: zbuf_func = PAZF_NOTEQUAL; break;
    case GL_ES2_GEQUAL:   zbuf_func = PAZF_GEQUAL; break;
    case GL_ES2_ALWAYS:   zbuf_func = PAZF_ALWAYS; break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  c->zbuf_func_ = zbuf_func;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DepthMask)(gl_es2_boolean flag) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DepthMask(c, flag);
  c->depth_mask_ = !!flag;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DepthRangef)(gl_es2_float n, gl_es2_float f) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DepthRangef(c, n, f);
  if (n < 0.f) n = 0.f;
  if (n > 1.f) n = 1.f;
  if (f < 0.f) f = 0.f;
  if (f > 1.f) f = 1.f;
  c->near_plane_ = n;
  c->far_plane_ = f;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DetachShader)(gl_es2_uint program, gl_es2_uint shader) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DetachShader(c, program, shader);
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_ctx_release(c);
    return ;
  }
  struct gl_es2_shader *shad = gl_es2_context_get_shader(c, shader);
  if (!shad) {
    set_bad_shader_error(c, shader);
    gl_es2_ctx_release(c);
    return;
  }
  int found = 0;
  if (shad == prog->vertex_shader_.shader_) {
    detach_program_shader_with_cascaded_delete(&prog->vertex_shader_);
    found = 1;
  }
  if (shad == prog->fragment_shader_.shader_) {
    detach_program_shader_with_cascaded_delete(&prog->fragment_shader_);
    found = 1;
  }
  if (!found) set_gl_err(GL_ES2_INVALID_OPERATION); /* shader is not attached to program */
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Disable)(gl_es2_enum cap) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Disable(c, cap);
  switch (cap) {
    case GL_ES2_BLEND:
      c->is_blend_enabled_ = 0;
      break;
    case GL_ES2_CULL_FACE:
      c->is_culling_enabled_ = 0;
      break;
    case GL_ES2_DEPTH_TEST:
      c->is_depth_test_enabled_ = 0;
      break;
    case GL_ES2_DITHER:
      c->is_dither_enabled_ = 0;
      break;
    case GL_ES2_POLYGON_OFFSET_FILL:
      c->is_polygon_offset_fill_enabled_ = 0;
      break;
    case GL_ES2_SAMPLE_ALPHA_TO_COVERAGE:
      c->is_sample_alpha_to_coverage_enabled_ = 0;
      break;
    case GL_ES2_SAMPLE_COVERAGE:
      c->is_sample_coverage_enabled_ = 0;
      break;
    case GL_ES2_SCISSOR_TEST:
      c->is_scissor_test_enabled_ = 0;
      break;
    case GL_ES2_STENCIL_TEST:
      c->is_stencil_test_enabled_ = 0;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DisableVertexAttribArray)(gl_es2_uint index) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DisableVertexAttribArray(c, index);
  if (index > UINT_MAX) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  unsigned int i_index = (unsigned int)index;
  if (i_index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  c->attribs_.attribs_[i_index].enabled_ = 0;
  gl_es2_ctx_release(c);
}

static int gl_mode_to_pam(gl_es2_enum mode, primitive_assembly_mode_t *ppam) {
  primitive_assembly_mode_t pam;
  switch (mode) {
    case GL_ES2_POINTS:         pam = PAM_POINTS; break;
    case GL_ES2_LINE_STRIP:     pam = PAM_LINE_STRIP; break;
    case GL_ES2_LINE_LOOP:      pam = PAM_LINE_LOOP; break;
    case GL_ES2_LINES:          pam = PAM_LINES; break;
    case GL_ES2_TRIANGLE_STRIP: pam = PAM_TRIANGLE_STRIP; break;
    case GL_ES2_TRIANGLE_FAN:   pam = PAM_TRIANGLE_FAN; break;
    case GL_ES2_TRIANGLES:      pam = PAM_TRIANGLES; break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      return 0;
  }
  *ppam = pam;
  return 1;
}

/* The software rasterizer, driven from a normalized draw.
 *
 * This is the reference path: it unpacks struct aex_draw_params back into exactly
 * the primitive_assembly_draw_elements() call perform_draw() used to make directly,
 * so a NULL backend and a declining backend both produce byte-identical output to
 * the pre-seam code. */
static void aex_draw_params_call_software(struct aex_draw_params *p) {
  primitive_assembly_draw_elements(p->pa_, p->as_, p->vertex_shader_, p->ar_, p->cs_, p->ras_,
                                   p->fragbuf_, p->fragment_shader_,
                                   p->vp_x_, p->vp_y_, p->vp_width_, p->vp_height_,
                                   p->depth_range_near_, p->depth_range_far_,
                                   p->screen_width_, p->screen_height_,
                                   p->scissor_left_, p->scissor_bottom_counted_from_bottom_, p->scissor_width_, p->scissor_height_,
                                   p->max_z_,
                                   p->rgba_, p->rgba_stride_,
                                   p->zbuf_, p->zbuf_stride_, p->zbuf_step_,
                                   p->stencil_buf_, p->stencil_stride_, p->stencil_step_,
                                   p->permitted_orientations_,
                                   p->front_facing_orientation_,
                                   p->enable_stencil_test_,
                                   p->stencil_cw_mask_,
                                   p->stencil_cw_func_, p->stencil_cw_func_ref_, p->stencil_cw_func_mask_,
                                   p->stencil_cw_sfail_, p->stencil_cw_zfail_, p->stencil_cw_zpass_,
                                   p->stencil_ccw_mask_,
                                   p->stencil_ccw_func_, p->stencil_ccw_func_ref_, p->stencil_ccw_func_mask_,
                                   p->stencil_ccw_sfail_, p->stencil_ccw_zfail_, p->stencil_ccw_zpass_,
                                   p->enable_zbuf_test_, p->zbuf_func_, p->enable_zbuf_write_,
                                   p->enable_red_, p->enable_green_, p->enable_blue_, p->enable_alpha_,
                                   p->rgb_eq_, p->alpha_eq_,
                                   p->src_rgb_fn_, p->src_alpha_fn_,
                                   p->dst_rgb_fn_, p->dst_alpha_fn_,
                                   p->constant_red_, p->constant_grn_, p->constant_blu_, p->constant_alpha_,
                                   p->offset_factor_, p->offset_units_,
                                   p->mode_, p->num_elements_, p->index_type_, p->arrayed_starting_index_, p->indices_);
}

static void perform_draw(primitive_assembly_mode_t mode, 
                         size_t num_elements,
                         primitive_assembly_index_type_t index_type,
                         size_t arrayed_starting_index,
                         const void *indices) {
  struct gl_es2_context *c = gl_es2_ctx_dont_lock();
  /* The completeness check comes first: it is a genuine error, whereas a draw
   * with no current program is merely undefined, so an incomplete framebuffer
   * must still be reported when no program is bound (dEQP draws on an
   * incomplete framebuffer with glUseProgram(0)). */
  if (gl_es2_framebuffer_complete != gl_es2_framebuffer_check_completeness(c->framebuffer_)) {
    set_gl_err(GL_ES2_INVALID_FRAMEBUFFER_OPERATION);
    return;
  }
  if (!c->current_program_) {
    /* Current program is invalid, however, no error is generated for this case (as per spec.) */
    return;
  }

  /* A zero-element draw rasterizes nothing. Skipping it here stops a backend
   * from being asked to handle it (and declining), which would otherwise force
   * a full framebuffer flush and re-seed for no output. */
  if (num_elements == 0) {
    return;
  }

  int width, height;
  gl_es2_framebuffer_get_dims(c->framebuffer_, &width, &height);

  struct sl_program *prog = &c->current_program_->program_;

  int32_t scissor_left, scissor_bottom, scissor_width, scissor_height;

  scissor_left = 0; scissor_bottom = 0; scissor_width = width; scissor_height = height;
  if (c->is_scissor_test_enabled_) {
    scissor_left = c->scissor_left_;
    scissor_bottom = c->scissor_bottom_counted_from_bottom_;
    scissor_width = c->scissor_width_;
    scissor_height = c->scissor_height_;
  }

  /* Get these from viewport settings */
  int32_t vp_x, vp_y, vp_width, vp_height;
  vp_x = c->vp_x_; 
  vp_y = c->vp_y_; 
  vp_width = c->vp_width_; 
  vp_height = c->vp_height_;

  /* Default max_z is 32 bits to set it to some value, the actual max_z
   * is the depth buffer attachment's bit depth */
  uint32_t max_z = 0xFFFFFFFF;
  size_t zbuf_step = 0;
  if (c->framebuffer_->depth_attachment_.kind_ == gl_es2_faot_none) {
  }
  else if (c->framebuffer_->depth_attachment_.kind_ == gl_es2_faot_renderbuffer) {
    struct gl_es2_renderbuffer *rb = c->framebuffer_->depth_attachment_.v_.rb_;
    if (rb) {
      switch (rb->format_) {
        case gl_es2_renderbuffer_format_depth16:
          max_z = 0xFFFF;
          zbuf_step = 2;
          break;
        case gl_es2_renderbuffer_format_depth32:
          max_z = 0xFFFFFFFF;
          zbuf_step = 4;
          break;
        default: break;
      }
    }
  }
  else if (c->framebuffer_->depth_attachment_.kind_ == gl_es2_faot_texture) {
    /* No known texture formats for depth buffers as of yet */
  }

  /* The stencil plane is 8 or 16 bits wide depending on the attachment's
   * format; stencil_step is its element size in bytes. */
  size_t stencil_step = 0;
  if (c->framebuffer_->stencil_attachment_.kind_ == gl_es2_faot_renderbuffer) {
    struct gl_es2_renderbuffer *rb = c->framebuffer_->stencil_attachment_.v_.rb_;
    if (rb) {
      switch (rb->format_) {
        case gl_es2_renderbuffer_format_stencil8:
          stencil_step = 1;
          break;
        case gl_es2_renderbuffer_format_stencil16:
          stencil_step = 2;
          break;
        default: break;
      }
    }
  }

  void *rgba_buffer_ptr = NULL;
  size_t rgba_buffer_stride = 0;
  gl_es2_framebuffer_attachment_raw_ptr(&c->framebuffer_->color_attachment0_, &rgba_buffer_ptr, &rgba_buffer_stride);
  int is_red_enabled, is_green_enabled, is_blue_enabled, is_alpha_enabled;
  is_red_enabled = !!rgba_buffer_ptr && c->red_mask_;
  is_green_enabled = !!rgba_buffer_ptr && c->green_mask_;
  is_blue_enabled = !!rgba_buffer_ptr && c->blue_mask_;
  is_alpha_enabled = !!rgba_buffer_ptr && c->alpha_mask_;

  void *depth_buffer_ptr = NULL;
  size_t depth_buffer_stride = 0;
  gl_es2_framebuffer_attachment_raw_ptr(&c->framebuffer_->depth_attachment_, &depth_buffer_ptr, &depth_buffer_stride);
  int is_zbuf_enabled = (!!depth_buffer_ptr) && c->is_depth_test_enabled_;

  void  *stencil_buffer_ptr = NULL;
  size_t stencil_buffer_stride = 0;
  gl_es2_framebuffer_attachment_raw_ptr(&c->framebuffer_->stencil_attachment_, &stencil_buffer_ptr, &stencil_buffer_stride);
  int is_stencil_enabled = (!!stencil_buffer_ptr) && c->is_stencil_test_enabled_;

  struct stencil_settings {
    uint32_t mask;
    primitive_assembly_stencil_func_t func;
    uint32_t func_ref;
    uint32_t func_mask;
    primitive_assembly_stencil_op_t sfail;
    primitive_assembly_stencil_op_t zfail;
    primitive_assembly_stencil_op_t zpass;
  } stencil_cw, stencil_ccw;
  struct stencil_settings *ss_front, *ss_back;

  int permitted_orientations = RASTERIZER_BOTH;
  int front_facing_orientation = RASTERIZER_COUNTERCLOCKWISE;

  if (c->front_face_ == gl_es2_front_face_clockwise) {
    front_facing_orientation = RASTERIZER_CLOCKWISE;
    ss_front = &stencil_cw;
    ss_back = &stencil_ccw;
    if (c->is_culling_enabled_) {
      switch (c->cull_face_mode_) {
        case gl_es2_cull_face_front:
          permitted_orientations &= ~RASTERIZER_CLOCKWISE;
          break;
        case gl_es2_cull_face_back:
          permitted_orientations &= ~RASTERIZER_COUNTERCLOCKWISE;
          break;
        case gl_es2_cull_face_front_and_back:
          permitted_orientations = 0;
          break;
      }
    }
  }
  else /* (c->front_face_ == gl_es2_front_face_counterclockwise) */ {
    ss_front = &stencil_ccw;
    ss_back = &stencil_cw;
    if (c->is_culling_enabled_) {
      switch (c->cull_face_mode_) {
        case gl_es2_cull_face_front:
          permitted_orientations &= ~RASTERIZER_COUNTERCLOCKWISE;
          break;
        case gl_es2_cull_face_back:
          permitted_orientations &= ~RASTERIZER_CLOCKWISE;
          break;
        case gl_es2_cull_face_front_and_back:
          permitted_orientations = 0;
          break;
      }
    }
  }

  ss_front->mask = c->stencil_writemask_;
  ss_back->mask = c->stencil_back_writemask_;

  /* Every field of both settings structs is filled in here. Upstream carried an
   * XXX here ("fill out ss_front and ss_back when glStencilXXX functions have
   * been implemented"); those functions are implemented and the fields below
   * are the fill-out, so the marker was stale and is gone. */
  ss_front->func = c->stencil_func_;
  ss_front->func_mask = c->stencil_func_mask_;
  ss_front->func_ref = c->stencil_func_ref_;
  ss_front->sfail = c->stencil_sfail_;
  ss_front->zfail = c->stencil_zfail_;
  ss_front->zpass = c->stencil_zpass_;
  ss_back->func = c->stencil_back_func_;
  ss_back->func_mask = c->stencil_back_func_mask_;
  ss_back->func_ref = c->stencil_back_func_ref_;
  ss_back->sfail = c->stencil_back_sfail_;
  ss_back->zfail = c->stencil_back_zfail_;
  ss_back->zpass = c->stencil_back_zpass_;

  blend_eq_t rgb_eq = c->blend_rgb_eq_; 
  blend_eq_t alpha_eq = c->blend_alpha_eq_;
  blend_func_t src_rgb_fn = c->blend_src_rgb_fn_; 
  blend_func_t src_alpha_fn = c->blend_src_alpha_fn_;
  blend_func_t dst_rgb_fn = c->blend_dst_rgb_fn_; 
  blend_func_t dst_alpha_fn = c->blend_dst_alpha_fn_;
  if (!c->is_blend_enabled_) {
    /* Blending is disabled, revert to default settings, these are just a plain copy of the fragment */
    rgb_eq = BEQ_FUNC_ADD;
    alpha_eq = BEQ_FUNC_ADD;

    src_rgb_fn = BF_ONE;
    src_alpha_fn = BF_ONE;
    dst_rgb_fn = BF_ZERO;
    dst_alpha_fn = BF_ZERO;
  }

  size_t n;
  for (n = 0; n < GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS; ++n) {
    c->sampler_2D_uniform_loading_table_[n] = &c->active_texture_units_[n].texture_2d_->texture_2d_;
    c->sampler_Cube_uniform_loading_table_[n] = c->active_texture_units_[n].texture_cube_map_->texture_cube_maps_;
  }
  if (!prog->linked_vertex_shader_ || !prog->linked_fragment_shader_) {
    /* No successfully linked executable. */
    return;
  }

  /* Normalize the draw into one value. Everything above computed the fields from
   * the GL state; from here on the software rasterizer and any GPU backend read
   * the same struct, so the projection cannot drift between the two paths. */
  struct aex_draw_params dp;
  dp.pa_ = &prog->pa_;
  dp.as_ = &c->attribs_;
  dp.vertex_shader_ = prog->linked_vertex_shader_;
  dp.ar_ = &prog->ar_;
  dp.cs_ = &prog->cs_;
  dp.ras_ = &c->ras_;
  dp.fragbuf_ = &prog->fragbuf_;
  dp.fragment_shader_ = prog->linked_fragment_shader_;
  dp.uniforms_ = &prog->uniforms_;
  dp.sampler_2d_units_ = c->sampler_2D_uniform_loading_table_;
  dp.num_sampler_2d_units_ = GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS;
  dp.vp_x_ = vp_x;
  dp.vp_y_ = vp_y;
  dp.vp_width_ = vp_width;
  dp.vp_height_ = vp_height;
  dp.depth_range_near_ = c->near_plane_;
  dp.depth_range_far_ = c->far_plane_;
  dp.screen_width_ = (uint32_t)width;
  dp.screen_height_ = (uint32_t)height;
  dp.framebuffer_generation_ = c->framebuffer_->content_generation_;
  dp.scissor_left_ = scissor_left;
  dp.scissor_bottom_counted_from_bottom_ = scissor_bottom;
  dp.scissor_width_ = scissor_width;
  dp.scissor_height_ = scissor_height;
  dp.max_z_ = max_z;
  dp.rgba_ = rgba_buffer_ptr;
  dp.rgba_stride_ = rgba_buffer_stride;
  dp.zbuf_ = depth_buffer_ptr;
  dp.zbuf_stride_ = depth_buffer_stride;
  dp.zbuf_step_ = zbuf_step;
  dp.stencil_buf_ = stencil_buffer_ptr;
  dp.stencil_stride_ = stencil_buffer_stride;
  dp.stencil_step_ = stencil_step;
  dp.permitted_orientations_ = permitted_orientations;
  dp.front_facing_orientation_ = front_facing_orientation;
  dp.enable_stencil_test_ = is_stencil_enabled;
  dp.stencil_cw_mask_ = stencil_cw.mask;
  dp.stencil_cw_func_ = stencil_cw.func;
  dp.stencil_cw_func_ref_ = stencil_cw.func_ref;
  dp.stencil_cw_func_mask_ = stencil_cw.func_mask;
  dp.stencil_cw_sfail_ = stencil_cw.sfail;
  dp.stencil_cw_zfail_ = stencil_cw.zfail;
  dp.stencil_cw_zpass_ = stencil_cw.zpass;
  dp.stencil_ccw_mask_ = stencil_ccw.mask;
  dp.stencil_ccw_func_ = stencil_ccw.func;
  dp.stencil_ccw_func_ref_ = stencil_ccw.func_ref;
  dp.stencil_ccw_func_mask_ = stencil_ccw.func_mask;
  dp.stencil_ccw_sfail_ = stencil_ccw.sfail;
  dp.stencil_ccw_zfail_ = stencil_ccw.zfail;
  dp.stencil_ccw_zpass_ = stencil_ccw.zpass;
  dp.enable_zbuf_test_ = is_zbuf_enabled;
  dp.zbuf_func_ = c->zbuf_func_;
  dp.enable_zbuf_write_ = is_zbuf_enabled && c->depth_mask_;
  dp.enable_red_ = is_red_enabled;
  dp.enable_green_ = is_green_enabled;
  dp.enable_blue_ = is_blue_enabled;
  dp.enable_alpha_ = is_alpha_enabled;
  dp.rgb_eq_ = rgb_eq;
  dp.alpha_eq_ = alpha_eq;
  dp.src_rgb_fn_ = src_rgb_fn;
  dp.src_alpha_fn_ = src_alpha_fn;
  dp.dst_rgb_fn_ = dst_rgb_fn;
  dp.dst_alpha_fn_ = dst_alpha_fn;
  dp.constant_red_ = c->blend_color_red_;
  dp.constant_grn_ = c->blend_color_grn_;
  dp.constant_blu_ = c->blend_color_blu_;
  dp.constant_alpha_ = c->blend_color_alpha_;
  dp.offset_factor_ = c->is_polygon_offset_fill_enabled_ ? c->polygon_offset_factor_ : 0.f;
  dp.offset_units_ = c->is_polygon_offset_fill_enabled_ ? c->polygon_offset_units_ : 0.f;
  dp.mode_ = mode;
  dp.num_elements_ = num_elements;
  dp.index_type_ = index_type;
  dp.arrayed_starting_index_ = arrayed_starting_index;
  dp.indices_ = indices;

  /* gl_DepthRange is a built-in uniform with no glUniform* entry point; its
   * values come from glDepthRangef() state. Populate its slab before the seam
   * so both the software path and a backend see the current depth range. */
  sl_program_set_builtin_depth_range(prog, c->near_plane_, c->far_plane_);

  /* The seam. A GPU backend may handle the draw; if there is none, or it declines
   * (returns 0), the software rasterizer renders it from the same struct. Before
   * handing the draw to the software path we must make sure any deferred GPU
   * output has been copied back into the CPU buffers the software path reads. */
  if (!c->backend_ || !c->backend_->draw_(c->backend_, &dp)) {
    if (c->backend_ && c->backend_->flush_) {
      c->backend_->flush_(c->backend_);
    }
    sl_program_load_uniforms_for_execution(prog, GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS, c->sampler_2D_uniform_loading_table_, c->sampler_Cube_uniform_loading_table_);
    aex_draw_params_call_software(&dp);
    /* The software path wrote the CPU-side buffers directly, so any GPU target
     * cache is now stale; advance the generation to force a re-seed next draw. */
    c->framebuffer_->content_generation_++;
  }

  const char *aex_dump_dir = getenv("AEX_DRAW_DUMP");
  if (aex_dump_dir) {
    if (c->backend_ && c->backend_->flush_) {
      c->backend_->flush_(c->backend_);
    }
    char s[1024];
    snprintf(s, sizeof s, "%s/draw-%d.bmp", aex_dump_dir, c->debug_frame_op_);
    void *rgba_ptr = NULL;
    size_t rgba_stride;
    int bmp_width, bmp_height;
  
    if (gl_es2_framebuffer_get_dims(c->framebuffer_, &bmp_width, &bmp_height)) {
      gl_es2_framebuffer_attachment_raw_ptr(&c->framebuffer_->color_attachment0_, &rgba_ptr, &rgba_stride);
      FILE *fp = fopen(s, "wb");
      if (fp) {
        dd_write_rgba_bmp(fp, rgba_ptr, bmp_width, bmp_height, rgba_stride);
        fclose(fp);
      }
    }
    c->debug_frame_op_++;
  }
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DrawArrays)(gl_es2_enum mode, gl_es2_int first, gl_es2_sizei count) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DrawArrays(c, mode, first, count);
  if ((count < 0) || (first < 0)) {
    /* 2.8 leaves a negative first undefined but recommends this error; without
     * it the vertex array is indexed from before its start. */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  primitive_assembly_mode_t pam;
  if (!gl_mode_to_pam(mode, &pam)) {
    gl_es2_ctx_release(c);
    return;
  }

  perform_draw(pam, count, PAIT_UNSIGNED_INT, first, NULL);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(DrawElements)(gl_es2_enum mode, gl_es2_sizei count, gl_es2_enum type, const void *indices) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_DrawElements(c, mode, count, type, indices);
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  primitive_assembly_mode_t pam;
  if (!gl_mode_to_pam(mode, &pam)) {
    gl_es2_ctx_release(c);
    return;
  }

  primitive_assembly_index_type_t pait;

  switch (type) {
    case GL_ES2_UNSIGNED_BYTE:
      pait = PAIT_UNSIGNED_BYTE;
      break;
    case GL_ES2_UNSIGNED_SHORT:
      pait = PAIT_UNSIGNED_SHORT;
      break;
    case GL_ES2_UNSIGNED_INT: /* strictly speaking not in spec but we'll support it because it's useful */
      pait = PAIT_UNSIGNED_INT;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }

  if (c->element_array_buffer_) {
    /* indices is an offset into te GL_ELEMENT_ARRAY_BUFFER and not a pointer itself */
    uintptr_t indices_offset = (uintptr_t)indices;
    char *indices_ptr = ((char *)c->element_array_buffer_->buf_.data_) + indices_offset;
    perform_draw(pam, count, pait, 0, indices_ptr);

    gl_es2_ctx_release(c);
    return;
  }

  perform_draw(pam, count, pait, 0, indices);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Enable)(gl_es2_enum cap) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Enable(c, cap);
  switch (cap) {
    case GL_ES2_BLEND:
      c->is_blend_enabled_ = 1;
      break;
    case GL_ES2_CULL_FACE:
      c->is_culling_enabled_ = 1;
      break;
    case GL_ES2_DEPTH_TEST:
      c->is_depth_test_enabled_ = 1;
      break;
    case GL_ES2_DITHER:
      c->is_dither_enabled_ = 1;
      break;
    case GL_ES2_POLYGON_OFFSET_FILL:
      c->is_polygon_offset_fill_enabled_ = 1;
      break;
    case GL_ES2_SAMPLE_ALPHA_TO_COVERAGE:
      c->is_sample_alpha_to_coverage_enabled_ = 1;
      break;
    case GL_ES2_SAMPLE_COVERAGE:
      c->is_sample_coverage_enabled_ = 1;
      break;
    case GL_ES2_SCISSOR_TEST:
      c->is_scissor_test_enabled_ = 1;
      break;
    case GL_ES2_STENCIL_TEST:
      c->is_stencil_test_enabled_ = 1;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(EnableVertexAttribArray)(gl_es2_uint index) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_EnableVertexAttribArray(c, index);
  if (index > UINT_MAX) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  unsigned int i_index = (unsigned int)index;
  if (i_index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  c->attribs_.attribs_[i_index].enabled_ = 1;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Finish)(void) {
  /* A GPU backend defers work; glFinish must wait for it. The software path has
   * no sync_ hook and draws synchronously, so this is a no-op there. */
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Finish(c);
  if (c->backend_ && c->backend_->sync_) {
    c->backend_->sync_(c->backend_);
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Flush)(void) {
  /* Submit deferred work. sync_ is the only submit hook the backend exposes, so
   * glFlush uses it; it waits for completion, which is stronger than GLES2
   * requires but correct. */
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Flush(c);
  if (c->backend_ && c->backend_->sync_) {
    c->backend_->sync_(c->backend_);
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(FramebufferRenderbuffer)(gl_es2_enum target, gl_es2_enum attachment, gl_es2_enum renderbuffertarget, gl_es2_uint renderbuffer) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_FramebufferRenderbuffer(c, target, attachment, renderbuffertarget, renderbuffer);
  if (target != GL_ES2_FRAMEBUFFER) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  if ((renderbuffertarget != GL_ES2_RENDERBUFFER) && renderbuffer) {
    /* renderbuffertarget is not GL_RENDERBUFFER and renderbuffer is not 0 */
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  if (!c->framebuffer_) {
    /* In boot-up state, no framebuffer bound, not even default fb 0 */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (c->framebuffer_->no_.name_ == 0) {
    /* The default framebuffer is bound (in which case you're not allowed to set any attachments) */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  struct gl_es2_renderbuffer *rb = NULL;
  if (renderbuffer) {
    rb = (struct gl_es2_renderbuffer *)not_find(&c->renderbuffer_not_, renderbuffer);
    if (!rb) {
      /* renderbuffer is neither 0, nor the name of an existing renderbuffer object */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  /* Note: type is not checked here, but at glCheckFramebufferStatus() */
  switch (attachment) {
    case GL_ES2_COLOR_ATTACHMENT0:
      gl_es2_framebuffer_attachment_attach_renderbuffer(&c->framebuffer_->color_attachment0_, rb);
      break;
    case GL_ES2_DEPTH_ATTACHMENT:
      gl_es2_framebuffer_attachment_attach_renderbuffer(&c->framebuffer_->depth_attachment_, rb);
      break;
    case GL_ES2_STENCIL_ATTACHMENT:
      gl_es2_framebuffer_attachment_attach_renderbuffer(&c->framebuffer_->stencil_attachment_, rb);
      break;
    default:
      /* attachment is not an accepted attachment point */
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(FramebufferTexture2D)(gl_es2_enum target, gl_es2_enum attachment, gl_es2_enum textarget, gl_es2_uint texture, gl_es2_int level) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_FramebufferTexture2D(c, target, attachment, textarget, texture, level);
  /* The shim supports GL_OES_fbo_render_mipmap: an attachment remembers the
   * level it was made at, and drawing, clearing and copying address that level.
   * The level itself must be a mipmap level that could be specified for a
   * texture image - 0 through log2(GL_MAX_TEXTURE_SIZE) - and may be one that
   * has no image yet, in which case the attachment is simply incomplete (ES 2.0
   * v2.0.25 4.4.4 glFramebufferTexture2D, GL_OES_fbo_render_mipmap). */
  if ((level < 0) || (level > GL_ES2_IMPL_MAX_TEXTURE_LEVEL)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (target != GL_ES2_FRAMEBUFFER) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  if (!c->framebuffer_) {
    /* In boot-up state, no framebuffer bound, not even default fb 0 */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (c->framebuffer_->no_.name_ == 0) {
    /* The default framebuffer is bound; its attachments are fixed and cannot be
     * set. Without this check a texture would be attached in place of the
     * surface, leaving the default framebuffer without a color image. */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  if (!texture) {
    /* Detach operation */
    struct gl_es2_framebuffer_attachment *fa = NULL;
    if (attachment == GL_ES2_COLOR_ATTACHMENT0) {
      fa = &c->framebuffer_->color_attachment0_;
    }
    else if (attachment == GL_ES2_DEPTH_ATTACHMENT) {
      fa = &c->framebuffer_->depth_attachment_;
    }
    else if (attachment == GL_ES2_STENCIL_ATTACHMENT) {
      fa = &c->framebuffer_->stencil_attachment_;
    }
    else {
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
    }
    gl_es2_framebuffer_attachment_detach(fa);
    gl_es2_ctx_release(c);
    return;
  }

  struct gl_es2_texture *tex = NULL;
  uintptr_t tex_name = (uintptr_t)texture;
  tex = (struct gl_es2_texture *)not_find(&c->texture_not_, tex_name);
  if (!tex) {
    /* texture is not the name of an existing texture object */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  struct sampler_2d *s2d = NULL;
  if (!get_tex_target(textarget, tex, &s2d)) {
    gl_es2_ctx_release(c);
    return;
  }
  struct gl_es2_framebuffer_attachment *fa = NULL;
  if (attachment == GL_ES2_COLOR_ATTACHMENT0) {
    fa = &c->framebuffer_->color_attachment0_;
  }
  else if (attachment == GL_ES2_DEPTH_ATTACHMENT) {
    fa = &c->framebuffer_->depth_attachment_;
  }
  else if (attachment == GL_ES2_STENCIL_ATTACHMENT) {
    fa = &c->framebuffer_->stencil_attachment_;
  }
  else {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  gl_es2_framebuffer_attachment_attach_texture(fa, tex);
  fa->cube_map_face_ = tex_target_gl_to_cubemap_face(textarget);
  fa->level_ = level;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(FrontFace)(gl_es2_enum mode) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_FrontFace(c, mode);
  switch (mode) {
    case GL_ES2_CW:
      c->front_face_ = gl_es2_front_face_clockwise;
      break;
    case GL_ES2_CCW:
      c->front_face_ = gl_es2_front_face_counterclockwise;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GenBuffers)(gl_es2_sizei n, gl_es2_uint *buffers) {
  struct gl_es2_context *c = gl_es2_ctx();
  generic_name_gen(&c->buffer_rra_, n, buffers);
  gl_es2_log_GenBuffers(c, n, buffers);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GenerateMipmap)(gl_es2_enum target) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_GenerateMipmap(c, target);

  gl_es2_enum t2d_targets[] = { GL_ES2_TEXTURE_2D };
  gl_es2_enum cube_targets[] = { GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X, GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X,
                                 GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y, GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y,
                                 GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z, GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z };

  gl_es2_enum *targets = NULL;
  size_t num_targets = 0;
  if (target == GL_ES2_TEXTURE_2D) {
    targets = t2d_targets;
    num_targets = sizeof(t2d_targets)/sizeof(*t2d_targets);
  }
  else if (target == GL_ES2_TEXTURE_CUBE_MAP) {
    targets = cube_targets;
    num_targets = sizeof(cube_targets)/sizeof(*cube_targets);
  }
  else {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }

  size_t n;
  /* 3.7.11 Mipmap Generation refuses a texture whose level 0 array is not a
   * power of two, because building that mip chain needs GL_OES_texture_npot,
   * which the fixed capability table does not advertise. A cube map texture
   * must also be cube complete (3.7.10), i.e. have all six faces defined at
   * level 0 with identical, positive and square dimensions. Every face is
   * checked before the first one is generated, so a bad cube map does not end
   * up with half of a new mip chain. */
  int base_width = 0;
  int base_height = 0;
  for (n = 0; n < num_targets; ++n) {
    struct gl_es2_texture *tex = NULL;
    struct sampler_2d *s2d = NULL;
    int width = 0;
    int height = 0;

    if (!get_active_tex_target(targets[n], &tex, &s2d)) {
      gl_es2_ctx_release(c);
      return;
    }
    if (s2d->num_maps_) {
      width = s2d->mipmaps_[0].width_;
      height = s2d->mipmaps_[0].height_;
    }
    if (!is_power_of_two_dimension(width) ||
        !is_power_of_two_dimension(height)) {
      /* no level 0 image, or a non-power-of-two one */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    if ((target == GL_ES2_TEXTURE_CUBE_MAP) && (width != height)) {
      /* a cube map face that is not square is not cube complete */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    if (n == 0) {
      base_width = width;
      base_height = height;
    }
    else if ((width != base_width) || (height != base_height)) {
      /* the six cube map faces are not all of one size */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }

  for (n = 0; n < num_targets; ++n) {
    struct gl_es2_texture *tex = NULL;
    struct sampler_2d *s2d = NULL;

    if (!get_active_tex_target(targets[n], &tex, &s2d)) {
      gl_es2_ctx_release(c);
      return;
    }
    switch (sampler_2d_generate_mipmaps(s2d)) {
      case SL_ERR_INVALID_ARG:
        /* no level 0 */
        set_gl_err(GL_ES2_INVALID_OPERATION);
        gl_es2_ctx_release(c);
        return;
      case SL_ERR_OVERFLOW:
      case SL_ERR_NO_MEM:
        set_gl_err(GL_ES2_OUT_OF_MEMORY);
        gl_es2_ctx_release(c);
        return;
      case SL_ERR_OK:
        break;
      default:
        set_gl_err(GL_ES2_INVALID_OPERATION);
        gl_es2_ctx_release(c);
        return;
    }
    s2d->content_revision_++;
    /* Generating one face's mipmaps can make the cube map complete or reveal
     * that it is not, and that is a verdict about all six faces. */
    gl_es2_texture_update_completeness(tex);
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GenFramebuffers)(gl_es2_sizei n, gl_es2_uint *framebuffers) {
  struct gl_es2_context *c = gl_es2_ctx();
  generic_name_gen(&c->framebuffer_rra_, n, framebuffers);
  gl_es2_log_GenFramebuffers(c, n, framebuffers);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GenRenderbuffers)(gl_es2_sizei n, gl_es2_uint *renderbuffers) {
  struct gl_es2_context *c = gl_es2_ctx();
  generic_name_gen(&c->renderbuffer_rra_, n, renderbuffers);
  gl_es2_log_GenRenderbuffers(c, n, renderbuffers);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GenTextures)(gl_es2_sizei n, gl_es2_uint *textures) {
  struct gl_es2_context *c = gl_es2_ctx();
  generic_name_gen(&c->texture_rra_, n, textures);
  gl_es2_log_GenTextures(c, n, textures);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetActiveAttrib)(gl_es2_uint program, gl_es2_uint index, gl_es2_sizei bufsize, gl_es2_sizei *length, gl_es2_int *size, gl_es2_enum *type, gl_es2_char *name) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_log_GetActiveAttrib(c, program, index, bufsize, length, size, type, name);
    gl_es2_ctx_release(c);
    return;
  }
  if (bufsize < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_log_GetActiveAttrib(c, program, index, bufsize, length, size, type, name);
    gl_es2_ctx_release(c);
    return;
  }
  struct attrib_binding *ab = abt_active_at(&prog->program_.abt_, (size_t)index);
  if (!ab) {
    /* An index past the last active attribute. Bound-but-absent names are not
     * active attributes, so they do not count here. */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_log_GetActiveAttrib(c, program, index, bufsize, length, size, type, name);
    gl_es2_ctx_release(c);
    return;
  }

  {
    struct sl_type *t = sl_type_unqualified(ab->var_->type_);
    uint64_t num_elements_in_array = 1;
    if (t->kind_ == sltk_array) {
      /* We'll tolerate arrays even though they're not supported in ES 2.0 */
      num_elements_in_array = t->array_size_;
      if (num_elements_in_array > INT_MAX) {
        set_gl_err(GL_ES2_INVALID_OPERATION);
        gl_es2_log_GetActiveAttrib(c, program, index, bufsize, length, size, type, name);
        gl_es2_ctx_release(c);
        return;
      }
      t = sl_type_unqualified(t->derived_type_);
    }
    switch (t->kind_) {
      case sltk_float:
        if (type) *type = GL_ES2_FLOAT;
        break;
      case sltk_vec2:
        if (type) *type = GL_ES2_FLOAT_VEC2;
        break;
      case sltk_vec3:
        if (type) *type = GL_ES2_FLOAT_VEC3;
        break;
      case sltk_vec4:
        if (type) *type = GL_ES2_FLOAT_VEC4;
        break;
      case sltk_mat2:
        if (type) *type = GL_ES2_FLOAT_MAT2;
        break;
      case sltk_mat3:
        if (type) *type = GL_ES2_FLOAT_MAT3;
        break;
      case sltk_mat4:
        if (type) *type = GL_ES2_FLOAT_MAT4;
        break;
      default:
        set_gl_err(GL_ES2_INVALID_OPERATION);
        gl_es2_log_GetActiveAttrib(c, program, index, bufsize, length, size, type, name);
        gl_es2_ctx_release(c);
        return;
    }
    if (size) *size = (gl_es2_int)num_elements_in_array;
  }
  size_t len = strlen(ab->name_);
  /* GL reports the number of characters actually written, which the buffer
   * size clamps. A bufsize of 0 or 1 therefore reports 0 (the name is only
   * ever truncated to bufsize-1 characters plus a null terminator). */
  size_t written = 0;
  if (bufsize > 0) {
    written = (len < (size_t)(bufsize - 1)) ? len : (size_t)(bufsize - 1);
  }
  if (length) *length = (gl_es2_sizei)written;
  if (name) {
    if (bufsize > len) {
      strcpy(name, ab->name_);
    }
    else if (bufsize > 0) {
      memcpy(name, ab->name_, bufsize - 1);
      name[bufsize - 1] = '\0';
    }
  }
  gl_es2_log_GetActiveAttrib(c, program, index, bufsize, length, size, type, name);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetActiveUniform)(gl_es2_uint program, gl_es2_uint index, gl_es2_sizei bufsize, gl_es2_sizei *length, gl_es2_int *size, gl_es2_enum *type, gl_es2_char *name) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_log_GetActiveUniform(c, program, index, bufsize, length, size, type, name);
    gl_es2_ctx_release(c);
    return;
  }
  if (bufsize < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_log_GetActiveUniform(c, program, index, bufsize, length, size, type, name);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *slab_mem = NULL;
  sl_reg_alloc_kind_t location_type;
  size_t name_length = 0;
  size_t final_array_size = 0;
  size_t entry_in_final_array = 0;
  /* First call to check name length, then, if name is requested, call again to get name */
  r = sl_uniform_get_active_info(&prog->program_.uniforms_, (size_t)index, &slab_mem, &location_type, &name_length, NULL, &final_array_size, &entry_in_final_array);
  switch (r) {
    case SL_ERR_INVALID_ARG:
      set_gl_err(GL_ES2_INVALID_VALUE);
      gl_es2_log_GetActiveUniform(c, program, index, bufsize, length, size, type, name);
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_OVERFLOW:
    case SL_ERR_NO_MEM:
    case SL_ERR_INTERNAL:
    default:
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_log_GetActiveUniform(c, program, index, bufsize, length, size, type, name);
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_OK:
      break;
  }
  if (bufsize && name) {
    if (bufsize > (name_length + 1)) {
      /* Size is big enough */
      sl_uniform_get_active_info(&prog->program_.uniforms_, (size_t)index, NULL, NULL, NULL, name, NULL, NULL);
    }
    else {
      /* Name is to be truncated, allocate full buffer & then copy truncated version */
      char *fullnamebuf = (char *)malloc(name_length + 1);
      if (!fullnamebuf) {
        set_gl_err(GL_ES2_OUT_OF_MEMORY);
        gl_es2_log_GetActiveUniform(c, program, index, bufsize, length, size, type, name);
        gl_es2_ctx_release(c);
        return;
      }
      fullnamebuf[0] = '\0';
      sl_uniform_get_active_info(&prog->program_.uniforms_, (size_t)index, NULL, NULL, NULL, fullnamebuf, NULL, NULL);
      fullnamebuf[name_length] = '\0';
      memcpy(name, fullnamebuf, bufsize - 1);
      name[bufsize - 1] = '\0';
      free(fullnamebuf);
    }
  }
  /* GL reports the number of characters actually written, which the buffer
   * size clamps. A bufsize of 0 or 1 therefore reports 0. */
  size_t written = 0;
  if (bufsize > 0) {
    written = (name_length < (size_t)(bufsize - 1)) ? name_length : (size_t)(bufsize - 1);
  }
  if (length) *length = (gl_es2_sizei)written;
  if (size) {
    if (!entry_in_final_array) {
      /* Leads an array, therefore gets the size */
      *size = (gl_es2_int)final_array_size;
    }
    else {
      *size = 1;
    }
  }
  if (type) {
    switch (location_type) {
      case slrak_float:       *type = GL_ES2_FLOAT; break;
      case slrak_int:         *type = GL_ES2_INT; break;
      case slrak_bool:        *type = GL_ES2_BOOL; break;
      case slrak_vec2:        *type = GL_ES2_FLOAT_VEC2; break;
      case slrak_vec3:        *type = GL_ES2_FLOAT_VEC3; break;
      case slrak_vec4:        *type = GL_ES2_FLOAT_VEC4; break;
      case slrak_bvec2:       *type = GL_ES2_BOOL_VEC2; break;
      case slrak_bvec3:       *type = GL_ES2_BOOL_VEC3; break;
      case slrak_bvec4:       *type = GL_ES2_BOOL_VEC4; break;
      case slrak_ivec2:       *type = GL_ES2_INT_VEC2; break;
      case slrak_ivec3:       *type = GL_ES2_INT_VEC3; break;
      case slrak_ivec4:       *type = GL_ES2_INT_VEC4; break;
      case slrak_mat2:        *type = GL_ES2_FLOAT_MAT2; break;
      case slrak_mat3:        *type = GL_ES2_FLOAT_MAT3; break;
      case slrak_mat4:        *type = GL_ES2_FLOAT_MAT4; break;
      case slrak_sampler2D:   *type = GL_ES2_SAMPLER_2D; break;
      case slrak_samplerCube: *type = GL_ES2_SAMPLER_CUBE; break;
      default:
        set_gl_err(GL_ES2_INVALID_OPERATION);
        gl_es2_log_GetActiveUniform(c, program, index, bufsize, length, size, type, name);
        gl_es2_ctx_release(c);
        return;
    }
  }
  gl_es2_log_GetActiveUniform(c, program, index, bufsize, length, size, type, name);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetAttachedShaders)(gl_es2_uint program, gl_es2_sizei maxCount, gl_es2_sizei *count, gl_es2_uint *shaders) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_log_GetAttachedShaders(c, program, maxCount, count, shaders);
    gl_es2_ctx_release(c);
    return;
  }
  if (maxCount < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_log_GetAttachedShaders(c, program, maxCount, count, shaders);
    gl_es2_ctx_release(c);
    return;
  }
  int num_shaders = 0;
  if (!shaders) maxCount = 0;
  if (prog->vertex_shader_.shader_) {
    if (num_shaders < maxCount) shaders[num_shaders] = (gl_es2_uint)prog->vertex_shader_.shader_->no_.name_;
    num_shaders++;
  }
  if (prog->fragment_shader_.shader_) {
    if (num_shaders < maxCount) shaders[num_shaders] = (gl_es2_uint)prog->fragment_shader_.shader_->no_.name_;
    num_shaders++;
  }
  /* count is the number of names actually written, not the number attached. */
  if (count) *count = (gl_es2_sizei)(num_shaders < maxCount ? num_shaders : maxCount);
  gl_es2_log_GetAttachedShaders(c, program, maxCount, count, shaders);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC gl_es2_int GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetAttribLocation)(gl_es2_uint program, const gl_es2_char *name) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_log_GetAttribLocation(c, program, name, -1);
    gl_es2_ctx_release(c);
    return -1;
  }

  if (!prog->program_.gl_last_link_status_) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_GetAttribLocation(c, program, name, -1);
    gl_es2_ctx_release(c);
    return -1;
  }

  if (!c->allow_internals_ && !strncmp(name, "gl_", 3)) {
    /* Not a name we are allowed to find */
    gl_es2_log_GetAttribLocation(c, program, name, -1);
    gl_es2_ctx_release(c);
    return -1;
  }

  struct attrib_binding *ab = abt_find(&prog->program_.abt_, name, strlen(name));

  if (!ab || !ab->var_) {
    /* Not a name we could find, or a name that was bound but does not name an
     * active attribute of this program: both report -1 (OpenGL ES 2.0 2.10.4). */
    gl_es2_log_GetAttribLocation(c, program, name, -1);
    gl_es2_ctx_release(c);
    return -1;
  }

  gl_es2_int ac_idx = (gl_es2_int)ab->active_index_;
  gl_es2_log_GetAttribLocation(c, program, name, ac_idx);
  gl_es2_ctx_release(c);

  return ac_idx;
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetBooleanv)(gl_es2_enum pname, gl_es2_boolean *data) {
  struct gl_es2_context *c = gl_es2_ctx();
  const struct gl_es2_cap_row *cap = gl_es2_caps_for_pname(pname);
  if (cap) {
    /* A fixed capability: report "is this value nonzero" for each value. */
    unsigned int n;
    for (n = 0; n < cap->count_; ++n) {
      data[n] = cap->values_[n] ? GL_ES2_TRUE : GL_ES2_FALSE;
    }
  }
  else switch (pname) {
    case GL_ES2_ACTIVE_TEXTURE:
      *data = (GL_ES2_TEXTURE0 + c->current_active_texture_unit_) ? GL_ES2_TRUE : GL_ES2_FALSE;
      break;
    case GL_ES2_DEPTH_RANGE:
      data[0] = (c->near_plane_ == 0.f) ? GL_ES2_FALSE : GL_ES2_TRUE;
      data[1] = (c->far_plane_ == 0.f) ? GL_ES2_FALSE : GL_ES2_TRUE;
      break;
    case GL_ES2_FRONT_FACE:
      switch (c->front_face_) {
        case gl_es2_front_face_clockwise:        data[0] = (gl_es2_boolean)(GL_ES2_CW ? GL_ES2_TRUE : GL_ES2_FALSE); break;
        case gl_es2_front_face_counterclockwise: data[0] = (gl_es2_boolean)(GL_ES2_CCW ? GL_ES2_TRUE : GL_ES2_FALSE); break;
      }
      break;
    case GL_ES2_CULL_FACE_MODE:
      switch (c->cull_face_mode_) {
        case gl_es2_cull_face_front:          data[0] = (gl_es2_boolean)(GL_ES2_FRONT ? GL_ES2_TRUE: GL_ES2_FALSE); break;
        case gl_es2_cull_face_back:           data[0] = (gl_es2_boolean)(GL_ES2_BACK ? GL_ES2_TRUE: GL_ES2_FALSE); break;
        case gl_es2_cull_face_front_and_back: data[0] = (gl_es2_boolean)(GL_ES2_FRONT_AND_BACK ? GL_ES2_TRUE: GL_ES2_FALSE); break;
      }
      break;

    case GL_ES2_VIEWPORT:
      data[0] = (gl_es2_boolean)(c->vp_x_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[1] = (gl_es2_boolean)(c->vp_y_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[2] = (gl_es2_boolean)(c->vp_width_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[3] = (gl_es2_boolean)(c->vp_height_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_DEPTH_FUNC:
      data[0] = (gl_es2_boolean)(zbuf_func_to_gl(c->zbuf_func_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_DEPTH_WRITEMASK:
      data[0] = (gl_es2_boolean)(c->depth_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_DEPTH_CLEAR_VALUE:
      data[0] = (gl_es2_boolean)(c->clear_depth_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_COLOR_WRITEMASK:
      data[0] = (gl_es2_boolean)(c->red_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[1] = (gl_es2_boolean)(c->green_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[2] = (gl_es2_boolean)(c->blue_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[3] = (gl_es2_boolean)(c->alpha_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_COLOR_CLEAR_VALUE:
      data[0] = (gl_es2_boolean)(c->clear_color_red_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[1] = (gl_es2_boolean)(c->clear_color_grn_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[2] = (gl_es2_boolean)(c->clear_color_blu_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[3] = (gl_es2_boolean)(c->clear_color_alpha_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_SCISSOR_BOX:
      data[0] = (gl_es2_boolean)(c->scissor_left_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[1] = (gl_es2_boolean)(c->scissor_bottom_counted_from_bottom_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[2] = (gl_es2_boolean)(c->scissor_width_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[3] = (gl_es2_boolean)(c->scissor_height_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_CLEAR_VALUE:
      data[0] = (gl_es2_boolean)(c->clear_stencil_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_WRITEMASK:
      data[0] = (gl_es2_boolean)(c->stencil_writemask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_BACK_WRITEMASK:
      data[0] = (gl_es2_boolean)(c->stencil_back_writemask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_GENERATE_MIPMAP_HINT:
      data[0] = (gl_es2_boolean)(c->generate_mipmap_hint_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_BLEND:
      data[0] = (gl_es2_boolean)(c->is_blend_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_CULL_FACE:
      data[0] = (gl_es2_boolean)(c->is_culling_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_DEPTH_TEST:
      data[0] = (gl_es2_boolean)(c->is_depth_test_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_DITHER:
      data[0] = (gl_es2_boolean)(c->is_dither_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_POLYGON_OFFSET_FILL:
      data[0] = (gl_es2_boolean)(c->is_polygon_offset_fill_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_SAMPLE_COVERAGE:
      data[0] = (gl_es2_boolean)(c->is_sample_coverage_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_SCISSOR_TEST:
      data[0] = (gl_es2_boolean)(c->is_scissor_test_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_TEST:
      data[0] = (gl_es2_boolean)(c->is_stencil_test_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_BLEND_EQUATION_RGB:
      data[0] = (gl_es2_boolean)(blend_eq_to_gl(c->blend_rgb_eq_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_BLEND_EQUATION_ALPHA:
      data[0] = (gl_es2_boolean)(blend_eq_to_gl(c->blend_alpha_eq_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_BLEND_SRC_RGB:
      data[0] = (gl_es2_boolean)(blend_func_to_gl(c->blend_src_rgb_fn_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_BLEND_SRC_ALPHA:
      data[0] = (gl_es2_boolean)(blend_func_to_gl(c->blend_src_alpha_fn_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_BLEND_DST_RGB:
      data[0] = (gl_es2_boolean)(blend_func_to_gl(c->blend_dst_rgb_fn_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_BLEND_DST_ALPHA:
      data[0] = (gl_es2_boolean)(blend_func_to_gl(c->blend_dst_alpha_fn_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
#if ! defined( AEX_SHOW_ORIGINAL_BUG)
    case GL_ES2_TEXTURE_BINDING_2D:
      data[0] = (gl_es2_boolean)(c->active_texture_units_[c->current_active_texture_unit_].texture_2d_ &&
                                 c->active_texture_units_[c->current_active_texture_unit_].texture_2d_->no_.name_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_TEXTURE_BINDING_CUBE_MAP:
      data[0] = (gl_es2_boolean)(c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_ &&
                                 c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_->no_.name_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_ARRAY_BUFFER_BINDING:
      data[0] = (gl_es2_boolean)((c->array_buffer_ && c->array_buffer_->no_.name_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_ELEMENT_ARRAY_BUFFER_BINDING:
      data[0] = (gl_es2_boolean)((c->element_array_buffer_ && c->element_array_buffer_->no_.name_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_FRAMEBUFFER_BINDING:
      data[0] = (gl_es2_boolean)((c->framebuffer_ && c->framebuffer_->no_.name_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_RENDERBUFFER_BINDING:
      data[0] = (gl_es2_boolean)((c->renderbuffer_ && c->renderbuffer_->no_.name_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
#endif
    case GL_ES2_STENCIL_FUNC:
      data[0] = (gl_es2_boolean)(stencil_func_pasf_to_gl(c->stencil_func_) ? GL_ES2_TRUE : GL_ES2_FALSE); break;
      break;
    case GL_ES2_STENCIL_VALUE_MASK:
      data[0] = (gl_es2_boolean)(c->stencil_func_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE); break;
      break;
    case GL_ES2_STENCIL_REF:
      data[0] = (gl_es2_boolean)(c->stencil_func_ref_ ? GL_ES2_TRUE : GL_ES2_FALSE); break;
      break;
    case GL_ES2_STENCIL_BACK_FUNC:
      data[0] = (gl_es2_boolean)(stencil_func_pasf_to_gl(c->stencil_back_func_) ? GL_ES2_TRUE : GL_ES2_FALSE); break;
      break;
    case GL_ES2_STENCIL_BACK_VALUE_MASK:
      data[0] = (gl_es2_boolean)(c->stencil_back_func_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE); break;
      break;
    case GL_ES2_STENCIL_BACK_REF:
      data[0] = (gl_es2_boolean)(c->stencil_back_func_ref_ ? GL_ES2_TRUE : GL_ES2_FALSE); break;
      break;
    case GL_ES2_DEPTH_BITS:
      data[0] = (gl_es2_boolean)(c->framebuffer_ &&
                                 c->framebuffer_->depth_attachment_.kind_ == gl_es2_faot_renderbuffer &&
                                 c->framebuffer_->depth_attachment_.v_.rb_->format_ != gl_es2_renderbuffer_format_none ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_BITS:
      data[0] = (gl_es2_boolean)(framebuffer_stencil_bits(c->framebuffer_) > 0 ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_FAIL:
      data[0] = (gl_es2_boolean)(stencil_op_paso_to_gl(c->stencil_sfail_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_PASS_DEPTH_PASS:
      data[0] = (gl_es2_boolean)(stencil_op_paso_to_gl(c->stencil_zpass_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_PASS_DEPTH_FAIL:
      data[0] = (gl_es2_boolean)(stencil_op_paso_to_gl(c->stencil_zfail_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_BACK_FAIL:
      data[0] = (gl_es2_boolean)(stencil_op_paso_to_gl(c->stencil_back_sfail_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_BACK_PASS_DEPTH_PASS:
      data[0] = (gl_es2_boolean)(stencil_op_paso_to_gl(c->stencil_back_zpass_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_BACK_PASS_DEPTH_FAIL:
      data[0] = (gl_es2_boolean)(stencil_op_paso_to_gl(c->stencil_back_zfail_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_POLYGON_OFFSET_FACTOR:
      data[0] = (gl_es2_boolean)((c->polygon_offset_factor_ == 0.f) ? GL_ES2_FALSE : GL_ES2_TRUE);
      break;
    case GL_ES2_POLYGON_OFFSET_UNITS:
      data[0] = (gl_es2_boolean)((c->polygon_offset_units_ == 0.f) ? GL_ES2_FALSE : GL_ES2_TRUE);
      break;
    case GL_ES2_LINE_WIDTH:
      data[0] = (gl_es2_boolean)((c->line_width_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_PACK_ALIGNMENT:
      data[0] = (gl_es2_boolean)((c->pack_alignment_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_UNPACK_ALIGNMENT:
      data[0] = (gl_es2_boolean)((c->unpack_alignment_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_UNPACK_PREMULTIPLY_ALPHA_WEBGL:
      data[0] = (gl_es2_boolean)((c->unpack_premultiply_alpha_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_CURRENT_PROGRAM:
      data[0] = (gl_es2_boolean)((c->current_program_ && c->current_program_->no_.name_) ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_SAMPLE_COVERAGE_VALUE:
      data[0] = (gl_es2_boolean)(c->sample_coverage_value_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_SAMPLE_COVERAGE_INVERT:
      data[0] = (gl_es2_boolean)(c->sample_coverage_invert_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_SAMPLE_ALPHA_TO_COVERAGE:
      data[0] = (gl_es2_boolean)(c->is_sample_alpha_to_coverage_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;

    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetBooleanv(c, pname, data);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_log_GetBooleanv(c, pname, data);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetBufferParameteriv)(gl_es2_enum target, gl_es2_enum pname, gl_es2_int *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_buffer *buf;

  switch (target) {
    case GL_ES2_ARRAY_BUFFER:
      buf = c->array_buffer_;
      break;
    case GL_ES2_ELEMENT_ARRAY_BUFFER:
      buf = c->element_array_buffer_;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetBufferParameteriv(c, target, pname, params);
      gl_es2_ctx_release(c);
      return;
  }

  if (!buf) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_GetBufferParameteriv(c, target, pname, params);
    gl_es2_ctx_release(c);
    return;
  }

  switch (pname) {
    case GL_ES2_BUFFER_SIZE:
      *params = (gl_es2_int)buf->buf_.size_;
      gl_es2_log_GetBufferParameteriv(c, target, pname, params);
      gl_es2_ctx_release(c);
      return;
    case GL_ES2_BUFFER_USAGE:
      *params = (gl_es2_int)buf->usage_;
      gl_es2_log_GetBufferParameteriv(c, target, pname, params);
      gl_es2_ctx_release(c);
      return;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetBufferParameteriv(c, target, pname, params);
      gl_es2_ctx_release(c);
      return;
  }
}

GL_ES2_DECL_SPEC gl_es2_enum GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetError)(void) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_enum err = c->current_error_;
  c->current_error_ = GL_ES2_NO_ERROR;
  gl_es2_log_GetError(c, err);
  gl_es2_ctx_release(c);
  return err;
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetFloatv)(gl_es2_enum pname, gl_es2_float *data) {
  struct gl_es2_context *c = gl_es2_ctx();
  const struct gl_es2_cap_row *cap = gl_es2_caps_for_pname(pname);
  if (cap) {
    /* A fixed capability, widened to float. */
    unsigned int n;
    for (n = 0; n < cap->count_; ++n) {
      data[n] = (gl_es2_float)cap->values_[n];
    }
  }
  else switch (pname) {
    case GL_ES2_ACTIVE_TEXTURE:
      *data = (gl_es2_float)(GL_ES2_TEXTURE0 + c->current_active_texture_unit_);
      break;
    case GL_ES2_DEPTH_RANGE:
      data[0] = c->near_plane_;
      data[1] = c->far_plane_;
      break;
    case GL_ES2_FRONT_FACE:
      switch (c->front_face_) {
        case gl_es2_front_face_clockwise:        data[0] = (float)GL_ES2_CW; break;
        case gl_es2_front_face_counterclockwise: data[0] = (float)GL_ES2_CCW; break;
      }
      break;
    case GL_ES2_CULL_FACE_MODE:
      switch (c->cull_face_mode_) {
        case gl_es2_cull_face_front:          data[0] = (float)GL_ES2_FRONT; break;
        case gl_es2_cull_face_back:           data[0] = (float)GL_ES2_BACK; break;
        case gl_es2_cull_face_front_and_back: data[0] = (float)GL_ES2_FRONT_AND_BACK; break;
      }
      break;
    case GL_ES2_VIEWPORT:
      data[0] = (float)c->vp_x_;
      data[1] = (float)c->vp_y_;
      data[2] = (float)c->vp_width_;
      data[3] = (float)c->vp_height_;
      break;
    case GL_ES2_DEPTH_FUNC:
      data[0] = (float)zbuf_func_to_gl(c->zbuf_func_);
      break;
    case GL_ES2_DEPTH_WRITEMASK:
      data[0] = (float)(c->depth_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_DEPTH_CLEAR_VALUE:
      data[0] = c->clear_depth_;
      break;
    case GL_ES2_COLOR_WRITEMASK:
      data[0] = (float)(c->red_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[1] = (float)(c->green_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[2] = (float)(c->blue_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[3] = (float)(c->alpha_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_COLOR_CLEAR_VALUE:
      data[0] = c->clear_color_red_;
      data[1] = c->clear_color_grn_;
      data[2] = c->clear_color_blu_;
      data[3] = c->clear_color_alpha_;
      break;
    case GL_ES2_SCISSOR_BOX:
      data[0] = (float)c->scissor_left_;
      data[1] = (float)c->scissor_bottom_counted_from_bottom_;
      data[2] = (float)c->scissor_width_;
      data[3] = (float)c->scissor_height_;
      break;
    case GL_ES2_STENCIL_CLEAR_VALUE:
      data[0] = (float)c->clear_stencil_;
      break;
    case GL_ES2_STENCIL_WRITEMASK:
      data[0] = (float)c->stencil_writemask_;
      break;
    case GL_ES2_STENCIL_BACK_WRITEMASK:
      data[0] = (float)c->stencil_back_writemask_;
      break;
    case GL_ES2_GENERATE_MIPMAP_HINT:
      data[0] = (float)c->generate_mipmap_hint_;
      break;
    case GL_ES2_BLEND:
      data[0] = (float)(c->is_blend_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_CULL_FACE:
      data[0] = (float)(c->is_culling_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_DEPTH_TEST:
      data[0] = (float)(c->is_depth_test_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_DITHER:
      data[0] = (float)(c->is_dither_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_POLYGON_OFFSET_FILL:
      data[0] = (float)(c->is_polygon_offset_fill_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_SAMPLE_COVERAGE:
      data[0] = (float)(c->is_sample_coverage_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_SCISSOR_TEST:
      data[0] = (float)(c->is_scissor_test_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_TEST:
      data[0] = (float)(c->is_stencil_test_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_BLEND_EQUATION_RGB:
      data[0] = (float)blend_eq_to_gl(c->blend_rgb_eq_);
      break;
    case GL_ES2_BLEND_EQUATION_ALPHA:
      data[0] = (float)blend_eq_to_gl(c->blend_alpha_eq_);
      break;
    case GL_ES2_BLEND_SRC_RGB:
      data[0] = (float)blend_func_to_gl(c->blend_src_rgb_fn_);
      break;
    case GL_ES2_BLEND_SRC_ALPHA:
      data[0] = (float)blend_func_to_gl(c->blend_src_alpha_fn_);
      break;
    case GL_ES2_BLEND_DST_RGB:
      data[0] = (float)blend_func_to_gl(c->blend_dst_rgb_fn_);
      break;
    case GL_ES2_BLEND_DST_ALPHA:
      data[0] = (float)blend_func_to_gl(c->blend_dst_alpha_fn_);
      break;
#if ! defined( AEX_SHOW_ORIGINAL_BUG)
    case GL_ES2_TEXTURE_BINDING_2D:
      data[0] = (float)(c->active_texture_units_[c->current_active_texture_unit_].texture_2d_ ?
                        c->active_texture_units_[c->current_active_texture_unit_].texture_2d_->no_.name_ : 0);
      break;
    case GL_ES2_TEXTURE_BINDING_CUBE_MAP:
      data[0] = (float)(c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_ ?
                        c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_->no_.name_ : 0);
      break;
    case GL_ES2_ARRAY_BUFFER_BINDING:
      data[0] = (float)(c->array_buffer_ ? c->array_buffer_->no_.name_ : 0);
      break;
    case GL_ES2_ELEMENT_ARRAY_BUFFER_BINDING:
      data[0] = (float)(c->element_array_buffer_ ? c->element_array_buffer_->no_.name_ : 0);
      break;
    case GL_ES2_FRAMEBUFFER_BINDING:
      data[0] = (float)(c->framebuffer_ ? c->framebuffer_->no_.name_ : 0);
      break;
    case GL_ES2_RENDERBUFFER_BINDING:
      data[0] = (float)(c->renderbuffer_ ? c->renderbuffer_->no_.name_ : 0);
      break;
#endif
    case GL_ES2_STENCIL_FUNC:
      data[0] = (float)stencil_func_pasf_to_gl(c->stencil_func_);
      break;
    case GL_ES2_STENCIL_VALUE_MASK:
      data[0] = (float)c->stencil_func_mask_;
      break;
    case GL_ES2_STENCIL_REF:
      data[0] = (float)c->stencil_func_ref_;
      break;
    case GL_ES2_STENCIL_BACK_FUNC:
      data[0] = (float)stencil_func_pasf_to_gl(c->stencil_back_func_);
      break;
    case GL_ES2_STENCIL_BACK_VALUE_MASK:
      data[0] = (float)c->stencil_back_func_mask_;
      break;
    case GL_ES2_STENCIL_BACK_REF:
      data[0] = (float)c->stencil_back_func_ref_;
      break;
    case GL_ES2_DEPTH_BITS:
      if (c->framebuffer_ &&
          c->framebuffer_->depth_attachment_.kind_ == gl_es2_faot_renderbuffer) {
        switch (c->framebuffer_->depth_attachment_.v_.rb_->format_) {
          case gl_es2_renderbuffer_format_depth16: data[0] = 16.f; break;
          case gl_es2_renderbuffer_format_depth32: data[0] = 32.f; break;
          default:                                 data[0] = 0.f;  break;
        }
      }
      else {
        data[0] = 0.f;
      }
      break;
    case GL_ES2_STENCIL_BITS:
      data[0] = (float)framebuffer_stencil_bits(c->framebuffer_);
      break;
    case GL_ES2_STENCIL_FAIL:
      data[0] = (float)stencil_op_paso_to_gl(c->stencil_sfail_);
      break;
    case GL_ES2_STENCIL_PASS_DEPTH_PASS:
      data[0] = (float)stencil_op_paso_to_gl(c->stencil_zpass_);
      break;
    case GL_ES2_STENCIL_PASS_DEPTH_FAIL:
      data[0] = (float)stencil_op_paso_to_gl(c->stencil_zfail_);
      break;
    case GL_ES2_STENCIL_BACK_FAIL:
      data[0] = (float)stencil_op_paso_to_gl(c->stencil_back_sfail_);
      break;
    case GL_ES2_STENCIL_BACK_PASS_DEPTH_PASS:
      data[0] = (float)stencil_op_paso_to_gl(c->stencil_back_zpass_);
      break;
    case GL_ES2_STENCIL_BACK_PASS_DEPTH_FAIL:
      data[0] = (float)stencil_op_paso_to_gl(c->stencil_back_zfail_);
      break;
    case GL_ES2_POLYGON_OFFSET_FACTOR:
      data[0] = c->polygon_offset_factor_;
      break;
    case GL_ES2_POLYGON_OFFSET_UNITS:
      data[0] = c->polygon_offset_units_;
      break;
    case GL_ES2_LINE_WIDTH:
      data[0] = (float)c->line_width_;
      break;
    case GL_ES2_PACK_ALIGNMENT:
      data[0] = (float)c->pack_alignment_;
      break;
    case GL_ES2_UNPACK_ALIGNMENT:
      data[0] = (float)c->unpack_alignment_;
      break;
    case GL_ES2_UNPACK_PREMULTIPLY_ALPHA_WEBGL:
      data[0] = (float)c->unpack_premultiply_alpha_;
      break;
    case GL_ES2_CURRENT_PROGRAM:
      data[0] = (float)(c->current_program_ ? c->current_program_->no_.name_ : 0);
      break;
    case GL_ES2_SAMPLE_COVERAGE_VALUE:
      data[0] = c->sample_coverage_value_;
      break;
    case GL_ES2_SAMPLE_COVERAGE_INVERT:
      data[0] = (float)(c->sample_coverage_invert_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_SAMPLE_ALPHA_TO_COVERAGE:
      data[0] = (float)(c->is_sample_alpha_to_coverage_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;

    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetFloatv(c, pname, data);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_log_GetFloatv(c, pname, data);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetFramebufferAttachmentParameteriv)(gl_es2_enum target, gl_es2_enum attachment, gl_es2_enum pname, gl_es2_int *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  if (target != GL_ES2_FRAMEBUFFER) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
    gl_es2_ctx_release(c);
    return;
  }

  if (!c->framebuffer_) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
    gl_es2_ctx_release(c);
    return;
  }

  if (c->framebuffer_->no_.name_ == 0) {
    /* When the default framebuffer is bound, you're not allowed to do this
     * (The default renderbuffers don't exist in the namespace of the user created
     *  renderbuffers, so there are no good values to return.) */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
    gl_es2_ctx_release(c);
    return;
  }

  struct gl_es2_framebuffer_attachment *fa = NULL;
  switch (attachment) {
    case GL_ES2_COLOR_ATTACHMENT0:
      fa = &c->framebuffer_->color_attachment0_;
      break;
    case GL_ES2_DEPTH_ATTACHMENT:
      fa = &c->framebuffer_->depth_attachment_;
      break;
    case GL_ES2_STENCIL_ATTACHMENT:
      fa = &c->framebuffer_->stencil_attachment_;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
      gl_es2_ctx_release(c);
      return;
  }
  
  switch (pname) {
    case GL_ES2_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE:
      switch (fa->kind_) {
        case gl_es2_faot_none:
          *params = GL_ES2_NONE;
          gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
          gl_es2_ctx_release(c);
          return;
        case gl_es2_faot_renderbuffer:
          *params = GL_ES2_RENDERBUFFER;
          gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
          gl_es2_ctx_release(c);
          return;
        case gl_es2_faot_texture:
          *params = GL_ES2_TEXTURE;
          gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
          gl_es2_ctx_release(c);
          return;
      }
    case GL_ES2_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME:
      switch (fa->kind_) {
        case gl_es2_faot_none:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
          gl_es2_ctx_release(c);
          return;
        case gl_es2_faot_renderbuffer:
          *params = (gl_es2_int)fa->v_.rb_->no_.name_;
          gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
          gl_es2_ctx_release(c);
          return;
        case gl_es2_faot_texture:
          *params = (gl_es2_int)fa->v_.tex_->no_.name_;
          gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
          gl_es2_ctx_release(c);
          return;
      }
    case GL_ES2_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL:
      switch (fa->kind_) {
        case gl_es2_faot_none:
        case gl_es2_faot_renderbuffer:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
          gl_es2_ctx_release(c);
          return;
        case gl_es2_faot_texture:
          *params = (gl_es2_int)fa->level_;
          gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
          gl_es2_ctx_release(c);
          return;
      }
    case GL_ES2_FRAMEBUFFER_ATTACHMENT_CUBE_MAP_FACE:
      switch (fa->kind_) {
        case gl_es2_faot_none:
        case gl_es2_faot_renderbuffer:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
          gl_es2_ctx_release(c);
          return;
        case gl_es2_faot_texture:
          /* A 2D texture attachment has no cube face; report GL_NONE as the
           * GLES2 spec requires. Only a cube-map attachment carries a face. */
          if (fa->v_.tex_->kind_ != gl_es2_texture_cube_map) {
            *params = GL_ES2_NONE;
            break;
          }
          switch (fa->cube_map_face_) {
            case gl_es2_cube_map_positive_x:
              *params = GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X;
              break;
            case gl_es2_cube_map_negative_x:
              *params = GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X;
              break;
            case gl_es2_cube_map_positive_y:
              *params = GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y;
              break;
            case gl_es2_cube_map_negative_y:
              *params = GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y;
              break;
            case gl_es2_cube_map_positive_z:
              *params = GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z;
              break;
            case gl_es2_cube_map_negative_z:
              *params = GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z;
              break;
          }
          gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
          gl_es2_ctx_release(c);
          return;
      }
  }
  gl_es2_log_GetFramebufferAttachmentParameteriv(c, target, attachment, pname, params);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetIntegerv)(gl_es2_enum pname, gl_es2_int *data) {
  struct gl_es2_context *c = gl_es2_ctx();
  const struct gl_es2_cap_row *cap = gl_es2_caps_for_pname(pname);
  if (cap) {
    /* A fixed capability. */
    unsigned int n;
    for (n = 0; n < cap->count_; ++n) {
      data[n] = cap->values_[n];
    }
  }
  else switch (pname) {
    case GL_ES2_ACTIVE_TEXTURE:
      *data = (gl_es2_int)(GL_ES2_TEXTURE0 + c->current_active_texture_unit_);
      break;
    case GL_ES2_DEPTH_RANGE:
      data[0] = gl_float_to_expanded_int(c->near_plane_);
      data[1] = gl_float_to_expanded_int(c->far_plane_);
      break;
    case GL_ES2_DEPTH_FUNC:
      data[0] = (gl_es2_int)zbuf_func_to_gl(c->zbuf_func_);
      break;
    case GL_ES2_DEPTH_WRITEMASK:
      data[0] = (gl_es2_int)(c->depth_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_DEPTH_CLEAR_VALUE:
      data[0] = gl_float_to_expanded_int(c->clear_depth_);
      break;
    case GL_ES2_COLOR_WRITEMASK:
      data[0] = (gl_es2_int)(c->red_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[1] = (gl_es2_int)(c->green_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[2] = (gl_es2_int)(c->blue_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      data[3] = (gl_es2_int)(c->alpha_mask_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_COLOR_CLEAR_VALUE:
      data[0] = gl_float_to_expanded_int(c->clear_color_red_);
      data[1] = gl_float_to_expanded_int(c->clear_color_grn_);
      data[2] = gl_float_to_expanded_int(c->clear_color_blu_);
      data[3] = gl_float_to_expanded_int(c->clear_color_alpha_);
      break;
    case GL_ES2_SCISSOR_BOX:
      data[0] = (gl_es2_int)c->scissor_left_;
      data[1] = (gl_es2_int)c->scissor_bottom_counted_from_bottom_;
      data[2] = (gl_es2_int)c->scissor_width_;
      data[3] = (gl_es2_int)c->scissor_height_;
      break;
    case GL_ES2_STENCIL_CLEAR_VALUE:
      data[0] = (gl_es2_int)c->clear_stencil_;
      break;
    case GL_ES2_STENCIL_WRITEMASK:
      data[0] = (gl_es2_int)c->stencil_writemask_;
      break;
    case GL_ES2_STENCIL_BACK_WRITEMASK:
      data[0] = (gl_es2_int)c->stencil_back_writemask_;
      break;
    case GL_ES2_DEPTH_BITS:
      if (c->framebuffer_ &&
          c->framebuffer_->depth_attachment_.kind_ == gl_es2_faot_renderbuffer) {
        switch (c->framebuffer_->depth_attachment_.v_.rb_->format_) {
          case gl_es2_renderbuffer_format_depth16: data[0] = 16; break;
          case gl_es2_renderbuffer_format_depth32: data[0] = 32; break;
          default:                                 data[0] = 0;  break;
        }
      }
      else {
        data[0] = 0;
      }
      break;
    case GL_ES2_GENERATE_MIPMAP_HINT:
      data[0] = (gl_es2_int)c->generate_mipmap_hint_;
      break;
    case GL_ES2_BLEND:
      data[0] = (gl_es2_int)(c->is_blend_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_CULL_FACE:
      data[0] = (gl_es2_int)(c->is_culling_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_DEPTH_TEST:
      data[0] = (gl_es2_int)(c->is_depth_test_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_DITHER:
      data[0] = (gl_es2_int)(c->is_dither_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_POLYGON_OFFSET_FILL:
      data[0] = (gl_es2_int)(c->is_polygon_offset_fill_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_SAMPLE_COVERAGE:
      data[0] = (gl_es2_int)(c->is_sample_coverage_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_SCISSOR_TEST:
      data[0] = (gl_es2_int)(c->is_scissor_test_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_STENCIL_TEST:
      data[0] = (gl_es2_int)(c->is_stencil_test_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_BLEND_EQUATION_RGB:
      data[0] = (gl_es2_int)blend_eq_to_gl(c->blend_rgb_eq_);
      break;
    case GL_ES2_BLEND_EQUATION_ALPHA:
      data[0] = (gl_es2_int)blend_eq_to_gl(c->blend_alpha_eq_);
      break;
    case GL_ES2_BLEND_SRC_RGB:
      data[0] = (gl_es2_int)blend_func_to_gl(c->blend_src_rgb_fn_);
      break;
    case GL_ES2_BLEND_SRC_ALPHA:
      data[0] = (gl_es2_int)blend_func_to_gl(c->blend_src_alpha_fn_);
      break;
    case GL_ES2_BLEND_DST_RGB:
      data[0] = (gl_es2_int)blend_func_to_gl(c->blend_dst_rgb_fn_);
      break;
    case GL_ES2_BLEND_DST_ALPHA:
      data[0] = (gl_es2_int)blend_func_to_gl(c->blend_dst_alpha_fn_);
      break;
#if ! defined( AEX_SHOW_ORIGINAL_BUG)
    case GL_ES2_TEXTURE_BINDING_2D:
      data[0] = (gl_es2_int)(c->active_texture_units_[c->current_active_texture_unit_].texture_2d_ ?
                             c->active_texture_units_[c->current_active_texture_unit_].texture_2d_->no_.name_ : 0);
      break;
    case GL_ES2_TEXTURE_BINDING_CUBE_MAP:
      data[0] = (gl_es2_int)(c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_ ?
                             c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_->no_.name_ : 0);
      break;
    case GL_ES2_ARRAY_BUFFER_BINDING:
      data[0] = (gl_es2_int)(c->array_buffer_ ? c->array_buffer_->no_.name_ : 0);
      break;
    case GL_ES2_ELEMENT_ARRAY_BUFFER_BINDING:
      data[0] = (gl_es2_int)(c->element_array_buffer_ ? c->element_array_buffer_->no_.name_ : 0);
      break;
    case GL_ES2_FRAMEBUFFER_BINDING:
      data[0] = (gl_es2_int)(c->framebuffer_ ? c->framebuffer_->no_.name_ : 0);
      break;
    case GL_ES2_RENDERBUFFER_BINDING:
      data[0] = (gl_es2_int)(c->renderbuffer_ ? c->renderbuffer_->no_.name_ : 0);
      break;
#endif
    case GL_ES2_STENCIL_FUNC:
      data[0] = stencil_func_pasf_to_gl(c->stencil_func_);
      break;
    case GL_ES2_STENCIL_VALUE_MASK: 
      data[0] = (gl_es2_int)c->stencil_func_mask_;
      break;
    case GL_ES2_STENCIL_REF: 
      data[0] = (gl_es2_int)c->stencil_func_ref_;
      break;
    case GL_ES2_STENCIL_BACK_FUNC: 
      data[0] = (gl_es2_int)stencil_func_pasf_to_gl(c->stencil_back_func_);
      break;
    case GL_ES2_STENCIL_BACK_VALUE_MASK: 
      data[0] = (gl_es2_int)c->stencil_back_func_mask_;
      break;
    case GL_ES2_STENCIL_BACK_REF: 
      data[0] = (gl_es2_int)c->stencil_back_func_ref_;
      break;
    case GL_ES2_FRONT_FACE:
      switch (c->front_face_) {
        case gl_es2_front_face_clockwise:        data[0] = (gl_es2_int)GL_ES2_CW; break;
        case gl_es2_front_face_counterclockwise: data[0] = (gl_es2_int)GL_ES2_CCW; break;
      }
      break;
    case GL_ES2_CULL_FACE_MODE:
      switch (c->cull_face_mode_) {
        case gl_es2_cull_face_front:          data[0] = (gl_es2_int)GL_ES2_FRONT; break;
        case gl_es2_cull_face_back:           data[0] = (gl_es2_int)GL_ES2_BACK; break;
        case gl_es2_cull_face_front_and_back: data[0] = (gl_es2_int)GL_ES2_FRONT_AND_BACK; break;
      }
      break;
    case GL_ES2_VIEWPORT:
      data[0] = (gl_es2_int)c->vp_x_;
      data[1] = (gl_es2_int)c->vp_y_;
      data[2] = (gl_es2_int)c->vp_width_;
      data[3] = (gl_es2_int)c->vp_height_;
      break;
    case GL_ES2_STENCIL_BITS:
      data[0] = (gl_es2_int)framebuffer_stencil_bits(c->framebuffer_);
      break;
    case GL_ES2_STENCIL_FAIL:
      data[0] = (gl_es2_int)stencil_op_paso_to_gl(c->stencil_sfail_);
      break;
    case GL_ES2_STENCIL_PASS_DEPTH_PASS:
      data[0] = (gl_es2_int)stencil_op_paso_to_gl(c->stencil_zpass_);
      break;
    case GL_ES2_STENCIL_PASS_DEPTH_FAIL:
      data[0] = (gl_es2_int)stencil_op_paso_to_gl(c->stencil_zfail_);
      break;
    case GL_ES2_STENCIL_BACK_FAIL:
      data[0] = (gl_es2_int)stencil_op_paso_to_gl(c->stencil_back_sfail_);
      break;
    case GL_ES2_STENCIL_BACK_PASS_DEPTH_PASS:
      data[0] = (gl_es2_int)stencil_op_paso_to_gl(c->stencil_back_zpass_);
      break;
    case GL_ES2_STENCIL_BACK_PASS_DEPTH_FAIL:
      data[0] = (gl_es2_int)stencil_op_paso_to_gl(c->stencil_back_zfail_);
      break;
    case GL_ES2_POLYGON_OFFSET_FACTOR:
      data[0] = gl_float_to_rounded_int(c->polygon_offset_factor_);
      break;
    case GL_ES2_POLYGON_OFFSET_UNITS:
      data[0] = gl_float_to_rounded_int(c->polygon_offset_units_);
      break;
    case GL_ES2_LINE_WIDTH:
      data[0] = gl_float_to_rounded_int(c->line_width_);
      break;
    case GL_ES2_PACK_ALIGNMENT:
      data[0] = (gl_es2_int)c->pack_alignment_;
      break;
    case GL_ES2_UNPACK_ALIGNMENT:
      data[0] = (gl_es2_int)c->unpack_alignment_;
      break;
    case GL_ES2_UNPACK_PREMULTIPLY_ALPHA_WEBGL:
      data[0] = (gl_es2_int)c->unpack_premultiply_alpha_;
      break;
    case GL_ES2_CURRENT_PROGRAM:
      data[0] = (gl_es2_int)(c->current_program_ ? c->current_program_->no_.name_ : 0);
      break;
    case GL_ES2_SAMPLE_COVERAGE_VALUE:
      data[0] = gl_float_to_rounded_int(c->sample_coverage_value_);
      break;
    case GL_ES2_SAMPLE_COVERAGE_INVERT:
      data[0] = (gl_es2_int)(c->sample_coverage_invert_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_SAMPLE_ALPHA_TO_COVERAGE:
      data[0] = (gl_es2_int)(c->is_sample_alpha_to_coverage_enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;

    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      break;
  }
  gl_es2_log_GetIntegerv(c, pname, data);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetProgramiv)(gl_es2_uint program, gl_es2_enum pname, gl_es2_int *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_log_GetProgramiv(c, program, pname, params);
    gl_es2_ctx_release(c);
    return;
  }
  switch (pname) {
    case GL_ES2_DELETE_STATUS: {
      *params = prog->flagged_for_deletion_ ? GL_ES2_TRUE : GL_ES2_FALSE;
      gl_es2_log_GetProgramiv(c, program, pname, params);
      gl_es2_ctx_release(c);
      return;
    }
    case GL_ES2_LINK_STATUS: {
      *params = prog->program_.gl_last_link_status_ ? GL_ES2_TRUE : GL_ES2_FALSE;
      gl_es2_log_GetProgramiv(c, program, pname, params);
      gl_es2_ctx_release(c);
      return;
    }
    case GL_ES2_VALIDATE_STATUS: {
      *params = prog->program_.gl_validate_status_ ? GL_ES2_TRUE : GL_ES2_FALSE;
      gl_es2_log_GetProgramiv(c, program, pname, params);
      gl_es2_ctx_release(c);
      return;
    }
    case GL_ES2_INFO_LOG_LENGTH: {
      *params = 0; /* if no program log, 0 is returned .. */
      if (prog->program_.log_.gl_info_log_size_) {
        /* .. otherwise the size of the log plus a null terminator is returned (this is different from GetProgramInfoLog) */
        *params = (gl_es2_int)(1 + prog->program_.log_.gl_info_log_size_);
      }
      break;
    }
    case GL_ES2_ATTACHED_SHADERS: {
      /* Number of attached shaders */
      *params = 0;
      if (prog->fragment_shader_.shader_) (*params)++;
      if (prog->vertex_shader_.shader_) (*params)++;
      break;
    }
    case GL_ES2_ACTIVE_ATTRIBUTES: {
      /* Only attributes that survived linking are active; glBindAttribLocation()
       * bindings for names the program does not use are not counted. */
      *params = (gl_es2_int)abt_num_active(&prog->program_.abt_);
      break;
    }
    case GL_ES2_ACTIVE_ATTRIBUTE_MAX_LENGTH: {
      struct attrib_binding *ab = prog->program_.abt_.seq_;
      size_t max_length = 1;
      if (ab) {
        do {
          if (ab->var_) {
            size_t len = ab->name_len_;
            if ((len + 1) > max_length) max_length = len + 1;
          }

          ab = ab->next_;
        } while (ab != prog->program_.abt_.seq_);
      }
      *params = (gl_es2_int)max_length;
      break;
    }
    case GL_ES2_ACTIVE_UNIFORMS: {
      int r;
      size_t num_uniforms = 0;
      r = sl_uniform_table_num_active_uniforms(&prog->program_.uniforms_, &num_uniforms);
      if (r == SL_ERR_NO_MEM) {
        set_gl_err(GL_ES2_OUT_OF_MEMORY);
        gl_es2_log_GetProgramiv(c, program, pname, params);
        gl_es2_ctx_release(c);
        return;
      }
      else if (r) {
        set_gl_err(GL_ES2_INVALID_OPERATION);
        gl_es2_log_GetProgramiv(c, program, pname, params);
        gl_es2_ctx_release(c);
        return;
      }
      if (num_uniforms > INT_MAX) {
        set_gl_err(GL_ES2_INVALID_VALUE);
        gl_es2_log_GetProgramiv(c, program, pname, params);
        gl_es2_ctx_release(c);
        return;
      }
      *params = (gl_es2_int)num_uniforms;
      break;
    }
    case GL_ES2_ACTIVE_UNIFORM_MAX_LENGTH: {
      size_t max_name_length = 0;
      int r;
      r = sl_uniform_table_max_name_length(&prog->program_.uniforms_, &max_name_length);
      if (r == SL_ERR_NO_MEM) {
        set_gl_err(GL_ES2_OUT_OF_MEMORY);
        gl_es2_log_GetProgramiv(c, program, pname, params);
        gl_es2_ctx_release(c);
        return;
      }
      else if (r) {
        set_gl_err(GL_ES2_INVALID_OPERATION);
        gl_es2_log_GetProgramiv(c, program, pname, params);
        gl_es2_ctx_release(c);
        return;
      }
      if (max_name_length > INT_MAX) {
        set_gl_err(GL_ES2_INVALID_VALUE);
        gl_es2_log_GetProgramiv(c, program, pname, params);
        gl_es2_ctx_release(c);
        return;
      }
      *params = (gl_es2_int)max_name_length;
      break;
    }
    default:
      /* An unrecognised pname leaves the queried parameter untouched and
       * records GL_INVALID_ENUM (ES 2.0 v2.0.25 6.1.8). */
      set_gl_err(GL_ES2_INVALID_ENUM);
      break;
  }
  gl_es2_log_GetProgramiv(c, program, pname, params);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetProgramInfoLog)(gl_es2_uint program, gl_es2_sizei bufsize, gl_es2_sizei *length, gl_es2_char *infoLog) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_log_GetProgramInfoLog(c, program, bufsize, length, infoLog);
    gl_es2_ctx_release(c);
    return;
  }
  if (bufsize < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_log_GetProgramInfoLog(c, program, bufsize, length, infoLog);
    gl_es2_ctx_release(c);
    return;
  }
  size_t slength = 0;
  sl_info_log_get_log(&prog->program_.log_, bufsize, &slength, (char *)infoLog);
  if (length) *length = (gl_es2_sizei)slength;
  gl_es2_log_GetProgramInfoLog(c, program, bufsize, length, infoLog);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetRenderbufferParameteriv)(gl_es2_enum target, gl_es2_enum pname, gl_es2_int *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  if (target != GL_ES2_RENDERBUFFER) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_log_GetRenderbufferParameteriv(c, target, pname, params);
    gl_es2_ctx_release(c);
    return;
  }
  struct gl_es2_renderbuffer *rb = c->renderbuffer_;
  if (!rb) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_GetRenderbufferParameteriv(c, target, pname, params);
    gl_es2_ctx_release(c);
    return;
  }
  switch (pname) {
    case GL_ES2_RENDERBUFFER_WIDTH:
      *params = (gl_es2_int)rb->width_;
      gl_es2_log_GetRenderbufferParameteriv(c, target, pname, params);
      gl_es2_ctx_release(c);
      return;
    case GL_ES2_RENDERBUFFER_HEIGHT:
      *params = (gl_es2_int)rb->height_;
      gl_es2_log_GetRenderbufferParameteriv(c, target, pname, params);
      gl_es2_ctx_release(c);
      return;
    case GL_ES2_RENDERBUFFER_INTERNAL_FORMAT:
      *params = (gl_es2_int)rb->internal_format_;
      break;
    case GL_ES2_RENDERBUFFER_RED_SIZE: {
      switch (rb->format_) {
        case gl_es2_renderbuffer_format_none:
          /* default: GL_ES2_RGBA4 */
          *params = 4;
          break;
        case gl_es2_renderbuffer_format_rgba32:
          *params = 8;
          break;
        case gl_es2_renderbuffer_format_depth16:
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_depth32:
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_stencil8:
        case gl_es2_renderbuffer_format_stencil16:
          *params = 0;
          break;
      }
      break;
    }
    case GL_ES2_RENDERBUFFER_GREEN_SIZE: {
      switch (rb->format_) {
        case gl_es2_renderbuffer_format_none:
          /* default: GL_ES2_RGBA4 */
          *params = 4;
          break;
        case gl_es2_renderbuffer_format_rgba32:
          *params = 8;
          break;
        case gl_es2_renderbuffer_format_depth16:
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_depth32:
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_stencil8:
        case gl_es2_renderbuffer_format_stencil16:
          *params = 0;
          break;
      }
      break;
    }
    case GL_ES2_RENDERBUFFER_BLUE_SIZE: {
      switch (rb->format_) {
        case gl_es2_renderbuffer_format_none:
          /* default: GL_ES2_RGBA4 */
          *params = 4;
          break;
        case gl_es2_renderbuffer_format_rgba32:
          *params = 8;
          break;
        case gl_es2_renderbuffer_format_depth16:
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_depth32:
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_stencil8:
        case gl_es2_renderbuffer_format_stencil16:
          *params = 0;
          break;
      }
      break;
    }
    case GL_ES2_RENDERBUFFER_ALPHA_SIZE: {
      switch (rb->format_) {
        case gl_es2_renderbuffer_format_none:
          /* default: GL_ES2_RGBA4 */
          *params = 4;
          break;
        case gl_es2_renderbuffer_format_rgba32:
          *params = 8;
          break;
        case gl_es2_renderbuffer_format_depth16:
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_depth32:
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_stencil8:
        case gl_es2_renderbuffer_format_stencil16:
          *params = 0;
          break;
      }
      break;
    }
    case GL_ES2_RENDERBUFFER_DEPTH_SIZE: {
      switch (rb->format_) {
        case gl_es2_renderbuffer_format_none:
          /* default: GL_ES2_RGBA4 */
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_rgba32:
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_depth16:
          *params = 16;
          break;
        case gl_es2_renderbuffer_format_depth32:
          *params = 32;
          break;
        case gl_es2_renderbuffer_format_stencil8:
        case gl_es2_renderbuffer_format_stencil16:
          *params = 0;
          break;
      }
      break;
    }
    case GL_ES2_RENDERBUFFER_STENCIL_SIZE: {
      switch (rb->format_) {
        case gl_es2_renderbuffer_format_none:
          /* default: GL_ES2_RGBA4 */
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_rgba32:
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_depth16:
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_depth32:
          *params = 0;
          break;
        case gl_es2_renderbuffer_format_stencil8:
          *params = 8;
          break;
        case gl_es2_renderbuffer_format_stencil16:
          *params = 16;
          break;
      }
      break;
    }
    default:
      /* An unrecognised pname records GL_INVALID_ENUM and leaves params
       * untouched (ES 2.0 v2.0.25 6.1.6). */
      set_gl_err(GL_ES2_INVALID_ENUM);
      break;
  }
  gl_es2_log_GetRenderbufferParameteriv(c, target, pname, params);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetShaderiv)(gl_es2_uint shader, gl_es2_enum pname, gl_es2_int *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_shader *shad = gl_es2_context_get_shader(c, shader);
  if (!shad) {
    set_bad_shader_error(c, shader);
    gl_es2_log_GetShaderiv(c, shader, pname, params);
    gl_es2_ctx_release(c);
    return;
  }
  switch (pname) {
    case GL_ES2_SHADER_TYPE:
      *params = (gl_es2_int)shad->type_;
      break;
    case GL_ES2_DELETE_STATUS:
      *params = shad->flagged_for_deletion_ ? GL_ES2_TRUE : GL_ES2_FALSE;
      break;
    case GL_ES2_COMPILE_STATUS:
      *params = shad->shader_.gl_last_compile_status_ ? GL_ES2_TRUE : GL_ES2_FALSE;
      break;
    case GL_ES2_INFO_LOG_LENGTH:
      *params = 0; /* if no shader log, 0 is returned .. */
      if (shad->shader_.gl_info_log_.gl_info_log_size_) {
        /* .. otherwise the size of the log plus a null terminator is returned (this is different from GetShaderInfoLog) */
        *params = (gl_es2_int)(1 + shad->shader_.gl_info_log_.gl_info_log_size_);
      }
      break;
    case GL_ES2_SHADER_SOURCE_LENGTH:
      /* The spec counts the null terminator, but a shader with no source at
       * all reports 0. The stored length excludes the null terminator. */
      *params = shad->shader_.source_length_
                  ? (gl_es2_int)(shad->shader_.source_length_ + 1)
                  : 0;
      break;
    default:
      /* An unrecognised pname records GL_INVALID_ENUM and leaves params
       * untouched (ES 2.0 v2.0.25 6.1.8). */
      set_gl_err(GL_ES2_INVALID_ENUM);
      break;
  }
  gl_es2_log_GetShaderiv(c, shader, pname, params);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetShaderInfoLog)(gl_es2_uint shader, gl_es2_sizei bufsize, gl_es2_sizei *length, gl_es2_char *infoLog) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_shader *shad = gl_es2_context_get_shader(c, shader);
  if (!shad) {
    set_bad_shader_error(c, shader);
    gl_es2_log_GetShaderInfoLog(c, shader, bufsize, length, infoLog);
    gl_es2_ctx_release(c);
    return;
  }
  if (bufsize < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_log_GetShaderInfoLog(c, shader, bufsize, length, infoLog);
    gl_es2_ctx_release(c);
    return;
  }
  size_t slength = 0;
  sl_info_log_get_log(&shad->shader_.gl_info_log_, bufsize, &slength, (char *)infoLog);
  if (length) *length = (gl_es2_sizei)slength;
  gl_es2_log_GetShaderInfoLog(c, shader, bufsize, length, infoLog);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetShaderPrecisionFormat)(gl_es2_enum shadertype, gl_es2_enum precisiontype, gl_es2_int *range, gl_es2_int *precision) {
  struct gl_es2_context *c = gl_es2_ctx();
  if ((shadertype != GL_ES2_VERTEX_SHADER) && (shadertype != GL_ES2_FRAGMENT_SHADER)) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_log_GetShaderPrecisionFormat(c, shadertype, precisiontype, range, precision);
    gl_es2_ctx_release(c);
    return;
  }
  switch (precisiontype) {
    case GL_ES2_LOW_FLOAT:
    case GL_ES2_MEDIUM_FLOAT:
    case GL_ES2_HIGH_FLOAT:
      /* IEEE 754 single: 23 mantissa bits, exponent range +-127. */
      range[0] = 127;
      range[1] = 127;
      *precision = 23;
      break;
    case GL_ES2_LOW_INT:
    case GL_ES2_MEDIUM_INT:
    case GL_ES2_HIGH_INT:
      /* The interpreter's int is a C int; 31 value bits and a sign bit. */
      range[0] = 31;
      range[1] = 31;
      *precision = 31;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetShaderPrecisionFormat(c, shadertype, precisiontype, range, precision);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_log_GetShaderPrecisionFormat(c, shadertype, precisiontype, range, precision);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetShaderSource)(gl_es2_uint shader, gl_es2_sizei bufsize, gl_es2_sizei *length, gl_es2_char *source) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_shader *shad = gl_es2_context_get_shader(c, shader);
  if (!shad) {
    set_bad_shader_error(c, shader);
    gl_es2_log_GetShaderSource(c, shader, bufsize, length, source);
    gl_es2_ctx_release(c);
    return;
  }
  if (bufsize < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_log_GetShaderSource(c, shader, bufsize, length, source);
    gl_es2_ctx_release(c);
    return;
  }
  if (bufsize > shad->shader_.source_length_) {
    memcpy(source, shad->shader_.source_, shad->shader_.source_length_);
    source[shad->shader_.source_length_] = '\0';
    if (length) *length = (gl_es2_sizei)shad->shader_.source_length_;
    gl_es2_log_GetShaderSource(c, shader, bufsize, length, source);
    gl_es2_ctx_release(c);
    return;
  }
  if (bufsize) {
    memcpy(source, shad->shader_.source_, bufsize - 1);
    source[bufsize - 1] = '\0';
    if (length) *length = (gl_es2_sizei)(bufsize - 1);
    gl_es2_log_GetShaderSource(c, shader, bufsize, length, source);
    gl_es2_ctx_release(c);
    return;
  }
  if (length) *length = 0;
  gl_es2_log_GetShaderSource(c, shader, bufsize, length, source);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC const gl_es2_ubyte *GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetString)(gl_es2_enum name) {
  /* The version strings and the extension set live in the capability
   * descriptor, so a host can read them without going through glGetString. */
  const char *cs = gl_es2_caps_string(name);
  struct gl_es2_context *c = gl_es2_ctx();
  if (!cs) {
    /* An unknown name is GL_INVALID_ENUM, not a NULL with no error. */
    set_gl_err(GL_ES2_INVALID_ENUM);
  }
  gl_es2_log_GetString(c, name, (const gl_es2_ubyte *) cs);
  gl_es2_ctx_release(c);

  return (const gl_es2_ubyte *) cs;
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetTexParameterfv)(gl_es2_enum target, gl_es2_enum pname, gl_es2_float *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_texture *tex;
  struct sampler_2d *s2d = NULL;
  switch (target) {
    case GL_ES2_TEXTURE_2D:
      tex = c->active_texture_units_[c->current_active_texture_unit_].texture_2d_;
      s2d = &tex->texture_2d_;
      break;
    case GL_ES2_TEXTURE_CUBE_MAP:
      tex = c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_;
      s2d = tex->texture_cube_maps_;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetTexParameterfv(c, target, pname, params);
      gl_es2_ctx_release(c);
      return;
  }

  switch (pname) {
    case GL_ES2_TEXTURE_MAG_FILTER:
      switch (s2d->mag_filter_) {
        case s2d_nearest:                *params = (gl_es2_float)GL_ES2_NEAREST; break;
        case s2d_linear:                 *params = (gl_es2_float)GL_ES2_LINEAR; break;
        case s2d_nearest_mipmap_nearest: *params = (gl_es2_float)GL_ES2_NEAREST_MIPMAP_NEAREST; break;
        case s2d_nearest_mipmap_linear:  *params = (gl_es2_float)GL_ES2_NEAREST_MIPMAP_LINEAR; break;
        case s2d_linear_mipmap_nearest:  *params = (gl_es2_float)GL_ES2_LINEAR_MIPMAP_NEAREST; break;
        case s2d_linear_mipmap_linear:   *params = (gl_es2_float)GL_ES2_LINEAR_MIPMAP_LINEAR; break;
      }
      break;
    case GL_ES2_TEXTURE_MIN_FILTER:
      switch (s2d->min_filter_) {
        case s2d_nearest:                *params = (gl_es2_float)GL_ES2_NEAREST; break;
        case s2d_linear:                 *params = (gl_es2_float)GL_ES2_LINEAR; break;
        case s2d_nearest_mipmap_nearest: *params = (gl_es2_float)GL_ES2_NEAREST_MIPMAP_NEAREST; break;
        case s2d_nearest_mipmap_linear:  *params = (gl_es2_float)GL_ES2_NEAREST_MIPMAP_LINEAR; break;
        case s2d_linear_mipmap_nearest:  *params = (gl_es2_float)GL_ES2_LINEAR_MIPMAP_NEAREST; break;
        case s2d_linear_mipmap_linear:   *params = (gl_es2_float)GL_ES2_LINEAR_MIPMAP_LINEAR; break;
      }
      break;
    case GL_ES2_TEXTURE_WRAP_S:
      switch (s2d->wrap_s_) {
        case s2d_clamp_to_edge:   *params = (gl_es2_float)GL_ES2_CLAMP_TO_EDGE; break;
        case s2d_repeat:          *params = (gl_es2_float)GL_ES2_REPEAT; break;
        case s2d_mirrored_repeat: *params = (gl_es2_float)GL_ES2_MIRRORED_REPEAT; break;
      }
      break;
    case GL_ES2_TEXTURE_WRAP_T:
      switch (s2d->wrap_t_) {
        case s2d_clamp_to_edge:   *params = (gl_es2_float)GL_ES2_CLAMP_TO_EDGE; break;
        case s2d_repeat:          *params = (gl_es2_float)GL_ES2_REPEAT; break;
        case s2d_mirrored_repeat: *params = (gl_es2_float)GL_ES2_MIRRORED_REPEAT; break;
      }
      break;
    case GL_ES2_TEXTURE_MAX_LEVEL:
      *params = (gl_es2_float)s2d->max_mipmap_level_;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetTexParameterfv(c, target, pname, params);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_log_GetTexParameterfv(c, target, pname, params);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetTexParameteriv)(gl_es2_enum target, gl_es2_enum pname, gl_es2_int *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_texture *tex;
  struct sampler_2d *s2d = NULL;
  switch (target) {
    case GL_ES2_TEXTURE_2D:
      tex = c->active_texture_units_[c->current_active_texture_unit_].texture_2d_;
      s2d = &tex->texture_2d_;
      break;
    case GL_ES2_TEXTURE_CUBE_MAP:
      tex = c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_;
      s2d = tex->texture_cube_maps_;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetTexParameteriv(c, target, pname, params);
      gl_es2_ctx_release(c);
      return;
  }

  switch (pname) {
    case GL_ES2_TEXTURE_MAG_FILTER:
      switch (s2d->mag_filter_) {
        case s2d_nearest:                *params = (gl_es2_int)GL_ES2_NEAREST; break;
        case s2d_linear:                 *params = (gl_es2_int)GL_ES2_LINEAR; break;
        case s2d_nearest_mipmap_nearest: *params = (gl_es2_int)GL_ES2_NEAREST_MIPMAP_NEAREST; break;
        case s2d_nearest_mipmap_linear:  *params = (gl_es2_int)GL_ES2_NEAREST_MIPMAP_LINEAR; break;
        case s2d_linear_mipmap_nearest:  *params = (gl_es2_int)GL_ES2_LINEAR_MIPMAP_NEAREST; break;
        case s2d_linear_mipmap_linear:   *params = (gl_es2_int)GL_ES2_LINEAR_MIPMAP_LINEAR; break;
      }
      break;
    case GL_ES2_TEXTURE_MIN_FILTER:
      switch (s2d->min_filter_) {
        case s2d_nearest:                *params = (gl_es2_int)GL_ES2_NEAREST; break;
        case s2d_linear:                 *params = (gl_es2_int)GL_ES2_LINEAR; break;
        case s2d_nearest_mipmap_nearest: *params = (gl_es2_int)GL_ES2_NEAREST_MIPMAP_NEAREST; break;
        case s2d_nearest_mipmap_linear:  *params = (gl_es2_int)GL_ES2_NEAREST_MIPMAP_LINEAR; break;
        case s2d_linear_mipmap_nearest:  *params = (gl_es2_int)GL_ES2_LINEAR_MIPMAP_NEAREST; break;
        case s2d_linear_mipmap_linear:   *params = (gl_es2_int)GL_ES2_LINEAR_MIPMAP_LINEAR; break;
      }
      break;
    case GL_ES2_TEXTURE_WRAP_S:
      switch (s2d->wrap_s_) {
        case s2d_clamp_to_edge:   *params = (gl_es2_int)GL_ES2_CLAMP_TO_EDGE; break;
        case s2d_repeat:          *params = (gl_es2_int)GL_ES2_REPEAT; break;
        case s2d_mirrored_repeat: *params = (gl_es2_int)GL_ES2_MIRRORED_REPEAT; break;
      }
      break;
    case GL_ES2_TEXTURE_WRAP_T:
      switch (s2d->wrap_t_) {
        case s2d_clamp_to_edge:   *params = (gl_es2_int)GL_ES2_CLAMP_TO_EDGE; break;
        case s2d_repeat:          *params = (gl_es2_int)GL_ES2_REPEAT; break;
        case s2d_mirrored_repeat: *params = (gl_es2_int)GL_ES2_MIRRORED_REPEAT; break;
      }
      break;
    case GL_ES2_TEXTURE_MAX_LEVEL:
      *params = (gl_es2_int)s2d->max_mipmap_level_;
      break;

    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetTexParameteriv(c, target, pname, params);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_log_GetTexParameteriv(c, target, pname, params);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetUniformfv)(gl_es2_uint program, gl_es2_int location, gl_es2_float *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_log_GetUniformfv(c, program, location, params);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_GetUniformfv(c, program, location, params);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, NULL, NULL);
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_log_GetUniformfv(c, program, location, params);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_log_GetUniformfv(c, program, location, params);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_GetUniformfv(c, program, location, params);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_GetUniformfv(c, program, location, params);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_float:*params = (gl_es2_float)*(float *)mem; break;
    case slrak_int:  *params = (gl_es2_float)*(int64_t *)mem; break;
    case slrak_bool: *params = (gl_es2_float)(!!*(uint8_t *)mem); break;
    case slrak_vec2: {
      params[0] = (gl_es2_float)((float *)mem)[0];
      params[1] = (gl_es2_float)((float *)mem)[1];
      break;
    }
    case slrak_vec3: {
      params[0] = (gl_es2_float)((float *)mem)[0];
      params[1] = (gl_es2_float)((float *)mem)[1];
      params[2] = (gl_es2_float)((float *)mem)[2];
      break;
    }
    case slrak_vec4: {
      params[0] = (gl_es2_float)((float *)mem)[0];
      params[1] = (gl_es2_float)((float *)mem)[1];
      params[2] = (gl_es2_float)((float *)mem)[2];
      params[3] = (gl_es2_float)((float *)mem)[3];
      break;
    }
    case slrak_bvec2: {
      params[0] = (gl_es2_float)!!((uint8_t *)mem)[0];
      params[1] = (gl_es2_float)!!((uint8_t *)mem)[1];
      break;
    }
    case slrak_bvec3: {
      params[0] = (gl_es2_float)!!((uint8_t *)mem)[0];
      params[1] = (gl_es2_float)!!((uint8_t *)mem)[1];
      params[2] = (gl_es2_float)!!((uint8_t *)mem)[2];
      break;
    }
    case slrak_bvec4: {
      params[0] = (gl_es2_float)!!((uint8_t *)mem)[0];
      params[1] = (gl_es2_float)!!((uint8_t *)mem)[1];
      params[2] = (gl_es2_float)!!((uint8_t *)mem)[2];
      params[3] = (gl_es2_float)!!((uint8_t *)mem)[3];
      break;
    }
    case slrak_ivec2: {
      params[0] = (gl_es2_float)((int64_t *)mem)[0];
      params[1] = (gl_es2_float)((int64_t *)mem)[1];
      break;
    }
    case slrak_ivec3: {
      params[0] = (gl_es2_float)((int64_t *)mem)[0];
      params[1] = (gl_es2_float)((int64_t *)mem)[1];
      params[2] = (gl_es2_float)((int64_t *)mem)[2];
      break;
    }
    case slrak_ivec4: {
      params[0] = (gl_es2_float)((int64_t *)mem)[0];
      params[1] = (gl_es2_float)((int64_t *)mem)[1];
      params[2] = (gl_es2_float)((int64_t *)mem)[2];
      params[3] = (gl_es2_float)((int64_t *)mem)[3];
      break;
    }
    case slrak_mat2: {
      int n;
      for (n = 0; n < 4; ++n) {
        params[n] = (gl_es2_float)((float *)mem)[n];
      }
      break;
    }
    case slrak_mat3: {
      int n;
      for (n = 0; n < 9; ++n) {
        params[n] = (gl_es2_float)((float *)mem)[n];
      }
      break;
    }
    case slrak_mat4: {
      int n;
      for (n = 0; n < 16; ++n) {
        params[n] = (gl_es2_float)((float *)mem)[n];
      }
      break;
    }
    case slrak_sampler2D: {
      *params = (gl_es2_float)*(int32_t *)mem; 
      break;
    }
    case slrak_samplerCube: {
      *params = (gl_es2_float)*(int32_t *)mem;
      break;
    }
    default: break;
  }
  gl_es2_log_GetUniformfv(c, program, location, params);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetUniformiv)(gl_es2_uint program, gl_es2_int location, gl_es2_int *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_log_GetUniformiv(c, program, location, params);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_GetUniformiv(c, program, location, params);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, NULL, NULL);
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_log_GetUniformiv(c, program, location, params);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_log_GetUniformiv(c, program, location, params);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_GetUniformiv(c, program, location, params);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_GetUniformiv(c, program, location, params);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_float:*params = (gl_es2_int)*(float *)mem; break;
    case slrak_int:  *params = (gl_es2_int)*(int64_t *)mem; break;
    case slrak_bool: *params = (gl_es2_int)(!!*(uint8_t *)mem); break;
    case slrak_vec2: {
      params[0] = (gl_es2_int)((float *)mem)[0];
      params[1] = (gl_es2_int)((float *)mem)[1];
      break;
    }
    case slrak_vec3: {
      params[0] = (gl_es2_int)((float *)mem)[0];
      params[1] = (gl_es2_int)((float *)mem)[1];
      params[2] = (gl_es2_int)((float *)mem)[2];
      break;
    }
    case slrak_vec4: {
      params[0] = (gl_es2_int)((float *)mem)[0];
      params[1] = (gl_es2_int)((float *)mem)[1];
      params[2] = (gl_es2_int)((float *)mem)[2];
      params[3] = (gl_es2_int)((float *)mem)[3];
      break;
    }
    case slrak_bvec2: {
      params[0] = (gl_es2_int)!!((uint8_t *)mem)[0];
      params[1] = (gl_es2_int)!!((uint8_t *)mem)[1];
      break;
    }
    case slrak_bvec3: {
      params[0] = (gl_es2_int)!!((uint8_t *)mem)[0];
      params[1] = (gl_es2_int)!!((uint8_t *)mem)[1];
      params[2] = (gl_es2_int)!!((uint8_t *)mem)[2];
      break;
    }
    case slrak_bvec4: {
      params[0] = (gl_es2_int)!!((uint8_t *)mem)[0];
      params[1] = (gl_es2_int)!!((uint8_t *)mem)[1];
      params[2] = (gl_es2_int)!!((uint8_t *)mem)[2];
      params[3] = (gl_es2_int)!!((uint8_t *)mem)[3];
      break;
    }
    case slrak_ivec2: {
      params[0] = (gl_es2_int)((int64_t *)mem)[0];
      params[1] = (gl_es2_int)((int64_t *)mem)[1];
      break;
    }
    case slrak_ivec3: {
      params[0] = (gl_es2_int)((int64_t *)mem)[0];
      params[1] = (gl_es2_int)((int64_t *)mem)[1];
      params[2] = (gl_es2_int)((int64_t *)mem)[2];
      break;
    }
    case slrak_ivec4: {
      params[0] = (gl_es2_int)((int64_t *)mem)[0];
      params[1] = (gl_es2_int)((int64_t *)mem)[1];
      params[2] = (gl_es2_int)((int64_t *)mem)[2];
      params[3] = (gl_es2_int)((int64_t *)mem)[3];
      break;
    }
    case slrak_mat2: {
      int n;
      for (n = 0; n < 4; ++n) {
        params[n] = (gl_es2_int)((float *)mem)[n];
      }
      break;
    }
    case slrak_mat3: {
      int n;
      for (n = 0; n < 9; ++n) {
        params[n] = (gl_es2_int)((float *)mem)[n];
      }
      break;
    }
    case slrak_mat4: {
      int n;
      for (n = 0; n < 16; ++n) {
        params[n] = (gl_es2_int)((float *)mem)[n];
      }
      break;
    }
    case slrak_sampler2D: {
      *params = (gl_es2_int)*(int32_t *)mem; 
      break;
    }
    case slrak_samplerCube: {
      *params = (gl_es2_int)*(int32_t *)mem;
      break;
    }
    default: break;
  }
  gl_es2_log_GetUniformiv(c, program, location, params);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC gl_es2_int GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetUniformLocation)(gl_es2_uint program, const gl_es2_char *name) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_log_GetUniformLocation(c, program, name, -1);
    gl_es2_ctx_release(c);
    return -1;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_GetUniformLocation(c, program, name, -1);
    gl_es2_ctx_release(c);
    return -1;
  }
  if (!c->allow_internals_ && !strncmp(name, "gl_", 3)) {
    gl_es2_log_GetUniformLocation(c, program, name, -1);
    gl_es2_ctx_release(c);
    return -1;
  }
  int r;
  size_t location = SIZE_MAX;
  r = sl_uniform_get_named_location(&prog->program_.uniforms_, name, &location);
  if (r == SL_ERR_INVALID_ARG) {
    /* No corresponding uniform was found. */
    gl_es2_log_GetUniformLocation(c, program, name, -1);
    gl_es2_ctx_release(c);
    return -1;
  }
  gl_es2_log_GetUniformLocation(c, program, name, (gl_es2_int)location);
  gl_es2_ctx_release(c);
  return (gl_es2_int)location;
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetVertexAttribfv)(gl_es2_uint index, gl_es2_enum pname, gl_es2_float *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  if (index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_log_GetVertexAttribfv(c, index, pname, params);
    gl_es2_ctx_release(c);
    return;
  }
  struct attrib *ab = c->attribs_.attribs_ + index;

  switch (pname) {
    case GL_ES2_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING: {
      if (!ab->buf_) {
        *params = (float)0;
        gl_es2_log_GetVertexAttribfv(c, index, pname, params);
        gl_es2_ctx_release(c);
        return;
      }
      /* All buffers are a struct data_buffer sitting as a "struct data_buffer buf_"
       * field in an gl_es2_buffer structure; use that to revert from the buf_ to the
       * gl_es2_buffer that contains it.
       * NOTE: this is fragile and will implode if, for whatever reason, we stray
       *       and start using data_buffer structs outside of a gl_es2_buffer. 
       * NOTE2: If you have problems with it here, you're going to have problems with it at glGetVertexAttribiv!!*/
      uintptr_t offset_to_buf_field = (uintptr_t)&(((struct gl_es2_buffer *)0)->buf_);
      struct gl_es2_buffer *gl_buf = (struct gl_es2_buffer *)(((char *)ab->buf_) - offset_to_buf_field);

      *params = (float)gl_buf->no_.name_;
      break;
    }
    case GL_ES2_VERTEX_ATTRIB_ARRAY_ENABLED:
      *params = (float)(ab->enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_VERTEX_ATTRIB_ARRAY_SIZE:
      *params = (float)(ab->size_);
      break;
    case GL_ES2_VERTEX_ATTRIB_ARRAY_STRIDE:
      *params = (float)(ab->api_stride_);
      break;
    case GL_ES2_VERTEX_ATTRIB_ARRAY_TYPE:
      switch (ab->data_type_) {
        case ADT_BYTE:
          *params = (float)GL_ES2_BYTE;
          break;
        case ADT_UNSIGNED_BYTE:
          *params = (float)GL_ES2_UNSIGNED_BYTE;
          break;
        case ADT_SHORT:
          *params = (float)GL_ES2_SHORT;
          break;
        case ADT_UNSIGNED_SHORT:
          *params = (float)GL_ES2_UNSIGNED_SHORT;
          break;
        case ADT_INT:
          *params = (float)GL_ES2_INT;
          break;
        case ADT_UNSIGNED_INT:
          *params = (float)GL_ES2_UNSIGNED_INT;
          break;
        case ADT_FIXED:
          *params = (float)GL_ES2_FIXED;
          break;
        case ADT_FLOAT:
          *params = (float)GL_ES2_FLOAT;
          break;
      }
      break;
    case GL_ES2_VERTEX_ATTRIB_ARRAY_NORMALIZED:
      *params = (float)(ab->normalize_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_CURRENT_VERTEX_ATTRIB:
      params[0] = ab->generic_values_[0];
      params[1] = ab->generic_values_[1];
      params[2] = ab->generic_values_[2];
      params[3] = ab->generic_values_[3];
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetVertexAttribfv(c, index, pname, params);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_log_GetVertexAttribfv(c, index, pname, params);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetVertexAttribiv)(gl_es2_uint index, gl_es2_enum pname, gl_es2_int *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  if (index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_log_GetVertexAttribiv(c, index, pname, params);
    gl_es2_ctx_release(c);
    return;
  }
  struct attrib *ab = c->attribs_.attribs_ + index;

  switch (pname) {
    case GL_ES2_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING: {
      if (!ab->buf_) {
        *params = 0;
        gl_es2_ctx_release(c);
        gl_es2_log_GetVertexAttribiv(c, index, pname, params);
        return;
      }
      /* All buffers are a struct data_buffer sitting as a "struct data_buffer buf_"
       * field in an gl_es2_buffer structure; use that to revert from the buf_ to the
       * gl_es2_buffer that contains it.
       * NOTE: this is fragile and will implode if, for whatever reason, we stray
       *       and start using data_buffer structs outside of a gl_es2_buffer.
       * NOTE2: If you have problems with it here, you're going to have problems with it at glGetVertexAttribfv!!*/
      uintptr_t offset_to_buf_field = (uintptr_t)&(((struct gl_es2_buffer *)0)->buf_);
      struct gl_es2_buffer *gl_buf = (struct gl_es2_buffer *)(((char *)ab->buf_) - offset_to_buf_field);

      *params = (gl_es2_int)gl_buf->no_.name_;
      break;
    }
    case GL_ES2_VERTEX_ATTRIB_ARRAY_ENABLED:
      *params = (gl_es2_int)(ab->enabled_ ? GL_ES2_TRUE : GL_ES2_FALSE);
      break;
    case GL_ES2_VERTEX_ATTRIB_ARRAY_SIZE:
      *params = (gl_es2_int)(ab->size_);
      break;
    case GL_ES2_VERTEX_ATTRIB_ARRAY_STRIDE:
      *params = (gl_es2_int)(ab->api_stride_);
      break;
    case GL_ES2_VERTEX_ATTRIB_ARRAY_TYPE:
      switch (ab->data_type_) {
        case ADT_BYTE:
          *params = GL_ES2_BYTE;
          break;
        case ADT_UNSIGNED_BYTE:
          *params = GL_ES2_UNSIGNED_BYTE;
          break;
        case ADT_SHORT:
          *params = GL_ES2_SHORT;
          break;
        case ADT_UNSIGNED_SHORT:
          *params = GL_ES2_UNSIGNED_SHORT;
          break;
        case ADT_INT:
          *params = GL_ES2_INT;
          break;
        case ADT_UNSIGNED_INT:
          *params = GL_ES2_UNSIGNED_INT;
          break;
        case ADT_FIXED:
          *params = GL_ES2_FIXED;
          break;
        case ADT_FLOAT:
          *params = GL_ES2_FLOAT;
          break;
      }
      break;
    case GL_ES2_VERTEX_ATTRIB_ARRAY_NORMALIZED:
      *params = ab->normalize_ ? GL_ES2_TRUE : GL_ES2_FALSE;
      break;
    case GL_ES2_CURRENT_VERTEX_ATTRIB:
      params[0] = (gl_es2_int)ab->generic_values_[0];
      params[1] = (gl_es2_int)ab->generic_values_[1];
      params[2] = (gl_es2_int)ab->generic_values_[2];
      params[3] = (gl_es2_int)ab->generic_values_[3];
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetVertexAttribiv(c, index, pname, params);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_log_GetVertexAttribiv(c, index, pname, params);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(GetVertexAttribPointerv)(gl_es2_uint index, gl_es2_enum pname, void **pointer) {
  struct gl_es2_context *c = gl_es2_ctx();
  if (index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_log_GetVertexAttribPointerv(c, index, pname, pointer);
    gl_es2_ctx_release(c);
    return;
  }

  struct attrib *ab = c->attribs_.attribs_ + index;

  switch (pname) {
    case GL_ES2_VERTEX_ATTRIB_ARRAY_POINTER:
      *pointer = ab->ptr_;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_GetVertexAttribPointerv(c, index, pname, pointer);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_log_GetVertexAttribPointerv(c, index, pname, pointer);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Hint)(gl_es2_enum target, gl_es2_enum mode) {
  struct gl_es2_context *c = gl_es2_ctx(); /* lock because set_gl_err() won't */
  switch (target) {
    case GL_ES2_GENERATE_MIPMAP_HINT:
      switch (mode) {
        case GL_ES2_FASTEST:
        case GL_ES2_NICEST:
        case GL_ES2_DONT_CARE:
          /* Thank you for this valid hint. */
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_log_Hint(c, target, mode);
          gl_es2_ctx_release(c);
          return;
      }
      c->generate_mipmap_hint_ = mode;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_Hint(c, target, mode);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_log_Hint(c, target, mode);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC gl_es2_boolean GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(IsBuffer)(gl_es2_uint buffer) {
  struct gl_es2_context *c = gl_es2_ctx();
  if (!buffer) {
    gl_es2_log_IsBuffer(c, buffer, GL_ES2_FALSE);
    gl_es2_ctx_release(c);
    return GL_ES2_FALSE;
  }
  /* Note: a name returned by glGenBuffers but not yet associated, is not the name of a buffer object. Consequently,
   * we must use the buffer named object table buffer_not_ and not the ref-range allocator buffer_rra_ to perform this
   * check */
  if (not_find(&c->buffer_not_, buffer)) {
    gl_es2_log_IsBuffer(c, buffer, GL_ES2_TRUE);
    gl_es2_ctx_release(c);
    return GL_ES2_TRUE;
  }
  gl_es2_log_IsBuffer(c, buffer, GL_ES2_FALSE);
  gl_es2_ctx_release(c);
  return GL_ES2_FALSE;
}

GL_ES2_DECL_SPEC gl_es2_boolean GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(IsEnabled)(gl_es2_enum cap) {
  struct gl_es2_context *c = gl_es2_ctx();
  int result = 0;

  switch (cap) {
    case GL_ES2_BLEND:
      result = c->is_blend_enabled_;
      break;
    case GL_ES2_CULL_FACE:
      result = c->is_culling_enabled_;
      break;
    case GL_ES2_DEPTH_TEST:
      result = c->is_depth_test_enabled_;
      break;
    case GL_ES2_DITHER:
      result = c->is_dither_enabled_;
      break;
    case GL_ES2_POLYGON_OFFSET_FILL:
      result = c->is_polygon_offset_fill_enabled_;
      break;
    case GL_ES2_SAMPLE_ALPHA_TO_COVERAGE:
      result = c->is_sample_alpha_to_coverage_enabled_;
      break;
    case GL_ES2_SAMPLE_COVERAGE:
      result = c->is_sample_coverage_enabled_;
      break;
    case GL_ES2_SCISSOR_TEST:
      result = c->is_scissor_test_enabled_;
      break;
    case GL_ES2_STENCIL_TEST:
      result = c->is_stencil_test_enabled_;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_log_IsEnabled(c, cap, GL_ES2_FALSE);
      gl_es2_ctx_release(c);
      return 0;
  }

  gl_es2_log_IsEnabled(c, cap, result ? GL_ES2_TRUE : GL_ES2_FALSE);
  gl_es2_ctx_release(c);
  return result ? GL_ES2_TRUE : GL_ES2_FALSE;
}

GL_ES2_DECL_SPEC gl_es2_boolean GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(IsFramebuffer)(gl_es2_uint framebuffer) {
  struct gl_es2_context *c = gl_es2_ctx();
  if (!framebuffer) {
    gl_es2_log_IsFramebuffer(c, framebuffer, GL_ES2_FALSE);
    gl_es2_ctx_release(c);
    return GL_ES2_FALSE;
  }
  /* Note: a name returned by glGenFramebuffers but not yet associated, is not the name of a framebuffer object. 
   * Consequently, we must use the framebuffer named object table framebuffer_not_ and not the ref-range allocator 
   * framebuffer_rra_ to perform this check */
  if (not_find(&c->framebuffer_not_, framebuffer)) {
    gl_es2_log_IsFramebuffer(c, framebuffer, GL_ES2_TRUE);
    gl_es2_ctx_release(c);
    return GL_ES2_TRUE;
  }
  gl_es2_log_IsFramebuffer(c, framebuffer, GL_ES2_FALSE);

  gl_es2_ctx_release(c);
  return GL_ES2_FALSE;
}

GL_ES2_DECL_SPEC gl_es2_boolean GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(IsProgram)(gl_es2_uint program) {
  struct gl_es2_context *c = gl_es2_ctx();
  if (!program) {
    gl_es2_log_IsProgram(c, program, GL_ES2_FALSE);
    gl_es2_ctx_release(c);
    return GL_ES2_FALSE;
  }
  if (not_find(&c->program_not_, program)) {
    gl_es2_log_IsProgram(c, program, GL_ES2_TRUE);
    gl_es2_ctx_release(c);
    return GL_ES2_TRUE;
  }
  gl_es2_log_IsProgram(c, program, GL_ES2_FALSE);
  gl_es2_ctx_release(c);
  return GL_ES2_FALSE;
}

GL_ES2_DECL_SPEC gl_es2_boolean GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(IsRenderbuffer)(gl_es2_uint renderbuffer) {
  struct gl_es2_context *c = gl_es2_ctx();
  if (!renderbuffer) {
    gl_es2_log_IsRenderbuffer(c, renderbuffer, GL_ES2_FALSE);
    gl_es2_ctx_release(c);
    return GL_ES2_FALSE;
  }
  /* Note: a name returned by glGenRenderbuffers but not yet associated, is not the name of a renderbuffer object.
   * Consequently, we must use the renderbuffer named object table renderbuffer_not_ and not the ref-range allocator
   * renderbuffer_rra_ to perform this check */
  if (not_find(&c->renderbuffer_not_, renderbuffer)) {
    gl_es2_log_IsRenderbuffer(c, renderbuffer, GL_ES2_TRUE);
    gl_es2_ctx_release(c);
    return GL_ES2_TRUE;
  }
  gl_es2_log_IsRenderbuffer(c, renderbuffer, GL_ES2_FALSE);
  gl_es2_ctx_release(c);
  return GL_ES2_FALSE;
}

GL_ES2_DECL_SPEC gl_es2_boolean GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(IsShader)(gl_es2_uint shader) {
  struct gl_es2_context *c = gl_es2_ctx();
  if (!shader) {
    gl_es2_log_IsShader(c, shader, GL_ES2_FALSE);
    gl_es2_ctx_release(c);
    return GL_ES2_FALSE;
  }
  if (not_find(&c->shader_not_, shader)) {
    gl_es2_log_IsShader(c, shader, GL_ES2_TRUE);
    gl_es2_ctx_release(c);
    return GL_ES2_TRUE;
  }
  gl_es2_log_IsShader(c, shader, GL_ES2_FALSE);
  gl_es2_ctx_release(c);
  return GL_ES2_FALSE;
}

GL_ES2_DECL_SPEC gl_es2_boolean GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(IsTexture)(gl_es2_uint texture) {
  struct gl_es2_context *c = gl_es2_ctx();
  if (!texture) {
    gl_es2_log_IsTexture(c, texture, GL_ES2_FALSE);
    gl_es2_ctx_release(c);
    return GL_ES2_FALSE;
  }
  /* Note: a name returned by glGenTextures but not yet associated, is not the name of a texture object.
   * Consequently, we must use the texture named object table texture_not_ and not the ref-range allocator
   * texture_rra_ to perform this check */
  if (not_find(&c->texture_not_, texture)) {
    gl_es2_log_IsTexture(c, texture, GL_ES2_TRUE);
    gl_es2_ctx_release(c);
    return GL_ES2_TRUE;
  }
  gl_es2_log_IsTexture(c, texture, GL_ES2_FALSE);
  gl_es2_ctx_release(c);
  return GL_ES2_FALSE;
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(LineWidth)(gl_es2_float width) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_LineWidth(c, width);
  /* GLES2 2.19.3: INVALID_VALUE if width is less than or equal to 0. Only width
   * 1 is guaranteed to be supported; the rasterizer draws 1-pixel lines and the
   * stored value is reported back by glGetFloatv(GL_LINE_WIDTH). */
  if (!(width > 0.f)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  c->line_width_ = width;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(LinkProgram)(gl_es2_uint program) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_LinkProgram(c, program);

  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_ctx_release(c);
    return;
  }

  prog->program_.gl_last_link_status_ = 0;

  sl_info_log_clear(&prog->program_.log_);

  int r;
  r = sl_program_link(&prog->program_);
  switch (r) {
    case SL_ERR_INVALID_ARG:
      /* Some link failure ; however that's not something we set an error for. */
      break;
    case SL_ERR_INTERNAL:
      dx_error(&prog->program_.log_.dx_, "An internal error occurred\n");
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_NO_MEM:
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_OK:
      release_program_linked_shaders(prog);
      acquire_program_linked_shaders(prog);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(PixelStorei)(gl_es2_enum pname, gl_es2_int param) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_PixelStorei(c, pname, param);

  switch (pname) {
    case GL_ES2_PACK_ALIGNMENT:
    case GL_ES2_UNPACK_ALIGNMENT:
      switch (param) {
        case 1:
        case 2:
        case 4:
        case 8:
          /* valid alignment */
          break;
        default:
          set_gl_err(GL_ES2_INVALID_VALUE);
          gl_es2_ctx_release(c);
          return;
      }
      if (pname == GL_ES2_PACK_ALIGNMENT) {
        c->pack_alignment_ = (int)param;
      }
      else {
        c->unpack_alignment_ = (int)param;
      }
      break;
    case GL_ES2_UNPACK_PREMULTIPLY_ALPHA_WEBGL:
      c->unpack_premultiply_alpha_ = (param != 0);
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(PolygonOffset)(gl_es2_float factor, gl_es2_float units) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_PolygonOffset(c, factor, units);
  c->polygon_offset_factor_ = factor;
  c->polygon_offset_units_ = units;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(ReadPixels)(gl_es2_int x, gl_es2_int y, gl_es2_sizei width, gl_es2_sizei height, gl_es2_enum format, gl_es2_enum type, void *pixels) {
  struct gl_es2_context *c = gl_es2_ctx();

  if (gl_es2_framebuffer_complete != gl_es2_framebuffer_check_completeness(c->framebuffer_)) {
    set_gl_err(GL_ES2_INVALID_FRAMEBUFFER_OPERATION);
    gl_es2_log_ReadPixels(c, x, y, width, height, format, type, pixels);
    gl_es2_ctx_release(c);
    return;
  }

  /* Make sure deferred GPU output is in the CPU-side color buffer we read. */
  if (c->backend_ && c->backend_->flush_) {
    c->backend_->flush_(c->backend_);
  }

  if ((width < 0) || (height < 0)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_log_ReadPixels(c, x, y, width, height, format, type, pixels);
    gl_es2_ctx_release(c);
    return;
  }

  if ((format == GL_ES2_DEPTH_COMPONENT) &&
      !((type == GL_ES2_UNSIGNED_SHORT) || (type == GL_ES2_UNSIGNED_INT))) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_log_ReadPixels(c, x, y, width, height, format, type, pixels);
    gl_es2_ctx_release(c);
    return;
  }
  else if (format == GL_ES2_DEPTH_COMPONENT) {
    /* Depth buffer access to either 16 bit or 32 bit destination, handle directly as special case
     * Note that this is not an officially supported use case of glReadPixels() but something we really
     * want to get at for debugging purposes instead. */
    void *db_data = NULL;
    size_t db_stride = 0;

    gl_es2_framebuffer_attachment_raw_ptr(&c->framebuffer_->depth_attachment_, &db_data, &db_stride);

    int num_src_bytes = 0;
    int num_dst_bytes = 0;
    switch (c->framebuffer_->depth_attachment_.kind_) {
      case gl_es2_faot_renderbuffer:
        switch (c->framebuffer_->depth_attachment_.v_.rb_->format_) {
          case gl_es2_renderbuffer_format_depth16:
            num_src_bytes = 2;
            break;
          case gl_es2_renderbuffer_format_depth32:
            num_src_bytes = 4;
            break;
          default: break;
        }
        break;
      case gl_es2_faot_texture: {
        struct sampler_2d *s2d = NULL;
        switch (c->framebuffer_->depth_attachment_.v_.tex_->kind_) {
          case gl_es2_texture_2d:
            s2d = &c->framebuffer_->depth_attachment_.v_.tex_->texture_2d_;
            break;
          case gl_es2_texture_cube_map:
            s2d = c->framebuffer_->depth_attachment_.v_.tex_->texture_cube_maps_ + c->framebuffer_->depth_attachment_.cube_map_face_;
            break;
          default: break;
        }
        if (!s2d || (c->framebuffer_->depth_attachment_.level_ >= s2d->num_maps_)) {
          set_gl_err(GL_ES2_INVALID_OPERATION);
          gl_es2_log_ReadPixels(c, x, y, width, height, format, type, pixels);
          gl_es2_ctx_release(c);
          return;
        }
        /* Known limitation, not a forgotten bug: GL_OES_depth_texture is not
         * implemented (see LIMITATIONS.md). A real implementation would define
         * an additional component type here, for the depth format; until then
         * this just accepts the component it finds. */
        num_src_bytes = (int) gl_es2_format_bytes_for_components(s2d->mipmaps_[c->framebuffer_->depth_attachment_.level_].components_);
        break;
      }
      default: break;
    }
    switch (type) {
      case GL_ES2_UNSIGNED_BYTE:
        num_dst_bytes = 1;
        break;
      case GL_ES2_UNSIGNED_SHORT:
        num_dst_bytes = 2;
        break;
      case GL_ES2_UNSIGNED_INT:
        num_dst_bytes = 4;
        break;
    }
    uint8_t *src_ptr = ((uint8_t *)db_data) +
                       ((size_t)gl_es2_framebuffer_get_bitmap_row_num(c->framebuffer_, y)) * db_stride +
                       ((size_t)x) * (size_t)num_src_bytes;
    uint8_t *dst_ptr = (uint8_t *)pixels;
    size_t db_stride_going_up = (size_t)-(intptr_t)db_stride; /* two's complement, this'll work, cast to prevent signed/unsigned warnings on - */
    size_t dst_stride = ((width * num_dst_bytes) + (size_t)c->pack_alignment_ - 1) & ~(((size_t)c->pack_alignment_) - 1);
    size_t row, col;
    for (row = 0; row < height; ++row) {
      uint8_t *start_of_row_dst_ptr = dst_ptr;
      uint8_t *start_of_row_src_ptr = src_ptr;
      for (col = 0; col < width; ++col) {
        uint32_t v = 0;
        switch (num_src_bytes) {
          case 1:
            v = *src_ptr++;
            v |= v << 8;
            v |= v << 16;
            break;
          case 2:
            v = *(uint16_t *)src_ptr;
            src_ptr += 2;
            v |= v << 16;
            break;
          case 3:
            /* go big endian for 24 bit depth buffer */
            v = (((uint32_t)src_ptr[0]) << 16)
              | (((uint32_t)src_ptr[1]) << 8)
              |  ((uint32_t)src_ptr[2]);
            src_ptr += 3;
            v = (v << 8) | (v >> 16);
            break;
          case 4:
            v = *(uint32_t *)src_ptr;
            src_ptr += 4;
            break;
        }
        switch (type) {
          case GL_ES2_UNSIGNED_BYTE:
            *(uint8_t *)dst_ptr = (uint8_t)(v >> 24);
            break;
          case GL_ES2_UNSIGNED_SHORT:
            *(uint16_t *)dst_ptr = (uint16_t)(v >> 16);
            dst_ptr += 2;
            break;
          case GL_ES2_UNSIGNED_INT:
            *(uint32_t *)dst_ptr = v;
            dst_ptr += 4;
            break;
        }
      }
      dst_ptr = start_of_row_dst_ptr + dst_stride;
      src_ptr = start_of_row_src_ptr + db_stride_going_up;
    }
    gl_es2_log_ReadPixels(c, x, y, width, height, format, type, pixels);
    gl_es2_ctx_release(c);
    return;
  }
  gl_es2_enum readback_err;
  readback_err = gl_es2_format_readback_error(format, type);
  if (readback_err != GL_ES2_NO_ERROR) {
    set_gl_err(readback_err);
    gl_es2_log_ReadPixels(c, x, y, width, height, format, type, pixels);
    gl_es2_ctx_release(c);
    return;
  }

  const struct gl_es2_transfer_row *transfer_row;
  transfer_row = gl_es2_format_for_transfer(format, type);
  if (!transfer_row) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_log_ReadPixels(c, x, y, width, height, format, type, pixels);
    gl_es2_ctx_release(c);
    return;
  }
  size_t bytes_per_pixel = transfer_row->bytes_per_pixel_;
  enum blitter_format blit_dst_format = transfer_row->blit_format_;

  size_t bytes_per_row = bytes_per_pixel * (size_t)width;
  size_t dst_stride = (bytes_per_row + (size_t)c->pack_alignment_ - 1) & ~(((size_t)c->pack_alignment_) - 1);

  void *fb_data = NULL;
  size_t fb_stride = 0;

  gl_es2_framebuffer_attachment_raw_ptr(&c->framebuffer_->color_attachment0_, &fb_data, &fb_stride);

  /* framebuffer pointer to last row, stride negative (so increasing Y goes back in memory) */
  int bottom_row = gl_es2_framebuffer_get_bitmap_row_num(c->framebuffer_, 0);
  void *fb_data_bottom_left = ((char *)fb_data) + ((size_t)bottom_row) * fb_stride;
  size_t fb_stride_going_up = (size_t)-(intptr_t)fb_stride; /* two's complement, this'll work, cast to prevent signed/unsigned warnings on - */

  blitter_blit_format(pixels, blit_dst_format, fb_data_bottom_left, blit_format_rgba, dst_stride, 0, 0, fb_stride_going_up, x, y, width, height);

  /* A color buffer whose format has no alpha channel reads as opaque, but the
   * blit above copied the stored alpha byte through. Overwrite it with 1
   * before the format-specific masking below (which drops or zeroes alpha for
   * GL_RGB and GL_ALPHA readbacks). */
  if (!gl_es2_framebuffer_attachment_color_has_alpha(&c->framebuffer_->color_attachment0_)) {
    switch (format) {
      case GL_ES2_ALPHA:
        if (type == GL_ES2_UNSIGNED_BYTE)
          blitter_blit_apply_mask8(pixels, dst_stride, 0xFF, 0xFF, 0, 0, width, height);
        break;
      case GL_ES2_RGBA:
        switch (type) {
          case GL_ES2_UNSIGNED_BYTE:
            blitter_blit_apply_mask32(pixels, dst_stride, 0xFF000000u, 0xFF000000u, 0, 0, width, height);
            break;
          case GL_ES2_UNSIGNED_SHORT_4_4_4_4:
            blitter_blit_apply_mask16(pixels, dst_stride, 0x000F, 0x000F, 0, 0, width, height);
            break;
          case GL_ES2_UNSIGNED_SHORT_5_5_5_1:
            blitter_blit_apply_mask16(pixels, dst_stride, 0x0001, 0x0001, 0, 0, width, height);
            break;
        }
        break;
      default:
        break;
    }
  }

  /* Check if we need to mask anything */
  switch (format) {
    case GL_ES2_ALPHA:
      /* mask out RGB to zero */
      switch (type) {
        case GL_ES2_UNSIGNED_BYTE:
          /* no need to mask, result was just alpha bytes */
          break;
        case GL_ES2_UNSIGNED_SHORT_5_6_5:
          /* Set everything to 0; there is no alpha channel yet everything else is 0 */
          blitter_blit_apply_mask16(pixels, dst_stride, 0xFFFF, 0x0000, 0, 0, width, height);
          break;
        case GL_ES2_UNSIGNED_SHORT_4_4_4_4:
          /* Clear everything but the alpha channel */
          blitter_blit_apply_mask16(pixels, dst_stride, 0xFFF0, 0x0000, 0, 0, width, height);
          break;
        case GL_ES2_UNSIGNED_SHORT_5_5_5_1:
          /* Clear everything but the alpha bit */
          blitter_blit_apply_mask16(pixels, dst_stride, 0xFFFE, 0x0000, 0, 0, width, height);
          break;
      }
    case GL_ES2_RGB:
      /* mask out alpha to zero */
      switch (type) {
        case GL_ES2_UNSIGNED_BYTE:
          /* no need to mask, result was just RGB bytes, no alpha channel */
          break;
        case GL_ES2_UNSIGNED_SHORT_5_6_5:
          /* Set alpha to 0; but there is no alpha so we're done */
          break;
        case GL_ES2_UNSIGNED_SHORT_4_4_4_4:
          /* Clear alpha channel */
          blitter_blit_apply_mask16(pixels, dst_stride, 0x000F, 0x0000, 0, 0, width, height);
          break;
        case GL_ES2_UNSIGNED_SHORT_5_5_5_1:
          /* Clear the alpha bit */
          blitter_blit_apply_mask16(pixels, dst_stride, 0x0001, 0x0000, 0, 0, width, height);
          break;
      }
      break;
    case GL_ES2_RGBA:
      /* nothing to mask, keep all the bits */
      break;
  }
  gl_es2_log_ReadPixels(c, x, y, width, height, format, type, pixels);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(ReleaseShaderCompiler)(void) {
  /* The hint is taken ... and ignored. */
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_ReleaseShaderCompiler(c);
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(RenderbufferStorage)(gl_es2_enum target, gl_es2_enum internalformat, gl_es2_sizei width, gl_es2_sizei height) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_RenderbufferStorage(c, target, internalformat, width, height);
  if (target != GL_ES2_RENDERBUFFER) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  if (!c->renderbuffer_) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  if ((width < 0) || (height < 0)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  if ((width > GL_ES2_IMPL_MAX_RENDERBUFFER_SIZE) || (height > GL_ES2_IMPL_MAX_RENDERBUFFER_SIZE)) {
    /* ES 2.0 v2.0.25 4.4.3: width or height is greater than the value of
     * GL_MAX_RENDERBUFFER_SIZE. The bound is exclusive. */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  const struct gl_es2_renderbuffer_format_row *renderbuffer_row;
  renderbuffer_row = gl_es2_format_for_renderbuffer(internalformat);
  if (!renderbuffer_row) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  enum gl_es2_renderbuffer_format actual_format = renderbuffer_row->format_;
  int r;
  r = gl_es2_renderbuffer_storage(c->renderbuffer_, actual_format, width, height);
  switch (r) {
    case SL_ERR_INVALID_ARG:
    case SL_ERR_OVERFLOW:
    case SL_ERR_INTERNAL:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_NO_MEM:
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
  }
  c->renderbuffer_->internal_format_ = internalformat;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(SampleCoverage)(gl_es2_float value, gl_es2_boolean invert) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_SampleCoverage(c, value, invert);
  if (value < 0.f) value = 0.f;
  if (value > 1.f) value = 1.f;
  c->sample_coverage_value_ = value;
  c->sample_coverage_invert_ = invert ? 1 : 0;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Scissor)(gl_es2_int x, gl_es2_int y, gl_es2_sizei width, gl_es2_sizei height) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Scissor(c, x, y, width, height);
  if ((width < 0) || (height < 0)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  /* Some more sanity checking beyond the spec, so we can feed it into internals without too much hassle */

  /* can it fit our 32 bit numbers.. */
  if ((width > INT32_MAX) ||
      (height > INT32_MAX) ||
      (x > INT32_MAX) ||
      (x < INT32_MIN) ||
      (y > INT32_MAX) ||
      (y < INT32_MIN)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  /* do the extents not exceed our 32 bit numbers... */
  int32_t w32 = (int32_t)width;
  int32_t h32 = (int32_t)height;

  /* width and height guaranteed positive; so only need to check overflow */
  int32_t x32 = w32 + x;
  int32_t y32 = h32 + y;
  if ((x32 < x) ||
      (y32 < y)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  c->scissor_left_ = x;
  c->scissor_bottom_counted_from_bottom_ = y;
  c->scissor_width_ = width;
  c->scissor_height_ = height;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(ShaderBinary)(gl_es2_sizei count, const gl_es2_uint *shaders, gl_es2_enum binaryformat, const void *binary, gl_es2_sizei length) {
  struct gl_es2_context *c = gl_es2_ctx(); /* we lock because set_gl_err won't */
  gl_es2_log_ShaderBinary(c, count, shaders, binaryformat, binary, length);
  /* The shim supports no shader binary formats (GL_NUM_SHADER_BINARY_FORMATS is
   * 0), so every binaryformat is "not a supported format returned in
   * GL_SHADER_BINARY_FORMATS" - GL_INVALID_ENUM. A negative count or length is
   * GL_INVALID_VALUE, which is checked first. Verified against Mesa llvmpipe,
   * which reports GL_INVALID_VALUE for a negative n/length and GL_INVALID_ENUM
   * for any binaryformat, including format 0. */
  if ((count < 0) || (length < 0)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
  }
  else {
    set_gl_err(GL_ES2_INVALID_ENUM);
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(ShaderSource)(gl_es2_uint shader, gl_es2_sizei count, const gl_es2_char *const *string, const gl_es2_int *length) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_ShaderSource(c, shader, count, string, length);
  struct gl_es2_shader *shad = gl_es2_context_get_shader(c, shader);
  if (!shad) {
    set_bad_shader_error(c, shader);
    gl_es2_ctx_release(c);
    return;
  }
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  /* guarantee that sizeof(gl_es2_int) == sizeof(int), that is to say, that we can pass the array
   * (poor man's compile time assert) */
  char check_gl_es2_int_is_an_int[1 - 2 * !(sizeof(gl_es2_int) == sizeof(int))];
  (void)check_gl_es2_int_is_an_int; /* dismiss unreferenced local variable */
  r = sl_shader_set_source(&shad->shader_, count, (const char * const *)string, length);
  switch (r) {
    case SL_ERR_INVALID_ARG:
    case SL_ERR_OVERFLOW:
      set_gl_err(GL_ES2_INVALID_VALUE);
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_INTERNAL:
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_NO_MEM:
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    case SL_ERR_OK:
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(StencilFunc)(gl_es2_enum func, gl_es2_int ref, gl_es2_uint mask) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_StencilFunc(c, func, ref, mask);
  primitive_assembly_stencil_func_t stencil_func;
  switch (func) {
    case GL_ES2_NEVER:    stencil_func = PASF_NEVER; break;
    case GL_ES2_LESS:     stencil_func = PASF_LESS; break;
    case GL_ES2_LEQUAL:   stencil_func = PASF_LEQUAL; break;
    case GL_ES2_GREATER:  stencil_func = PASF_GREATER; break;
    case GL_ES2_GEQUAL:   stencil_func = PASF_GEQUAL; break;
    case GL_ES2_EQUAL:    stencil_func = PASF_EQUAL; break;
    case GL_ES2_NOTEQUAL: stencil_func = PASF_NOTEQUAL; break;
    case GL_ES2_ALWAYS:   stencil_func = PASF_ALWAYS; break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }

  c->stencil_func_ = stencil_func;
  c->stencil_func_ref_ = (uint32_t)ref;
  c->stencil_func_mask_ = (uint32_t)mask;
  c->stencil_back_func_ = stencil_func;
  c->stencil_back_func_ref_ = (uint32_t)ref;
  c->stencil_back_func_mask_ = (uint32_t)mask;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(StencilFuncSeparate)(gl_es2_enum face, gl_es2_enum func, gl_es2_int ref, gl_es2_uint mask) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_StencilFuncSeparate(c, face, func, ref, mask);
  primitive_assembly_stencil_func_t stencil_func;
  switch (func) {
    case GL_ES2_NEVER:    stencil_func = PASF_NEVER; break;
    case GL_ES2_LESS:     stencil_func = PASF_LESS; break;
    case GL_ES2_LEQUAL:   stencil_func = PASF_LEQUAL; break;
    case GL_ES2_GREATER:  stencil_func = PASF_GREATER; break;
    case GL_ES2_GEQUAL:   stencil_func = PASF_GEQUAL; break;
    case GL_ES2_EQUAL:    stencil_func = PASF_EQUAL; break;
    case GL_ES2_NOTEQUAL: stencil_func = PASF_NOTEQUAL; break;
    case GL_ES2_ALWAYS:   stencil_func = PASF_ALWAYS; break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }

  if ((face != GL_ES2_FRONT) && (face != GL_ES2_BACK) && (face != GL_ES2_FRONT_AND_BACK)) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }

  if ((face == GL_ES2_FRONT) || (face == GL_ES2_FRONT_AND_BACK)) {
    c->stencil_func_ = stencil_func;
    c->stencil_func_ref_ = (uint32_t)ref;
    c->stencil_func_mask_ = (uint32_t)mask;
  }
  if ((face == GL_ES2_BACK) || (face == GL_ES2_FRONT_AND_BACK)) {
    c->stencil_back_func_ = stencil_func;
    c->stencil_back_func_ref_ = (uint32_t)ref;
    c->stencil_back_func_mask_ = (uint32_t)mask;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(StencilMask)(gl_es2_uint mask) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_StencilMask(c, mask);
  c->stencil_writemask_ = (uint32_t)mask;
  c->stencil_back_writemask_ = (uint32_t)mask;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(StencilMaskSeparate)(gl_es2_enum face, gl_es2_uint mask) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_StencilMaskSeparate(c, face, mask);
  switch (face) {
    case GL_ES2_FRONT_AND_BACK:
      c->stencil_writemask_ = (uint32_t)mask;
      c->stencil_back_writemask_ = (uint32_t)mask;
      break;
    case GL_ES2_FRONT:
      c->stencil_writemask_ = (uint32_t)mask;
      break;
    case GL_ES2_BACK:
      c->stencil_back_writemask_ = (uint32_t)mask;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(StencilOp)(gl_es2_enum sfail, gl_es2_enum dpfail, gl_es2_enum dppass) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_StencilOp(c, sfail, dpfail, dppass);
  primitive_assembly_stencil_op_t sfail_op, dpfail_op, dppass_op;
  if (!stencil_op_gl_to_paso(sfail, &sfail_op) ||
    !stencil_op_gl_to_paso(dpfail, &dpfail_op) ||
    !stencil_op_gl_to_paso(dppass, &dppass_op)) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }

  c->stencil_sfail_ = sfail_op;
  c->stencil_zfail_ = dpfail_op;
  c->stencil_zpass_ = dppass_op;
  c->stencil_back_sfail_ = sfail_op;
  c->stencil_back_zfail_ = dpfail_op;
  c->stencil_back_zpass_ = dppass_op;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(StencilOpSeparate)(gl_es2_enum face, gl_es2_enum sfail, gl_es2_enum dpfail, gl_es2_enum dppass) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_StencilOpSeparate(c, face, sfail, dpfail, dppass);
  if ((face != GL_ES2_FRONT) && (face != GL_ES2_BACK) && (face != GL_ES2_FRONT_AND_BACK)) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  primitive_assembly_stencil_op_t sfail_op, dpfail_op, dppass_op;
  if (!stencil_op_gl_to_paso(sfail, &sfail_op) ||
      !stencil_op_gl_to_paso(dpfail, &dpfail_op) ||
      !stencil_op_gl_to_paso(dppass, &dppass_op)) {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }

  if ((face == GL_ES2_FRONT) || (face == GL_ES2_FRONT_AND_BACK)) {
    c->stencil_sfail_ = sfail_op;
    c->stencil_zfail_ = dpfail_op;
    c->stencil_zpass_ = dppass_op;
  }
  if ((face == GL_ES2_BACK) || (face == GL_ES2_FRONT_AND_BACK)) {
    c->stencil_back_sfail_ = sfail_op;
    c->stencil_back_zfail_ = dpfail_op;
    c->stencil_back_zpass_ = dppass_op;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(TexImage2D)(gl_es2_enum target, gl_es2_int level, gl_es2_int internalformat, gl_es2_sizei width, gl_es2_sizei height, gl_es2_int border, gl_es2_enum format, gl_es2_enum type, const void *pixels) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_TexImage2D(c, target, level, internalformat, width, height, border, format, type, pixels);
  if ((level < 0) || (level > GL_ES2_IMPL_MAX_TEXTURE_LEVEL)) {
    /* ES 2.0 v2.0.25 3.7.1: level is greater than log_2( maxtexturesize) */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (level > 0) {
    /* ES 2.0 v2.0.25 3.7.1 page 69: "If level is greater than zero, and either
     * width or height is not a power of two, the error INVALID_VALUE is
     * generated." A texture with a non-power-of-two array cannot be mipmap
     * complete without GL_OES_texture_npot, which the fixed capability table
     * does not advertise, so such an array can never be used and is refused
     * right away. The level zero array may be a non-power-of-two size. */
    if (!is_power_of_two_dimension(width) || !is_power_of_two_dimension(height)) {
      set_gl_err(GL_ES2_INVALID_VALUE);
      gl_es2_ctx_release(c);
      return;
    }
  }
  int r;
  struct gl_es2_texture *tex = NULL;
  struct sampler_2d *s2d = NULL;
  if (!get_active_tex_target(target, &tex, &s2d)) {
    /* error already set */
    gl_es2_ctx_release(c);
    return;
  }

  if ((target == GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X) ||
      (target == GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X) ||
      (target == GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y) ||
      (target == GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y) ||
      (target == GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z) ||
      (target == GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z)) {
    if (height != width) {
      /* one of the cube map targets and width & height are not equal */
      set_gl_err(GL_ES2_INVALID_VALUE);
      gl_es2_ctx_release(c);
      return;
    }
  }

  /* The internalformat must be one a texture can actually store, which is the
   * set in gl_es2_format.c -- the sized GL_RGB8 / GL_RGBA8 are renderbuffer
   * formats and land here too. 3.7.1 makes an unaccepted internalformat
   * GL_INVALID_VALUE, and it is checked before <format> is, because <format>
   * then has to match it. */
  const struct gl_es2_format_row *internal_format_row;
  internal_format_row = gl_es2_format_for_internalformat(internalformat);
  if (!internal_format_row) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  enum s2d_tex_components internal_components = internal_format_row->components_;
  enum s2d_tex_components internal_read_components = internal_format_row->read_components_;
  enum blitter_format internal_blit_format = internal_format_row->blit_format_;

  gl_es2_enum transfer_err;
  transfer_err = gl_es2_format_transfer_error(format, type);
  if (transfer_err != GL_ES2_NO_ERROR) {
    set_gl_err(transfer_err);
    gl_es2_ctx_release(c);
    return;
  }

  if (internalformat != format) {
    /* No conversion between formats, the base internal format has to match
     * <format>: GL_RGB data into a GL_RGBA texture is an error too. */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  if ((width < 0) || (height < 0)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  if ((width > GL_ES2_IMPL_MAX_TEXTURE_SIZE) || (height > GL_ES2_IMPL_MAX_TEXTURE_SIZE)) {
    /* ES 2.0 v2.0.25 3.7.1: width or height is greater than maxtexturesize.
     * The bound is exclusive, GL_MAX_TEXTURE_SIZE itself is a legal size, and
     * a cube map face uses the same number. */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  if (border != 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  const struct gl_es2_transfer_row *transfer_row;
  transfer_row = gl_es2_format_for_transfer(format, type);
  if (!transfer_row) {
    /* gl_es2_format_transfer_error() already rejected illegal pairs */
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  enum blitter_format src_blit_format = transfer_row->blit_format_;
  size_t src_bytes_per_pixel = transfer_row->bytes_per_pixel_;

  gl_es2_flush_before_texture_respecify(c, tex);
  r = sampler_2d_set_storage(s2d, level, internal_components, internal_read_components, width, height);
  if (r == SL_ERR_INVALID_ARG) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  else if (r == SL_ERR_NO_MEM) {
    set_gl_err(GL_ES2_OUT_OF_MEMORY);
    gl_es2_ctx_release(c);
    return;
  }
  else if (r != SL_ERR_OK) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  /* Completeness wants the format, internal format and type of every array of
   * a texture to be the same (3.7.10); store what the application asked for,
   * because RGB and RGBA arrays are kept the same way internally. */
  sampler_2d_set_specified_format(s2d, level, (uint32_t) internalformat, (uint32_t) type);
  gl_es2_texture_update_completeness(tex);

  size_t src_stride = (src_bytes_per_pixel * width + c->unpack_alignment_ - 1) & ~(size_t)(c->unpack_alignment_ - 1);
  /* Invert the stride so it goes down the bitmap, and not up */
  size_t src_downwards_stride = (size_t)-(intptr_t)src_stride;

  if (pixels) {
    void *premultiplied = premultiply_alpha_source(c, pixels, src_blit_format,
                                                   src_stride, width, height);
    const void *src = premultiplied ? premultiplied : pixels;

    blitter_blit_format(s2d->mipmaps_[level].bitmap_, internal_blit_format, ((char *)src) + src_stride * (height - 1), src_blit_format,
                        s2d->mipmaps_[level].num_bytes_per_bitmap_row_, 0, 0,
                        src_downwards_stride,
                        0, 0, width, height);

    free(premultiplied);

    //char s[50];
    //sprintf(s, "C:\\temp\\aex-debug\\tex%p.bmp", s2d);
    //dd_write_bmp(s, s2d);
  }
  s2d->content_revision_++;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(TexParameterf)(gl_es2_enum target, gl_es2_enum pname, gl_es2_float param) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_TexParameterf(c, target, pname, param);

  size_t num_s2ds = 0;
  struct sampler_2d *s2ds = NULL;

  if (target == GL_ES2_TEXTURE_2D) {
    if (c->active_texture_units_[c->current_active_texture_unit_].texture_2d_) {
      s2ds = &c->active_texture_units_[c->current_active_texture_unit_].texture_2d_->texture_2d_;
      num_s2ds = 1;
    }
    else {
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  else if (target == GL_ES2_TEXTURE_CUBE_MAP) {
    if (c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_) {
      s2ds = c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_->texture_cube_maps_;
      num_s2ds = 6;
    }
    else {
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  else {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }

  size_t n;
  switch (pname) {
    case GL_ES2_TEXTURE_MIN_FILTER:
      switch ((int)param) {
        case GL_ES2_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_nearest;
          break;
        case GL_ES2_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_linear;
          break;
        case GL_ES2_NEAREST_MIPMAP_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_nearest_mipmap_nearest;
          break;
        case GL_ES2_LINEAR_MIPMAP_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_linear_mipmap_nearest;
          break;
        case GL_ES2_NEAREST_MIPMAP_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_nearest_mipmap_linear;
          break;
        case GL_ES2_LINEAR_MIPMAP_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_linear_mipmap_linear;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_MAG_FILTER:
      switch ((int)param) {
        case GL_ES2_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].mag_filter_ = s2d_nearest;
          break;
        case GL_ES2_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].mag_filter_ = s2d_linear;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_WRAP_S:
      switch ((int)param) {
        case GL_ES2_CLAMP_TO_EDGE:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_s_ = s2d_clamp_to_edge;
          break;
        case GL_ES2_MIRRORED_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_s_ = s2d_mirrored_repeat;
          break;
        case GL_ES2_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_s_ = s2d_repeat;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_WRAP_T:
      switch ((int)param) {
        case GL_ES2_CLAMP_TO_EDGE:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_t_ = s2d_clamp_to_edge;
          break;
        case GL_ES2_MIRRORED_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_t_ = s2d_mirrored_repeat;
          break;
        case GL_ES2_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_t_ = s2d_repeat;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_MAX_LEVEL:
      if ((int)param < 0) {
        set_gl_err(GL_ES2_INVALID_VALUE);
        gl_es2_ctx_release(c);
        return;
      }
      for (n = 0; n < num_s2ds; ++n) s2ds[n].max_mipmap_level_ = (int)param;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  for (n = 0; n < num_s2ds; ++n) {
    sampler_2d_update_level_repetition_masks(s2ds + n);
    sampler_2d_update_completeness(s2ds + n);
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(TexParameterfv)(gl_es2_enum target, gl_es2_enum pname, const gl_es2_float *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_TexParameterfv(c, target, pname, params);

  if (!params) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  size_t num_s2ds = 0;
  struct sampler_2d *s2ds = NULL;

  if (target == GL_ES2_TEXTURE_2D) {
    if (c->active_texture_units_[c->current_active_texture_unit_].texture_2d_) {
      s2ds = &c->active_texture_units_[c->current_active_texture_unit_].texture_2d_->texture_2d_;
      num_s2ds = 1;
    }
    else {
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  else if (target == GL_ES2_TEXTURE_CUBE_MAP) {
    if (c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_) {
      s2ds = c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_->texture_cube_maps_;
      num_s2ds = 6;
    }
    else {
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  else {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }

  size_t n;
  switch (pname) {
    case GL_ES2_TEXTURE_MIN_FILTER:
      switch ((int)params[0]) {
        case GL_ES2_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_nearest;
          break;
        case GL_ES2_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_linear;
          break;
        case GL_ES2_NEAREST_MIPMAP_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_nearest_mipmap_nearest;
          break;
        case GL_ES2_LINEAR_MIPMAP_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_linear_mipmap_nearest;
          break;
        case GL_ES2_NEAREST_MIPMAP_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_nearest_mipmap_linear;
          break;
        case GL_ES2_LINEAR_MIPMAP_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_linear_mipmap_linear;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_MAG_FILTER:
      switch ((int)params[0]) {
        case GL_ES2_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].mag_filter_ = s2d_nearest;
          break;
        case GL_ES2_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].mag_filter_ = s2d_linear;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_WRAP_S:
      switch ((int)params[0]) {
        case GL_ES2_CLAMP_TO_EDGE:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_s_ = s2d_clamp_to_edge;
          break;
        case GL_ES2_MIRRORED_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_s_ = s2d_mirrored_repeat;
          break;
        case GL_ES2_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_s_ = s2d_repeat;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_WRAP_T:
      switch ((int)params[0]) {
        case GL_ES2_CLAMP_TO_EDGE:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_t_ = s2d_clamp_to_edge;
          break;
        case GL_ES2_MIRRORED_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_t_ = s2d_mirrored_repeat;
          break;
        case GL_ES2_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_t_ = s2d_repeat;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_MAX_LEVEL:
      if ((int)params[0] < 0) {
        set_gl_err(GL_ES2_INVALID_VALUE);
        gl_es2_ctx_release(c);
        return;
      }
      for (n = 0; n < num_s2ds; ++n) s2ds[n].max_mipmap_level_ = (int)params[0];
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  for (n = 0; n < num_s2ds; ++n) {
    sampler_2d_update_level_repetition_masks(s2ds + n);
    sampler_2d_update_completeness(s2ds + n);
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(TexParameteri)(gl_es2_enum target, gl_es2_enum pname, gl_es2_int param) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_TexParameteri(c, target, pname, param);

  size_t num_s2ds = 0;
  struct sampler_2d *s2ds = NULL;

  if (target == GL_ES2_TEXTURE_2D) {
    if (c->active_texture_units_[c->current_active_texture_unit_].texture_2d_) {
      s2ds = &c->active_texture_units_[c->current_active_texture_unit_].texture_2d_->texture_2d_;
      num_s2ds = 1;
    }
    else {
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  else if (target == GL_ES2_TEXTURE_CUBE_MAP) {
    if (c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_) {
      s2ds = c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_->texture_cube_maps_;
      num_s2ds = 6;
    }
    else {
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  else {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }

  size_t n;
  switch (pname) {
    case GL_ES2_TEXTURE_MIN_FILTER:
      switch (param) {
        case GL_ES2_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_nearest;
          break;
        case GL_ES2_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_linear;
          break;
        case GL_ES2_NEAREST_MIPMAP_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_nearest_mipmap_nearest;
          break;
        case GL_ES2_LINEAR_MIPMAP_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_linear_mipmap_nearest;
          break;
        case GL_ES2_NEAREST_MIPMAP_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_nearest_mipmap_linear;
          break;
        case GL_ES2_LINEAR_MIPMAP_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_linear_mipmap_linear;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_MAG_FILTER:
      switch (param) {
        case GL_ES2_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].mag_filter_ = s2d_nearest;
          break;
        case GL_ES2_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].mag_filter_ = s2d_linear;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_WRAP_S:
      switch (param) {
        case GL_ES2_CLAMP_TO_EDGE:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_s_ = s2d_clamp_to_edge;
          break;
        case GL_ES2_MIRRORED_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_s_ = s2d_mirrored_repeat;
          break;
        case GL_ES2_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_s_ = s2d_repeat;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_WRAP_T:
      switch (param) {
        case GL_ES2_CLAMP_TO_EDGE:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_t_ = s2d_clamp_to_edge;
          break;
        case GL_ES2_MIRRORED_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_t_ = s2d_mirrored_repeat;
          break;
        case GL_ES2_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_t_ = s2d_repeat;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_MAX_LEVEL:
      if ((int)param < 0) {
        set_gl_err(GL_ES2_INVALID_VALUE);
        gl_es2_ctx_release(c);
        return;
      }
      for (n = 0; n < num_s2ds; ++n) s2ds[n].max_mipmap_level_ = (int)param;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  for (n = 0; n < num_s2ds; ++n) {
    sampler_2d_update_level_repetition_masks(s2ds + n);
    sampler_2d_update_completeness(s2ds + n);
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(TexParameteriv)(gl_es2_enum target, gl_es2_enum pname, const gl_es2_int *params) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_TexParameteriv(c, target, pname, params);
  if (!params) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  size_t num_s2ds = 0;
  struct sampler_2d *s2ds = NULL;

  if (target == GL_ES2_TEXTURE_2D) {
    if (c->active_texture_units_[c->current_active_texture_unit_].texture_2d_) {
      s2ds = &c->active_texture_units_[c->current_active_texture_unit_].texture_2d_->texture_2d_;
      num_s2ds = 1;
    }
    else {
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  else if (target == GL_ES2_TEXTURE_CUBE_MAP) {
    if (c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_) {
      s2ds = c->active_texture_units_[c->current_active_texture_unit_].texture_cube_map_->texture_cube_maps_;
      num_s2ds = 6;
    }
    else {
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  else {
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }

  size_t n;
  switch (pname) {
    case GL_ES2_TEXTURE_MIN_FILTER:
      switch (params[0]) {
        case GL_ES2_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_nearest;
          break;
        case GL_ES2_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_linear;
          break;
        case GL_ES2_NEAREST_MIPMAP_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_nearest_mipmap_nearest;
          break;
        case GL_ES2_LINEAR_MIPMAP_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_linear_mipmap_nearest;
          break;
        case GL_ES2_NEAREST_MIPMAP_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_nearest_mipmap_linear;
          break;
        case GL_ES2_LINEAR_MIPMAP_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].min_filter_ = s2d_linear_mipmap_linear;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_MAG_FILTER:
      switch (params[0]) {
        case GL_ES2_NEAREST:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].mag_filter_ = s2d_nearest;
          break;
        case GL_ES2_LINEAR:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].mag_filter_ = s2d_linear;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_WRAP_S:
      switch (params[0]) {
        case GL_ES2_CLAMP_TO_EDGE:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_s_ = s2d_clamp_to_edge;
          break;
        case GL_ES2_MIRRORED_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_s_ = s2d_mirrored_repeat;
          break;
        case GL_ES2_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_s_ = s2d_repeat;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_WRAP_T:
      switch (params[0]) {
        case GL_ES2_CLAMP_TO_EDGE:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_t_ = s2d_clamp_to_edge;
          break;
        case GL_ES2_MIRRORED_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_t_ = s2d_mirrored_repeat;
          break;
        case GL_ES2_REPEAT:
          for (n = 0; n < num_s2ds; ++n) s2ds[n].wrap_t_ = s2d_repeat;
          break;
        default:
          set_gl_err(GL_ES2_INVALID_ENUM);
          gl_es2_ctx_release(c);
          return;
      }
      break;
    case GL_ES2_TEXTURE_MAX_LEVEL:
      if ((int)params[0] < 0) {
        set_gl_err(GL_ES2_INVALID_VALUE);
        gl_es2_ctx_release(c);
        return;
      }
      for (n = 0; n < num_s2ds; ++n) s2ds[n].max_mipmap_level_ = (int)params[0];
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }
  for (n = 0; n < num_s2ds; ++n) {
    sampler_2d_update_level_repetition_masks(s2ds + n);
    sampler_2d_update_completeness(s2ds + n);
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(TexSubImage2D)(gl_es2_enum target, gl_es2_int level, 
                                                                                 gl_es2_int x, gl_es2_int y, 
                                                                                 gl_es2_sizei width, gl_es2_sizei height, 
                                                                                 gl_es2_enum format, gl_es2_enum type, const void *pixels) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_TexSubImage2D(c, target, level, x, y, width, height, format, type, pixels);
  struct gl_es2_texture *tex = NULL;
  struct sampler_2d *s2d = NULL;
  if (!get_active_tex_target(target, &tex, &s2d)) {
    /* error already set */
    gl_es2_ctx_release(c);
    return;
  }

  if ((level < 0) || (level > GL_ES2_IMPL_MAX_TEXTURE_LEVEL)) {
    /* ES 2.0 v2.0.25 3.7.4: level is greater than log_2( maxtexturesize) */
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  if (level >= s2d->num_maps_) {
    /* Level texture array has not yet been defined */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  if ((x < 0) || (y < 0)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  if ((width < 0) || (height < 0)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  if (((x + width) > s2d->mipmaps_[level].width_) ||
      ((y + height) > s2d->mipmaps_[level].height_)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  gl_es2_enum transfer_err;
  transfer_err = gl_es2_format_transfer_error(format, type);
  if (transfer_err != GL_ES2_NO_ERROR) {
    set_gl_err(transfer_err);
    gl_es2_ctx_release(c);
    return;
  }

  const struct gl_es2_transfer_row *transfer_row;
  transfer_row = gl_es2_format_for_transfer(format, type);
  if (!transfer_row) {
    /* gl_es2_format_transfer_error() already rejected illegal pairs */
    set_gl_err(GL_ES2_INVALID_ENUM);
    gl_es2_ctx_release(c);
    return;
  }
  enum blitter_format src_blit_format = transfer_row->blit_format_;
  size_t src_bytes_per_pixel = transfer_row->bytes_per_pixel_;

  enum blitter_format texture_blit_format = gl_es2_format_blit_for_components(s2d->mipmaps_[level].components_);

  size_t src_stride = (src_bytes_per_pixel * width + c->unpack_alignment_ - 1) & ~(size_t)(c->unpack_alignment_ - 1);
  /* Invert the stride so it goes down the bitmap, and not up */
  size_t src_downwards_stride = (size_t)-(intptr_t)src_stride;
  void *premultiplied = premultiply_alpha_source(c, pixels, src_blit_format,
                                                 src_stride, width, height);
  char *src_top_left = ((char *)(premultiplied ? premultiplied : pixels)) + src_stride * (height - 1);

  /* The bitmap is stored top-down; y is the bottom-left origin of GL. */
  size_t dst_y = (size_t)(s2d->mipmaps_[level].height_ - y - height);

  blitter_blit_format(s2d->mipmaps_[level].bitmap_, texture_blit_format, src_top_left, src_blit_format,
                      s2d->mipmaps_[level].num_bytes_per_bitmap_row_, x, dst_y,
                      src_downwards_stride,
                      0, 0, width, height);
  free(premultiplied);
  s2d->content_revision_++;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform1f)(gl_es2_int location, gl_es2_float v0) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform1f(c, location, v0);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, NULL, NULL);
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_float: *(float *)mem = v0; break;
    case slrak_bool: *(uint8_t *)mem = (uint8_t)(v0 ? 0xFF : 0x00); break;
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform1fv)(gl_es2_int location, gl_es2_sizei count, const gl_es2_float *value) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform1fv(c, location, count, value);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  size_t final_array_size = 0, entry_in_final_array = 0;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, &final_array_size, &entry_in_final_array);
  size_t entries_remaining = final_array_size - entry_in_final_array;
  size_t num_entries = (size_t)count;
  size_t n;
  if (entries_remaining < (size_t)count) {
    /* This would overflow the array, or this is not an array; if not an array, report error,
     * otherwise limit the range of what we'll copy. */
    if (entries_remaining > 1) {
      /* This is an array, copy what we can */
      num_entries = entries_remaining;
    }
    else {
      /* This is not an array, error out */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_float: {
      for (n = 0; n < num_entries; ++n) {
        ((float *)mem)[n] = value[n];
      }
      break;
    }
    case slrak_bool: {
      for (n = 0; n < num_entries; ++n) {
        ((uint8_t *)mem)[n] = (uint8_t)(value[n] ? 0xFF : 0x00);
      }
      break;
    }
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform1i)(gl_es2_int location, gl_es2_int v0) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform1i(c, location, v0);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, NULL, NULL);
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_int: *(int64_t *)mem = v0; break;
    case slrak_bool: *(uint8_t *)mem = (uint8_t)(v0 ? 0xFF : 0x00); break;
    case slrak_sampler2D: *(uint32_t *)mem = (uint32_t)v0; break;
    case slrak_samplerCube: *(uint32_t *)mem = (uint32_t)v0; break;
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform1iv)(gl_es2_int location, gl_es2_sizei count, const gl_es2_int *value) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform1iv(c, location, count, value);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  size_t final_array_size = 0, entry_in_final_array = 0;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, &final_array_size, &entry_in_final_array);
  size_t entries_remaining = final_array_size - entry_in_final_array;
  size_t num_entries = (size_t)count;
  size_t n;
  if (entries_remaining < (size_t)count) {
    /* This would overflow the array, or this is not an array; if not an array, report error,
     * otherwise limit the range of what we'll copy. */
    if (entries_remaining > 1) {
      /* This is an array, copy what we can */
      num_entries = entries_remaining;
    }
    else {
      /* This is not an array, error out */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_int: {
      for (n = 0; n < num_entries; ++n) {
        ((int64_t *)mem)[n] = (int64_t)value[n];
      }
      break;
    }
    case slrak_bool: {
      for (n = 0; n < num_entries; ++n) {
        ((uint8_t *)mem)[n] = (uint8_t)(value[n] ? 0xFF : 0x00);
      }
      break;
    }
    case slrak_sampler2D: 
      for (n = 0; n < num_entries; ++n) {
        ((uint32_t *)mem)[n] = (uint32_t)value[n];
      }
      break;

    case slrak_samplerCube: 
      for (n = 0; n < num_entries; ++n) {
        ((uint32_t *)mem)[n] = (uint32_t)value[n];
      }
      break;
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform2f)(gl_es2_int location, gl_es2_float v0, gl_es2_float v1) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform2f(c, location, v0, v1);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, NULL, NULL);
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_vec2: 
      ((float *)mem)[0] = v0;
      ((float *)mem)[1] = v1;
      break;
    case slrak_bvec2: 
      ((uint8_t *)mem)[0] = (uint8_t)(v0 ? 0xFF : 0x00);
      ((uint8_t *)mem)[1] = (uint8_t)(v1 ? 0xFF : 0x00);
      break;
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform2fv)(gl_es2_int location, gl_es2_sizei count, const gl_es2_float *value) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform2fv(c, location, count, value);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  size_t final_array_size = 0, entry_in_final_array = 0;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, &final_array_size, &entry_in_final_array);
  size_t entries_remaining = final_array_size - entry_in_final_array;
  size_t num_entries = (size_t)count;
  size_t n;
  if (entries_remaining < (size_t)count) {
    /* This would overflow the array, or this is not an array; if not an array, report error,
     * otherwise limit the range of what we'll copy. */
    if (entries_remaining > 1) {
      /* This is an array, copy what we can */
      num_entries = entries_remaining;
    }
    else {
      /* This is not an array, error out */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_vec2: {
      for (n = 0; n < num_entries; ++n) {
        ((float *)mem)[n * 2 + 0] = value[n * 2 + 0];
        ((float *)mem)[n * 2 + 1] = value[n * 2 + 1];
      }
      break;
    }
    case slrak_bvec2: {
      for (n = 0; n < num_entries; ++n) {
        ((uint8_t *)mem)[n * 2 + 0] = (uint8_t)(value[n * 2 + 0] ? 0xFF : 0x00);
        ((uint8_t *)mem)[n * 2 + 1] = (uint8_t)(value[n * 2 + 1] ? 0xFF : 0x00);
      }
      break;
    }
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform2i)(gl_es2_int location, gl_es2_int v0, gl_es2_int v1) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform2i(c, location, v0, v1);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, NULL, NULL);
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_ivec2: 
      ((int64_t *)mem)[0] = v0;
      ((int64_t *)mem)[1] = v1;
      break;
    case slrak_bvec2: 
      ((uint8_t *)mem)[0] = (uint8_t)(v0 ? 0xFF : 0x00);
      ((uint8_t *)mem)[1] = (uint8_t)(v1 ? 0xFF : 0x00);
      break;
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform2iv)(gl_es2_int location, gl_es2_sizei count, const gl_es2_int *value) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform2iv(c, location, count, value);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  size_t final_array_size = 0, entry_in_final_array = 0;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, &final_array_size, &entry_in_final_array);
  size_t entries_remaining = final_array_size - entry_in_final_array;
  size_t num_entries = (size_t)count;
  size_t n;
  if (entries_remaining < (size_t)count) {
    /* This would overflow the array, or this is not an array; if not an array, report error,
     * otherwise limit the range of what we'll copy. */
    if (entries_remaining > 1) {
      /* This is an array, copy what we can */
      num_entries = entries_remaining;
    }
    else {
      /* This is not an array, error out */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_ivec2: {
      for (n = 0; n < num_entries; ++n) {
        ((int64_t *)mem)[n * 2 + 0] = (int64_t)value[n * 2 + 0];
        ((int64_t *)mem)[n * 2 + 1] = (int64_t)value[n * 2 + 1];
      }
      break;
    }
    case slrak_bvec2: {
      for (n = 0; n < num_entries; ++n) {
        ((uint8_t *)mem)[n * 2 + 0] = (uint8_t)(value[n * 2 + 0] ? 0xFF : 0x00);
        ((uint8_t *)mem)[n * 2 + 1] = (uint8_t)(value[n * 2 + 1] ? 0xFF : 0x00);
      }
      break;
    }
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform3f)(gl_es2_int location, gl_es2_float v0, gl_es2_float v1, gl_es2_float v2) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform3f(c, location, v0, v1, v2);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, NULL, NULL);
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_vec3:
      ((float *)mem)[0] = v0;
      ((float *)mem)[1] = v1;
      ((float *)mem)[2] = v2;
      break;
    case slrak_bvec3:
      ((uint8_t *)mem)[0] = (uint8_t)(v0 ? 0xFF : 0x00);
      ((uint8_t *)mem)[1] = (uint8_t)(v1 ? 0xFF : 0x00);
      ((uint8_t *)mem)[2] = (uint8_t)(v2 ? 0xFF : 0x00);
      break;
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform3fv)(gl_es2_int location, gl_es2_sizei count, const gl_es2_float *value) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform3fv(c, location, count, value);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  size_t final_array_size = 0, entry_in_final_array = 0;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, &final_array_size, &entry_in_final_array);
  size_t entries_remaining = final_array_size - entry_in_final_array;
  size_t num_entries = (size_t)count;
  size_t n;
  if (entries_remaining < (size_t)count) {
    /* This would overflow the array, or this is not an array; if not an array, report error,
     * otherwise limit the range of what we'll copy. */
    if (entries_remaining > 1) {
      /* This is an array, copy what we can */
      num_entries = entries_remaining;
    }
    else {
      /* This is not an array, error out */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_vec3: {
      for (n = 0; n < num_entries; ++n) {
        ((float *)mem)[n * 3 + 0] = value[n * 3 + 0];
        ((float *)mem)[n * 3 + 1] = value[n * 3 + 1];
        ((float *)mem)[n * 3 + 2] = value[n * 3 + 2];
      }
      break;
    }
    case slrak_bvec3: {
      for (n = 0; n < num_entries; ++n) {
        ((uint8_t *)mem)[n * 3 + 0] = (uint8_t)(value[n * 3 + 0] ? 0xFF : 0x00);
        ((uint8_t *)mem)[n * 3 + 1] = (uint8_t)(value[n * 3 + 1] ? 0xFF : 0x00);
        ((uint8_t *)mem)[n * 3 + 2] = (uint8_t)(value[n * 3 + 2] ? 0xFF : 0x00);
      }
      break;
    }
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform3i)(gl_es2_int location, gl_es2_int v0, gl_es2_int v1, gl_es2_int v2) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform3i(c, location, v0, v1, v2);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, NULL, NULL);
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_ivec3: 
      ((int64_t *)mem)[0] = v0;
      ((int64_t *)mem)[1] = v1;
      ((int64_t *)mem)[2] = v2;
      break;
    case slrak_bvec3: 
      ((uint8_t *)mem)[0] = (uint8_t)(v0 ? 0xFF : 0x00);
      ((uint8_t *)mem)[1] = (uint8_t)(v1 ? 0xFF : 0x00);
      ((uint8_t *)mem)[2] = (uint8_t)(v2 ? 0xFF : 0x00);
      break;
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform3iv)(gl_es2_int location, gl_es2_sizei count, const gl_es2_int *value) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform3iv(c, location, count, value);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  size_t final_array_size = 0, entry_in_final_array = 0;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, &final_array_size, &entry_in_final_array);
  size_t entries_remaining = final_array_size - entry_in_final_array;
  size_t num_entries = (size_t)count;
  size_t n;
  if (entries_remaining < (size_t)count) {
    /* This would overflow the array, or this is not an array; if not an array, report error,
     * otherwise limit the range of what we'll copy. */
    if (entries_remaining > 1) {
      /* This is an array, copy what we can */
      num_entries = entries_remaining;
    }
    else {
      /* This is not an array, error out */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_ivec3: {
      for (n = 0; n < num_entries; ++n) {
        ((int64_t *)mem)[n * 3 + 0] = (int64_t)value[n * 3 + 0];
        ((int64_t *)mem)[n * 3 + 1] = (int64_t)value[n * 3 + 1];
        ((int64_t *)mem)[n * 3 + 2] = (int64_t)value[n * 3 + 2];
      }
      break;
    }
    case slrak_bvec3: {
      for (n = 0; n < num_entries; ++n) {
        ((uint8_t *)mem)[n * 3 + 0] = (uint8_t)(value[n * 3 + 0] ? 0xFF : 0x00);
        ((uint8_t *)mem)[n * 3 + 1] = (uint8_t)(value[n * 3 + 1] ? 0xFF : 0x00);
        ((uint8_t *)mem)[n * 3 + 2] = (uint8_t)(value[n * 3 + 2] ? 0xFF : 0x00);
      }
      break;
    }
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform4f)(gl_es2_int location, gl_es2_float v0, gl_es2_float v1, gl_es2_float v2, gl_es2_float v3) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform4f(c, location, v0, v1, v2, v3);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, NULL, NULL);
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_vec4:
      ((float *)mem)[0] = v0;
      ((float *)mem)[1] = v1;
      ((float *)mem)[2] = v2;
      ((float *)mem)[3] = v3;
      break;
    case slrak_bvec4:
      ((uint8_t *)mem)[0] = (uint8_t)(v0 ? 0xFF : 0x00);
      ((uint8_t *)mem)[1] = (uint8_t)(v1 ? 0xFF : 0x00);
      ((uint8_t *)mem)[2] = (uint8_t)(v2 ? 0xFF : 0x00);
      ((uint8_t *)mem)[3] = (uint8_t)(v3 ? 0xFF : 0x00);
      break;
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform4fv)(gl_es2_int location, gl_es2_sizei count, const gl_es2_float *value) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform4fv(c, location, count, value);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  size_t final_array_size = 0, entry_in_final_array = 0;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, &final_array_size, &entry_in_final_array);
  size_t entries_remaining = final_array_size - entry_in_final_array;
  size_t num_entries = (size_t)count;
  size_t n;
  if (entries_remaining < (size_t)count) {
    /* This would overflow the array, or this is not an array; if not an array, report error,
     * otherwise limit the range of what we'll copy. */
    if (entries_remaining > 1) {
      /* This is an array, copy what we can */
      num_entries = entries_remaining;
    }
    else {
      /* This is not an array, error out */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_vec4: {
      for (n = 0; n < num_entries; ++n) {
        ((float *)mem)[n * 4 + 0] = value[n * 4 + 0];
        ((float *)mem)[n * 4 + 1] = value[n * 4 + 1];
        ((float *)mem)[n * 4 + 2] = value[n * 4 + 2];
        ((float *)mem)[n * 4 + 3] = value[n * 4 + 3];
      }
      break;
    }
    case slrak_bvec4: {
      for (n = 0; n < num_entries; ++n) {
        ((uint8_t *)mem)[n * 4 + 0] = (uint8_t)(value[n * 4 + 0] ? 0xFF : 0x00);
        ((uint8_t *)mem)[n * 4 + 1] = (uint8_t)(value[n * 4 + 1] ? 0xFF : 0x00);
        ((uint8_t *)mem)[n * 4 + 2] = (uint8_t)(value[n * 4 + 2] ? 0xFF : 0x00);
        ((uint8_t *)mem)[n * 4 + 3] = (uint8_t)(value[n * 4 + 3] ? 0xFF : 0x00);
      }
      break;
    }
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform4i)(gl_es2_int location, gl_es2_int v0, gl_es2_int v1, gl_es2_int v2, gl_es2_int v3) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform4i(c, location, v0, v1, v2, v3);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, NULL, NULL);
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_ivec4: 
      ((int64_t *)mem)[0] = v0;
      ((int64_t *)mem)[1] = v1;
      ((int64_t *)mem)[2] = v2;
      ((int64_t *)mem)[3] = v3;
      break;
    case slrak_bvec4: 
      ((uint8_t *)mem)[0] = (uint8_t)(v0 ? 0xFF : 0x00);
      ((uint8_t *)mem)[1] = (uint8_t)(v1 ? 0xFF : 0x00);
      ((uint8_t *)mem)[2] = (uint8_t)(v2 ? 0xFF : 0x00);
      ((uint8_t *)mem)[3] = (uint8_t)(v3 ? 0xFF : 0x00);
      break;
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Uniform4iv)(gl_es2_int location, gl_es2_sizei count, const gl_es2_int *value) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Uniform4iv(c, location, count, value);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  size_t final_array_size = 0, entry_in_final_array = 0;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, &final_array_size, &entry_in_final_array);
  size_t entries_remaining = final_array_size - entry_in_final_array;
  size_t num_entries = (size_t)count;
  size_t n;
  if (entries_remaining < (size_t)count) {
    /* This would overflow the array, or this is not an array; if not an array, report error,
     * otherwise limit the range of what we'll copy. */
    if (entries_remaining > 1) {
      /* This is an array, copy what we can */
      num_entries = entries_remaining;
    }
    else {
      /* This is not an array, error out */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_ivec4: {
      for (n = 0; n < num_entries; ++n) {
        ((int64_t *)mem)[n * 4 + 0] = (int64_t)value[n * 4 + 0];
        ((int64_t *)mem)[n * 4 + 1] = (int64_t)value[n * 4 + 1];
        ((int64_t *)mem)[n * 4 + 2] = (int64_t)value[n * 4 + 2];
        ((int64_t *)mem)[n * 4 + 3] = (int64_t)value[n * 4 + 3];
      }
      break;
    }
    case slrak_bvec4: {
      for (n = 0; n < num_entries; ++n) {
        ((uint8_t *)mem)[n * 4 + 0] = (uint8_t)(value[n * 4 + 0] ? 0xFF : 0x00);
        ((uint8_t *)mem)[n * 4 + 1] = (uint8_t)(value[n * 4 + 1] ? 0xFF : 0x00);
        ((uint8_t *)mem)[n * 4 + 2] = (uint8_t)(value[n * 4 + 2] ? 0xFF : 0x00);
        ((uint8_t *)mem)[n * 4 + 3] = (uint8_t)(value[n * 4 + 3] ? 0xFF : 0x00);
      }
      break;
    }
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(UniformMatrix2fv)(gl_es2_int location, gl_es2_sizei count, gl_es2_boolean transpose, const gl_es2_float *value) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_UniformMatrix2fv(c, location, count, transpose, value);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (transpose) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  size_t final_array_size = 0, entry_in_final_array = 0;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, &final_array_size, &entry_in_final_array);
  size_t entries_remaining = final_array_size - entry_in_final_array;
  size_t num_entries = (size_t)count;
  size_t n;
  if (entries_remaining < (size_t)count) {
    /* This would overflow the array, or this is not an array; if not an array, report error,
     * otherwise limit the range of what we'll copy. */
    if (entries_remaining > 1) {
      /* This is an array, copy what we can */
      num_entries = entries_remaining;
    }
    else {
      /* This is not an array, error out */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_mat2: {
      for (n = 0; n < num_entries; ++n) {
        ((float *)mem)[n * 4 + 0] = value[n * 4 + 0];
        ((float *)mem)[n * 4 + 1] = value[n * 4 + 1];
        ((float *)mem)[n * 4 + 2] = value[n * 4 + 2];
        ((float *)mem)[n * 4 + 3] = value[n * 4 + 3];
      }
      break;
    }
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(UniformMatrix3fv)(gl_es2_int location, gl_es2_sizei count, gl_es2_boolean transpose, const gl_es2_float *value) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_UniformMatrix3fv(c, location, count, transpose, value);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (transpose) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  size_t final_array_size = 0, entry_in_final_array = 0;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, &final_array_size, &entry_in_final_array);
  size_t entries_remaining = final_array_size - entry_in_final_array;
  size_t num_entries = (size_t)count;
  size_t n;
  if (entries_remaining < (size_t)count) {
    /* This would overflow the array, or this is not an array; if not an array, report error,
     * otherwise limit the range of what we'll copy. */
    if (entries_remaining > 1) {
      /* This is an array, copy what we can */
      num_entries = entries_remaining;
    }
    else {
      /* This is not an array, error out */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_mat3: {
      for (n = 0; n < num_entries; ++n) {
        ((float *)mem)[n * 9 + 0] = value[n * 9 + 0];
        ((float *)mem)[n * 9 + 1] = value[n * 9 + 1];
        ((float *)mem)[n * 9 + 2] = value[n * 9 + 2];
        ((float *)mem)[n * 9 + 3] = value[n * 9 + 3];
        ((float *)mem)[n * 9 + 4] = value[n * 9 + 4];
        ((float *)mem)[n * 9 + 5] = value[n * 9 + 5];
        ((float *)mem)[n * 9 + 6] = value[n * 9 + 6];
        ((float *)mem)[n * 9 + 7] = value[n * 9 + 7];
        ((float *)mem)[n * 9 + 8] = value[n * 9 + 8];
      }
      break;
    }
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(UniformMatrix4fv)(gl_es2_int location, gl_es2_sizei count, gl_es2_boolean transpose, const gl_es2_float *value) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_UniformMatrix4fv(c, location, count, transpose, value);
  struct gl_es2_program *prog = c->current_program_;
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!prog->program_.gl_last_link_status_) {
    /* program has not been successfully linked */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (location == -1) {
    /* silently ignore */
    gl_es2_ctx_release(c);
    return;
  }
  if (count < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  if (transpose) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  int r;
  void *mem = NULL;
  sl_reg_alloc_kind_t slrak = slrak_void;
  size_t final_array_size = 0, entry_in_final_array = 0;
  r = sl_uniform_get_location_info(&prog->program_.uniforms_, location, &mem, &slrak, NULL, NULL, &final_array_size, &entry_in_final_array);
  size_t entries_remaining = final_array_size - entry_in_final_array;
  size_t num_entries = (size_t)count;
  size_t n;
  if (entries_remaining < (size_t)count) {
    /* This would overflow the array, or this is not an array; if not an array, report error,
     * otherwise limit the range of what we'll copy. */
    if (entries_remaining > 1) {
      /* This is an array, copy what we can */
      num_entries = entries_remaining;
    }
    else {
      /* This is not an array, error out */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
  }
  if (r != SL_ERR_OK) {
    if (r == SL_ERR_NO_MEM) {
      set_gl_err(GL_ES2_OUT_OF_MEMORY);
      gl_es2_ctx_release(c);
      return;
    }
    else if (r == SL_ERR_INVALID_ARG) {
      /* invalid location */
      set_gl_err(GL_ES2_INVALID_OPERATION);
      gl_es2_ctx_release(c);
      return;
    }
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }
  if (!mem) {
    /* Never got the mem ?? */
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  switch (slrak) {
    case slrak_mat4: {
      for (n = 0; n < num_entries; ++n) {
        ((float *)mem)[n * 16 + 0] = value[n * 16 + 0];
        ((float *)mem)[n * 16 + 1] = value[n * 16 + 1];
        ((float *)mem)[n * 16 + 2] = value[n * 16 + 2];
        ((float *)mem)[n * 16 + 3] = value[n * 16 + 3];
        ((float *)mem)[n * 16 + 4] = value[n * 16 + 4];
        ((float *)mem)[n * 16 + 5] = value[n * 16 + 5];
        ((float *)mem)[n * 16 + 6] = value[n * 16 + 6];
        ((float *)mem)[n * 16 + 7] = value[n * 16 + 7];
        ((float *)mem)[n * 16 + 8] = value[n * 16 + 8];
        ((float *)mem)[n * 16 + 9] = value[n * 16 + 9];
        ((float *)mem)[n * 16 + 10] = value[n * 16 + 10];
        ((float *)mem)[n * 16 + 11] = value[n * 16 + 11];
        ((float *)mem)[n * 16 + 12] = value[n * 16 + 12];
        ((float *)mem)[n * 16 + 13] = value[n * 16 + 13];
        ((float *)mem)[n * 16 + 14] = value[n * 16 + 14];
        ((float *)mem)[n * 16 + 15] = value[n * 16 + 15];
      }
      break;
    }
    default:
      set_gl_err(GL_ES2_INVALID_OPERATION);
      break;
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(UseProgram)(gl_es2_uint program) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_UseProgram(c, program);
  uintptr_t prog_name = (uintptr_t)program;
  if (!prog_name) {
    check_old_program_for_deletion(c->current_program_);
    c->current_program_ = NULL;
    gl_es2_ctx_release(c);
    return;
  }
  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (prog) {
    if (c->current_program_ != prog) check_old_program_for_deletion(c->current_program_);
    c->current_program_ = prog;
  }
  else {
    set_bad_program_error(c, program);
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(ValidateProgram)(gl_es2_uint program) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_ValidateProgram(c, program);

  struct gl_es2_program *prog = gl_es2_context_get_program(c, program);
  if (!prog) {
    set_bad_program_error(c, program);
    gl_es2_ctx_release(c);
    return;
  }

  /* A program validates when it has a linked executable. glLinkProgram already
   * rejects programs without compiled shaders and with incompatible varyings, so
   * a successful link is the condition. Validation leaves the link diagnostics in
   * place when they exist; a program that was never linked gets a message. */
  prog->program_.gl_validate_status_ = prog->program_.gl_last_link_status_ ? 1 : 0;
  if (!prog->program_.gl_validate_status_ && !prog->program_.log_.gl_info_log_size_) {
    dx_error(&prog->program_.log_.dx_, "Program has not been successfully linked\n");
  }
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(VertexAttrib1f)(gl_es2_uint index, gl_es2_float x) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_VertexAttrib1f(c, index, x);
  if (index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  c->attribs_.attribs_[index].generic_values_[0] = x;
  c->attribs_.attribs_[index].generic_values_[1] = 0.f;
  c->attribs_.attribs_[index].generic_values_[2] = 0.f;
  c->attribs_.attribs_[index].generic_values_[3] = 1.f;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(VertexAttrib1fv)(gl_es2_uint index, const gl_es2_float *v) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_VertexAttrib1fv(c, index, v);
  if (index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  c->attribs_.attribs_[index].generic_values_[0] = v[0];
  c->attribs_.attribs_[index].generic_values_[1] = 0.f;
  c->attribs_.attribs_[index].generic_values_[2] = 0.f;
  c->attribs_.attribs_[index].generic_values_[3] = 1.f;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(VertexAttrib2f)(gl_es2_uint index, gl_es2_float x, gl_es2_float y) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_VertexAttrib2f(c, index, x, y);
  if (index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  c->attribs_.attribs_[index].generic_values_[0] = x;
  c->attribs_.attribs_[index].generic_values_[1] = y;
  c->attribs_.attribs_[index].generic_values_[2] = 0.f;
  c->attribs_.attribs_[index].generic_values_[3] = 1.f;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(VertexAttrib2fv)(gl_es2_uint index, const gl_es2_float *v) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_VertexAttrib2fv(c, index, v);
  if (index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  c->attribs_.attribs_[index].generic_values_[0] = v[0];
  c->attribs_.attribs_[index].generic_values_[1] = v[1];
  c->attribs_.attribs_[index].generic_values_[2] = 0.f;
  c->attribs_.attribs_[index].generic_values_[3] = 1.f;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(VertexAttrib3f)(gl_es2_uint index, gl_es2_float x, gl_es2_float y, gl_es2_float z) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_VertexAttrib3f(c, index, x, y, z);
  if (index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  c->attribs_.attribs_[index].generic_values_[0] = x;
  c->attribs_.attribs_[index].generic_values_[1] = y;
  c->attribs_.attribs_[index].generic_values_[2] = z;
  c->attribs_.attribs_[index].generic_values_[3] = 1.f;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(VertexAttrib3fv)(gl_es2_uint index, const gl_es2_float *v) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_VertexAttrib3fv(c, index, v);
  if (index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  c->attribs_.attribs_[index].generic_values_[0] = v[0];
  c->attribs_.attribs_[index].generic_values_[1] = v[1];
  c->attribs_.attribs_[index].generic_values_[2] = v[2];
  c->attribs_.attribs_[index].generic_values_[3] = 1.f;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(VertexAttrib4f)(gl_es2_uint index, gl_es2_float x, gl_es2_float y, gl_es2_float z, gl_es2_float w) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_VertexAttrib4f(c, index, x, y, z, w);
  if (index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  c->attribs_.attribs_[index].generic_values_[0] = x;
  c->attribs_.attribs_[index].generic_values_[1] = y;
  c->attribs_.attribs_[index].generic_values_[2] = z;
  c->attribs_.attribs_[index].generic_values_[3] = w;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(VertexAttrib4fv)(gl_es2_uint index, const gl_es2_float *v) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_VertexAttrib4fv(c, index, v);
  if (index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  c->attribs_.attribs_[index].generic_values_[0] = v[0];
  c->attribs_.attribs_[index].generic_values_[1] = v[1];
  c->attribs_.attribs_[index].generic_values_[2] = v[2];
  c->attribs_.attribs_[index].generic_values_[3] = v[3];
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(VertexAttribPointer)(gl_es2_uint index, gl_es2_int size, gl_es2_enum type, gl_es2_boolean normalized, gl_es2_sizei stride, const void *pointer) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_VertexAttribPointer(c, index, size, type, normalized, stride, pointer);
  if (index >= c->attribs_.num_attribs_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  struct attrib *attr = c->attribs_.attribs_ + index;
  int new_size;
  switch (size) {
    case 1:
    case 2:
    case 3:
    case 4:
      new_size = (int)size;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_VALUE);
      gl_es2_ctx_release(c);
      return;
  }

  attrib_data_type_t new_type;
  size_t natural_stride = 0;
  switch (type) {
    case GL_ES2_BYTE:           
      new_type = ADT_BYTE; 
      natural_stride = 1;
      break;
    case GL_ES2_UNSIGNED_BYTE:  
      new_type = ADT_UNSIGNED_BYTE; 
      natural_stride = 1;
      break;
    case GL_ES2_SHORT:          
      new_type = ADT_SHORT; 
      natural_stride = 2;
      break;
    case GL_ES2_UNSIGNED_SHORT: 
      new_type = ADT_UNSIGNED_SHORT; 
      natural_stride = 2;
      break;
    case GL_ES2_FIXED:          
      new_type = ADT_FIXED; 
      natural_stride = 4;
      break;
    case GL_ES2_FLOAT:          
      new_type = ADT_FLOAT; 
      natural_stride = 4;
      break;
    default:
      set_gl_err(GL_ES2_INVALID_ENUM);
      gl_es2_ctx_release(c);
      return;
  }

  if (stride < 0) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  size_t new_stride = (size_t)stride;
  if (!new_stride) new_stride = natural_stride * new_size;

  if (c->array_buffer_) {
    /* Bind array buffer */
    attr->buf_ = &c->array_buffer_->buf_;
  }
  else {
    /* Clear any array buffer binding */
    attr->buf_ = NULL;
  }

  attr->size_ = new_size;
  attr->data_type_ = new_type;
  attr->normalize_ = normalized ? 1 : 0;
  attr->stride_ = new_stride;
  attr->api_stride_ = (size_t)stride;
  attr->ptr_ = (void *)pointer;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(Viewport)(gl_es2_int x, gl_es2_int y, gl_es2_sizei width, gl_es2_sizei height) {
  struct gl_es2_context *c = gl_es2_ctx();
  gl_es2_log_Viewport(c, x, y, width, height);

  if ((width < 0) || (height < 0)) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }
  
  if (x < INT_MIN) x = INT_MIN;
  if (x > INT_MAX) x = INT_MAX;
  if (y < INT_MIN) y = INT_MIN;
  if (y > INT_MAX) y = INT_MAX;

  if (width > GL_ES2_IMPL_MAX_VIEWPORT_DIMS) {
    width = GL_ES2_IMPL_MAX_VIEWPORT_DIMS;
  }
  if (height > GL_ES2_IMPL_MAX_VIEWPORT_DIMS) {
    height = GL_ES2_IMPL_MAX_VIEWPORT_DIMS;
  }
  
  c->vp_x_ = (int32_t)x;
  c->vp_y_ = (int32_t)y;
  c->vp_width_ = (int32_t)width;
  c->vp_height_ = (int32_t)height;
  gl_es2_ctx_release(c);
}

GL_ES2_DECL_SPEC void GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(run_debug_shader)(int program) {
  struct gl_es2_context *c = gl_es2_ctx();

  uintptr_t prog_name = (uintptr_t)program;
  struct gl_es2_program *prog = NULL;
  prog = (struct gl_es2_program *)not_find(&c->program_not_, prog_name);
  if (!prog) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return ;
  }

  if (!prog->program_.linked_debug_shader_) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  int r;
  struct sl_function *vmain = NULL;
  struct sl_shader *debug_shader = prog->program_.linked_debug_shader_;
  vmain = sl_compilation_unit_find_function(&debug_shader->cu_, "main");
  if (!vmain) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return;
  }

  /* Set up execution chain of 1 single isolated row only. */
  uint8_t *exec_chain = debug_shader->exec_.exec_chain_reg_;
  exec_chain[0] = 0;

  r = sl_exec_run(&debug_shader->exec_, vmain, 0);

  if (r) {
    set_gl_err(GL_ES2_INVALID_OPERATION);
    gl_es2_ctx_release(c);
    return;
  }

  gl_es2_ctx_release(c);
  return ;
}

GL_ES2_DECL_SPEC const char *GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(get_shader_debug_string)(int shader) {
  struct gl_es2_context *c = gl_es2_ctx();

  uintptr_t shad_name = (uintptr_t)shader;
  struct gl_es2_shader *shad = NULL;
  shad = (struct gl_es2_shader *)not_find(&c->shader_not_, shad_name);
  if (!shad) {
    set_gl_err(GL_ES2_INVALID_VALUE);
    gl_es2_ctx_release(c);
    return "";
  }
  const char *text = shad->shader_.exec_.dump_text_ ? shad->shader_.exec_.dump_text_ : "";
  gl_es2_ctx_release(c);
  return text;
}

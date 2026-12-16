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

/* Modified by Nat: detached shaders from the backend program on glDetachShader and initialized the new linked-shader bookkeeping; exported the context lifetime functions; the context lock is a mulle_thread_mutex_t directly now that the thread_mutex wrapper is gone; gl_es2_ctx_dont_lock() asserts in debug builds that the calling thread owns the lock; added `default: break;` to the storage-size switch so -Wswitch does not fire (2026). */

#ifndef STDLIB_H_INCLUDED
#define STDLIB_H_INCLUDED
#include <stdlib.h>
#endif

#ifndef GL_ES2_IMPL_H_INCLUDED
#define GL_ES2_IMPL_H_INCLUDED
#include "gl_es2_impl.h"
#endif

#ifndef GL_ES2_CONTEXT_H_INCLUDED
#define GL_ES2_CONTEXT_H_INCLUDED
#include "gl_es2_context.h"
#endif

#ifndef GL_ES2_LOG_H_INCLUDED
#define GL_ES2_LOG_H_INCLUDED
#include "gl_es2_log.h"
#endif

#ifndef THREAD_CONTEXT_H_INCLUDED
#define THREAD_CONTEXT_H_INCLUDED
#include "thread_context.h"
#endif

#ifndef SAMPLER_2D_H_INCLUDED
#define SAMPLER_2D_H_INCLUDED
#include "sampler_2d.h"
#endif

#ifndef SL_DEFS_H_INCLUDED
#define SL_DEFS_H_INCLUDED
#include "sl_defs.h"
#endif

#ifndef ASSERT_H_INCLUDED
#define ASSERT_H_INCLUDED
#include <assert.h>
#endif

#ifndef STRING_H_INCLUDED
#define STRING_H_INCLUDED
#include <string.h>
#endif

void gl_es2_framebuffer_attachment_init(struct gl_es2_framebuffer *fb, struct gl_es2_framebuffer_attachment *fa) {
  fa->kind_ = gl_es2_faot_none;
  fa->v_.rb_ = NULL;
  fa->level_ = 0;
  fa->cube_map_face_ = gl_es2_cube_map_positive_x;
  fa->next_ = fa->prev_ = NULL;
  fa->fb_ = fb;
}

void gl_es2_framebuffer_attachment_cleanup(struct gl_es2_framebuffer_attachment *fa) {
  gl_es2_framebuffer_attachment_detach(fa);
}

void gl_es2_framebuffer_attachment_detach(struct gl_es2_framebuffer_attachment *fa) {
  if ((fa->kind_ == gl_es2_faot_renderbuffer) && (fa->v_.rb_)) {
    struct gl_es2_renderbuffer *rb;
    rb = fa->v_.rb_;
    if (fa->next_ == fa) {
      rb->first_framebuffer_attached_to_ = NULL;
    }
    else /* not the last attachment to this renderbuffer */ {
      if (rb->first_framebuffer_attached_to_ == fa) {
        rb->first_framebuffer_attached_to_ = fa->next_;
      }
      fa->next_->prev_ = fa->prev_;
      fa->prev_->next_ = fa->next_;
    }
    fa->kind_ = gl_es2_faot_none;
    fa->v_.rb_ = NULL;
    fa->next_ = fa->prev_ = NULL;
    gl_es2_renderbuffer_delete_if_unreferenced(rb);
  }
  else if (fa->kind_ == gl_es2_faot_texture) {
    struct gl_es2_texture *tex;
    tex = fa->v_.tex_;
    if (fa->next_ == fa) {
      tex->first_framebuffer_attached_to_ = NULL;
    }
    else /* not the last attachment to this framebuffer */ {
      if (tex->first_framebuffer_attached_to_ == fa) {
        tex->first_framebuffer_attached_to_ = fa->next_;
      }
      fa->next_->prev_ = fa->prev_;
      fa->prev_->next_ = fa->next_;
    }
    fa->kind_ = gl_es2_faot_none;
    fa->v_.tex_ = NULL;
    fa->next_ = fa->prev_ = NULL;
    gl_es2_texture_delete_if_unreferenced(tex);
  }
  else /* gl_es2_faot_none -- no attachment */ {
  }
}

void gl_es2_framebuffer_attachment_attach_texture(struct gl_es2_framebuffer_attachment *fa, struct gl_es2_texture *tex) {
  gl_es2_framebuffer_attachment_detach(fa);
  if (!tex) return;
  fa->kind_ = gl_es2_faot_texture;
  fa->v_.tex_ = tex;
  if (tex->first_framebuffer_attached_to_) {
    fa->next_ = tex->first_framebuffer_attached_to_;
    fa->prev_ = fa->next_->prev_;
    fa->prev_->next_ = fa->next_->prev_ = fa;
  }
  else {
    fa->next_ = fa->prev_ = fa;
    tex->first_framebuffer_attached_to_ = fa;
  }
  fa->level_ = 0;
  fa->cube_map_face_ = gl_es2_cube_map_positive_x; /* caller should override; this just sets the default */
}

void gl_es2_framebuffer_attachment_attach_renderbuffer(struct gl_es2_framebuffer_attachment *fa, struct gl_es2_renderbuffer *rb) {
  gl_es2_framebuffer_attachment_detach(fa);
  if (!rb) return;
  fa->kind_ = gl_es2_faot_renderbuffer;
  fa->v_.rb_ = rb;
  if (rb->first_framebuffer_attached_to_) {
    fa->next_ = rb->first_framebuffer_attached_to_;
    fa->prev_ = fa->next_->prev_;
    fa->prev_->next_ = fa->next_->prev_ = fa;
  }
  else {
    fa->next_ = fa->prev_ = fa;
    rb->first_framebuffer_attached_to_ = fa;
  }
  fa->level_ = 0;
  fa->cube_map_face_ = gl_es2_cube_map_positive_x;
}

void gl_es2_framebuffer_attachment_raw_ptr(struct gl_es2_framebuffer_attachment *fa, void **prawptr, size_t *pstride) {
  switch (fa->kind_) {
    case gl_es2_faot_none:
      *prawptr = NULL;
      *pstride = 0;
      break;
    case gl_es2_faot_renderbuffer:
      *prawptr = fa->v_.rb_->bitmap_;
      *pstride = fa->v_.rb_->num_bytes_per_bitmap_row_;
      break;
    case gl_es2_faot_texture: {
      struct sampler_2d *s2d = gl_es2_framebuffer_attachment_get_texture_sampler_2d(fa);
      /* The attachment names a specific mip level; use that level's map, not
       * level 0, which may be undefined when only a higher level was given. */
      if (s2d && s2d->num_maps_ && (unsigned) fa->level_ < (unsigned) s2d->num_maps_) {
        *prawptr = s2d->mipmaps_[fa->level_].bitmap_;
        *pstride = s2d->mipmaps_[fa->level_].num_bytes_per_bitmap_row_;
      }
      else {
        *prawptr = NULL;
        *pstride = 0;
      }
      break;
    }
    default:
      *prawptr = NULL;
      *pstride = 0;
      break;
  }
}

struct sampler_2d *gl_es2_framebuffer_attachment_get_texture_sampler_2d(struct gl_es2_framebuffer_attachment *fa) {
  if (fa->kind_ != gl_es2_faot_texture) return NULL;
  struct gl_es2_texture *tex = fa->v_.tex_;
  if (tex->kind_ == gl_es2_texture_2d) {
    return &tex->texture_2d_;
  }
  if (tex->kind_ != gl_es2_texture_cube_map) {
    return NULL;
  }
  return gl_es2_texture_get_sampler_2d_for_cube_map_face(tex, fa->cube_map_face_);
}

/* Whether a read of the color attachment returns an alpha channel the format
 * defines. Several formats are stored four bytes to the pixel without defining
 * an alpha channel: GL_RGB565 and GL_RGB8 land on the RGBA32 renderbuffer
 * layout, and an RGB texture is stored as RGBA. A read of any of those returns
 * alpha 1 whatever the storage holds (ES 2.0 v2.0.25 3.6.3, and table 3.12 for
 * a texture), so glReadPixels() has to overwrite the stored byte. LUMINANCE and
 * RGB read as opaque for the same reason; ALPHA and LUMINANCE_ALPHA do carry
 * one. */
int gl_es2_framebuffer_attachment_color_has_alpha(struct gl_es2_framebuffer_attachment *fa) {
  switch (fa->kind_) {
    case gl_es2_faot_renderbuffer:
      switch (fa->v_.rb_->internal_format_) {
        case GL_ES2_RGBA4:
        case GL_ES2_RGBA8:
        case GL_ES2_RGBA5_A1:
          return 1;
        default:
          return 0;
      }
    case gl_es2_faot_texture: {
      struct sampler_2d *s2d = gl_es2_framebuffer_attachment_get_texture_sampler_2d(fa);
      if (!s2d || !s2d->num_maps_ || (unsigned) fa->level_ >= (unsigned) s2d->num_maps_)
        return 0;
      switch (s2d->mipmaps_[ fa->level_].read_components_) {
        case s2d_rgba:
        case s2d_luminance_alpha:
        case s2d_alpha:
          return 1;
        default:
          return 0;
      }
    }
    default:
      return 0;
  }
}

static int gl_es2_framebuffer_attachment_get_dims(struct gl_es2_framebuffer_attachment *fa, int *pwidth, int *pheight) {
  switch (fa->kind_) {
    case gl_es2_faot_none:
      return 0;
    case gl_es2_faot_renderbuffer:
      *pwidth = fa->v_.rb_->width_;
      *pheight = fa->v_.rb_->height_;
      return 1;
    case gl_es2_faot_texture: {
      struct sampler_2d *s2d = gl_es2_framebuffer_attachment_get_texture_sampler_2d(fa);
      /* Dimensions come from the level the attachment names. A level whose map
       * is undefined (or out of range) has no usable dimensions. */
      if (s2d && s2d->num_maps_ && (unsigned) fa->level_ < (unsigned) s2d->num_maps_) {
        *pwidth = s2d->mipmaps_[fa->level_].width_;
        *pheight = s2d->mipmaps_[fa->level_].height_;
      }
      else {
        *pwidth = *pheight = 0;
      }
      return 1;
    }
  }
  return 0;
}

int gl_es2_framebuffer_get_dims(struct gl_es2_framebuffer *fb, int *pwidth, int *pheight) {
  int width, height;
  if (!gl_es2_framebuffer_attachment_get_dims(&fb->color_attachment0_, &width, &height) &&
      !gl_es2_framebuffer_attachment_get_dims(&fb->depth_attachment_, &width, &height) &&
      !gl_es2_framebuffer_attachment_get_dims(&fb->stencil_attachment_, &width, &height)) {
    /* No attachments */
    *pwidth = *pheight = 0;
    return 0;
  }
  *pwidth = width;
  *pheight = height;
  return 1;
}

int gl_es2_framebuffer_get_bitmap_row_num(struct gl_es2_framebuffer *fa, int y) {
  int width = 0, height = 0;
  if (!gl_es2_framebuffer_get_dims(fa, &width, &height)) {
    return 0;
  }
  return height - y - 1;
}

enum gl_es2_framebuffer_completeness gl_es2_framebuffer_check_completeness(struct gl_es2_framebuffer *fb) {
  if (!fb) return gl_es2_framebuffer_incomplete_unsupported;
  int width, height;
  if (!gl_es2_framebuffer_get_dims(fb, &width, &height)) {
    /* No attachments */
    return gl_es2_framebuffer_incomplete_missing_attachment;
  }

  int have_zero_dim = 0;
  int attachment_width;
  int attachment_height;

  if (gl_es2_framebuffer_attachment_get_dims(&fb->color_attachment0_, &attachment_width, &attachment_height)) {
    have_zero_dim = have_zero_dim || !attachment_width || !attachment_height;
  }
  if (gl_es2_framebuffer_attachment_get_dims(&fb->depth_attachment_, &attachment_width, &attachment_height)) {
    have_zero_dim = have_zero_dim || !attachment_width || !attachment_height;
  }
  if (gl_es2_framebuffer_attachment_get_dims(&fb->stencil_attachment_, &attachment_width, &attachment_height)) {
    have_zero_dim = have_zero_dim || !attachment_width || !attachment_height;
  }

  if (have_zero_dim) {
    /* One of the attached images has a 0 width or height */
    return gl_es2_framebuffer_incomplete_attachment;
  }

  int not_same_dims = 0;

  if (gl_es2_framebuffer_attachment_get_dims(&fb->color_attachment0_, &attachment_width, &attachment_height)) {
    not_same_dims = not_same_dims || (width != attachment_width);
    not_same_dims = not_same_dims || (height != attachment_height);
  }
  if (gl_es2_framebuffer_attachment_get_dims(&fb->depth_attachment_, &attachment_width, &attachment_height)) {
    not_same_dims = not_same_dims || (width != attachment_width);
    not_same_dims = not_same_dims || (height != attachment_height);
  }
  if (gl_es2_framebuffer_attachment_get_dims(&fb->stencil_attachment_, &attachment_width, &attachment_height)) {
    not_same_dims = not_same_dims || (width != attachment_width);
    not_same_dims = not_same_dims || (height != attachment_height);
  }

  if (not_same_dims) {
    return gl_es2_framebuffer_incomplete_dimensions;
  }

  /* Check the formats are ok */
  int format_ok = 1;
  if (fb->color_attachment0_.kind_ == gl_es2_faot_renderbuffer) {
    struct gl_es2_renderbuffer *rb = fb->color_attachment0_.v_.rb_;
    format_ok = format_ok && (rb->format_ == gl_es2_renderbuffer_format_rgba32);
  }
  else if (fb->color_attachment0_.kind_ == gl_es2_faot_texture) {
    struct sampler_2d *s2d = gl_es2_framebuffer_attachment_get_texture_sampler_2d(&fb->color_attachment0_);
    int level = fb->color_attachment0_.level_;
    format_ok = format_ok && s2d && s2d->num_maps_ &&
                (unsigned) level < (unsigned) s2d->num_maps_ &&
                (s2d->mipmaps_[level].components_ == s2d_rgb ||
                 s2d->mipmaps_[level].components_ == s2d_rgba);
  }
  if (fb->depth_attachment_.kind_ == gl_es2_faot_renderbuffer) {
    struct gl_es2_renderbuffer *rb = fb->depth_attachment_.v_.rb_;
    /* GL_DEPTH24_STENCIL8 is only stored as a depth-only buffer (see the note
     * in gl_es2_format.c) and GL_OES_packed_depth_stencil is not advertised, so
     * a renderbuffer created with it is not a usable depth attachment either:
     * reporting the framebuffer complete would hand the application a
     * framebuffer whose stencil half silently does nothing. */
    format_ok = format_ok && (rb->internal_format_ != GL_ES2_DEPTH24_STENCIL8) &&
                ((rb->format_ == gl_es2_renderbuffer_format_depth16) ||
                 (rb->format_ == gl_es2_renderbuffer_format_depth32));
  }
  else if (fb->depth_attachment_.kind_ == gl_es2_faot_texture) {
    /* currently no textures supported with depth-buffer characteristics */
    format_ok = 0;
  }
  if (fb->stencil_attachment_.kind_ == gl_es2_faot_renderbuffer) {
    struct gl_es2_renderbuffer *rb = fb->stencil_attachment_.v_.rb_;
    /* GL_DEPTH24_STENCIL8 stores as depth32, so it is not a stencil buffer
     * here either -- the renderable stencil formats are GL_STENCIL_INDEX8,
     * which is stored 8 bits wide, and the library's own 16 bit variant. */
    format_ok = format_ok && ((rb->format_ == gl_es2_renderbuffer_format_stencil8) ||
                              (rb->format_ == gl_es2_renderbuffer_format_stencil16));
  }
  else if (fb->stencil_attachment_.kind_ == gl_es2_faot_texture) {
    /* currently no textures supported with stencil-buffer characteristics */
    format_ok = 0;
  }
  if (!format_ok) return gl_es2_framebuffer_incomplete_attachment;

  return gl_es2_framebuffer_complete;
}

void gl_es2_program_shader_attachment_init(struct gl_es2_program *prog, struct gl_es2_program_shader_attachment *psa) {
  psa->program_ = prog;
  psa->shader_ = NULL;
  psa->next_ = psa->prev_ = NULL;
}

void gl_es2_program_shader_attachment_cleanup(struct gl_es2_program_shader_attachment *psa) {
  gl_es2_program_shader_attachment_detach(psa);
}

void gl_es2_program_shader_attachment_detach(struct gl_es2_program_shader_attachment *psa) {
  struct gl_es2_shader *shad;
  shad = psa->shader_;
  if (shad) {
    if (psa->next_ == psa) {
      shad->first_program_attached_to_ = NULL;
    }
    else {
      if (shad->first_program_attached_to_ == psa) {
        shad->first_program_attached_to_ = psa->next_;
      }
      psa->next_->prev_ = psa->prev_;
      psa->prev_->next_ = psa->next_;
    }
    psa->shader_ = NULL;
    psa->next_ = psa->prev_ = NULL;

#if ! defined( AEX_SHOW_ORIGINAL_BUG)
    /* Keep the backend attachment in sync; the linked shader reference (if any)
     * remains unaffected. */
    sl_program_detach_shader(&psa->program_->program_, &shad->shader_);
#else
    /* Pre-fix: only the GL-side attachment was dropped, leaving the backend
     * program with a dangling shader pointer. */
#endif
  }
}

void gl_es2_program_shader_attachment_attach(struct gl_es2_program_shader_attachment *psa, struct gl_es2_shader *shad) {
  gl_es2_program_shader_attachment_detach(psa);
  if (!shad) return;
  psa->shader_ = shad;
  if (shad->first_program_attached_to_) {
    psa->next_ = shad->first_program_attached_to_;
    psa->prev_ = psa->next_->prev_;
    psa->prev_->next_ = psa->next_->prev_ = psa;
  }
  else {
    psa->next_ = psa->prev_ = psa;
    shad->first_program_attached_to_ = psa;
  }
  /* Wire up the backend implementation as well */
  sl_program_attach_shader(&psa->program_->program_, &shad->shader_);
}


void gl_es2_framebuffer_init(struct gl_es2_framebuffer *fb) {
  static unsigned long framebuffer_init_counter_ = 0;
  gl_es2_framebuffer_attachment_init(fb, &fb->color_attachment0_);
  gl_es2_framebuffer_attachment_init(fb, &fb->depth_attachment_);
  gl_es2_framebuffer_attachment_init(fb, &fb->stencil_attachment_);
  /* A fresh (re)initialization invalidates any backend's cached target; use a
   * monotonically increasing counter so even repeated inits differ. */
  fb->content_generation_ = ++framebuffer_init_counter_;
}

void gl_es2_framebuffer_cleanup(struct gl_es2_framebuffer *fb) {
  gl_es2_framebuffer_attachment_cleanup(&fb->color_attachment0_);
  gl_es2_framebuffer_attachment_cleanup(&fb->depth_attachment_);
  gl_es2_framebuffer_attachment_cleanup(&fb->stencil_attachment_);
}

void gl_es2_renderbuffer_init(struct gl_es2_renderbuffer *rb) {
  rb->first_framebuffer_attached_to_ = NULL;
  rb->flagged_for_deletion_ = 0;
  rb->format_ = gl_es2_renderbuffer_format_none;
  rb->internal_format_ = GL_ES2_RGBA4;
  rb->width_ = 0;
  rb->height_ = 0;
  rb->bitmap_ = NULL;
  rb->num_bytes_per_bitmap_row_ = 0;
}

void gl_es2_renderbuffer_cleanup(struct gl_es2_renderbuffer *rb) {
  rb->flagged_for_deletion_ = 0; /* a real free supersedes a pending delete */
  while (rb->first_framebuffer_attached_to_) {
    gl_es2_framebuffer_attachment_detach(rb->first_framebuffer_attached_to_);
  }
  if (rb->bitmap_) free(rb->bitmap_);
}

/* Drop the renderbuffer's image from the currently bound framebuffer and free
 * it if nothing else refers to it. GLES2 (4.4.4) only detaches a deleted
 * renderbuffer from the *currently bound* framebuffer; an attachment on any
 * other framebuffer keeps referring to this object, so it stays alive (flagged)
 * until its last attachment is gone.
 *
 * The *name*, though, is released at once: glIsRenderbuffer() reports it gone
 * immediately and glGenRenderbuffers() may reuse it for a fresh object, which
 * then no longer aliases this surviving one. See gl_es2_texture_delete() for the
 * same reasoning. */
void gl_es2_renderbuffer_delete(struct gl_es2_renderbuffer *rb) {
  struct gl_es2_context *c = gl_es2_ctx_dont_lock();
  struct gl_es2_framebuffer_attachment *fa;
  ref_range_mark_range_free(&c->renderbuffer_rra_, rb->no_.name_, rb->no_.name_ + 1);
  not_remove(&c->renderbuffer_not_, &rb->no_);
  fa = rb->first_framebuffer_attached_to_;
  while (fa) {
    struct gl_es2_framebuffer_attachment *next;
    next = (fa->next_ == fa) ? NULL : fa->next_;
    if (fa->fb_ == c->framebuffer_) {
      gl_es2_framebuffer_attachment_detach(fa);
    }
    fa = next;
  }
  rb->flagged_for_deletion_ = 1;
  gl_es2_renderbuffer_delete_if_unreferenced(rb);
}

void gl_es2_renderbuffer_delete_if_unreferenced(struct gl_es2_renderbuffer *rb) {
  if (!rb->flagged_for_deletion_ || rb->first_framebuffer_attached_to_) {
    return;
  }
  /* The name was already released in gl_es2_renderbuffer_delete(). */
  gl_es2_renderbuffer_cleanup(rb);
  free(rb);
}

int gl_es2_renderbuffer_storage(struct gl_es2_renderbuffer *rb, enum gl_es2_renderbuffer_format format, uint32_t width, uint32_t height) {
  size_t num_bytes_per_row;
  size_t num_bytes_per_pixel = 0;
  switch (format) { 
    case gl_es2_renderbuffer_format_rgba32:
      num_bytes_per_pixel = 4;
      break;
    case gl_es2_renderbuffer_format_depth16:
      num_bytes_per_pixel = 2;
      break;
    case gl_es2_renderbuffer_format_depth32:
      num_bytes_per_pixel = 4;
      break;
    case gl_es2_renderbuffer_format_stencil8:
      num_bytes_per_pixel = 1;
      break;
    case gl_es2_renderbuffer_format_stencil16:
      num_bytes_per_pixel = 2;
      break;
    default: break;
  }

  /* align to 16 bytes */
  if (width > (SIZE_MAX / num_bytes_per_pixel)) {
    return SL_ERR_OVERFLOW;
  }
  num_bytes_per_row = num_bytes_per_pixel * width;

  if (num_bytes_per_row > (SIZE_MAX - 16)) {
    return SL_ERR_OVERFLOW;
  }
  num_bytes_per_row = (num_bytes_per_row + 15) & ~(size_t)15;

  if (height > (SIZE_MAX / num_bytes_per_row)) {
    return SL_ERR_OVERFLOW;
  }

  /* oversize the height to accommodate for 2x2 pixel fragment processing,
   * if the height is odd, we'll need an extra row of scratch memory allocated such
   * that an even line follows the last (odd) line. */
  uint32_t alloc_height = (height + 1) & ~(uint32_t)1;

  void *bmp = malloc(num_bytes_per_row * alloc_height);
  if (!bmp) {
    return SL_ERR_NO_MEM;
  }
  /* Zero the whole allocation. The blitter only writes the pixels a draw or a
   * clear touches, and it does not necessarily define every byte of the edge
   * words it merges into. A freshly allocated renderbuffer is read by
   * ReadPixels and by framebuffer blits before anything has drawn into it, so
   * leaving it uninitialised trips valgrind and leaks heap contents. This
   * mirrors sampler_2d_set_storage, which zeroes texture storage for the same
   * reason. */
  memset(bmp, 0, num_bytes_per_row * alloc_height);

  if (rb->bitmap_) free(rb->bitmap_);
  rb->format_ = format;
  rb->width_ = (int)width;
  rb->height_ = (int)height;
  rb->num_bytes_per_bitmap_row_ = num_bytes_per_row;
  rb->bitmap_ = bmp;

  return SL_ERR_OK;
}

void gl_es2_texture_init(struct gl_es2_texture *tex) {
  tex->kind_ = gl_es2_texture_invalid;
  tex->first_framebuffer_attached_to_ = NULL;
  tex->flagged_for_deletion_ = 0;
  sampler_2d_init(&tex->texture_2d_);
  size_t n;
  for (n = 0; n < 6; ++n) {
    sampler_2d_init(&tex->texture_cube_maps_[n]);
    /* Every face needs to see the other five: whether a cube map may be sampled
     * at all depends on all six faces together (see sampler_2d.h). The array
     * lives in the texture object and does not move. */
    tex->texture_cube_maps_[n].cube_map_faces_ = tex->texture_cube_maps_;
  }
}

/* Recomputes completeness for the texture's 2D image and all six cube map
 * faces. A face cannot be judged on its own, so specifying the image of one
 * face can change the verdict for the other five, and the GL layer changes
 * storage one face at a time. */
void gl_es2_texture_update_completeness(struct gl_es2_texture *tex) {
  size_t n;
  sampler_2d_update_completeness(&tex->texture_2d_);
  for (n = 0; n < 6; ++n) {
    sampler_2d_update_completeness(&tex->texture_cube_maps_[n]);
  }
}

void gl_es2_texture_cleanup(struct gl_es2_texture *tex) {
  tex->flagged_for_deletion_ = 0; /* a real free supersedes a pending delete */
  while (tex->first_framebuffer_attached_to_) {
    gl_es2_framebuffer_attachment_detach(tex->first_framebuffer_attached_to_);
  }
  sampler_2d_cleanup(&tex->texture_2d_);
  size_t n;
  for (n = 0; n < 6; ++n) {
    sampler_2d_cleanup(&tex->texture_cube_maps_[n]);
  }
  named_object_cleanup(&tex->no_);
}

/* Detach the texture from every texture unit and from the currently bound
 * framebuffer, then free it if nothing else refers to it. As with
 * renderbuffers, a delete only detaches from the *currently bound* framebuffer;
 * a texture attached to another framebuffer survives (flagged) until that
 * attachment is gone (GLES2 4.4.4, "if a texture object is deleted while its
 * image is attached to the currently bound framebuffer, it is as if
 * glFramebufferTexture2D had been called ... with texture 0").
 *
 * The *name* is always released right away, even while the object survives as
 * an attachment: glIsTexture() reports the name gone at once, and a later
 * glGenTextures() may hand the same name to a brand new object. The surviving
 * object keeps its former name_ only so that a query of the framebuffer's
 * attachment can report it. Do not free the name in
 * gl_es2_texture_delete_if_unreferenced(): by then it may belong to someone
 * else. */
void gl_es2_texture_delete(struct gl_es2_texture *tex) {
  struct gl_es2_context *c = gl_es2_ctx_dont_lock();
  size_t m;
  ref_range_mark_range_free(&c->texture_rra_, tex->no_.name_, tex->no_.name_ + 1);
  not_remove(&c->texture_not_, &tex->no_);
  for (m = 0; m < c->num_active_texture_units_; ++m) {
    if (c->active_texture_units_[m].texture_2d_ == tex) {
      c->active_texture_units_[m].texture_2d_ = &c->active_texture_units_[m].default_texture_2d_;
    }
    else if (c->active_texture_units_[m].texture_cube_map_ == tex) {
      c->active_texture_units_[m].texture_cube_map_ = &c->active_texture_units_[m].default_cube_map_;
    }
  }
  struct gl_es2_framebuffer_attachment *fa;
  fa = tex->first_framebuffer_attached_to_;
  while (fa) {
    struct gl_es2_framebuffer_attachment *next;
    next = (fa->next_ == fa) ? NULL : fa->next_;
    if (fa->fb_ == c->framebuffer_) {
      gl_es2_framebuffer_attachment_detach(fa);
    }
    fa = next;
  }
  tex->flagged_for_deletion_ = 1;
  gl_es2_texture_delete_if_unreferenced(tex);
}

void gl_es2_texture_delete_if_unreferenced(struct gl_es2_texture *tex) {
  if (!tex->flagged_for_deletion_ || tex->first_framebuffer_attached_to_) {
    return;
  }
  /* The name was already released in gl_es2_texture_delete(). */
  gl_es2_texture_cleanup(tex);
  free(tex);
}

struct sampler_2d *gl_es2_texture_get_sampler_2d_for_cube_map_face(struct gl_es2_texture *tex, enum gl_es2_cube_map_face cube_map_face) {
  switch (cube_map_face) {
    case gl_es2_cube_map_positive_x: return &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_x];
    case gl_es2_cube_map_negative_x: return &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_x];
    case gl_es2_cube_map_positive_y: return &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_y];
    case gl_es2_cube_map_negative_y: return &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_y];
    case gl_es2_cube_map_positive_z: return &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_z];
    case gl_es2_cube_map_negative_z: return &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_z];
  }
  return NULL;
}

struct sampler_2d *gl_es2_texture_get_sampler_2d_for_gl_es2_cube_map_face(struct gl_es2_texture *tex, int cube_map_face) {
  switch (cube_map_face) {
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X: return &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_x];
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X: return &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_x];
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y: return &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_y];
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y: return &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_y];
    case GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z: return &tex->texture_cube_maps_[gl_es2_texture_cube_map_positive_z];
    case GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z: return &tex->texture_cube_maps_[gl_es2_texture_cube_map_negative_z];
  }
  return NULL;
}

void gl_es2_texture_unit_init(struct gl_es2_texture_unit *tex_unit) {
  gl_es2_texture_init(&tex_unit->default_texture_2d_);
  gl_es2_texture_init(&tex_unit->default_cube_map_);
  tex_unit->texture_2d_ = &tex_unit->default_texture_2d_;
  tex_unit->texture_cube_map_ = &tex_unit->default_cube_map_;

  /* Reset the default objects; this also ensures their name is 0 */
  named_object_init(&tex_unit->default_texture_2d_.no_);
  named_object_init(&tex_unit->default_cube_map_.no_);
  tex_unit->default_texture_2d_.kind_ = gl_es2_texture_2d;
  tex_unit->default_cube_map_.kind_ = gl_es2_texture_cube_map;
}

void gl_es2_texture_unit_cleanup(struct gl_es2_texture_unit *tex_unit) {
  gl_es2_texture_cleanup(&tex_unit->default_texture_2d_);
  gl_es2_texture_cleanup(&tex_unit->default_cube_map_);
}

void gl_es2_buffer_init(struct gl_es2_buffer *buf) {
  data_buffer_init(&buf->buf_);
  buf->usage_ = GL_ES2_STATIC_DRAW;
}

void gl_es2_buffer_cleanup(struct gl_es2_buffer *buf) {
  data_buffer_cleanup(&buf->buf_);
}

/* Programs and shaders share one name pool (gl_es2_context::program_shader_rra_)
 * but keep separate object tables. The name is looked up in the table for the
 * type the caller wants, so a name that actually names an object of the other
 * type comes back NULL. Callers that must tell "wrong object type" from "no
 * such name" ask for the other type as well. */
struct gl_es2_program *gl_es2_context_get_program(struct gl_es2_context *c, gl_es2_uint name) {
  return (struct gl_es2_program *)not_find(&c->program_not_, (uintptr_t)name);
}

struct gl_es2_shader *gl_es2_context_get_shader(struct gl_es2_context *c, gl_es2_uint name) {
  return (struct gl_es2_shader *)not_find(&c->shader_not_, (uintptr_t)name);
}

void gl_es2_program_init(struct gl_es2_program *prog) {
  prog->flagged_for_deletion_ = 0;
  gl_es2_program_shader_attachment_init(prog, &prog->vertex_shader_);
  gl_es2_program_shader_attachment_init(prog, &prog->fragment_shader_);
  gl_es2_program_shader_attachment_init(prog, &prog->debug_shader_);
  prog->linked_vertex_shader_ = NULL;
  prog->linked_fragment_shader_ = NULL;
  prog->linked_debug_shader_ = NULL;
  sl_program_init(&prog->program_);
}

void gl_es2_program_cleanup(struct gl_es2_program *prog) {
  gl_es2_program_shader_attachment_cleanup(&prog->vertex_shader_);
  gl_es2_program_shader_attachment_cleanup(&prog->fragment_shader_);
  gl_es2_program_shader_attachment_cleanup(&prog->debug_shader_);
  sl_program_cleanup(&prog->program_);
}

void gl_es2_shader_init(struct gl_es2_shader *shad) {
  shad->flagged_for_deletion_ = 0;
  shad->first_program_attached_to_ = NULL;

  shad->num_programs_linked_ = 0;
  shad->compilation_status_ = 0;

  sl_shader_init(&shad->shader_);
}

void gl_es2_shader_cleanup(struct gl_es2_shader *shad) {
  while (shad->first_program_attached_to_) {
    gl_es2_program_shader_attachment_detach(shad->first_program_attached_to_);
  }

  sl_shader_cleanup(&shad->shader_);
}


GL_ES2_DECL_SPEC void gl_es2_ctx_init(struct gl_es2_context *c) {
  mulle_thread_mutex_init(&c->lock_);
#ifndef NDEBUG
  c->lock_owner_ = 0; /* no thread holds lock_ yet */
#endif
  c->backend_ = NULL; /* software rasterizer is the default; a GPU backend overrides this */
  c->is_egl_context_ = 0; /* EGL will override this if we're called from there */
  c->is_detailed_debug_frame_ = 0; /* Set to true by EGL */
  c->debug_frame_ordinal_ = 0;
  c->debug_frame_op_ = 0;
  c->log_file_ = NULL;
  c->log_callback_ = NULL;
  c->log_callback_user_data_ = NULL;
  c->debug_callback_ = NULL;
  c->debug_callback_user_data_ = NULL;
  c->log_line_ = NULL;
  c->log_line_length_ = 0;
  c->log_line_capacity_ = 0;
  c->current_error_ = GL_ES2_NO_ERROR;

  ref_range_allocator_init(&c->framebuffer_rra_);
  not_init(&c->framebuffer_not_);

  ref_range_allocator_init(&c->renderbuffer_rra_);
  not_init(&c->renderbuffer_not_);

  ref_range_allocator_init(&c->texture_rra_);
  not_init(&c->texture_not_);

  ref_range_allocator_init(&c->buffer_rra_);
  not_init(&c->buffer_not_);

  ref_range_allocator_init(&c->program_shader_rra_);
  not_init(&c->program_not_);

  not_init(&c->shader_not_);

  attrib_set_init(&c->attribs_);

  rasterizer_init(&c->ras_);

  gl_es2_renderbuffer_init(&c->default_color_attachment_);
  gl_es2_renderbuffer_init(&c->default_depth_attachment_);
  gl_es2_renderbuffer_init(&c->default_stencil_attachment_);

  c->framebuffer_ = NULL;
  c->renderbuffer_ = NULL;

  c->num_active_texture_units_ = GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS;
  c->current_active_texture_unit_ = 0;
  size_t n;
  for (n = 0; n < c->num_active_texture_units_; ++n) {
    gl_es2_texture_unit_init(c->active_texture_units_ + n);
  }
  for (n = 0; n < c->num_active_texture_units_; ++n) {
    c->sampler_2D_uniform_loading_table_[n] = NULL;
    c->sampler_Cube_uniform_loading_table_[n] = NULL;
  }

  c->array_buffer_ = NULL;
  c->element_array_buffer_ = NULL;
  c->current_program_ = NULL;

  c->is_depth_test_enabled_ = 0;
  c->zbuf_func_ = PAZF_LESS;

  c->is_culling_enabled_ = 0;
  c->cull_face_mode_ = gl_es2_cull_face_back;
  c->front_face_ = gl_es2_front_face_counterclockwise;

  c->near_plane_ = 0.f;
  c->far_plane_ = 1.f;

  c->vp_x_ = c->vp_y_ = 0;
  c->vp_width_ = c->vp_height_ = 0;

  c->is_scissor_test_enabled_ = 0; /* default off */

  /* should initialize to window-supplied-framebuffer as soon as it's attached */
  c->scissor_left_ = 0;
  c->scissor_bottom_counted_from_bottom_ = 0;
  c->scissor_width_ = 0;
  c->scissor_height_ = 0;

  c->stencil_writemask_ = ~(uint32_t)0;
  c->stencil_back_writemask_ = ~(uint32_t)0;
  c->stencil_func_ = PASF_ALWAYS;
  c->stencil_func_ref_ = 0;
  c->stencil_func_mask_ = ~(uint32_t)0;
  c->stencil_back_func_ = PASF_ALWAYS;
  c->stencil_back_func_ref_ = 0;
  c->stencil_back_func_mask_ = ~(uint32_t)0;
  c->stencil_sfail_ = PASO_KEEP;
  c->stencil_zfail_ = PASO_KEEP;
  c->stencil_zpass_ = PASO_KEEP;
  c->stencil_back_sfail_ = PASO_KEEP;
  c->stencil_back_zfail_ = PASO_KEEP;
  c->stencil_back_zpass_ = PASO_KEEP;

  c->depth_mask_ = 1;
  c->red_mask_ = c->green_mask_ = c->blue_mask_ = c->alpha_mask_ = 1;

  c->clear_color_red_ = c->clear_color_grn_ = c->clear_color_blu_ = c->clear_color_alpha_ = 0;
  c->clear_depth_ = 1.f;
  c->clear_stencil_ = 0;

  c->is_blend_enabled_ = 0;

  c->blend_rgb_eq_ = BEQ_FUNC_ADD;
  c->blend_alpha_eq_ = BEQ_FUNC_ADD;

  c->blend_src_rgb_fn_ = BF_ONE;
  c->blend_src_alpha_fn_ = BF_ONE;
  c->blend_dst_rgb_fn_ = BF_ZERO;
  c->blend_dst_alpha_fn_ = BF_ZERO;

  c->blend_color_red_ = c->blend_color_grn_ = c->blend_color_blu_ = c->blend_color_alpha_ = 0;

  c->polygon_offset_factor_ = 0.f;
  c->polygon_offset_units_ = 0.f;

  c->line_width_ = 1.f;

  c->sample_coverage_value_ = 1.f;
  c->sample_coverage_invert_ = 0;

  c->pack_alignment_ = 4;
  c->unpack_alignment_ = 4;
  c->unpack_premultiply_alpha_ = 0;
  c->generate_mipmap_hint_ = GL_ES2_DONT_CARE;

  c->is_stencil_test_enabled_ = 0;
  c->is_polygon_offset_fill_enabled_ = 0;

  c->is_dither_enabled_ = 0;
  c->is_sample_alpha_to_coverage_enabled_ = 0;
  c->is_sample_coverage_enabled_ = 0;
}

GL_ES2_DECL_SPEC void gl_es2_ctx_cleanup(struct gl_es2_context *c) {
  gl_es2_log_flush(c);
  free(c->log_line_);
  c->log_line_ = NULL;
  c->log_line_length_ = 0;
  c->log_line_capacity_ = 0;
  c->log_callback_ = NULL;
  c->log_callback_user_data_ = NULL;
  c->debug_callback_ = NULL;
  c->debug_callback_user_data_ = NULL;

  /* A renderbuffer or texture deleted while attached to a non-currently-bound
   * framebuffer survives (flagged) until its last attachment is gone. Teardown
   * must not take that deferred-free path: it frees every object through the
   * loops below, and it can run with the context already detached from the
   * thread (eglDestroyContext), in which case gl_es2_ctx_dont_lock() would
   * resolve to the default context and free into the wrong tables. Clearing the
   * flags first turns the detach hook into a no-op. */
  if (c->renderbuffer_not_.seq_) {
    struct named_object *no = c->renderbuffer_not_.seq_;
    do {
      ((struct gl_es2_renderbuffer *)no)->flagged_for_deletion_ = 0;
      no = no->next_;
    } while (no != c->renderbuffer_not_.seq_);
  }
  if (c->texture_not_.seq_) {
    struct named_object *no = c->texture_not_.seq_;
    do {
      ((struct gl_es2_texture *)no)->flagged_for_deletion_ = 0;
      no = no->next_;
    } while (no != c->texture_not_.seq_);
  }

  ref_range_allocator_cleanup(&c->framebuffer_rra_);
  while (c->framebuffer_not_.seq_) {
    struct gl_es2_framebuffer *fb = (struct gl_es2_framebuffer *)c->framebuffer_not_.seq_;
    not_remove(&c->framebuffer_not_, &fb->no_);
    gl_es2_framebuffer_cleanup(fb);
    free(fb);
  }

  ref_range_allocator_cleanup(&c->renderbuffer_rra_);
  while (c->renderbuffer_not_.seq_) {
    struct gl_es2_renderbuffer *rb = (struct gl_es2_renderbuffer *)c->renderbuffer_not_.seq_;
    not_remove(&c->renderbuffer_not_, &rb->no_);
    gl_es2_renderbuffer_cleanup(rb);
    free(rb);
  }

  ref_range_allocator_cleanup(&c->texture_rra_);
  while (c->texture_not_.seq_) {
    struct gl_es2_texture *tex = (struct gl_es2_texture *)c->texture_not_.seq_;
    not_remove(&c->texture_not_, &tex->no_);
    gl_es2_texture_cleanup(tex);
    free(tex);
  }

  ref_range_allocator_cleanup(&c->buffer_rra_);
  while (c->buffer_not_.seq_) {
    struct gl_es2_buffer *buf = (struct gl_es2_buffer *)c->buffer_not_.seq_;
    not_remove(&c->buffer_not_, &buf->no_);
    gl_es2_buffer_cleanup(buf);
    free(buf);
  }

  while (c->program_not_.seq_) {
    struct gl_es2_program *prog = (struct gl_es2_program *)c->program_not_.seq_;
    not_remove(&c->program_not_, &prog->no_);
    gl_es2_program_cleanup(prog);
    free(prog);
  }

  while (c->shader_not_.seq_) {
    struct gl_es2_shader *shad = (struct gl_es2_shader *)c->shader_not_.seq_;
    not_remove(&c->shader_not_, &shad->no_);
    gl_es2_shader_cleanup(shad);
    free(shad);
  }

  ref_range_allocator_cleanup(&c->program_shader_rra_);

  size_t n;
  for (n = 0; n < c->num_active_texture_units_; ++n) {
    gl_es2_texture_unit_cleanup(c->active_texture_units_ + n);
  }

  attrib_set_cleanup(&c->attribs_);

  rasterizer_cleanup(&c->ras_);

  gl_es2_renderbuffer_cleanup(&c->default_color_attachment_);
  gl_es2_renderbuffer_cleanup(&c->default_depth_attachment_);
  gl_es2_renderbuffer_cleanup(&c->default_stencil_attachment_);
  mulle_thread_mutex_done(&c->lock_);
}

GL_ES2_DECL_SPEC int gl_es2_ctx_complete_initialization(struct gl_es2_context *c) {
  if (attrib_alloc_fixed_num_attribs(&c->attribs_, GL_ES2_IMPL_MAX_NUM_VERTEX_ATTRIBS)) {
    c->current_error_ = GL_ES2_OUT_OF_MEMORY;
    return SL_ERR_NO_MEM;
  }

  /* Reserve 0 names to avoid allocation code cheerfully returning it */
  int r = SL_ERR_OK;
  r = r ? r : ref_range_mark_range_allocated(&c->framebuffer_rra_, 0, 1);
  r = r ? r : ref_range_mark_range_allocated(&c->renderbuffer_rra_, 0, 1);
  r = r ? r : ref_range_mark_range_allocated(&c->texture_rra_, 0, 1);
  r = r ? r : ref_range_mark_range_allocated(&c->buffer_rra_, 0, 1);
  r = r ? r : ref_range_mark_range_allocated(&c->program_shader_rra_, 0, 1);

  return r;
}

GL_ES2_DECL_SPEC void gl_es2_ctx_get_normalized_scissor_rect(struct gl_es2_context *c, uint32_t *left, uint32_t *top, uint32_t *right, uint32_t *bottom) {
  /* Normalize scissor rect from "bottom-left positive-y is up" coordinate system to
   * "top-left positive-y is down" coordinate system that rasterizer expects.
   * Clamp to the actual screen while doing so. */
  int screen_width, screen_height;
  if ((!c->framebuffer_) ||
      !gl_es2_framebuffer_get_dims(c->framebuffer_, &screen_width, &screen_height)) {
    *left = *top = *right = *bottom = 0;
    return;
  }

  if (!c->is_scissor_test_enabled_) {
    *left = 0;
    *top = 0;
    *right = screen_width;
    *bottom = screen_height;
    return;
  }

  int32_t norm_scissor_left, norm_scissor_top, norm_scissor_right, norm_scissor_bottom;
  norm_scissor_left = c->scissor_left_;
  norm_scissor_right = c->scissor_left_ + c->scissor_width_;
  if (norm_scissor_right < norm_scissor_left) {
    /* Overflow, clamp to max, we'll get to screen later */
    norm_scissor_right = INT_MAX;
  }
  norm_scissor_bottom = c->scissor_bottom_counted_from_bottom_;
  norm_scissor_top = c->scissor_bottom_counted_from_bottom_ + c->scissor_height_;
  if (norm_scissor_top < norm_scissor_bottom) {
    /* overflow */
    norm_scissor_top = INT_MAX;
  }

  /* Now clamp to screen region */
  if (norm_scissor_left < 0) norm_scissor_left = 0;
  else if (norm_scissor_left > screen_width) norm_scissor_left = screen_width;
  if (norm_scissor_right < 0) norm_scissor_right = 0;
  else if (norm_scissor_right > screen_width) norm_scissor_right = screen_width;
  if (norm_scissor_bottom < 0) norm_scissor_bottom = 0;
  else if (norm_scissor_bottom > screen_height) norm_scissor_bottom = screen_height;
  if (norm_scissor_top < 0) norm_scissor_top = 0;
  else if (norm_scissor_top > screen_height) norm_scissor_top = screen_height;
  
  /* Now write back and, as we do so, flip the Y axis
   * Note that this is about pixel corner coordinates, and not pixel rows, as such, we want 
   * a bottom of "screen_height" to translate to a flipped Y axis of 0. */
  *left = norm_scissor_left;
  *top = screen_height - norm_scissor_top;
  *right = norm_scissor_right;
  *bottom = screen_height - norm_scissor_bottom;
}

GL_ES2_DECL_SPEC struct gl_es2_context *gl_es2_ctx(void) {
  struct gl_es2_context *ctx = tc_get_context();
  if (ctx) {
    mulle_thread_mutex_lock(&ctx->lock_);
#ifndef NDEBUG
    ctx->lock_owner_ = mulle_thread_id();
#endif
    return ctx;
  }

  /* No context set on the current thread; find or create the default
   * context, and return that instead. Note that we don't *set* it as the
   * thread's context because we'd like to reflect (from an EGL perspective)
   * that the current context is "none", and GL calls on "none" are GL calls
   * on the default context. */
  ctx = tc_get_default_context();

  if (ctx) {
    mulle_thread_mutex_lock(&ctx->lock_);
#ifndef NDEBUG
    ctx->lock_owner_ = mulle_thread_id();
#endif
    return ctx;
  }

  return NULL;
}

/* This is like gl_es2_ctx() but does not acquire the lock (instead assumes
 * it is already held by the calling thread. In debug builds that assumption
 * is checked against the lock-owner recorded by gl_es2_ctx(), so reaching
 * here from outside the locked entry-point discipline aborts rather than
 * racing. */
GL_ES2_DECL_SPEC struct gl_es2_context *gl_es2_ctx_dont_lock(void) {
  struct gl_es2_context *ctx = tc_get_context();
  ctx = ctx ? ctx : tc_get_default_context();

#ifndef NDEBUG
  assert(!ctx || ctx->lock_owner_ == mulle_thread_id());
#endif

  return ctx;
}

GL_ES2_DECL_SPEC void gl_es2_ctx_release(struct gl_es2_context *c) {
  if (c) {
#ifndef NDEBUG
    c->lock_owner_ = 0;
#endif
    mulle_thread_mutex_unlock(&c->lock_);
  }
}

/* The callback setters do not take the context lock: the documented way to reach
 * a context is gl_es2_ctx(), which returns it locked, and a setter that locked
 * would deadlock there. They are setup calls, made while no other thread uses the
 * context. */
GL_ES2_DECL_SPEC void gl_es2_ctx_set_log_callback(struct gl_es2_context *c, gl_es2_log_callback callback, void *user_data) {
  if (!c) return;
  if (c->log_callback_ && c->log_callback_ != callback) {
    /* Deliver the tail of a line that was still being composed to the old sink. */
    gl_es2_log_flush(c);
  }
  c->log_callback_ = callback;
  c->log_callback_user_data_ = callback ? user_data : NULL;
}

GL_ES2_DECL_SPEC void gl_es2_ctx_set_debug_callback(struct gl_es2_context *c, gl_es2_log_callback callback, void *user_data) {
  if (!c) return;
  c->debug_callback_ = callback;
  c->debug_callback_user_data_ = callback ? user_data : NULL;
}

static int set_framebuffer_storage_impl(struct gl_es2_context *c,
                                        int num_rgba_bits,
                                        int num_stencil_bits,
                                        int num_depth_bits,
                                        int width, int height) {
  int r;
  struct gl_es2_framebuffer *fb = NULL;
  /* Flush any deferred backend output into the current buffers before they are
   * replaced/reallocated below. */
  if (c->backend_ && c->backend_->flush_) {
    c->backend_->flush_(c->backend_);
  }
  r = not_find_or_insert(&c->framebuffer_not_, 0 /* name */, sizeof(struct gl_es2_framebuffer), (struct named_object **)&fb);
  if (r == NOT_NOMEM) {
    return SL_ERR_NO_MEM;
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

  /* Initialize RGBA storage */
  r = gl_es2_renderbuffer_storage(&c->default_color_attachment_, gl_es2_renderbuffer_format_rgba32, width, height);
  if (r) {
    return r;
  }
  gl_es2_framebuffer_attachment_attach_renderbuffer(&fb->color_attachment0_, &c->default_color_attachment_);

  if (num_stencil_bits) {
    enum gl_es2_renderbuffer_format stencil_format =
      (num_stencil_bits == 8) ? gl_es2_renderbuffer_format_stencil8
                              : gl_es2_renderbuffer_format_stencil16;
    r = gl_es2_renderbuffer_storage(&c->default_stencil_attachment_, stencil_format, width, height);
    if (r) {
      return r;
    }
    gl_es2_framebuffer_attachment_attach_renderbuffer(&fb->stencil_attachment_, &c->default_stencil_attachment_);
  }

  if (num_depth_bits) {
    enum gl_es2_renderbuffer_format depth_format = gl_es2_renderbuffer_format_none;
    switch (num_depth_bits) {
      case 16: depth_format = gl_es2_renderbuffer_format_depth16; break;
      case 32: depth_format = gl_es2_renderbuffer_format_depth32; break;
        /* note: validation already handled above. */
    }
    r = gl_es2_renderbuffer_storage(&c->default_depth_attachment_, depth_format, width, height);
    if (r) {
      return r;
    }
    gl_es2_framebuffer_attachment_attach_renderbuffer(&fb->depth_attachment_, &c->default_depth_attachment_);
  }
  return SL_ERR_OK;
}

GL_ES2_DECL_SPEC int GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(context_set_framebuffer_storage)(int num_rgba_bits,
                                                                                                  int num_stencil_bits,
                                                                                                  int num_depth_bits,
                                                                                                  int width, int height) {
  int r;
  if (num_rgba_bits != 32) {
    return SL_ERR_INVALID_ARG;
  }

  if ((num_stencil_bits != 0) &&
    (num_stencil_bits != 8) &&
    (num_stencil_bits != 16)) {
    return SL_ERR_INVALID_ARG;
  }

  if ((num_depth_bits != 0) &&
    (num_depth_bits != 16) &&
    (num_depth_bits != 32)) {
    return SL_ERR_INVALID_ARG;
  }

  if ((width < 0) || (height < 0)) {
    return SL_ERR_INVALID_ARG;
  }

  if ((width > GL_ES2_IMPL_MAX_VIEWPORT_DIMS) || (height > GL_ES2_IMPL_MAX_VIEWPORT_DIMS)) {
    return SL_ERR_INVALID_ARG;
  }

  struct gl_es2_context *c = gl_es2_ctx();
  r = set_framebuffer_storage_impl(c, num_rgba_bits, num_stencil_bits, num_depth_bits, width, height);
  gl_es2_ctx_release(c);
  return r;
}

GL_ES2_DECL_SPEC int GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(context_init)(int num_rgba_bits,
                                                                               int num_stencil_bits,
                                                                               int num_depth_bits,
                                                                               int width, int height) {
  int r;
  if (num_rgba_bits != 32) {
    return SL_ERR_INVALID_ARG;
  }

  if ((num_stencil_bits != 0) && 
      (num_stencil_bits != 8) && 
      (num_stencil_bits != 16)) {
    return SL_ERR_INVALID_ARG;
  }

  if ((num_depth_bits != 0) &&
      (num_depth_bits != 16) &&
      (num_depth_bits != 32)) {
    return SL_ERR_INVALID_ARG;
  }

  if ((width < 0) || (height < 0)) {
    return SL_ERR_INVALID_ARG;
  }

  if ((width > GL_ES2_IMPL_MAX_VIEWPORT_DIMS) || (height > GL_ES2_IMPL_MAX_VIEWPORT_DIMS)) {
    return SL_ERR_INVALID_ARG;
  }

  struct gl_es2_context *c = gl_es2_ctx();

  c->vp_x_ = 0;
  c->vp_y_ = 0;
  c->vp_width_ = width;
  c->vp_height_ = height;

  r = set_framebuffer_storage_impl(c, num_rgba_bits, num_stencil_bits, num_depth_bits, width, height);
  gl_es2_ctx_release(c);
  return r;
}

GL_ES2_DECL_SPEC struct aex_backend *GL_ES2_DECLARATOR_ATTRIB GL_ES2_FUNCTION_ID(set_backend)(struct aex_backend *backend) {
  struct gl_es2_context *c = gl_es2_ctx();
  struct aex_backend *previous = c->backend_;
  /* Flush the outgoing backend so any deferred output is in the CPU buffers
   * before it stops receiving draws (e.g. before ReadPixels via the software
   * path, or before the backend is destroyed). */
  if (previous && previous != backend && previous->flush_) {
    previous->flush_(previous);
  }
  c->backend_ = backend;
  gl_es2_ctx_release(c);
  return previous;
}

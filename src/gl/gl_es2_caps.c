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

/* Modified by Nat: added the single capability descriptor that GetString,
 * GetIntegerv, GetFloatv and GetBooleanv answer from, and that a host may read
 * directly instead of hard-coding a second list of names and limits (2026). */

#include <stddef.h>
#include <string.h>

#include "gl_es2_caps.h"

#ifndef GL_ES2_CONTEXT_H_INCLUDED
#define GL_ES2_CONTEXT_H_INCLUDED
#include "gl_es2_context.h"
#endif

#ifndef RASTERIZER_H_INCLUDED
#define RASTERIZER_H_INCLUDED
#include "rasterizer.h"
#endif

/* The version strings. glGetString returns these verbatim. */
static const struct gl_es2_cap_string_row gl_es2_cap_string_rows_[] = {
  { GL_ES2_VENDOR,                   "Kinglet B.V." },
  { GL_ES2_RENDERER,                 "Aex" },
  { GL_ES2_VERSION,                  "OpenGL ES 2.0.0 Aex 0.01" },
  { GL_ES2_SHADING_LANGUAGE_VERSION, "OpenGL ES GLSL ES 1.00 (Aex 0.01)" },
  { GL_ES2_EXTENSIONS,               "GL_OES_depth24 GL_OES_depth32 GL_OES_element_index_uint GL_OES_fbo_render_mipmap GL_OES_rgb8_rgba8 GL_OES_standard_derivatives" },
  { 0, NULL }
};

/* The extension set, one space-separated list, which is also what
 * glGetString(GL_EXTENSIONS) returns. Only extensions that are implemented end
 * to end are listed:
 *
 *   GL_OES_depth24              GL_DEPTH_COMPONENT24 renderbuffers
 *   GL_OES_depth32              GL_DEPTH_COMPONENT32 renderbuffers
 *   GL_OES_element_index_uint   GL_UNSIGNED_INT element indices
 *   GL_OES_fbo_render_mipmap    glFramebufferTexture2D() accepts a non-zero
 *                               level, and drawing, clearing and copying
 *                               address the attached level
 *   GL_OES_rgb8_rgba8           GL_RGB8 / GL_RGBA8 renderbuffers, and the
 *                               matching unsized GL_RGB / GL_RGBA textures as
 *                               render targets
 *   GL_OES_standard_derivatives dFdx / dFdy / fwidth in fragment shaders
 *
 * Near misses, deliberately not listed: GL_OES_depth_texture is not implemented
 * (see the note at glTexImage2D); GL_OES_packed_depth_stencil is absent because
 * a renderbuffer has a single plane, so GL_DEPTH24_STENCIL8 can only hold its
 * depth half (see the note in gl_es2_format.c); GL_OES_texture_float /
 * half_float are absent; GL_OES_texture_npot is not needed because NPOT
 * textures are core (with the ES 2.0 restrictions).
 *
 * This string is the single source of truth; gl_es2_caps_has_extension() scans
 * it. Keep the two in step, which the capability test checks. */
static const char gl_es2_cap_extensions_[] =
  "GL_OES_depth24 GL_OES_depth32 GL_OES_element_index_uint GL_OES_fbo_render_mipmap GL_OES_rgb8_rgba8 GL_OES_standard_derivatives";

/* The fixed numeric capabilities. Anything that depends on context state (the
 * viewport, bindings, depth and stencil state) is not here; it stays in the
 * Get* switches. count_ is the number of values the query returns. */
static const struct gl_es2_cap_row gl_es2_cap_rows_[] = {
  /* Texture units. One unit table backs all three counts; vertex texture fetch
   * is not implemented, so the vertex count is 0 and the combined count is the
   * fragment count. */
  { GL_ES2_MAX_TEXTURE_IMAGE_UNITS,          1, { GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS } },
  { GL_ES2_MAX_VERTEX_TEXTURE_IMAGE_UNITS,   1, { GL_ES2_IMPL_MAX_VERTEX_TEXTURE_IMAGE_UNITS } },
  { GL_ES2_MAX_COMBINED_TEXTURE_IMAGE_UNITS, 1, { GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS } },

  /* Vertex attributes. */
  { GL_ES2_MAX_VERTEX_ATTRIBS,               1, { GL_ES2_IMPL_MAX_NUM_VERTEX_ATTRIBS } },

  /* Shader resource floors (see gl_es2_context.h for why these are the ES 2.0
   * minimums rather than a real per-stage limit). */
  { GL_ES2_MAX_VERTEX_UNIFORM_VECTORS,       1, { GL_ES2_IMPL_MAX_VERTEX_UNIFORM_VECTORS } },
  { GL_ES2_MAX_VARYING_VECTORS,              1, { GL_ES2_IMPL_MAX_VARYING_VECTORS } },
  { GL_ES2_MAX_FRAGMENT_UNIFORM_VECTORS,     1, { GL_ES2_IMPL_MAX_FRAGMENT_UNIFORM_VECTORS } },

  /* Sizes. Viewport, texture, cube-map face and renderbuffer share one bound. */
  { GL_ES2_MAX_VIEWPORT_DIMS,                2, { GL_ES2_IMPL_MAX_VIEWPORT_DIMS,
                                                  GL_ES2_IMPL_MAX_VIEWPORT_DIMS } },
  { GL_ES2_MAX_TEXTURE_SIZE,                 1, { GL_ES2_IMPL_MAX_TEXTURE_SIZE } },
  { GL_ES2_MAX_CUBE_MAP_TEXTURE_SIZE,        1, { GL_ES2_IMPL_MAX_CUBE_MAP_TEXTURE_SIZE } },
  { GL_ES2_MAX_RENDERBUFFER_SIZE,            1, { GL_ES2_IMPL_MAX_RENDERBUFFER_SIZE } },

  /* Rasterizer. The viewport and scissor are evaluated on the rasterizer's
   * subpixel grid. */
  { GL_ES2_SUBPIXEL_BITS,                    1, { RASTERIZER_SUBPIXEL_BITS } },
  { GL_ES2_ALIASED_LINE_WIDTH_RANGE,         2, { GL_ES2_IMPL_MIN_LINE_WIDTH,
                                                  GL_ES2_IMPL_MAX_LINE_WIDTH } },
  { GL_ES2_ALIASED_POINT_SIZE_RANGE,         2, { GL_ES2_IMPL_MIN_POINT_SIZE,
                                                  GL_ES2_IMPL_MAX_POINT_SIZE } },

  /* Color buffer depth. The color attachment is always an RGBA32 renderbuffer,
   * so each channel is 8 bits. */
  { GL_ES2_RED_BITS,                         1, { 8 } },
  { GL_ES2_GREEN_BITS,                       1, { 8 } },
  { GL_ES2_BLUE_BITS,                        1, { 8 } },
  { GL_ES2_ALPHA_BITS,                       1, { 8 } },

  /* Multisampling is not implemented. */
  { GL_ES2_SAMPLE_BUFFERS,                   1, { 0 } },
  { GL_ES2_SAMPLES,                          1, { 0 } },

  /* No compressed texture formats and no shader binary formats; the shader
   * compiler itself is always present. */
  { GL_ES2_NUM_COMPRESSED_TEXTURE_FORMATS,   1, { 0 } },
  { GL_ES2_COMPRESSED_TEXTURE_FORMATS,       0, { 0 } },
  { GL_ES2_NUM_SHADER_BINARY_FORMATS,        1, { 0 } },
  { GL_ES2_SHADER_BINARY_FORMATS,            0, { 0 } },
  { GL_ES2_SHADER_COMPILER,                  1, { GL_ES2_TRUE } },

  /* Readback. (GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1) is one of the pairs
   * glReadPixels accepts for the RGBA32 color buffer. */
  { GL_ES2_IMPLEMENTATION_COLOR_READ_FORMAT, 1, { GL_ES2_RGBA } },
  { GL_ES2_IMPLEMENTATION_COLOR_READ_TYPE,   1, { GL_ES2_UNSIGNED_SHORT_5_5_5_1 } },

  { 0, 0, { 0 } }
};


const char *gl_es2_caps_string(gl_es2_enum name) {
  const struct gl_es2_cap_string_row *row;

  for (row = gl_es2_cap_string_rows_; row->value_; row++)
    if (row->name_ == name)
      return row->value_;
  return NULL;
}


const struct gl_es2_cap_row *gl_es2_caps_for_pname(gl_es2_enum pname) {
  const struct gl_es2_cap_row *row;

  for (row = gl_es2_cap_rows_; row->pname_; row++)
    if (row->pname_ == pname)
      return row;
  return NULL;
}


size_t gl_es2_caps_string_row_count(void) {
  return sizeof(gl_es2_cap_string_rows_) / sizeof(gl_es2_cap_string_rows_[0]) - 1;
}


const struct gl_es2_cap_string_row *gl_es2_caps_string_row_at(size_t index) {
  size_t count = gl_es2_caps_string_row_count();

  if (index >= count)
    return NULL;
  return &gl_es2_cap_string_rows_[index];
}


size_t gl_es2_caps_row_count(void) {
  return sizeof(gl_es2_cap_rows_) / sizeof(gl_es2_cap_rows_[0]) - 1;
}


const struct gl_es2_cap_row *gl_es2_caps_row_at(size_t index) {
  size_t count = gl_es2_caps_row_count();

  if (index >= count)
    return NULL;
  return &gl_es2_cap_rows_[index];
}


const char *gl_es2_caps_extensions(void) {
  return gl_es2_cap_extensions_;
}


int gl_es2_caps_has_extension(const char *gl_extension_name) {
  const char *p;
  size_t n;

  if (!gl_extension_name || !gl_extension_name[0])
    return 0;
  n = strlen(gl_extension_name);

  /* Token scan: a match must be a whole space-delimited name, so asking for
   * "GL_OES_depth3" does not match "GL_OES_depth32". */
  for (p = gl_es2_cap_extensions_; *p; ) {
    const char *end = strchr(p, ' ');
    size_t len = end ? (size_t) (end - p) : strlen(p);
    if ((len == n) && !memcmp(p, gl_extension_name, n))
      return 1;
    if (!end)
      break;
    p = end + 1;
  }
  return 0;
}

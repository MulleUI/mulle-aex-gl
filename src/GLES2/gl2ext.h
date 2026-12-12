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

/*
 * GLES2 extension tokens supported by mulle-aex-gl.
 *
 * Like <GLES2/gl2.h>, this header is self-contained: there is no
 * #include_next and no external Khronos tree behind it. It declares only the
 * extensions that are implemented end to end, because those are the ones an
 * application may conditionalize on. glGetString( GL_EXTENSIONS) is the
 * authoritative runtime list, and src/gl/gl_es2_caps.c holds both in step.
 *
 * Extensions with no new tokens are only named here, not defined:
 *
 *   GL_OES_element_index_uint     GL_UNSIGNED_INT element indices
 *                                 (GL_UNSIGNED_INT is core)
 *   GL_OES_fbo_render_mipmap      glFramebufferTexture2D() honours a
 *                                 non-zero level (no new tokens)
 *   GL_OES_standard_derivatives   dFdx/dFdy/fwidth in fragment shaders
 *                                 (a GLSL feature, no GL tokens)
 *
 * Deliberately absent, i.e. NOT supported: GL_OES_depth_texture,
 * GL_OES_packed_depth_stencil, GL_OES_texture_float, GL_OES_texture_half_float,
 * GL_OES_vertex_array_object, GL_EXT_texture_filter_anisotropic, the
 * GL_ANGLE_* family, and everything from ES 3.x. See the comments in
 * src/gl/gl_es2_caps.c for why.
 */

#ifndef MULLE_AEX_GL_GLES2_GL2EXT_H
#define MULLE_AEX_GL_GLES2_GL2EXT_H

#ifdef __cplusplus
extern "C" {
#endif

#if defined( MULLE__AEX__GL_BUILD)
# include "gl2.h"
#else
# include <GLES2/gl2.h>
#endif

/* GL_OES_rgb8_rgba8 */
#define GL_RGB8_OES  GL_ES2_RGB8
#define GL_RGBA8_OES GL_ES2_RGBA8

/* GL_OES_depth24 */
#define GL_DEPTH_COMPONENT24_OES GL_ES2_DEPTH_COMPONENT24

/* GL_OES_depth32 */
#define GL_DEPTH_COMPONENT32_OES GL_ES2_DEPTH_COMPONENT32

#ifdef __cplusplus
}
#endif

#endif /* MULLE_AEX_GL_GLES2_GL2EXT_H */

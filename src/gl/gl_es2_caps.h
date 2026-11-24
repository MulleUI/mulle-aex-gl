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

#ifndef GL_ES2_CAPS_H
#define GL_ES2_CAPS_H

#ifndef STDDEF_H_INCLUDED
#define STDDEF_H_INCLUDED
#include <stddef.h>
#endif

#ifndef GL_ES2_IMPL_H_INCLUDED
#define GL_ES2_IMPL_H_INCLUDED
#include "gl_es2_impl.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* A string-valued capability: one of the names glGetString answers. */
struct gl_es2_cap_string_row {
  gl_es2_enum name_;
  const char *value_;
};

/* A numeric capability: one of the fixed names the glGet* family answers, with
 * the one or two values it returns. count_ is 0 for an empty array (e.g.
 * GL_COMPRESSED_TEXTURE_FORMATS). Capabilities are global to the
 * implementation: they do not depend on the context or the installed backend,
 * because aex-gl loads no extensions and a backend only changes speed, never
 * the feature set. */
struct gl_es2_cap_row {
  gl_es2_enum pname_;
  unsigned int count_;
  gl_es2_int values_[4];
};

/* String lookup. Returns NULL for a name that is not a capability string. */
GL_ES2_DECL_SPEC const char *gl_es2_caps_string(gl_es2_enum name);

/* Numeric lookup. Returns NULL for a pname that is not a fixed capability. */
GL_ES2_DECL_SPEC const struct gl_es2_cap_row *gl_es2_caps_for_pname(gl_es2_enum pname);

/* Row iteration, so a host (or the capability test) can walk the whole set
 * without linking against its storage. _at returns NULL once index is past the
 * last row. The tables are static, so the row pointers stay valid for the
 * lifetime of the process. */
GL_ES2_DECL_SPEC size_t gl_es2_caps_string_row_count(void);
GL_ES2_DECL_SPEC const struct gl_es2_cap_string_row *gl_es2_caps_string_row_at(size_t index);
GL_ES2_DECL_SPEC size_t gl_es2_caps_row_count(void);
GL_ES2_DECL_SPEC const struct gl_es2_cap_row *gl_es2_caps_row_at(size_t index);

/* The extension set, as the space-separated string glGetString(GL_EXTENSIONS)
 * returns. The names are GL names; a WebGL front end maps its own names onto
 * these. */
GL_ES2_DECL_SPEC const char *gl_es2_caps_extensions(void);
GL_ES2_DECL_SPEC int gl_es2_caps_has_extension(const char *gl_extension_name);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* GL_ES2_CAPS_H */

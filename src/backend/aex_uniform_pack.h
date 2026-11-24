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

#ifndef aex_uniform_pack_h__
#define aex_uniform_pack_h__

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sl_uniform_table;

/* Pack a program's uniform table into a GPU constant/uniform block image: one
 * 16-byte slot per uniform location, in location order (the same order the HLSL
 * and SPIR-V emitters declare the block members). GLSL slab storage is `words`
 * 32-bit words wide (vec2 = 2, vec3 = 3, float = 1); the rest of the 16-byte slot
 * is zero. A matrix is column-major: each column occupies one 16-byte slot.
 *
 * Builtin gl_* uniforms are skipped. Returns a malloc'd buffer of *pbytes bytes
 * in the return value (caller frees with free()), or NULL on failure or an empty
 * table. This is the single definition of the block layout shared by the D3D11
 * and Vulkan backends, so the two cannot drift. */
uint8_t *aex_pack_uniform_block(struct sl_uniform_table *ut, size_t *pbytes);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* aex_uniform_pack_h__ */

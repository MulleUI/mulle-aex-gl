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

#ifndef aex_spirv_emitter_h__
#define aex_spirv_emitter_h__

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Export spec: same static/dynamic rules as MULLE__CONTAINER_GLOBAL.
 * building the library -> dllexport, consuming the DLL -> dllimport,
 * otherwise plain extern. */
#if defined( _WIN32) || defined( __CYGWIN__)
# if defined( MULLE__AEX__GL_BUILD)
#  define AEX_SPIRV_DECL_SPEC extern __declspec( dllexport)
# else
#  if defined( MULLE__AEX__GL_INCLUDE_DYNAMIC) || (defined( MULLE_INCLUDE_DYNAMIC) && ! defined( MULLE__AEX__GL_INCLUDE_STATIC))
#   define AEX_SPIRV_DECL_SPEC extern __declspec( dllimport)
#  else
#   define AEX_SPIRV_DECL_SPEC extern
#  endif
# endif
#else
# define AEX_SPIRV_DECL_SPEC
#endif


struct sl_shader;
struct sl_uniform_table;

/* The SPIR-V emitter turns the checked GLSL ES 1.00 AST of a single shader into
 * a SPIR-V 1.0 module (a malloc'd array of 32-bit words), which the Vulkan
 * backend feeds to vkCreateShaderModule. Vulkan takes SPIR-V binary, not source,
 * so this is a code *generator* rather than the HLSL emitter's pretty-printer:
 * it builds an SSA instruction stream with a type section, decorations and an
 * entry-point interface.
 *
 * Like the HLSL emitter it works from the AST the software interpreter executes
 * (sl_shader::cu_), not from sl_ir, and is a pure function of the AST with no
 * device, so it can be validated on any host (glslangValidator, spirv-dis).
 *
 * The binding model matches the D3D11 backend: the program's uniforms live in a
 * single uniform block at set 0, binding 0 (the analogue of cbuffer b0), and
 * sampler2D units are at set 0, binding 1 + location. Attributes and varyings
 * use Location <declaration order>.
 *
 * Scope: the GLSL ES 1.00 subset NanoVG and the regression suite use. Anything
 * the emitter cannot express returns -1 (the caller declines to the software
 * rasterizer, which is always correct).
 */

typedef enum aex_spirv_stage {
  aex_spirv_stage_vertex,
  aex_spirv_stage_fragment
} aex_spirv_stage_t;

/* Emit a SPIR-V module for `shader` (already compiled; cu_ populated).
 *
 * On success returns 0 and sets *out_words to a malloc'd array of
 * *out_num_words 32-bit SPIR-V words (caller frees with free()).
 * On failure returns -1 and leaves the outputs untouched.
 *
 * If `uniform_table` is non-NULL the uniform block is emitted at program level
 * from that table in location order (identical in both stages, matching
 * glUniform* and the CPU uniform-block packing). If it is NULL the emitter uses
 * the shader's own uniform globals in declaration order. */
AEX_SPIRV_DECL_SPEC int aex_spirv_emit_shader(struct sl_shader *shader,
                                              aex_spirv_stage_t stage,
                                              struct sl_uniform_table *uniform_table,
                                              uint32_t **out_words,
                                              size_t *out_num_words);

/* Convenience: compile GLSL ES 1.00 source and emit SPIR-V. Returns 0 on success
 * with a malloc'd word array in *out_words / *out_num_words, -1 on compile or
 * emit failure. Exported so the SPIR-V acceptance test can drive it. */
AEX_SPIRV_DECL_SPEC int aex_spirv_translate(const char *glsl_source,
                                            int is_vertex,
                                            uint32_t **out_words,
                                            size_t *out_num_words);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* aex_spirv_emitter_h__ */

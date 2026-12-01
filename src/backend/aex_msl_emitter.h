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

#ifndef AEX_MSL_EMITTER_H
#define AEX_MSL_EMITTER_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>

#if defined( _WIN32) || defined( __CYGWIN__)
# if defined( MULLE__AEX__GL_BUILD)
#  define AEX_MSL_DECL_SPEC extern __declspec( dllexport)
# else
#  if defined( MULLE__AEX__GL_INCLUDE_DYNAMIC) || (defined( MULLE_INCLUDE_DYNAMIC) && ! defined( MULLE__AEX__GL_INCLUDE_STATIC))
#   define AEX_MSL_DECL_SPEC extern __declspec( dllimport)
#  else
#   define AEX_MSL_DECL_SPEC extern
#  endif
# endif
#else
# define AEX_MSL_DECL_SPEC
#endif

struct source_gen;
struct sl_shader;
struct sl_uniform_table;

/* MSL emitter: checked GLSL ES 1.00 AST -> Metal Shading Language source.
 *
 * Sibling of aex_hlsl_emitter/aex_spirv_emitter. It prints from the checked AST
 * (sl_shader::cu_), not IR, so it is a pure function of the AST and can be
 * golden-tested device-free. Unsupported constructs return -1 and the caller
 * declines to the software rasterizer.
 */

typedef enum aex_msl_stage {
  aex_msl_stage_vertex,
  aex_msl_stage_fragment
} aex_msl_stage_t;

AEX_MSL_DECL_SPEC int aex_msl_emit_shader(struct source_gen *sg,
                                          struct sl_shader *shader,
                                          aex_msl_stage_t stage);

AEX_MSL_DECL_SPEC int aex_msl_emit_program_shader(struct source_gen *sg,
                                                  struct sl_shader *shader,
                                                  aex_msl_stage_t stage,
                                                  struct sl_uniform_table *uniform_table);

AEX_MSL_DECL_SPEC int aex_msl_translate(const char *glsl_source,
                                        int is_vertex,
                                        char **out_msl);

AEX_MSL_DECL_SPEC int aex_msl_translate_shader(struct sl_shader *shader,
                                               int is_vertex,
                                               char **out_msl);

AEX_MSL_DECL_SPEC int aex_msl_translate_program_shader(struct sl_shader *shader,
                                                       int is_vertex,
                                                       struct sl_uniform_table *uniform_table,
                                                       char **out_msl);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* AEX_MSL_EMITTER_H */

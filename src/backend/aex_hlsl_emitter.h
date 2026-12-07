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

#ifndef AEX_HLSL_EMITTER_H
#define AEX_HLSL_EMITTER_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdio.h>

/* Export spec: same static/dynamic rules as MULLE__CONTAINER_GLOBAL.
 * building the library -> dllexport, consuming the DLL -> dllimport,
 * otherwise plain extern. */
#if defined( _WIN32) || defined( __CYGWIN__)
# if defined( MULLE__AEX__GL_BUILD)
#  define AEX_HLSL_DECL_SPEC extern __declspec( dllexport)
# else
#  if defined( MULLE__AEX__GL_INCLUDE_DYNAMIC) || (defined( MULLE_INCLUDE_DYNAMIC) && ! defined( MULLE__AEX__GL_INCLUDE_STATIC))
#   define AEX_HLSL_DECL_SPEC extern __declspec( dllimport)
#  else
#   define AEX_HLSL_DECL_SPEC extern
#  endif
# endif
#else
# define AEX_HLSL_DECL_SPEC
#endif

struct source_gen;
struct sl_shader;
struct sl_expr;
struct sl_stmt;
struct sl_type_base;

/* The HLSL emitter turns the checked GLSL ES 1.00 AST of a single shader into
 * HLSL source text, which is then compiled with D3DCompile at backend init.
 *
 * It works from the same AST the software interpreter executes (sl_shader::cu_),
 * NOT from the intermediate register/IR form (sl_ir), so it sees constructs
 * (if, loops, swizzles, constructors, builtins) in their source shape. This keeps
 * the emitter close to a pretty-printer: it is a pure function of the AST and
 * needs no device, so it can be golden-tested on any host.
 *
 * Scope: the GLSL ES 1.00 subset NanoVG and the regression suite use. Anything
 * the emitter cannot express sets sg->error_ (via sg_printf failing) and the
 * caller declines to the software rasterizer. Declining is always correct.
 */

typedef enum aex_hlsl_stage {
  aex_hlsl_stage_vertex,
  aex_hlsl_stage_fragment
} aex_hlsl_stage_t;

/* Emit HLSL for the shader into sg. Returns 0 on success, -1 if the shader uses
 * something the emitter cannot express (sg->error_ is also set). The caller must
 * have already compiled the shader (sl_shader::cu_ populated). */
AEX_HLSL_DECL_SPEC int aex_hlsl_emit_shader(struct source_gen *sg,
                         struct sl_shader *shader,
                         aex_hlsl_stage_t stage);

struct sl_uniform_table;
/* Like aex_hlsl_emit_shader, but the cbuffer is emitted at the program level
 * from the uniform table in location order (identical in both stages, matching
 * glUniform* and the CPU constant-buffer packing). Pass NULL for uniform_table to
 * get the plain per-shader declaration-order cbuffer. Returns 0 on success, -1 if
 * a uniform kind cannot yet be placed in a cbuffer. */
AEX_HLSL_DECL_SPEC int aex_hlsl_emit_program_shader(struct source_gen *sg,
                                 struct sl_shader *shader,
                                 aex_hlsl_stage_t stage,
                                 struct sl_uniform_table *uniform_table);

/* Convenience: compile GLSL ES 1.00 source and emit HLSL, returning a malloc'd,
 * NUL-terminated string in *out_hlsl (caller frees with free()). Returns 0 on
 * success, -1 on compile or emit failure. This is the GLSL-source-to-HLSL entry
 * the D3D11 backend uses to translate a program's shaders at device init; it is
 * also what the D3DCompile acceptance test drives, so it is exported. */
AEX_HLSL_DECL_SPEC int aex_hlsl_translate(const char *glsl_source,
                                          int is_vertex,
                                          char **out_hlsl);

/* Emit HLSL for an already-compiled shader, returning a malloc'd, NUL-terminated
 * string in *out_hlsl (caller frees with free()). Returns 0 on success, -1 on
 * emit failure. This is what the D3D11 draw path uses, since the shaders are
 * already compiled as part of the program. */
AEX_HLSL_DECL_SPEC int aex_hlsl_translate_shader(struct sl_shader *shader,
                                                 int is_vertex,
                                                 char **out_hlsl);

/* Bridge for cbuffer packing: given a uniform location kind (a
 * sl_reg_alloc_kind_t cast to int), return the HLSL type name, the number of
 * 32-bit source words, and the number of 16-byte cbuffer slots it occupies.
 * Returns 0 on success, -1 if the kind cannot be placed in a cbuffer (so the
 * backend declines the draw). Kept here so the emitter's cbuffer declaration and
 * the backend's packing use one definition of the layout. */
int aex_hlsl_uniform_kind_info(int kind, size_t *pwords, size_t *pslots,
                               const char **pname);

/* Like aex_hlsl_translate_shader, but emits the program-level cbuffer from the
 * uniform table (location order, identical across stages). This is what the draw
 * path uses when the program has uniforms. Returns 0 on success, -1 on failure. */
AEX_HLSL_DECL_SPEC int aex_hlsl_translate_program_shader(struct sl_shader *shader,
                                                         int is_vertex,
                                                         struct sl_uniform_table *uniform_table,
                                                         char **out_hlsl);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* AEX_HLSL_EMITTER_H */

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
/* Modified by Nat: added a guarded <stddef.h> include for size_t, and the
 * writes_gl_FragColor_/writes_gl_FragData_ flags that enforce GLSL ES 1.00 7.2
 * and tell the fragment stage where the colour output comes from (2026). */
#ifndef SL_SHADER_H
#define SL_SHADER_H

#ifndef STDDEF_H_INCLUDED
#define STDDEF_H_INCLUDED
#include <stddef.h>
#endif

#ifndef SL_COMPILATION_UNIT_H_INCLUDED
#define SL_COMPILATION_UNIT_H_INCLUDED
#include "sl_compilation_unit.h"
#endif

#ifndef SL_TYPE_BASE_H_INCLUDED
#define SL_TYPE_BASE_H_INCLUDED
#include "sl_types.h"
#endif

#ifndef SL_EXECUTION_H_INCLUDED
#define SL_EXECUTION_H_INCLUDED
#include "sl_execution.h"
#endif

#ifndef SL_INFO_LOG_H_INCLUDED
#define SL_INFO_LOG_H_INCLUDED
#include "sl_info_log.h"
#endif

/* Export spec: same static/dynamic rules as MULLE__AEX__GL_GLOBAL.
 * building the library -> dllexport, consuming the DLL -> dllimport,
 * otherwise plain extern. */
#if defined( _WIN32) || defined( __CYGWIN__)
# if defined( MULLE__AEX__GL_BUILD)
#  define SL_SHADER_DECL_SPEC extern __declspec( dllexport)
# else
#  if defined( MULLE__AEX__GL_INCLUDE_DYNAMIC) || (defined( MULLE_INCLUDE_DYNAMIC) && ! defined( MULLE__AEX__GL_INCLUDE_STATIC))
#   define SL_SHADER_DECL_SPEC extern __declspec( dllimport)
#  else
#   define SL_SHADER_DECL_SPEC extern
#  endif
# endif
#else
# define SL_SHADER_DECL_SPEC
#endif

enum sl_shader_type {
  SLST_INVALID_SHADER,
  SLST_VERTEX_SHADER,
  SLST_FRAGMENT_SHADER,
  SLST_DEBUG_SHADER
};

#ifdef __cplusplus
extern "C" {
#endif

struct sl_program;

struct sl_shader {
  /* Type of shader */
  enum sl_shader_type type_;

  /* Type base for types in this shader; note that different shaders in the same
   * program use different typebases, this reflects that a struct can be defined
   * to mean one thing in one shader, and another thing in another shader, and these
   * things need not clash. */
  struct sl_type_base tb_;

  /* Shader can be set as only one kind (e.g. vertex or fragment) for a program,
   * but can be used in multiple programs.
   * Depending on the kind of shader, this will chain all programs using this shader
   * via sl_program::next/prev_program_using_vertex_shader_ or
   * sl_program::next/prev_program_using_fragment_shader_ or
   * sl_program::next/prev_program_using_debug_shader_
   */
  struct sl_program *programs_;

  /* Sourcecode for the shader
   * note: source_length_ excludes null terminator. */
  size_t source_length_;
  char *source_;

  /* Hash for the sourcecode, to help identify shaders across executable invocations
   * without having to string compare the entire source */
  uint64_t hash_;

  /* The compilation unit for the shader; contains the AST and symbol tables */
  struct sl_compilation_unit cu_;

  /* The execution for the shader; holds the runtime execution state of the shader */
  struct sl_execution exec_;

  /* GL specific bits */
  uint32_t gl_shader_object_name_;
  unsigned gl_last_compile_status_:1;

  /* For a fragment shader, whether the shader statically assigns to gl_FragColor
   * and/or gl_FragData. Only one of the two may be written (GLSL ES 1.00 7.2),
   * which makes this pair a compile-time check on one hand and, on the other, the
   * answer to where the color output has to be read from after the shader has run
   * (see primitive_assembly_process_fragments()). The flags cover an assignment
   * anywhere in the shader, including inside a function that is never called: the
   * rule constrains the shader's text, not what a particular draw happens to
   * execute. */
  unsigned writes_gl_FragColor_:1;
  unsigned writes_gl_FragData_:1;

  /* Info log for shader compilation */
  struct sl_info_log gl_info_log_;

};

SL_SHADER_DECL_SPEC void sl_shader_init(struct sl_shader *sh);
SL_SHADER_DECL_SPEC void sl_shader_cleanup(struct sl_shader *sh);

SL_SHADER_DECL_SPEC void sl_shader_set_type(struct sl_shader *sh, enum sl_shader_type typ);

/* Set the sourcecode for the shader, consisting of zero or more fragments; each fragment's length
 * is either explicitly set using the lengths array, or implicitly derived from a null terminator if lengths is NULL. */
SL_SHADER_DECL_SPEC int sl_shader_set_source(struct sl_shader *sh, size_t num_strings, const char *const *string_ptrs, const int *lengths);

SL_SHADER_DECL_SPEC int sl_shader_compile(struct sl_shader *sh);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SL_SHADER_H */
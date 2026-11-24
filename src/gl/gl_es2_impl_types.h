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

/* Modified by Nat: moved the GL_ES2_DECL_SPEC / GL_ES2_DECLARATOR_ATTRIB /
 * GL_ES2_FUNCTION_ID declaration macros here from gl_es2_impl.h so the context
 * lifetime API in gl_es2_context.h and thread_context.h can be exported too (2026). */

#ifndef GL_ES2_IMPL_TYPES_H
#define GL_ES2_IMPL_TYPES_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

typedef uint8_t gl_es2_ubyte;
typedef unsigned int gl_es2_enum;
typedef unsigned int gl_es2_uint;
typedef char gl_es2_char;
typedef float gl_es2_float;
#ifdef _WIN64
typedef int64_t gl_es2_sizeiptr;
typedef int64_t gl_es2_intptr;
#else
typedef long gl_es2_sizeiptr;
typedef long gl_es2_intptr;
#endif
typedef unsigned int gl_es2_bitfield;
typedef int gl_es2_int;
typedef unsigned char gl_es2_boolean;
typedef int gl_es2_sizei;

/* Declaration specifier.
 *
 * On Windows a DLL exports nothing unless each symbol is marked; on other
 * platforms the default visibility exports everything. This follows the same
 * static/dynamic rules as MULLE__CONTAINER_GLOBAL:
 *
 *   MULLE__AEX__GL_BUILD             building this library (static or DLL)
 *                                    -> dllexport (harmless for a static lib)
 *   MULLE__AEX__GL_INCLUDE_DYNAMIC   consuming the DLL
 *   (or the global MULLE_INCLUDE_DYNAMIC, unless _INCLUDE_STATIC)
 *                                    -> dllimport
 *   neither                          -> plain extern (static or direct-source
 *                                       build, e.g. the demo compiling
 *                                       ../src .c files into its executable;
 *                                       here a
 *                                       dllimport on a definition would be the
 *                                       bug, plain extern is not)
 *
 * This lives in the types header (rather than next to the GL entry points)
 * because the context lifetime API in gl_es2_context.h and thread_context.h
 * is exported too, and both headers include this one.
 */
#if defined( _WIN32) || defined( __CYGWIN__)
# if defined( MULLE__AEX__GL_BUILD)
#  define GL_ES2_DECL_SPEC extern __declspec( dllexport)
# else
#  if defined( MULLE__AEX__GL_INCLUDE_DYNAMIC) || (defined( MULLE_INCLUDE_DYNAMIC) && ! defined( MULLE__AEX__GL_INCLUDE_STATIC))
#   define GL_ES2_DECL_SPEC extern __declspec( dllimport)
#  else
#   define GL_ES2_DECL_SPEC extern
#  endif
# endif
#else
# define GL_ES2_DECL_SPEC
#endif

/* Declarator attribute */
#define GL_ES2_DECLARATOR_ATTRIB

/* Function identifier decoration */
#define GL_ES2_FUNCTION_ID(id) aex_gl_es2_##id

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* GL_ES2_IMPL_TYPES_H */

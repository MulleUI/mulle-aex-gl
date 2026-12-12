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
 * GLES2 compatibility header for mulle-aex-gl.
 *
 * This is the complete OpenGL ES 2.0 API surface the software renderer
 * implements: types, constants, and the mapping of the standard gl* names onto
 * the aex_gl_es2_* entry points. It is self-contained -- no Khronos header, no
 * system <GLES2/gl2.h>, no include path beyond this library's own. A program
 * that includes <GLES2/gl2.h> gets this file on every platform, both from the
 * source tree and from the installed tree.
 *
 * (This header used to be a thin wrapper over a real Khronos gl2.h, reached
 * through #include_next on Linux and through a fetched copy under
 * 3rdparty/khronos elsewhere. The fetched copy is gone: it was only ever a
 * transitive dependency for the types and constants, and it made the installed
 * header depend on where it happened to sit on disk.)
 *
 * The implementation proper does not use this header. src/gl/gl_es2_impl.h
 * declares the API in gl_es2_* terms, and everything inside the library talks
 * that dialect; this header is the translation layer for code written against
 * standard GLES2 (nanovg in the demo is the only such consumer in this tree).
 *
 * Types: the GL* typedefs are the same underlying types as the gl_es2_*
 * typedefs, so a GLenum may be passed to a gl_es2_* function and vice versa
 * without a cast.
 *
 * Constants: every core GL_* constant is a #define onto its GL_ES2_*
 * counterpart, so there is exactly one copy of each value. The four names
 * where this project's vocabulary differs from the spec carry a comment.
 *
 * Functions: #define glClear aex_gl_es2_Clear. Consequences:
 *
 *   - glClear is a macro, not a symbol, so you cannot take its address. Call
 *     the aex_gl_es2_* name, or look up "glClear" through eglGetProcAddress()
 *     with your own function pointer type.
 *   - There are no PFNGL* function pointer typedefs, for the same reason: the
 *     entry points are declared by gl_es2_impl.h, not loaded by the client.
 *   - GL_APIENTRY and GL_APICALL are empty rather than __stdcall, because the
 *     aex_gl_es2_* entry points use the C calling convention on Windows too.
 *
 * The GL_OES_* extensions this implementation actually supports live in the
 * companion header <GLES2/gl2ext.h>; glGetString( GL_EXTENSIONS) is the
 * authoritative list.
 */

#ifndef MULLE_AEX_GL_GLES2_GL2_H
#define MULLE_AEX_GL_GLES2_GL2_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* The declaration specifier, the gl_es2_* types and the entry points. */
#if defined( MULLE__AEX__GL_BUILD)
# include "gl_es2_impl.h"
#else
# include <mulle-aex-gl/gl_es2_impl.h>
#endif

/*
 * GL types (OpenGL ES 2.0, section 2.2)
 *
 * The same underlying types as gl_es2_enum, gl_es2_uint and friends. GLintptr
 * and GLsizeiptr come from the gl_es2_* pair, so the pointer-sized types follow
 * the same 32/64-bit rule as the declarations they end up in.
 */
typedef gl_es2_enum     GLenum;
typedef gl_es2_boolean  GLboolean;
typedef gl_es2_bitfield GLbitfield;
typedef void            GLvoid;
typedef int8_t          GLbyte;
typedef uint8_t         GLubyte;
typedef int16_t         GLshort;
typedef uint16_t        GLushort;
typedef gl_es2_int      GLint;
typedef gl_es2_uint     GLuint;
typedef gl_es2_sizei    GLsizei;
typedef gl_es2_float    GLfloat;
typedef gl_es2_float    GLclampf;
typedef int32_t         GLfixed;
typedef gl_es2_intptr   GLintptr;
typedef gl_es2_sizeiptr GLsizeiptr;
typedef gl_es2_char     GLchar;

/* Present in the Khronos header, not used by any entry point here. Kept so a
 * program that mentions them still compiles. */
typedef struct __GLsync *GLsync;
typedef int64_t         GLint64;
typedef uint64_t        GLuint64;

/* No calling convention decoration: the aex_gl_es2_* functions are cdecl. */
#ifndef GL_APIENTRY
# define GL_APIENTRY
#endif
#ifndef GL_APICALL
# define GL_APICALL
#endif
#ifndef GL_APIENTRYP
# define GL_APIENTRYP GL_APIENTRY *
#endif

/*
 * Constants, in the order of the OpenGL ES 2.0 header. Every value is the
 * GL_ES2_* one from gl_es2_impl.h, not a second copy.
 */
#define GL_DEPTH_BUFFER_BIT                             GL_ES2_DEPTH_BUFFER_BIT
#define GL_STENCIL_BUFFER_BIT                           GL_ES2_STENCIL_BUFFER_BIT
#define GL_COLOR_BUFFER_BIT                             GL_ES2_COLOR_BUFFER_BIT
#define GL_FALSE                                        GL_ES2_FALSE
#define GL_TRUE                                         GL_ES2_TRUE
#define GL_POINTS                                       GL_ES2_POINTS
#define GL_LINES                                        GL_ES2_LINES
#define GL_LINE_LOOP                                    GL_ES2_LINE_LOOP
#define GL_LINE_STRIP                                   GL_ES2_LINE_STRIP
#define GL_TRIANGLES                                    GL_ES2_TRIANGLES
#define GL_TRIANGLE_STRIP                               GL_ES2_TRIANGLE_STRIP
#define GL_TRIANGLE_FAN                                 GL_ES2_TRIANGLE_FAN
#define GL_ZERO                                         GL_ES2_ZERO
#define GL_ONE                                          GL_ES2_ONE
#define GL_SRC_COLOR                                    GL_ES2_SRC_COLOR
#define GL_ONE_MINUS_SRC_COLOR                          GL_ES2_ONE_MINUS_SRC_COLOR
#define GL_SRC_ALPHA                                    GL_ES2_SRC_ALPHA
#define GL_ONE_MINUS_SRC_ALPHA                          GL_ES2_ONE_MINUS_SRC_ALPHA
#define GL_DST_ALPHA                                    GL_ES2_DST_ALPHA
#define GL_ONE_MINUS_DST_ALPHA                          GL_ES2_ONE_MINUS_DST_ALPHA
#define GL_DST_COLOR                                    GL_ES2_DST_COLOR
#define GL_ONE_MINUS_DST_COLOR                          GL_ES2_ONE_MINUS_DST_COLOR
#define GL_SRC_ALPHA_SATURATE                           GL_ES2_SRC_ALPHA_SATURATE
#define GL_FUNC_ADD                                     GL_ES2_FUNC_ADD
#define GL_BLEND_EQUATION                               GL_ES2_BLEND_EQUATION_RGB /* same value as BLEND_EQUATION_RGB */
#define GL_BLEND_EQUATION_RGB                           GL_ES2_BLEND_EQUATION_RGB
#define GL_BLEND_EQUATION_ALPHA                         GL_ES2_BLEND_EQUATION_ALPHA
#define GL_FUNC_SUBTRACT                                GL_ES2_FUNC_SUBTRACT
#define GL_FUNC_REVERSE_SUBTRACT                        GL_ES2_FUNC_REVERSE_SUBTRACT
#define GL_BLEND_DST_RGB                                GL_ES2_BLEND_DST_RGB
#define GL_BLEND_SRC_RGB                                GL_ES2_BLEND_SRC_RGB
#define GL_BLEND_DST_ALPHA                              GL_ES2_BLEND_DST_ALPHA
#define GL_BLEND_SRC_ALPHA                              GL_ES2_BLEND_SRC_ALPHA
#define GL_CONSTANT_COLOR                               GL_ES2_CONSTANT_COLOR
#define GL_ONE_MINUS_CONSTANT_COLOR                     GL_ES2_ONE_MINUS_CONSTANT_COLOR
#define GL_CONSTANT_ALPHA                               GL_ES2_CONSTANT_ALPHA
#define GL_ONE_MINUS_CONSTANT_ALPHA                     GL_ES2_ONE_MINUS_CONSTANT_ALPHA
#define GL_BLEND_COLOR                                  0x8005 /* no GL_ES2_ counterpart, only glBlendColor() needs it */
#define GL_ARRAY_BUFFER                                 GL_ES2_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER                         GL_ES2_ELEMENT_ARRAY_BUFFER
#define GL_ARRAY_BUFFER_BINDING                         GL_ES2_ARRAY_BUFFER_BINDING
#define GL_ELEMENT_ARRAY_BUFFER_BINDING                 GL_ES2_ELEMENT_ARRAY_BUFFER_BINDING
#define GL_STREAM_DRAW                                  GL_ES2_STREAM_DRAW
#define GL_STATIC_DRAW                                  GL_ES2_STATIC_DRAW
#define GL_DYNAMIC_DRAW                                 GL_ES2_DYNAMIC_DRAW
#define GL_BUFFER_SIZE                                  GL_ES2_BUFFER_SIZE
#define GL_BUFFER_USAGE                                 GL_ES2_BUFFER_USAGE
#define GL_CURRENT_VERTEX_ATTRIB                        GL_ES2_CURRENT_VERTEX_ATTRIB
#define GL_FRONT                                        GL_ES2_FRONT
#define GL_BACK                                         GL_ES2_BACK
#define GL_FRONT_AND_BACK                               GL_ES2_FRONT_AND_BACK
#define GL_TEXTURE_2D                                   GL_ES2_TEXTURE_2D
#define GL_CULL_FACE                                    GL_ES2_CULL_FACE
#define GL_BLEND                                        GL_ES2_BLEND
#define GL_DITHER                                       GL_ES2_DITHER
#define GL_STENCIL_TEST                                 GL_ES2_STENCIL_TEST
#define GL_DEPTH_TEST                                   GL_ES2_DEPTH_TEST
#define GL_SCISSOR_TEST                                 GL_ES2_SCISSOR_TEST
#define GL_POLYGON_OFFSET_FILL                          GL_ES2_POLYGON_OFFSET_FILL
#define GL_SAMPLE_ALPHA_TO_COVERAGE                     GL_ES2_SAMPLE_ALPHA_TO_COVERAGE
#define GL_SAMPLE_COVERAGE                              GL_ES2_SAMPLE_COVERAGE
#define GL_NO_ERROR                                     GL_ES2_NO_ERROR
#define GL_INVALID_ENUM                                 GL_ES2_INVALID_ENUM
#define GL_INVALID_VALUE                                GL_ES2_INVALID_VALUE
#define GL_INVALID_OPERATION                            GL_ES2_INVALID_OPERATION
#define GL_OUT_OF_MEMORY                                GL_ES2_OUT_OF_MEMORY
#define GL_CW                                           GL_ES2_CW
#define GL_CCW                                          GL_ES2_CCW
#define GL_LINE_WIDTH                                   GL_ES2_LINE_WIDTH
#define GL_ALIASED_POINT_SIZE_RANGE                     GL_ES2_ALIASED_POINT_SIZE_RANGE
#define GL_ALIASED_LINE_WIDTH_RANGE                     GL_ES2_ALIASED_LINE_WIDTH_RANGE
#define GL_CULL_FACE_MODE                               GL_ES2_CULL_FACE_MODE
#define GL_FRONT_FACE                                   GL_ES2_FRONT_FACE
#define GL_DEPTH_RANGE                                  GL_ES2_DEPTH_RANGE
#define GL_DEPTH_WRITEMASK                              GL_ES2_DEPTH_WRITEMASK
#define GL_DEPTH_CLEAR_VALUE                            GL_ES2_DEPTH_CLEAR_VALUE
#define GL_DEPTH_FUNC                                   GL_ES2_DEPTH_FUNC
#define GL_STENCIL_CLEAR_VALUE                          GL_ES2_STENCIL_CLEAR_VALUE
#define GL_STENCIL_FUNC                                 GL_ES2_STENCIL_FUNC
#define GL_STENCIL_FAIL                                 GL_ES2_STENCIL_FAIL
#define GL_STENCIL_PASS_DEPTH_FAIL                      GL_ES2_STENCIL_PASS_DEPTH_FAIL
#define GL_STENCIL_PASS_DEPTH_PASS                      GL_ES2_STENCIL_PASS_DEPTH_PASS
#define GL_STENCIL_REF                                  GL_ES2_STENCIL_REF
#define GL_STENCIL_VALUE_MASK                           GL_ES2_STENCIL_VALUE_MASK
#define GL_STENCIL_WRITEMASK                            GL_ES2_STENCIL_WRITEMASK
#define GL_STENCIL_BACK_FUNC                            GL_ES2_STENCIL_BACK_FUNC
#define GL_STENCIL_BACK_FAIL                            GL_ES2_STENCIL_BACK_FAIL
#define GL_STENCIL_BACK_PASS_DEPTH_FAIL                 GL_ES2_STENCIL_BACK_PASS_DEPTH_FAIL
#define GL_STENCIL_BACK_PASS_DEPTH_PASS                 GL_ES2_STENCIL_BACK_PASS_DEPTH_PASS
#define GL_STENCIL_BACK_REF                             GL_ES2_STENCIL_BACK_REF
#define GL_STENCIL_BACK_VALUE_MASK                      GL_ES2_STENCIL_BACK_VALUE_MASK
#define GL_STENCIL_BACK_WRITEMASK                       GL_ES2_STENCIL_BACK_WRITEMASK
#define GL_VIEWPORT                                     GL_ES2_VIEWPORT
#define GL_SCISSOR_BOX                                  GL_ES2_SCISSOR_BOX
#define GL_COLOR_CLEAR_VALUE                            GL_ES2_COLOR_CLEAR_VALUE
#define GL_COLOR_WRITEMASK                              GL_ES2_COLOR_WRITEMASK
#define GL_UNPACK_ALIGNMENT                             GL_ES2_UNPACK_ALIGNMENT
#define GL_PACK_ALIGNMENT                               GL_ES2_PACK_ALIGNMENT
#define GL_MAX_TEXTURE_SIZE                             GL_ES2_MAX_TEXTURE_SIZE
#define GL_MAX_VIEWPORT_DIMS                            GL_ES2_MAX_VIEWPORT_DIMS
#define GL_SUBPIXEL_BITS                                GL_ES2_SUBPIXEL_BITS
#define GL_RED_BITS                                     GL_ES2_RED_BITS
#define GL_GREEN_BITS                                   GL_ES2_GREEN_BITS
#define GL_BLUE_BITS                                    GL_ES2_BLUE_BITS
#define GL_ALPHA_BITS                                   GL_ES2_ALPHA_BITS
#define GL_DEPTH_BITS                                   GL_ES2_DEPTH_BITS
#define GL_STENCIL_BITS                                 GL_ES2_STENCIL_BITS
#define GL_POLYGON_OFFSET_UNITS                         GL_ES2_POLYGON_OFFSET_UNITS
#define GL_POLYGON_OFFSET_FACTOR                        GL_ES2_POLYGON_OFFSET_FACTOR
#define GL_TEXTURE_BINDING_2D                           GL_ES2_TEXTURE_BINDING_2D
#define GL_SAMPLE_BUFFERS                               GL_ES2_SAMPLE_BUFFERS
#define GL_SAMPLES                                      GL_ES2_SAMPLES
#define GL_SAMPLE_COVERAGE_VALUE                        GL_ES2_SAMPLE_COVERAGE_VALUE
#define GL_SAMPLE_COVERAGE_INVERT                       GL_ES2_SAMPLE_COVERAGE_INVERT
#define GL_NUM_COMPRESSED_TEXTURE_FORMATS               GL_ES2_NUM_COMPRESSED_TEXTURE_FORMATS
#define GL_COMPRESSED_TEXTURE_FORMATS                   GL_ES2_COMPRESSED_TEXTURE_FORMATS
#define GL_DONT_CARE                                    GL_ES2_DONT_CARE
#define GL_FASTEST                                      GL_ES2_FASTEST
#define GL_NICEST                                       GL_ES2_NICEST
#define GL_GENERATE_MIPMAP_HINT                         GL_ES2_GENERATE_MIPMAP_HINT
#define GL_BYTE                                         GL_ES2_BYTE
#define GL_UNSIGNED_BYTE                                GL_ES2_UNSIGNED_BYTE
#define GL_SHORT                                        GL_ES2_SHORT
#define GL_UNSIGNED_SHORT                               GL_ES2_UNSIGNED_SHORT
#define GL_INT                                          GL_ES2_INT
#define GL_UNSIGNED_INT                                 GL_ES2_UNSIGNED_INT
#define GL_FLOAT                                        GL_ES2_FLOAT
#define GL_FIXED                                        GL_ES2_FIXED
#define GL_DEPTH_COMPONENT                              GL_ES2_DEPTH_COMPONENT
#define GL_ALPHA                                        GL_ES2_ALPHA
#define GL_RGB                                          GL_ES2_RGB
#define GL_RGBA                                         GL_ES2_RGBA
#define GL_LUMINANCE                                    GL_ES2_LUMINANCE
#define GL_LUMINANCE_ALPHA                              GL_ES2_LUMINANCE_ALPHA
#define GL_UNSIGNED_SHORT_4_4_4_4                       GL_ES2_UNSIGNED_SHORT_4_4_4_4
#define GL_UNSIGNED_SHORT_5_5_5_1                       GL_ES2_UNSIGNED_SHORT_5_5_5_1
#define GL_UNSIGNED_SHORT_5_6_5                         GL_ES2_UNSIGNED_SHORT_5_6_5
#define GL_FRAGMENT_SHADER                              GL_ES2_FRAGMENT_SHADER
#define GL_VERTEX_SHADER                                GL_ES2_VERTEX_SHADER
#define GL_MAX_VERTEX_ATTRIBS                           GL_ES2_MAX_VERTEX_ATTRIBS
#define GL_MAX_VERTEX_UNIFORM_VECTORS                   GL_ES2_MAX_VERTEX_UNIFORM_VECTORS
#define GL_MAX_VARYING_VECTORS                          GL_ES2_MAX_VARYING_VECTORS
#define GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS             GL_ES2_MAX_COMBINED_TEXTURE_IMAGE_UNITS
#define GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS               GL_ES2_MAX_VERTEX_TEXTURE_IMAGE_UNITS
#define GL_MAX_TEXTURE_IMAGE_UNITS                      GL_ES2_MAX_TEXTURE_IMAGE_UNITS
#define GL_MAX_FRAGMENT_UNIFORM_VECTORS                 GL_ES2_MAX_FRAGMENT_UNIFORM_VECTORS
#define GL_SHADER_TYPE                                  GL_ES2_SHADER_TYPE
#define GL_DELETE_STATUS                                GL_ES2_DELETE_STATUS
#define GL_LINK_STATUS                                  GL_ES2_LINK_STATUS
#define GL_VALIDATE_STATUS                              GL_ES2_VALIDATE_STATUS
#define GL_ATTACHED_SHADERS                             GL_ES2_ATTACHED_SHADERS
#define GL_ACTIVE_UNIFORMS                              GL_ES2_ACTIVE_UNIFORMS
#define GL_ACTIVE_UNIFORM_MAX_LENGTH                    GL_ES2_ACTIVE_UNIFORM_MAX_LENGTH
#define GL_ACTIVE_ATTRIBUTES                            GL_ES2_ACTIVE_ATTRIBUTES
#define GL_ACTIVE_ATTRIBUTE_MAX_LENGTH                  GL_ES2_ACTIVE_ATTRIBUTE_MAX_LENGTH
#define GL_SHADING_LANGUAGE_VERSION                     GL_ES2_SHADING_LANGUAGE_VERSION
#define GL_CURRENT_PROGRAM                              GL_ES2_CURRENT_PROGRAM
#define GL_NEVER                                        GL_ES2_NEVER
#define GL_LESS                                         GL_ES2_LESS
#define GL_EQUAL                                        GL_ES2_EQUAL
#define GL_LEQUAL                                       GL_ES2_LEQUAL
#define GL_GREATER                                      GL_ES2_GREATER
#define GL_NOTEQUAL                                     GL_ES2_NOTEQUAL
#define GL_GEQUAL                                       GL_ES2_GEQUAL
#define GL_ALWAYS                                       GL_ES2_ALWAYS
#define GL_KEEP                                         GL_ES2_KEEP
#define GL_REPLACE                                      GL_ES2_REPLACE
#define GL_INCR                                         GL_ES2_INCR
#define GL_DECR                                         GL_ES2_DECR
#define GL_INVERT                                       GL_ES2_INVERT
#define GL_INCR_WRAP                                    GL_ES2_INCR_WRAP
#define GL_DECR_WRAP                                    GL_ES2_DECR_WRAP
#define GL_VENDOR                                       GL_ES2_VENDOR
#define GL_RENDERER                                     GL_ES2_RENDERER
#define GL_VERSION                                      GL_ES2_VERSION
#define GL_EXTENSIONS                                   GL_ES2_EXTENSIONS
#define GL_NEAREST                                      GL_ES2_NEAREST
#define GL_LINEAR                                       GL_ES2_LINEAR
#define GL_NEAREST_MIPMAP_NEAREST                       GL_ES2_NEAREST_MIPMAP_NEAREST
#define GL_LINEAR_MIPMAP_NEAREST                        GL_ES2_LINEAR_MIPMAP_NEAREST
#define GL_NEAREST_MIPMAP_LINEAR                        GL_ES2_NEAREST_MIPMAP_LINEAR
#define GL_LINEAR_MIPMAP_LINEAR                         GL_ES2_LINEAR_MIPMAP_LINEAR
#define GL_TEXTURE_MAG_FILTER                           GL_ES2_TEXTURE_MAG_FILTER
#define GL_TEXTURE_MIN_FILTER                           GL_ES2_TEXTURE_MIN_FILTER
#define GL_TEXTURE_WRAP_S                               GL_ES2_TEXTURE_WRAP_S
#define GL_TEXTURE_WRAP_T                               GL_ES2_TEXTURE_WRAP_T
#define GL_TEXTURE                                      GL_ES2_TEXTURE
#define GL_TEXTURE_CUBE_MAP                             GL_ES2_TEXTURE_CUBE_MAP
#define GL_TEXTURE_BINDING_CUBE_MAP                     GL_ES2_TEXTURE_BINDING_CUBE_MAP
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X                  GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X
#define GL_TEXTURE_CUBE_MAP_NEGATIVE_X                  GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X
#define GL_TEXTURE_CUBE_MAP_POSITIVE_Y                  GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y
#define GL_TEXTURE_CUBE_MAP_NEGATIVE_Y                  GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y
#define GL_TEXTURE_CUBE_MAP_POSITIVE_Z                  GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z
#define GL_TEXTURE_CUBE_MAP_NEGATIVE_Z                  GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z
#define GL_MAX_CUBE_MAP_TEXTURE_SIZE                    GL_ES2_MAX_CUBE_MAP_TEXTURE_SIZE
#define GL_TEXTURE0                                     GL_ES2_TEXTURE0
#define GL_TEXTURE1                                     (GL_ES2_TEXTURE0 + 1)
#define GL_TEXTURE2                                     (GL_ES2_TEXTURE0 + 2)
#define GL_TEXTURE3                                     (GL_ES2_TEXTURE0 + 3)
#define GL_TEXTURE4                                     (GL_ES2_TEXTURE0 + 4)
#define GL_TEXTURE5                                     (GL_ES2_TEXTURE0 + 5)
#define GL_TEXTURE6                                     (GL_ES2_TEXTURE0 + 6)
#define GL_TEXTURE7                                     (GL_ES2_TEXTURE0 + 7)
#define GL_TEXTURE8                                     (GL_ES2_TEXTURE0 + 8)
#define GL_TEXTURE9                                     (GL_ES2_TEXTURE0 + 9)
#define GL_TEXTURE10                                    (GL_ES2_TEXTURE0 + 10)
#define GL_TEXTURE11                                    (GL_ES2_TEXTURE0 + 11)
#define GL_TEXTURE12                                    (GL_ES2_TEXTURE0 + 12)
#define GL_TEXTURE13                                    (GL_ES2_TEXTURE0 + 13)
#define GL_TEXTURE14                                    (GL_ES2_TEXTURE0 + 14)
#define GL_TEXTURE15                                    (GL_ES2_TEXTURE0 + 15)
#define GL_TEXTURE16                                    (GL_ES2_TEXTURE0 + 16)
#define GL_TEXTURE17                                    (GL_ES2_TEXTURE0 + 17)
#define GL_TEXTURE18                                    (GL_ES2_TEXTURE0 + 18)
#define GL_TEXTURE19                                    (GL_ES2_TEXTURE0 + 19)
#define GL_TEXTURE20                                    (GL_ES2_TEXTURE0 + 20)
#define GL_TEXTURE21                                    (GL_ES2_TEXTURE0 + 21)
#define GL_TEXTURE22                                    (GL_ES2_TEXTURE0 + 22)
#define GL_TEXTURE23                                    (GL_ES2_TEXTURE0 + 23)
#define GL_TEXTURE24                                    (GL_ES2_TEXTURE0 + 24)
#define GL_TEXTURE25                                    (GL_ES2_TEXTURE0 + 25)
#define GL_TEXTURE26                                    (GL_ES2_TEXTURE0 + 26)
#define GL_TEXTURE27                                    (GL_ES2_TEXTURE0 + 27)
#define GL_TEXTURE28                                    (GL_ES2_TEXTURE0 + 28)
#define GL_TEXTURE29                                    (GL_ES2_TEXTURE0 + 29)
#define GL_TEXTURE30                                    (GL_ES2_TEXTURE0 + 30)
#define GL_TEXTURE31                                    (GL_ES2_TEXTURE0 + 31)
#define GL_ACTIVE_TEXTURE                               GL_ES2_ACTIVE_TEXTURE
#define GL_REPEAT                                       GL_ES2_REPEAT
#define GL_CLAMP_TO_EDGE                                GL_ES2_CLAMP_TO_EDGE
#define GL_MIRRORED_REPEAT                              GL_ES2_MIRRORED_REPEAT
#define GL_FLOAT_VEC2                                   GL_ES2_FLOAT_VEC2
#define GL_FLOAT_VEC3                                   GL_ES2_FLOAT_VEC3
#define GL_FLOAT_VEC4                                   GL_ES2_FLOAT_VEC4
#define GL_INT_VEC2                                     GL_ES2_INT_VEC2
#define GL_INT_VEC3                                     GL_ES2_INT_VEC3
#define GL_INT_VEC4                                     GL_ES2_INT_VEC4
#define GL_BOOL                                         GL_ES2_BOOL
#define GL_BOOL_VEC2                                    GL_ES2_BOOL_VEC2
#define GL_BOOL_VEC3                                    GL_ES2_BOOL_VEC3
#define GL_BOOL_VEC4                                    GL_ES2_BOOL_VEC4
#define GL_FLOAT_MAT2                                   GL_ES2_FLOAT_MAT2
#define GL_FLOAT_MAT3                                   GL_ES2_FLOAT_MAT3
#define GL_FLOAT_MAT4                                   GL_ES2_FLOAT_MAT4
#define GL_SAMPLER_2D                                   GL_ES2_SAMPLER_2D
#define GL_SAMPLER_CUBE                                 GL_ES2_SAMPLER_CUBE
#define GL_VERTEX_ATTRIB_ARRAY_ENABLED                  GL_ES2_VERTEX_ATTRIB_ARRAY_ENABLED
#define GL_VERTEX_ATTRIB_ARRAY_SIZE                     GL_ES2_VERTEX_ATTRIB_ARRAY_SIZE
#define GL_VERTEX_ATTRIB_ARRAY_STRIDE                   GL_ES2_VERTEX_ATTRIB_ARRAY_STRIDE
#define GL_VERTEX_ATTRIB_ARRAY_TYPE                     GL_ES2_VERTEX_ATTRIB_ARRAY_TYPE
#define GL_VERTEX_ATTRIB_ARRAY_NORMALIZED               GL_ES2_VERTEX_ATTRIB_ARRAY_NORMALIZED
#define GL_VERTEX_ATTRIB_ARRAY_POINTER                  GL_ES2_VERTEX_ATTRIB_ARRAY_POINTER
#define GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING           GL_ES2_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING
#define GL_IMPLEMENTATION_COLOR_READ_TYPE               GL_ES2_IMPLEMENTATION_COLOR_READ_TYPE
#define GL_IMPLEMENTATION_COLOR_READ_FORMAT             GL_ES2_IMPLEMENTATION_COLOR_READ_FORMAT
#define GL_COMPILE_STATUS                               GL_ES2_COMPILE_STATUS
#define GL_INFO_LOG_LENGTH                              GL_ES2_INFO_LOG_LENGTH
#define GL_SHADER_SOURCE_LENGTH                         GL_ES2_SHADER_SOURCE_LENGTH
#define GL_SHADER_COMPILER                              GL_ES2_SHADER_COMPILER
#define GL_SHADER_BINARY_FORMATS                        GL_ES2_SHADER_BINARY_FORMATS
#define GL_NUM_SHADER_BINARY_FORMATS                    GL_ES2_NUM_SHADER_BINARY_FORMATS
#define GL_LOW_FLOAT                                    GL_ES2_LOW_FLOAT
#define GL_MEDIUM_FLOAT                                 GL_ES2_MEDIUM_FLOAT
#define GL_HIGH_FLOAT                                   GL_ES2_HIGH_FLOAT
#define GL_LOW_INT                                      GL_ES2_LOW_INT
#define GL_MEDIUM_INT                                   GL_ES2_MEDIUM_INT
#define GL_HIGH_INT                                     GL_ES2_HIGH_INT
#define GL_FRAMEBUFFER                                  GL_ES2_FRAMEBUFFER
#define GL_RENDERBUFFER                                 GL_ES2_RENDERBUFFER
#define GL_RGBA4                                        GL_ES2_RGBA4
#define GL_RGB5_A1                                      GL_ES2_RGBA5_A1 /* gl_es2_impl.h spells it RGBA5_A1 */
#define GL_RGB565                                       GL_ES2_RGB565
#define GL_DEPTH_COMPONENT16                            GL_ES2_DEPTH_COMPONENT16
#define GL_STENCIL_INDEX8                               GL_ES2_STENCIL_INDEX8
#define GL_RENDERBUFFER_WIDTH                           GL_ES2_RENDERBUFFER_WIDTH
#define GL_RENDERBUFFER_HEIGHT                          GL_ES2_RENDERBUFFER_HEIGHT
#define GL_RENDERBUFFER_INTERNAL_FORMAT                 GL_ES2_RENDERBUFFER_INTERNAL_FORMAT
#define GL_RENDERBUFFER_RED_SIZE                        GL_ES2_RENDERBUFFER_RED_SIZE
#define GL_RENDERBUFFER_GREEN_SIZE                      GL_ES2_RENDERBUFFER_GREEN_SIZE
#define GL_RENDERBUFFER_BLUE_SIZE                       GL_ES2_RENDERBUFFER_BLUE_SIZE
#define GL_RENDERBUFFER_ALPHA_SIZE                      GL_ES2_RENDERBUFFER_ALPHA_SIZE
#define GL_RENDERBUFFER_DEPTH_SIZE                      GL_ES2_RENDERBUFFER_DEPTH_SIZE
#define GL_RENDERBUFFER_STENCIL_SIZE                    GL_ES2_RENDERBUFFER_STENCIL_SIZE
#define GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE           GL_ES2_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE
#define GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME           GL_ES2_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME
#define GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL         GL_ES2_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL
#define GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_CUBE_MAP_FACE GL_ES2_FRAMEBUFFER_ATTACHMENT_CUBE_MAP_FACE /* gl_es2_impl.h drops the TEXTURE */
#define GL_COLOR_ATTACHMENT0                            GL_ES2_COLOR_ATTACHMENT0
#define GL_DEPTH_ATTACHMENT                             GL_ES2_DEPTH_ATTACHMENT
#define GL_STENCIL_ATTACHMENT                           GL_ES2_STENCIL_ATTACHMENT
#define GL_NONE                                         GL_ES2_NONE
#define GL_FRAMEBUFFER_COMPLETE                         GL_ES2_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT            GL_ES2_FRAMEBUFFER_INCOMPLETE_ATTACHMENT
#define GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT    GL_ES2_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT
#define GL_FRAMEBUFFER_INCOMPLETE_DIMENSIONS            GL_ES2_FRAMEBUFFER_INCOMPLETE_DIMENSIONS
#define GL_FRAMEBUFFER_UNSUPPORTED                      GL_ES2_FRAMEBUFFER_UNSUPPORTED
#define GL_FRAMEBUFFER_BINDING                          GL_ES2_FRAMEBUFFER_BINDING
#define GL_RENDERBUFFER_BINDING                         GL_ES2_RENDERBUFFER_BINDING
#define GL_MAX_RENDERBUFFER_SIZE                        GL_ES2_MAX_RENDERBUFFER_SIZE
#define GL_INVALID_FRAMEBUFFER_OPERATION                GL_ES2_INVALID_FRAMEBUFFER_OPERATION
#define GL_ES_VERSION_2_0                               1 /* this is a GLES2 implementation */

/*
 * Standard entry point names -> aex_gl_es2_* declarations.
 *
 * One line per function in gl_es2_impl.h. test/113-egl-proc-table reads this
 * block at run time and demands that eglGetProcAddress() resolve every name in
 * it, so a new entry point cannot be added on only one side.
 */
#define glActiveTexture aex_gl_es2_ActiveTexture
#define glAttachShader aex_gl_es2_AttachShader
#define glBindAttribLocation aex_gl_es2_BindAttribLocation
#define glBindBuffer aex_gl_es2_BindBuffer
#define glBindFramebuffer aex_gl_es2_BindFramebuffer
#define glBindRenderbuffer aex_gl_es2_BindRenderbuffer
#define glBindTexture aex_gl_es2_BindTexture
#define glBlendColor aex_gl_es2_BlendColor
#define glBlendEquation aex_gl_es2_BlendEquation
#define glBlendEquationSeparate aex_gl_es2_BlendEquationSeparate
#define glBlendFunc aex_gl_es2_BlendFunc
#define glBlendFuncSeparate aex_gl_es2_BlendFuncSeparate
#define glBufferData aex_gl_es2_BufferData
#define glBufferSubData aex_gl_es2_BufferSubData
#define glCheckFramebufferStatus aex_gl_es2_CheckFramebufferStatus
#define glClear aex_gl_es2_Clear
#define glClearColor aex_gl_es2_ClearColor
#define glClearDepthf aex_gl_es2_ClearDepthf
#define glClearStencil aex_gl_es2_ClearStencil
#define glColorMask aex_gl_es2_ColorMask
#define glCompileShader aex_gl_es2_CompileShader
#define glCompressedTexImage2D aex_gl_es2_CompressedTexImage2D
#define glCompressedTexSubImage2D aex_gl_es2_CompressedTexSubImage2D
#define glCopyTexImage2D aex_gl_es2_CopyTexImage2D
#define glCopyTexSubImage2D aex_gl_es2_CopyTexSubImage2D
#define glCreateProgram aex_gl_es2_CreateProgram
#define glCreateShader aex_gl_es2_CreateShader
#define glCullFace aex_gl_es2_CullFace
#define glDeleteBuffers aex_gl_es2_DeleteBuffers
#define glDeleteFramebuffers aex_gl_es2_DeleteFramebuffers
#define glDeleteProgram aex_gl_es2_DeleteProgram
#define glDeleteRenderbuffers aex_gl_es2_DeleteRenderbuffers
#define glDeleteShader aex_gl_es2_DeleteShader
#define glDeleteTextures aex_gl_es2_DeleteTextures
#define glDepthFunc aex_gl_es2_DepthFunc
#define glDepthMask aex_gl_es2_DepthMask
#define glDepthRangef aex_gl_es2_DepthRangef
#define glDetachShader aex_gl_es2_DetachShader
#define glDisable aex_gl_es2_Disable
#define glDisableVertexAttribArray aex_gl_es2_DisableVertexAttribArray
#define glDrawArrays aex_gl_es2_DrawArrays
#define glDrawElements aex_gl_es2_DrawElements
#define glEnable aex_gl_es2_Enable
#define glEnableVertexAttribArray aex_gl_es2_EnableVertexAttribArray
#define glFinish aex_gl_es2_Finish
#define glFlush aex_gl_es2_Flush
#define glFramebufferRenderbuffer aex_gl_es2_FramebufferRenderbuffer
#define glFramebufferTexture2D aex_gl_es2_FramebufferTexture2D
#define glFrontFace aex_gl_es2_FrontFace
#define glGenBuffers aex_gl_es2_GenBuffers
#define glGenFramebuffers aex_gl_es2_GenFramebuffers
#define glGenRenderbuffers aex_gl_es2_GenRenderbuffers
#define glGenTextures aex_gl_es2_GenTextures
#define glGenerateMipmap aex_gl_es2_GenerateMipmap
#define glGetActiveAttrib aex_gl_es2_GetActiveAttrib
#define glGetActiveUniform aex_gl_es2_GetActiveUniform
#define glGetAttachedShaders aex_gl_es2_GetAttachedShaders
#define glGetAttribLocation aex_gl_es2_GetAttribLocation
#define glGetBooleanv aex_gl_es2_GetBooleanv
#define glGetBufferParameteriv aex_gl_es2_GetBufferParameteriv
#define glGetError aex_gl_es2_GetError
#define glGetFloatv aex_gl_es2_GetFloatv
#define glGetFramebufferAttachmentParameteriv aex_gl_es2_GetFramebufferAttachmentParameteriv
#define glGetIntegerv aex_gl_es2_GetIntegerv
#define glGetProgramInfoLog aex_gl_es2_GetProgramInfoLog
#define glGetProgramiv aex_gl_es2_GetProgramiv
#define glGetRenderbufferParameteriv aex_gl_es2_GetRenderbufferParameteriv
#define glGetShaderInfoLog aex_gl_es2_GetShaderInfoLog
#define glGetShaderPrecisionFormat aex_gl_es2_GetShaderPrecisionFormat
#define glGetShaderSource aex_gl_es2_GetShaderSource
#define glGetShaderiv aex_gl_es2_GetShaderiv
#define glGetString aex_gl_es2_GetString
#define glGetTexParameterfv aex_gl_es2_GetTexParameterfv
#define glGetTexParameteriv aex_gl_es2_GetTexParameteriv
#define glGetUniformLocation aex_gl_es2_GetUniformLocation
#define glGetUniformfv aex_gl_es2_GetUniformfv
#define glGetUniformiv aex_gl_es2_GetUniformiv
#define glGetVertexAttribPointerv aex_gl_es2_GetVertexAttribPointerv
#define glGetVertexAttribfv aex_gl_es2_GetVertexAttribfv
#define glGetVertexAttribiv aex_gl_es2_GetVertexAttribiv
#define glHint aex_gl_es2_Hint
#define glIsBuffer aex_gl_es2_IsBuffer
#define glIsEnabled aex_gl_es2_IsEnabled
#define glIsFramebuffer aex_gl_es2_IsFramebuffer
#define glIsProgram aex_gl_es2_IsProgram
#define glIsRenderbuffer aex_gl_es2_IsRenderbuffer
#define glIsShader aex_gl_es2_IsShader
#define glIsTexture aex_gl_es2_IsTexture
#define glLineWidth aex_gl_es2_LineWidth
#define glLinkProgram aex_gl_es2_LinkProgram
#define glPixelStorei aex_gl_es2_PixelStorei
#define glPolygonOffset aex_gl_es2_PolygonOffset
#define glReadPixels aex_gl_es2_ReadPixels
#define glReleaseShaderCompiler aex_gl_es2_ReleaseShaderCompiler
#define glRenderbufferStorage aex_gl_es2_RenderbufferStorage
#define glSampleCoverage aex_gl_es2_SampleCoverage
#define glScissor aex_gl_es2_Scissor
#define glShaderBinary aex_gl_es2_ShaderBinary
#define glShaderSource aex_gl_es2_ShaderSource
#define glStencilFunc aex_gl_es2_StencilFunc
#define glStencilFuncSeparate aex_gl_es2_StencilFuncSeparate
#define glStencilMask aex_gl_es2_StencilMask
#define glStencilMaskSeparate aex_gl_es2_StencilMaskSeparate
#define glStencilOp aex_gl_es2_StencilOp
#define glStencilOpSeparate aex_gl_es2_StencilOpSeparate
#define glTexImage2D aex_gl_es2_TexImage2D
#define glTexParameterf aex_gl_es2_TexParameterf
#define glTexParameterfv aex_gl_es2_TexParameterfv
#define glTexParameteri aex_gl_es2_TexParameteri
#define glTexParameteriv aex_gl_es2_TexParameteriv
#define glTexSubImage2D aex_gl_es2_TexSubImage2D
#define glUniform1f aex_gl_es2_Uniform1f
#define glUniform1fv aex_gl_es2_Uniform1fv
#define glUniform1i aex_gl_es2_Uniform1i
#define glUniform1iv aex_gl_es2_Uniform1iv
#define glUniform2f aex_gl_es2_Uniform2f
#define glUniform2fv aex_gl_es2_Uniform2fv
#define glUniform2i aex_gl_es2_Uniform2i
#define glUniform2iv aex_gl_es2_Uniform2iv
#define glUniform3f aex_gl_es2_Uniform3f
#define glUniform3fv aex_gl_es2_Uniform3fv
#define glUniform3i aex_gl_es2_Uniform3i
#define glUniform3iv aex_gl_es2_Uniform3iv
#define glUniform4f aex_gl_es2_Uniform4f
#define glUniform4fv aex_gl_es2_Uniform4fv
#define glUniform4i aex_gl_es2_Uniform4i
#define glUniform4iv aex_gl_es2_Uniform4iv
#define glUniformMatrix2fv aex_gl_es2_UniformMatrix2fv
#define glUniformMatrix3fv aex_gl_es2_UniformMatrix3fv
#define glUniformMatrix4fv aex_gl_es2_UniformMatrix4fv
#define glUseProgram aex_gl_es2_UseProgram
#define glValidateProgram aex_gl_es2_ValidateProgram
#define glVertexAttrib1f aex_gl_es2_VertexAttrib1f
#define glVertexAttrib1fv aex_gl_es2_VertexAttrib1fv
#define glVertexAttrib2f aex_gl_es2_VertexAttrib2f
#define glVertexAttrib2fv aex_gl_es2_VertexAttrib2fv
#define glVertexAttrib3f aex_gl_es2_VertexAttrib3f
#define glVertexAttrib3fv aex_gl_es2_VertexAttrib3fv
#define glVertexAttrib4f aex_gl_es2_VertexAttrib4f
#define glVertexAttrib4fv aex_gl_es2_VertexAttrib4fv
#define glVertexAttribPointer aex_gl_es2_VertexAttribPointer
#define glViewport aex_gl_es2_Viewport

#ifdef __cplusplus
}
#endif

#endif /* MULLE_AEX_GL_GLES2_GL2_H */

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

/* Modified by Nat: set the shader stage flags, seeded the stage's predeclared
 * default precisions (highp float/int in the vertex stage, mediump int and no
 * float default in the fragment stage), validated the main() signature after
 * compilation, reset the compilation unit, type base and executable so a shader
 * can be compiled again, treated a negative source length as null terminated,
 * derived the built-in limit constants from the capability macros, and analysed
 * the shader for gl_FragColor/gl_FragData writes to enforce GLSL ES 1.00 7.2
 * and tell the rasterizer where the fragment colour comes from; added
 * `default: break;` to the debug-suffix switch so -Wswitch does not fire
 * (2026). */

#ifndef STDLIB_H_INCLUDED
#define STDLIB_H_INCLUDED
#include <stdlib.h>
#endif

#ifndef STRING_H_INCLUDED
#define STRING_H_INCLUDED
#include <string.h>
#endif

#ifndef ASSERT_H_INCLUDED
#define ASSERT_H_INCLUDED
#include <assert.h>
#endif

#ifndef INTTYPES_H_INCLUDED
#define INTTYPES_H_INCLUDED
#include <inttypes.h>
#endif

#ifndef SL_DEFS_H_INCLUDED
#define SL_DEFS_H_INCLUDED
#include "sl_defs.h"
#endif

#ifndef SL_SHADER_H_INCLUDED
#define SL_SHADER_H_INCLUDED
#include "sl_shader.h"
#endif

#ifndef SL_COMPILATION_UNIT_H_INCLUDED
#define SL_COMPILATION_UNIT_H_INCLUDED
#include "sl_compilation_unit.h"
#endif

#ifndef SL_EXECUTION_H_INCLUDED
#define SL_EXECUTION_H_INCLUDED
#include "sl_execution.h"
#endif

#ifndef SL_STMT_H_INCLUDED
#define SL_STMT_H_INCLUDED
#include "sl_stmt.h"
#endif

#ifndef SL_EXPR_H_INCLUDED
#define SL_EXPR_H_INCLUDED
#include "sl_expr.h"
#endif

#ifndef SL_PROGRAM_H_INCLUDED
#define SL_PROGRAM_H_INCLUDED
#include "sl_program.h"
#endif

#ifndef GLSL_ES1_COMPILER_H_INCLUDED
#define GLSL_ES1_COMPILER_H_INCLUDED
#include "glsl_es1_compiler.h"
#endif

/* The GL_ES2_IMPL_MAX_* macros in gl_es2_context.h are the values glGet*()
 * reports for the corresponding limits. The built-in constants a shader sees
 * have to agree with them, so they are stringified from the same macros. */
#ifndef GL_ES2_CONTEXT_H_INCLUDED
#define GL_ES2_CONTEXT_H_INCLUDED
#include "gl_es2_context.h"
#endif

#define AEX_GL_STRINGIFY_VALUE_(value) #value
#define AEX_GL_STRINGIFY_VALUE(value)  AEX_GL_STRINGIFY_VALUE_(value)

#ifndef SHA1_H_INCLUDED
#define SHA1_H_INCLUDED
#include "sha1.h"
#endif

void sl_shader_init(struct sl_shader *sh) {
  sh->type_ = SLST_INVALID_SHADER;
  sh->source_length_ = 0;
  sh->source_ = NULL;
  sh->hash_ = 0; /* filled in at compilation time */
  sl_type_base_init(&sh->tb_);
  sl_compilation_unit_init(&sh->cu_);
  sl_exec_init(&sh->exec_);

  sh->programs_ = NULL;
  
  sh->gl_shader_object_name_ = 0; /* no name assigned yet */
  sh->gl_last_compile_status_ = 0;
  sh->writes_gl_FragColor_ = 0;
  sh->writes_gl_FragData_ = 0;
  sl_info_log_init(&sh->gl_info_log_);
}

void sl_shader_cleanup(struct sl_shader *sh) {
  sl_exec_cleanup(&sh->exec_);
  sl_compilation_unit_cleanup(&sh->cu_);
  if (sh->source_) free(sh->source_);
  sl_info_log_cleanup(&sh->gl_info_log_);
  while (sh->programs_) {
    sl_program_detach_shader(sh->programs_, sh);
  }
  sl_type_base_cleanup(&sh->tb_);
}

void sl_shader_set_type(struct sl_shader *sh, enum sl_shader_type typ) {
  sl_shader_cleanup(sh);
  sl_shader_init(sh);
  sh->type_ = typ;
}

int sl_shader_set_source(struct sl_shader *sh, size_t num_strings, const char * const * string_ptrs, const int *lengths) {
  size_t total_length = 0;
  size_t n;
  for (n = 0; n < num_strings; ++n) {
    size_t new_length;
    size_t len_n;
    if (lengths) {
      if (lengths[n] && !string_ptrs[n]) {
        /* invalid argument */
        return SL_ERR_INVALID_ARG;
      }
      /* A negative length means the string is null terminated (OpenGL ES 2.0
       * 2.9.3 glShaderSource). Note lengths[n] != 0 here, so the pointer was
       * checked above. */
      len_n = (lengths[n] < 0) ? strlen(string_ptrs[n]) : (size_t) lengths[n];
    }
    else {
      if (!string_ptrs[n]) {
        /* invalid argument */
        return SL_ERR_INVALID_ARG;
      }
      len_n = strlen(string_ptrs[n]);
    }
    new_length = total_length + len_n;
    if (new_length < total_length) {
      /* overflow */
      return SL_ERR_OVERFLOW;
    }
    total_length = new_length;
  }
  size_t bufsize = total_length + 1;
  if (bufsize < total_length) return SL_ERR_OVERFLOW;

  char *buf = (char *)malloc(bufsize);
  if (!buf) return SL_ERR_NO_MEM;
  size_t at = 0;
  for (n = 0; n < num_strings; ++n) {
    /* If we get this far we can assume the buffers are good */
    size_t len = 0;
    if (lengths) {
      /* A negative length means the string is null terminated. */
      len = (lengths[n] < 0) ? strlen(string_ptrs[n]) : (size_t) lengths[n];
    }
    else {
      len = strlen(string_ptrs[n]);
    }
    memcpy(buf + at, string_ptrs[n], len);
    at += len;
  }
  buf[at++] = '\0';
  assert(at == bufsize);
  if (sh->source_) free(sh->source_);
  sh->source_ = buf;
  sh->source_length_ = total_length;
  return 0;
}


/* -------------------------------------------------------------------------
 * gl_FragColor / gl_FragData write analysis.
 *
 * A fragment shader may write to gl_FragColor or to gl_FragData, but not to both
 * (GLSL ES 1.00 7.2). Both are ordinary variables in the compilation unit,
 * declared by the builtin prologue, so the answer is a walk over every statement
 * of every function for an assignment whose target resolves to one of them. It is
 * deliberately a static walk and not a reachability analysis: the rule is a
 * property of the shader's text, so a write on a statically dead branch, or
 * inside a function that is never called, counts just the same (deqp's
 * fragdata.test negative cases are written exactly like that).
 *
 * The same answer tells the rasterizer where the color to store comes from:
 * gl_FragData[0] when the shader writes gl_FragData, gl_FragColor otherwise.
 * ------------------------------------------------------------------------- */

enum sl_frag_output_write {
  slfow_none      = 0u,
  slfow_fragcolor = 1u,
  slfow_fragdata  = 2u
};

/* Returns the mask of {gl_FragColor, gl_FragData} that x itself, or any
 * assignment nested within it, writes to. */
static unsigned sl_expr_frag_output_write_mask(const struct sl_expr *x,
                                               const struct sl_variable *fragcolor,
                                               const struct sl_variable *fragdata) {
  unsigned mask = slfow_none;
  size_t n;

  switch (x->op_) {
    case exop_assign:
    case exop_mul_assign:
    case exop_div_assign:
    case exop_add_assign:
    case exop_sub_assign:
    case exop_pre_inc:
    case exop_pre_dec:
    case exop_post_inc:
    case exop_post_dec: {
      /* Peel the lvalue down to the variable it names: gl_FragColor or
       * gl_FragData themselves, gl_FragData[..] (an array subscript),
       * gl_FragColor.x (a component selection), or a field of either. */
      const struct sl_expr *lvalue = x->children_[0];
      while (lvalue) {
        if (lvalue->op_ == exop_variable) {
          if (lvalue->variable_ == fragcolor) mask |= slfow_fragcolor;
          else if (lvalue->variable_ == fragdata) mask |= slfow_fragdata;
          break;
        }
        if ((lvalue->op_ == exop_array_subscript) ||
            (lvalue->op_ == exop_component_selection) ||
            (lvalue->op_ == exop_field_selection)) {
          lvalue = lvalue->children_[0];
          continue;
        }
        break;
      }
      break;
    }
    default:
      break;
  }

  /* The right hand side, and the operands of a non-assignment operation, may
   * nest further assignments, e.g. "a = (gl_FragData[0] = b);". */
  for (n = 0; n < x->num_children_; ++n) {
    if (x->children_[n]) {
      mask |= sl_expr_frag_output_write_mask(x->children_[n], fragcolor, fragdata);
    }
  }
  return mask;
}

/* Walks a statement list and its nested branches once, accumulating the
 * gl_FragColor/gl_FragData write mask. The traversal mirrors
 * sl_stmt_alloc_registers(). */
static unsigned sl_stmt_frag_output_write_mask(struct sl_stmt *stmt_list,
                                               const struct sl_variable *fragcolor,
                                               const struct sl_variable *fragdata) {
  unsigned mask = slfow_none;
  struct sl_stmt *s;

  if (!stmt_list) return slfow_none;

  s = stmt_list;
  for (;;) {
    if (s->expr_) {
      mask |= sl_expr_frag_output_write_mask(s->expr_, fragcolor, fragdata);
    }
    if (s->condition_) {
      mask |= sl_expr_frag_output_write_mask(s->condition_, fragcolor, fragdata);
    }
    if (s->post_) {
      mask |= sl_expr_frag_output_write_mask(s->post_, fragcolor, fragdata);
    }

    struct sl_stmt *child = sl_stmt_first_child(s);
    if (child) {
      s = child;
    }
    else {
      /* At a leaf; move to the next sibling, climbing back out of a branch as
       * needed, and stop once we would leave stmt_list. */
      struct sl_stmt *next = NULL;
      do {
        next = sl_stmt_next_sibling(s);
        if (!next) {
          if (s->parent_ == stmt_list->parent_) return mask;
          s = s->parent_;
        }
      } while (!next);
      s = next;
    }
  }
}

int sl_shader_compile(struct sl_shader *sh) {
  int r = SL_ERR_OK;

  /* A shader can be compiled more than once (glCompileShader on an already
   * compiled shader). The compilation unit, type base and executable carry the
   * builtin prologue and the previous compile's symbols, so they have to be
   * discarded first; otherwise the builtins collide with themselves and the
   * second compile fails with "duplicate identifier". The source, GL object
   * name, info log and program back-references live outside these structures
   * and are left alone. */
  sl_exec_cleanup(&sh->exec_);
  sl_exec_init(&sh->exec_);
  sl_compilation_unit_cleanup(&sh->cu_);
  sl_compilation_unit_init(&sh->cu_);
  sl_type_base_cleanup(&sh->tb_);
  sl_type_base_init(&sh->tb_);

  /* The write-analysis below fills these in for a fragment shader; a compile that
   * fails (or a non-fragment shader) must not leave a previous compile's answer
   * behind. */
  sh->writes_gl_FragColor_ = 0;
  sh->writes_gl_FragData_ = 0;

  struct glsl_es1_compiler cc;
  glsl_es1_compiler_init(&cc);

  /* Overwrite default dx in favor of info log dx */
  cc.dx_ = &sh->gl_info_log_.dx_;
  cc.pp_.dx_ = cc.dx_;

  /* Overwrite type-base to be the one from the shader */
  cc.tb_ = &sh->tb_;
  cc.shader_is_vertex_ = (sh->type_ == SLST_VERTEX_SHADER);
  cc.shader_is_fragment_ = (sh->type_ == SLST_FRAGMENT_SHADER);

  /* The predeclared default precisions of the stage (OpenGL ES 2.0 4.5.4).
   * A declaration without a precision qualifier takes the default in effect
   * where it appears; the fragment language has no default float precision
   * until a "precision ... float;" statement supplies one, which is why
   * default_float_precision_ stays 0 there. */
  cc.default_sampler_precision_ = SL_TYPE_QUALIFIER_LOW_PRECISION;
  if (cc.shader_is_vertex_) {
    cc.default_float_precision_ = SL_TYPE_QUALIFIER_HIGH_PRECISION;
    cc.default_int_precision_ = SL_TYPE_QUALIFIER_HIGH_PRECISION;
  }
  else if (cc.shader_is_fragment_) {
    cc.default_int_precision_ = SL_TYPE_QUALIFIER_MEDIUM_PRECISION;
  }

  /* Have glsl_es1_compiler use sl_shader's compilation-unit instead of creating its own */
  cc.cu_ = &sh->cu_;

  enum glsl_es1_compiler_result cr;
  if (sh->type_ == SLST_INVALID_SHADER) {
    dx_error(cc.dx_, "Shader type has not been specified\n");
    r = SL_ERR_INVALID_ARG;
    goto cleanup;
  }

  if (cc.shader_is_fragment_) {
    if (glsl_es1_compiler_define_macro(&cc, "GL_FRAGMENT_PRECISION_HIGH", "1")) {
      r = SL_ERR_INTERNAL;
      goto cleanup;
    }
  }

  /* Declare built-in constants for GLSL v1 shaders. These must match what the
   * GL side reports for the same limits (see gl_es2_caps.c); a shader that
   * compares gl_MaxTextureImageUnits against glGetIntegerv() has to agree. */
  cr = glsl_es1_compile_builtin_prologue(&cc,
    "const mediump int gl_MaxVertexAttribs = " AEX_GL_STRINGIFY_VALUE(GL_ES2_IMPL_MAX_NUM_VERTEX_ATTRIBS) ";\n"
    "const mediump int gl_MaxVertexUniformVectors = " AEX_GL_STRINGIFY_VALUE(GL_ES2_IMPL_MAX_VERTEX_UNIFORM_VECTORS) ";\n"
    "const mediump int gl_MaxVaryingVectors = " AEX_GL_STRINGIFY_VALUE(GL_ES2_IMPL_MAX_VARYING_VECTORS) ";\n"
    "const mediump int gl_MaxVertexTextureImageUnits = " AEX_GL_STRINGIFY_VALUE(GL_ES2_IMPL_MAX_VERTEX_TEXTURE_IMAGE_UNITS) ";\n"
    "const mediump int gl_MaxCombinedTextureImageUnits = " AEX_GL_STRINGIFY_VALUE(GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS) ";\n"
    "const mediump int gl_MaxTextureImageUnits = " AEX_GL_STRINGIFY_VALUE(GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS) ";\n"
    "const mediump int gl_MaxFragmentUniformVectors = " AEX_GL_STRINGIFY_VALUE(GL_ES2_IMPL_MAX_FRAGMENT_UNIFORM_VECTORS) ";\n"
    "const mediump int gl_MaxDrawBuffers = " AEX_GL_STRINGIFY_VALUE(GL_ES2_IMPL_MAX_DRAW_BUFFERS) ";\n");
  if (cr != GLSL_ES1_R_SUCCESS) {
    r = SL_ERR_INTERNAL;
    goto cleanup;
  }

  /* Built-in uniform state */
  cr = glsl_es1_compile_builtin_prologue(&cc,
    "/* Depth range in window coordinates */\n"
    "struct gl_DepthRangeParameters {\n"
    "  highp float near;  // n\n"
    "  highp float far;   // f\n"
    "  highp float diff;  // f - n\n"
    "};"
    "uniform gl_DepthRangeParameters gl_DepthRange;\n");
  if (cr != GLSL_ES1_R_SUCCESS) {
    r = SL_ERR_INTERNAL;
    goto cleanup;
  }

  if (sh->type_ == SLST_VERTEX_SHADER) {
    /* Declare builtins for the vertex shader */
    cr = glsl_es1_compile_builtin_prologue(&cc,
      "highp   vec4  gl_Position;\n"
      "mediump float gl_PointSize;\n");

    if (cr != GLSL_ES1_R_SUCCESS) {
      r = SL_ERR_INTERNAL;
      goto cleanup;
    }
  }
  else if (sh->type_ == SLST_FRAGMENT_SHADER) {
    /* Declare builtins for the GLSL v1 fragment shader */
    cr = glsl_es1_compile_builtin_prologue(&cc, 
      "mediump vec4 gl_FragCoord;\n"
      "        bool gl_FrontFacing;\n"
      "mediump vec4 gl_FragColor;\n"
      "mediump vec4 gl_FragData[gl_MaxDrawBuffers];\n"
      "mediump vec2 gl_PointCoord;\n");

    if (cr != GLSL_ES1_R_SUCCESS) {
      r = SL_ERR_INTERNAL;
      goto cleanup;
    }
  }
  else if (sh->type_ == SLST_DEBUG_SHADER) {
    cr = glsl_es1_compile_builtin_prologue(&cc, "void dump(float f); "); /* trailing space matters!! otherwise compiler won't see final semicolon */

    if (cr != GLSL_ES1_R_SUCCESS) {
      r = SL_ERR_INTERNAL;
      goto cleanup;
    }
    /* Last declaration emited is our output function */
    assert(cc.cu_->global_scope_.seq_);
    assert(cc.cu_->global_scope_.seq_->prev_->kind_ == SK_FUNCTION);
    struct sl_function *f = cc.cu_->global_scope_.seq_->prev_->v_.function_;
    f->is_dump_fn_ = 1;
    f->builtin_runtime_fn_ = sl_exec_debug_dump_builtin;
  }

  /* All variables introduced this far should not be subject to initialization from its literal. */
  struct sl_variable *v = cc.current_frame_->variables_;
  if (v) {
    do {
      v = v->chain_;

      /* This flag will preserve register contents and prevent sl_exec_run() from initializing 
       * the variable from its literal (see sl_exec_initialize_globals). */
      v->is_externally_initialized_ = 1;
    } while (v != cc.current_frame_->variables_);
  }

  /* Develop a hash for the shader source and store in shader->hash_ */
  union {
    uint8_t sha1_digest[160/8];
    uint64_t tokens[3];
  } sha1_token;

  struct sha1_inner_state sha1;
  aex_sha1_init(&sha1);
  aex_sha1_process(&sha1, sh->source_, sh->source_length_);
  aex_sha1_finish(&sha1, sha1_token.sha1_digest);
  sh->hash_ = sha1_token.tokens[0];

  const char *debug_file_extension = ".xunknown";
  const char *debug_file_prefix = "x";
  const char *filename = "";
  switch (sh->type_) {
    case SLST_FRAGMENT_SHADER:
      filename = "fragment-shader";
      debug_file_extension = ".frag";
      debug_file_prefix = "f";
      break;
    case SLST_VERTEX_SHADER:
      filename = "vertex-shader";
      debug_file_extension = ".vert";
      debug_file_prefix = "v";
      break;
    case SLST_DEBUG_SHADER:
      filename = "debug-shader";
      debug_file_extension = ".debug";
      debug_file_prefix = "d";
      break;
    default: break;
  };
  cr = glsl_es1_compiler_compile_mem(&cc, filename, sh->source_, sh->source_length_);
  const char *compilation_suffix = "";
  if (cr != GLSL_ES1_R_SUCCESS) {
    sh->gl_last_compile_status_ = 0;
    switch (cr) {
      case GLSL_ES1_R_HAVE_ERRORS:
        r = SL_ERR_HAD_ERRORS;
        compilation_suffix = "-e";
        break;
      case GLSL_ES1_R_FAILED:
      default:
        compilation_suffix = "-x";
        r = SL_ERR_INTERNAL;
        break;
    }
  }
  else {
    sh->gl_last_compile_status_ = 1;
  }

  if ((r == SL_ERR_OK) && (sh->type_ == SLST_FRAGMENT_SHADER)) {
    /* Work out whether the shader writes gl_FragColor or gl_FragData; both are
     * declared by the builtin prologue and so are ordinary variables here. */
    struct sl_variable *fragcolor = sl_compilation_unit_find_variable(&sh->cu_, "gl_FragColor");
    struct sl_variable *fragdata = sl_compilation_unit_find_variable(&sh->cu_, "gl_FragData");
    unsigned mask = slfow_none;
    /* Functions live in the global scope's symbol table, one symbol per name with
     * every overload hanging off it, so walk that rather than the (self-linked)
     * sl_function::chain_. Only functions that were given a body have statements
     * to inspect; builtins have none. */
    struct sym *s = sh->cu_.global_scope_.seq_;
    if (s) {
      do {
        if (s->kind_ == SK_FUNCTION) {
          struct sl_function *fn = s->v_.function_;
          if (fn) {
            do {
              fn = fn->overload_chain_;
              if (fn->body_) {
                mask |= sl_stmt_frag_output_write_mask(fn->body_, fragcolor, fragdata);
              }
            } while (fn != s->v_.function_);
          }
        }
        s = s->next_;
      } while (s != sh->cu_.global_scope_.seq_);
    }
    sh->writes_gl_FragColor_ = (mask & slfow_fragcolor) ? 1 : 0;
    sh->writes_gl_FragData_ = (mask & slfow_fragdata) ? 1 : 0;

    /* "If a shader statically assigns a value to gl_FragColor, it may not assign
     * a value to any element of gl_FragData. If a shader statically writes a value
     * to any element of gl_FragData, it may not assign a value to gl_FragColor.
     * That is, a shader may assign values to either gl_FragColor or gl_FragData,
     * but not both." (GLSL ES 1.00 rev.17 7.2). The same section defines a static
     * assignment as any statement that would write the variable, "whether or not
     * run-time flow of control will cause that statement to be executed", which is
     * why the analysis above walks dead branches and uncalled functions too; deqp's
     * fragdata.test wants the run-time-dead variants rejected as well. */
    if (sh->writes_gl_FragColor_ && sh->writes_gl_FragData_) {
      dx_error(cc.dx_, "Error: fragment shader writes to both gl_FragColor and gl_FragData\n");
      sh->gl_last_compile_status_ = 0;
      r = SL_ERR_HAD_ERRORS;
    }
  }

  if ((r == SL_ERR_OK) && (sh->type_ != SLST_DEBUG_SHADER)) {
    struct sl_function *main_fn;
    main_fn = sl_compilation_unit_find_function(&sh->cu_, "main");
    if (!main_fn) {
      dx_error(cc.dx_, "Error: shader does not have a main function\n");
      sh->gl_last_compile_status_ = 0;
      r = SL_ERR_HAD_ERRORS;
    }
    else if (main_fn->num_parameters_) {
      dx_error_loc(cc.dx_, &main_fn->location_,
                   "Error: shader main() function should not have parameters");
      sh->gl_last_compile_status_ = 0;
      r = SL_ERR_HAD_ERRORS;
    }
    else if (main_fn->return_type_->kind_ != sltk_void) {
      dx_error_loc(cc.dx_, &main_fn->location_,
                   "Error: shader main() function should have 'void' return type");
      sh->gl_last_compile_status_ = 0;
      r = SL_ERR_HAD_ERRORS;
    }
  }


  if (0) {
    char s[150];
    sprintf(s, "C:\\temp\\aex-debug-shader\\%s%016" PRIX64 "%s%s", debug_file_prefix, sha1_token.tokens[0], compilation_suffix, debug_file_extension);
    FILE *fp = fopen(s, "wb");
    if (fp) {
      fwrite(sh->source_, 1, sh->source_length_, fp);
      fclose(fp);
    }
  }

cleanup:
  /* Set to NULL so the compilation-unit of the shader is not cleaned up */
  cc.cu_ = NULL;
  glsl_es1_compiler_cleanup(&cc);

  return r;
}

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

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#include "source_gen.h"
#include "sl_types.h"
#include "sl_expr.h"
#include "sl_stmt.h"
#include "sl_frame.h"
#include "sl_shader.h"
#include "sl_compilation_unit.h"
#include "sl_expr_temp.h"
#include "sl_uniforms.h"
#include "sl_reg_alloc.h"
#include "aex_hlsl_emitter.h"

/* The HLSL emitter: AST -> HLSL source text.
 *
 * Design notes (see MATCHPLAN-AEXGL-ACCELERATION.md, D3D11 backend section):
 *
 *  - We print from the checked AST, not from IR. The AST still has the source
 *    shape (if/for/while, swizzles, constructors), which maps 1:1 to HLSL. The
 *    IR has register slots and jumps, which we would have to reverse-engineer.
 *
 *  - Precedence: we parenthesize conservatively. Any binary or ternary
 *    sub-expression is wrapped in parentheses. This is always correct for HLSL
 *    and avoids a precedence table that could silently miscompile. A pretty
 *    printer that is occasionally over-parenthesized is fine; one that drops a
 *    needed paren is not.
 *
 *  - Builtins: GLSL ES 1.00 names map to HLSL names via hlsl_builtin_name().
 *    Names that have no HLSL equivalent in our subset are emitted as-is and, if
 *    D3DCompile rejects them, the backend declines at draw time.
 *
 *  - Samplers: GLSL sampler2D/samplerCube become HLSL Texture2D/TextureCube plus
 *    a SamplerState. texture2D(s, uv) becomes tex.Sample(sampler, uv). We keep a
 *    side table mapping each sampler variable name to its texture/sampler pair.
 *
 *  - Types: GLSL vecN/matN map to HLSL floatN/floatNxN; int/bool stay; ivec/bvec
 *    become intN/boolN.
 *
 *  - main: emitted with a stage-appropriate signature. gl_Position becomes the
 *    SV_Position output; gl_FragColor becomes SV_Target. Vertex attributes become
 *    the input parameters; varyings become struct fields (flattened).
 */

/* -------------------------------------------------------------------------
 * Builtin name mapping: GLSL ES 1.00 -> HLSL.
 * Returns NULL if there is no mapping (caller emits the GLSL name verbatim,
 * which D3DCompile will reject if truly unsupported; the backend then declines).
 * ------------------------------------------------------------------------- */
static const char *hlsl_builtin_name(const char *glsl) {
  /* Trigonometric / exponential / common: names match HLSL 1:1. */
  static const char *same[] = {
    "radians", "degrees", "sin", "cos", "tan", "asin", "acos", "atan",
    "pow", "exp", "log", "exp2", "log2", "sqrt", "inversesqrt",
    "abs", "sign", "floor", "ceil", "fract",
    "min", "max", "clamp", "step", "smoothstep",
    "length", "distance", "dot", "cross", "normalize",
    "reflect", "refract", "faceforward",
    "matrixCompMult",
    NULL
  };
  /* Renamed builtins. */
  static const struct { const char *glsl; const char *hlsl; } renamed[] = {
    /* GLSL mod(x,y) == x - y*floor(x/y); HLSL fmod truncates, so mod MUST NOT
     * map to fmod. There is no exact single HLSL intrinsic; we emit the formula
     * at the call site (see emit_function_call), so mod is handled there, not
     * here. Listing it here as NULL marker is not needed. */
    { "mix", "lerp" },
    { "dFdx", "ddx" },
    { "dFdy", "ddy" },
    { "fwidth", "fwidth" },
    { "not", "!" }, /* handled specially: component-wise logical not */
    { NULL, NULL }
  };
  int i;

  for (i = 0; same[i]; i++) {
    if (!strcmp(glsl, same[i])) return same[i];
  }
  for (i = 0; renamed[i].glsl; i++) {
    if (!strcmp(glsl, renamed[i].glsl)) return renamed[i].hlsl;
  }
  /* Component-wise comparison builtins: HLSL has the same names. */
  if (!strcmp(glsl, "lessThan") || !strcmp(glsl, "lessThanEqual") ||
      !strcmp(glsl, "greaterThan") || !strcmp(glsl, "greaterThanEqual") ||
      !strcmp(glsl, "equal") || !strcmp(glsl, "notEqual") ||
      !strcmp(glsl, "any") || !strcmp(glsl, "all")) {
    return glsl;
  }
  return NULL;
}

/* -------------------------------------------------------------------------
 * Type printing: GLSL type -> HLSL type.
 * ------------------------------------------------------------------------- */

/* Print the HLSL spelling of a (possibly qualified) type. Qualifiers are ignored
 * here; they are handled by the caller (uniform/attribute/varying placement). */
static const char *hlsl_type_name(const struct sl_type *t) {
  /* Peel qualifier and array wrappers for the element type name; arrays are
   * printed by the declaration code, not here. */
  while (t && (t->kind_ == sltk_qualifier || t->kind_ == sltk_array)) {
    t = t->derived_type_;
  }
  if (!t) return "float";
  switch (t->kind_) {
    case sltk_void:         return "void";
    case sltk_float:        return "float";
    case sltk_int:          return "int";
    case sltk_bool:         return "bool";
    case sltk_vec2:         return "float2";
    case sltk_vec3:         return "float3";
    case sltk_vec4:         return "float4";
    case sltk_bvec2:        return "bool2";
    case sltk_bvec3:        return "bool3";
    case sltk_bvec4:        return "bool4";
    case sltk_ivec2:        return "int2";
    case sltk_ivec3:        return "int3";
    case sltk_ivec4:        return "int4";
    case sltk_mat2:         return "float2x2";
    case sltk_mat3:         return "float3x3";
    case sltk_mat4:         return "float4x4";
    case sltk_sampler2D:    return "Texture2D";
    case sltk_samplerCube:  return "TextureCube";
    case sltk_struct:       return t->tag_ ? t->tag_ : "struct_t";
    default:                return "float";
  }
}

static int type_is_sampler(const struct sl_type *t) {
  while (t && (t->kind_ == sltk_qualifier || t->kind_ == sltk_array)) {
    t = t->derived_type_;
  }
  return t && (t->kind_ == sltk_sampler2D || t->kind_ == sltk_samplerCube);
}

static int type_kind_is_matrix(sl_type_kind_t k) {
  return k == sltk_mat2 || k == sltk_mat3 || k == sltk_mat4;
}

static const struct sl_type *type_strip(const struct sl_type *t) {
  while (t && (t->kind_ == sltk_qualifier || t->kind_ == sltk_array)) {
    t = t->derived_type_;
  }
  return t;
}

static int type_kind_is_scalar(sl_type_kind_t k) {
  return k == sltk_float || k == sltk_int || k == sltk_bool;
}

static int type_vector_components(const struct sl_type *t) {
  while (t && (t->kind_ == sltk_qualifier || t->kind_ == sltk_array)) {
    t = t->derived_type_;
  }
  if (!t) return 0;
  switch (t->kind_) {
    case sltk_vec2: case sltk_bvec2: case sltk_ivec2: return 2;
    case sltk_vec3: case sltk_bvec3: case sltk_ivec3: return 3;
    case sltk_vec4: case sltk_bvec4: case sltk_ivec4: return 4;
    default: return 0;
  }
}

static int type_kind_is_vector(sl_type_kind_t k) {
  return (k >= sltk_vec2 && k <= sltk_vec4) ||
         (k >= sltk_bvec2 && k <= sltk_bvec4) ||
         (k >= sltk_ivec2 && k <= sltk_ivec4);
}

static int type_kind_vector_components(sl_type_kind_t k) {
  switch (k) {
    case sltk_vec2: case sltk_bvec2: case sltk_ivec2: return 2;
    case sltk_vec3: case sltk_bvec3: case sltk_ivec3: return 3;
    case sltk_vec4: case sltk_bvec4: case sltk_ivec4: return 4;
    default: return 0;
  }
}

/* Resolve the (unqualified, unarrayed) kind of an expression's type, or
 * sltk_invalid if unknown. */
static sl_type_kind_t expr_type_kind(struct sl_type_base *tb, const struct sl_expr *x) {
  struct sl_type *t = sl_expr_type(tb, (struct sl_expr *) x);
  while (t && (t->kind_ == sltk_qualifier || t->kind_ == sltk_array)) {
    t = t->derived_type_;
  }
  return t ? t->kind_ : sltk_invalid;
}

/* -------------------------------------------------------------------------
 * Expression emission.
 *
 * emit_expr() prints an expression into sg. All binary/ternary operands are
 * parenthesized (see design notes). We never emit a statement; only expressions.
 * ------------------------------------------------------------------------- */

static void emit_expr(struct source_gen *sg, struct sl_type_base *tb, const struct sl_expr *x);

static void emit_expr_list(struct source_gen *sg, struct sl_type_base *tb,
                           const struct sl_expr *const *children, size_t n) {
  size_t i;
  for (i = 0; i < n; i++) {
    if (i) sg_printf(sg, ", ");
    emit_expr(sg, tb, children[i]);
  }
}

/* Print a literal value. */
static void emit_literal(struct source_gen *sg, const struct sl_expr_temp *v) {
  switch (v->kind_) {
    case sletk_float: {
      float f = v->v_.f_;
      /* Use enough digits to round-trip, and always include a decimal point or
       * exponent so HLSL treats it as a float, not an int. */
      if (f == (float)(int)f && fabsf(f) < 1e7f) {
        sg_printf(sg, "%d.0", (int)f);
      } else {
        sg_printf(sg, "%.9g", (double)f);
      }
      break;
    }
    case sletk_int:
      sg_printf(sg, "%lld", (long long)v->v_.i_);
      break;
    case sletk_bool:
      sg_printf(sg, "%s", v->v_.b_ ? "true" : "false");
      break;
    default:
      /* Vector/matrix literals do not appear as exop_literal in GLSL source
       * (they come from constructors), but guard anyway. */
      sg_printf(sg, "0.0");
      break;
  }
}

/* Binary operator spelling for HLSL. */
static const char *binop_spelling(expr_op_t op) {
  switch (op) {
    case exop_multiply:    return "*";
    case exop_divide:      return "/";
    case exop_add:         return "+";
    case exop_subtract:    return "-";
    case exop_lt:          return "<";
    case exop_le:          return "<=";
    case exop_ge:          return ">=";
    case exop_gt:          return ">";
    case exop_eq:          return "==";
    case exop_ne:          return "!=";
    case exop_logical_and: return "&&";
    case exop_logical_or:  return "||";
    case exop_logical_xor: return "!="; /* GLSL ^^ on bools == != */
    case exop_assign:      return "=";
    case exop_mul_assign:  return "*=";
    case exop_div_assign:  return "/=";
    case exop_add_assign:  return "+=";
    case exop_sub_assign:  return "-=";
    case exop_sequence:    return ",";
    default:               return "?";
  }
}

/* GLSL mod(x, y) = x - y * floor(x / y). HLSL fmod is truncated division, NOT
 * the same. Emit the exact formula. Handles scalar and vector (via HLSL's
 * component-wise operator semantics). */
static void emit_mod(struct source_gen *sg, struct sl_type_base *tb, const struct sl_expr *x) {
  struct sl_expr *a = x->children_[0];
  struct sl_expr *b = x->children_[1];
  /* (a) - (b) * floor((a) / (b)) */
  sg_printf(sg, "(");
  emit_expr(sg, tb, a);
  sg_printf(sg, " - ");
  emit_expr(sg, tb, b);
  sg_printf(sg, " * floor(");
  emit_expr(sg, tb, a);
  sg_printf(sg, " / ");
  emit_expr(sg, tb, b);
  sg_printf(sg, "))");
}

/* texture2D(sampler, uv) -> sampler.Sample(sampler_state, uv)
 * textureCube(sampler, dir) -> sampler.Sample(sampler_state, dir)
 * The sampler variable is emitted by name; the SamplerState uses the same name
 * with a "_sampler" suffix (declared alongside the texture). We detect the
 * builtin by name. */
static int emit_texture_call(struct source_gen *sg, struct sl_type_base *tb,
                             const struct sl_expr *x, const char *fn) {
  struct sl_expr *samp;
  if (x->num_children_ < 2) return -1;
  samp = x->children_[0];
  /* First argument is the sampler (a variable). Emit its name, then .Sample. */
  if (samp->op_ != exop_variable || !samp->variable_ || !samp->variable_->name_) {
    return -1;
  }
  sg_printf(sg, "%s.Sample(%s_sampler", samp->variable_->name_, samp->variable_->name_);
  /* Remaining args (uv / dir, and optional bias). texture2DProj needs a divide
   * by w first; those are handled in the caller by name. */
  {
    size_t i;
    for (i = 1; i < x->num_children_; i++) {
      sg_printf(sg, ", ");
      emit_expr(sg, tb, x->children_[i]);
    }
  }
  sg_printf(sg, ")");
  return 0;
}

static void emit_function_call(struct source_gen *sg, struct sl_type_base *tb, const struct sl_expr *x) {
  struct sl_function *f = x->function_;
  const char *name = f && f->name_ ? f->name_ : "unknown";

  /* texture2D / textureCube family. */
  if (!strcmp(name, "texture2D") || !strcmp(name, "textureCube") ||
      !strcmp(name, "texture2DLod") || !strcmp(name, "textureCubeLod")) {
    if (emit_texture_call(sg, tb, x, name) == 0) return;
    /* fall through to plain call if shape unexpected */
  }

  /* GLSL mod() is not HLSL fmod. */
  if (!strcmp(name, "mod") && x->num_children_ == 2) {
    emit_mod(sg, tb, x);
    return;
  }

  /* Component-wise logical not: GLSL not(bvecN) -> HLSL ! works component-wise
   * on bool vectors, so plain '!' is fine. */
  {
    const char *mapped = hlsl_builtin_name(name);
    sg_printf(sg, "%s(", mapped ? mapped : name);
  }
  emit_expr_list(sg, tb, (const struct sl_expr *const *)x->children_, x->num_children_);
  sg_printf(sg, ")");
}

static void emit_expr(struct source_gen *sg, struct sl_type_base *tb, const struct sl_expr *x) {
  if (!x) {
    sg_printf(sg, "0");
    return;
  }
  switch (x->op_) {
    case exop_variable:
      sg_printf(sg, "%s", (x->variable_ && x->variable_->name_) ? x->variable_->name_ : "_var");
      break;
    case exop_literal:
      emit_literal(sg, &x->literal_value_);
      break;
    case exop_array_subscript: {
      /* GLSL m[i] on a matrix is column i; HLSL M[i] is row i. With the
       * column_major cbuffer convention, GLSL column i == (M[0][i], M[1][i], ...).
       * Handle the common constant-index case explicitly; a dynamic matrix index
       * is left as-is (HLSL would give a row) — such shaders are rare and would
       * be caught by tests. */
      sl_type_kind_t bk = expr_type_kind(tb, x->children_[0]);
      if (type_kind_is_matrix(bk) &&
          x->children_[1] && x->children_[1]->op_ == exop_literal &&
          x->children_[1]->literal_value_.kind_ == sletk_int) {
        int n = (bk == sltk_mat2) ? 2 : (bk == sltk_mat3) ? 3 : 4;
        int idx = (int) x->children_[1]->literal_value_.v_.i_;
        int r;
        sg_printf(sg, "float%d(", n);
        for (r = 0; r < n; r++) {
          if (r) sg_printf(sg, ", ");
          emit_expr(sg, tb, x->children_[0]);
          sg_printf(sg, "[%d][%d]", r, idx);
        }
        sg_printf(sg, ")");
        break;
      }
      /* children_[0] [ children_[1] ] */
      emit_expr(sg, tb, x->children_[0]);
      sg_printf(sg, "[");
      emit_expr(sg, tb, x->children_[1]);
      sg_printf(sg, "]");
      break;
    }
    case exop_component_selection: {
      int i;
      emit_expr(sg, tb, x->children_[0]);
      sg_printf(sg, ".");
      for (i = 0; i < x->num_components_; i++) {
        sg_printf(sg, "%c", x->component_selection_[i]);
      }
      break;
    }
    case exop_field_selection:
      emit_expr(sg, tb, x->children_[0]);
      sg_printf(sg, ".%s", x->field_selection_ && x->field_selection_->ident_
                              ? x->field_selection_->ident_ : "_f");
      break;
    case exop_post_inc:
      sg_printf(sg, "(");
      emit_expr(sg, tb, x->children_[0]);
      sg_printf(sg, "++)");
      break;
    case exop_post_dec:
      sg_printf(sg, "(");
      emit_expr(sg, tb, x->children_[0]);
      sg_printf(sg, "--)");
      break;
    case exop_pre_inc:
      sg_printf(sg, "(++");
      emit_expr(sg, tb, x->children_[0]);
      sg_printf(sg, ")");
      break;
    case exop_pre_dec:
      sg_printf(sg, "(--");
      emit_expr(sg, tb, x->children_[0]);
      sg_printf(sg, ")");
      break;
    case exop_negate:
      sg_printf(sg, "(-");
      emit_expr(sg, tb, x->children_[0]);
      sg_printf(sg, ")");
      break;
    case exop_logical_not:
      sg_printf(sg, "(!");
      emit_expr(sg, tb, x->children_[0]);
      sg_printf(sg, ")");
      break;
    case exop_function_call:
      emit_function_call(sg, tb, x);
      break;
    case exop_constructor: {
      /* Type(args...) - HLSL constructors have the same spelling, except that
       * GLSL broadcasts a single scalar to every component while HLSL requires
       * one initializer per component. A scalar swizzle preserves the single
       * evaluation and gives HLSL the vector shape it expects. */
      int components = type_vector_components(x->constructor_type_);
      int matrix_from_vectors = 0;
      if (type_kind_is_matrix(type_strip(x->constructor_type_)->kind_) &&
          x->num_children_ >= 2) {
        int dim = (type_strip(x->constructor_type_)->kind_ == sltk_mat2) ? 2 :
                  (type_strip(x->constructor_type_)->kind_ == sltk_mat3) ? 3 : 4;
        size_t i;
        matrix_from_vectors = 1;
        for (i = 0; i < x->num_children_; i++) {
          if (type_kind_vector_components(expr_type_kind(tb, x->children_[i])) != dim) {
            matrix_from_vectors = 0;
            break;
          }
        }
      }
      if (matrix_from_vectors) {
        /* GLSL matN(v0, v1, ...) initializes columns; HLSL initializes rows.
         * Transpose the constructor result so the logical matrix matches. */
        sg_printf(sg, "transpose(%s(", hlsl_type_name(x->constructor_type_));
        emit_expr_list(sg, tb, (const struct sl_expr *const *)x->children_, x->num_children_);
        sg_printf(sg, "))");
      } else if (components > 1 && x->num_children_ == 1 &&
          type_kind_is_scalar(expr_type_kind(tb, x->children_[0]))) {
        static const char *swizzles[] = { "", ".x", ".xx", ".xxx", ".xxxx" };
        sg_printf(sg, "((");
        emit_expr(sg, tb, x->children_[0]);
        sg_printf(sg, ")%s)", swizzles[components]);
      } else {
        sg_printf(sg, "%s(", hlsl_type_name(x->constructor_type_));
        emit_expr_list(sg, tb, (const struct sl_expr *const *)x->children_, x->num_children_);
        sg_printf(sg, ")");
      }
      break;
    }
    case exop_conditional:
      /* cond ? a : b */
      sg_printf(sg, "(");
      emit_expr(sg, tb, x->children_[0]);
      sg_printf(sg, " ? ");
      emit_expr(sg, tb, x->children_[1]);
      sg_printf(sg, " : ");
      emit_expr(sg, tb, x->children_[2]);
      sg_printf(sg, ")");
      break;
    case exop_multiply: {
      /* GLSL matrix/vector products must use HLSL mul(), not `*` (which is
       * component-wise for scalars but matrix-multiply for matrices). With the
       * column_major cbuffer convention, GLSL m*v == HLSL mul(M,v), GLSL v*m ==
       * HLSL mul(v,M), GLSL m*n == HLSL mul(M,N) — order is preserved. Only when
       * a matrix meets a matrix or vector; matrix*scalar and scalar*matrix stay
       * component-wise `*`. */
      sl_type_kind_t lk = expr_type_kind(tb, x->children_[0]);
      sl_type_kind_t rk = expr_type_kind(tb, x->children_[1]);
      int lmat = type_kind_is_matrix(lk);
      int rmat = type_kind_is_matrix(rk);
      if ((lmat && (rmat || type_kind_is_vector(rk))) ||
          (rmat && type_kind_is_vector(lk))) {
        sg_printf(sg, "mul(");
        emit_expr(sg, tb, x->children_[0]);
        sg_printf(sg, ", ");
        emit_expr(sg, tb, x->children_[1]);
        sg_printf(sg, ")");
        break;
      }
      sg_printf(sg, "(");
      emit_expr(sg, tb, x->children_[0]);
      sg_printf(sg, " %s ", binop_spelling(x->op_));
      emit_expr(sg, tb, x->children_[1]);
      sg_printf(sg, ")");
      break;
    }
    case exop_divide: case exop_add: case exop_subtract:
    case exop_lt: case exop_le: case exop_ge: case exop_gt: case exop_eq: case exop_ne:
    case exop_logical_and: case exop_logical_or: case exop_logical_xor:
    case exop_assign: case exop_mul_assign: case exop_div_assign:
    case exop_add_assign: case exop_sub_assign:
    case exop_sequence:
      /* Binary: parenthesize the whole thing (always safe). */
      sg_printf(sg, "(");
      emit_expr(sg, tb, x->children_[0]);
      sg_printf(sg, " %s ", binop_spelling(x->op_));
      emit_expr(sg, tb, x->children_[1]);
      sg_printf(sg, ")");
      break;
    default:
      sg_printf(sg, "/* unsupported expr op %d */0", (int)x->op_);
      break;
  }
}

/* -------------------------------------------------------------------------
 * Statement emission.
 * ------------------------------------------------------------------------- */

static void emit_stmt(struct source_gen *sg, struct sl_type_base *tb, const struct sl_stmt *s);

static void emit_block(struct source_gen *sg, struct sl_type_base *tb, const struct sl_stmt *body) {
  const struct sl_stmt *s;
  sg_printf(sg, "{\n");
  if (body) {
    /* Statement lists are cyclic (sl_stmt::next_ wraps back to the head), so we
     * iterate do-while until we return to the head. Indentation is handled by
     * source_gen's brace tracking, so we never touch sg->indent_ here. */
    s = body;
    do {
      emit_stmt(sg, tb, s);
      s = s->next_;
    } while (s && s != body);
  }
  sg_printf(sg, "}\n");
}

static void emit_stmt(struct source_gen *sg, struct sl_type_base *tb, const struct sl_stmt *s) {
  if (!s) return;
  switch (s->kind_) {
    case slsk_expression:
      if (s->expr_) {
        emit_expr(sg, tb, s->expr_);
        sg_printf(sg, ";\n");
      } else {
        sg_printf(sg, ";\n");
      }
      break;
    case slsk_compound:
      emit_block(sg, tb, s->true_branch_);
      break;
    case slsk_if:
      sg_printf(sg, "if (");
      emit_expr(sg, tb, s->condition_);
      sg_printf(sg, ") ");
      if (s->true_branch_ && s->true_branch_->kind_ == slsk_compound &&
          !s->true_branch_->next_) {
        emit_block(sg, tb, s->true_branch_->true_branch_);
      } else {
        sg_printf(sg, "{\n");
        emit_stmt(sg, tb, s->true_branch_);
        sg_printf(sg, "}\n");
      }
      if (s->false_branch_) {
        sg_printf(sg, "else ");
        if (s->false_branch_->kind_ == slsk_compound && !s->false_branch_->next_) {
          emit_block(sg, tb, s->false_branch_->true_branch_);
        } else {
          sg_printf(sg, "{\n");
          emit_stmt(sg, tb, s->false_branch_);
          sg_printf(sg, "}\n");
        }
      }
      break;
    case slsk_while:
      sg_printf(sg, "while (");
      emit_expr(sg, tb, s->condition_);
      sg_printf(sg, ") ");
      emit_block(sg, tb, s->true_branch_);
      break;
    case slsk_do:
      sg_printf(sg, "do ");
      emit_block(sg, tb, s->true_branch_);
      sg_printf(sg, "while (");
      emit_expr(sg, tb, s->condition_);
      sg_printf(sg, ");\n");
      break;
    case slsk_for: {
      sg_printf(sg, "for (");
      /* Init: prep_ (e.g. "int x = 1;") emitted without trailing semicolon. */
      if (s->prep_) {
        const struct sl_stmt *p = s->prep_;
        /* Emit the init statement inline; slsk_expression prints "expr;\n".
         * We strip the trailing newline/semicolon handling by emitting the expr
         * directly when possible. */
        if (p->kind_ == slsk_expression && p->expr_) {
          emit_expr(sg, tb, p->expr_);
        } else {
          /* Declaration-init inside for is not representable without decl
           * statements; emit the expression if any. */
          if (p->expr_) emit_expr(sg, tb, p->expr_);
        }
      }
      sg_printf(sg, "; ");
      if (s->condition_) emit_expr(sg, tb, s->condition_);
      sg_printf(sg, "; ");
      if (s->post_) emit_expr(sg, tb, s->post_);
      sg_printf(sg, ") ");
      emit_block(sg, tb, s->true_branch_);
      break;
    }
    case slsk_continue:
      sg_printf(sg, "continue;\n");
      break;
    case slsk_break:
      sg_printf(sg, "break;\n");
      break;
    case slsk_return:
      if (s->expr_) {
        sg_printf(sg, "return ");
        emit_expr(sg, tb, s->expr_);
        sg_printf(sg, ";\n");
      } else {
        sg_printf(sg, "return;\n");
      }
      break;
    case slsk_discard:
      sg_printf(sg, "discard;\n");
      break;
    default:
      sg_printf(sg, "/* unsupported stmt %d */;\n", (int)s->kind_);
      break;
  }
}

/* -------------------------------------------------------------------------
 * Top-level emission: uniforms, inputs, varyings, functions, main.
 * ------------------------------------------------------------------------- */

static void emit_struct_fields(struct source_gen *sg, const struct sl_type *st) {
  const struct sl_type_field *f;
  if (!st || st->kind_ != sltk_struct) return;
  f = st->fields_;
  if (f) {
    do {
      sg_printf(sg, "%s %s;\n", hlsl_type_name(f->type_), f->ident_ ? f->ident_ : "_f");
      f = f->chain_;
    } while (f != st->fields_);
  }
}

/* The compiler injects a prologue of built-in globals (gl_MaxVertexAttribs,
 * gl_DepthRange, ...). Those are compile-time constants/state for the GLSL
 * front-end, not part of the shader's HLSL interface, so we skip them. Only the
 * handful of real built-in interface variables are kept. */
static int is_builtin_interface_global(const char *name) {
  static const char *keep[] = {
    "gl_Position", "gl_FragColor", "gl_FragData", "gl_FragCoord",
    "gl_FrontFacing", "gl_PointCoord", "gl_PointSize",
    NULL
  };
  int i;
  if (!name || strncmp(name, "gl_", 3)) return 0; /* not a built-in name */
  for (i = 0; keep[i]; i++) {
    if (!strcmp(name, keep[i])) return 1;
  }
  return 0;
}

/* True if this global should be skipped as compiler prologue noise. */
static int skip_prologue_global(struct sl_variable *v) {
  if (!v->name_) return 1;
  if (!strncmp(v->name_, "gl_", 3)) {
    return !is_builtin_interface_global(v->name_);
  }
  return 0;
}

static void emit_global_var(struct source_gen *sg, struct sl_type_base *tb, struct sl_variable *v,
                            aex_hlsl_stage_t stage) {
  int qualifiers = 0;
  struct sl_type *t = v->type_;
  while (t && t->kind_ == sltk_qualifier) {
    qualifiers |= t->qualifiers_;
    t = t->derived_type_;
  }

  /* Struct type: emit the struct definition once before use. We rely on the
   * caller having emitted struct definitions; here we just declare the var. */

  if (type_is_sampler(v->type_)) {
    /* Sampler: Texture2D/Cube plus a SamplerState. Must be checked before the
     * uniform case, because samplers carry the uniform qualifier but need the
     * Texture/SamplerState pair, not a cbuffer entry. */
    const char *tex = (hlsl_type_name(v->type_) [0] == 'T' &&
                       !strncmp(hlsl_type_name(v->type_), "TextureCube", 11))
                        ? "TextureCube" : "Texture2D";
    sg_printf(sg, "%s %s : register(t0);\n", tex, v->name_);
    sg_printf(sg, "SamplerState %s_sampler : register(s0);\n", v->name_);
    return;
  }
  if (qualifiers & SL_TYPE_QUALIFIER_UNIFORM) {
    /* Uniforms go into a cbuffer (declared by the caller around this block). */
    sg_printf(sg, "%s %s;\n", hlsl_type_name(v->type_), v->name_);
    return;
  }
  if (qualifiers & SL_TYPE_QUALIFIER_ATTRIBUTE) {
    /* Vertex attributes are main() parameters with an ATTRn semantic (see
     * emit_main); the parameter shadows this name inside main, so no global
     * declaration is emitted. */
    return;
  }
  if (qualifiers & SL_TYPE_QUALIFIER_VARYING) {
    /* Varying: in the vertex shader it is an output, in the fragment shader an
     * input. Declared as a global with a semantic for linkage. */
    if (stage == aex_hlsl_stage_vertex) {
      sg_printf(sg, "static %s %s;\n", hlsl_type_name(v->type_), v->name_);
    } else {
      sg_printf(sg, "static %s %s;\n", hlsl_type_name(v->type_), v->name_);
    }
    return;
  }
  /* Plain global (const or mutable). Emit with initializer if constant-foldable;
   * otherwise static zero-init (the interpreter also zero-inits). */
  if (t && t->kind_ == sltk_struct) {
    sg_printf(sg, "static %s %s;\n", hlsl_type_name(v->type_), v->name_);
    return;
  }
  sg_printf(sg, "static %s %s;\n", hlsl_type_name(v->type_), v->name_);
}

/* The AST hoists every local into one function frame, so two locals with the same
 * source name from different GLSL scopes would be declared twice in HLSL. Rename
 * the later ones for the duration of emission; every reference goes through the
 * sl_variable pointer, so assignments follow the new name. Locals that shadow a
 * parameter or global are renamed too, which keeps the global's references valid
 * at function scope. */
struct local_rename {
  struct sl_variable *v_;
  char *old_name_;
  char *new_name_;
  struct local_rename *next_;
};

struct used_name {
  const char *name_;
  struct used_name *next_;
};

static int name_is_used(struct used_name *u, const char *name) {
  for (; u; u = u->next_) if (!strcmp(u->name_, name)) return 1;
  return 0;
}

static int remember_name(struct used_name **u, const char *name) {
  struct used_name *n = (struct used_name *) malloc(sizeof(*n));
  if (!n) return -1;
  n->name_ = name;
  n->next_ = *u;
  *u = n;
  return 0;
}

static char *make_unique_name(const char *name, struct used_name *used) {
  size_t n = strlen(name), suffix;
  for (suffix = 2;; suffix++) {
    char suffix_buf[32];
    size_t slen;
    char *candidate;

    snprintf(suffix_buf, sizeof(suffix_buf), "_%lu", (unsigned long) suffix);
    slen = strlen(suffix_buf);
    candidate = (char *) malloc(n + slen + 1);
    if (!candidate) return NULL;
    memcpy(candidate, name, n);
    memcpy(candidate + n, suffix_buf, slen + 1);
    if (!name_is_used(used, candidate)) return candidate;
    free(candidate);
  }
}

static struct local_rename *rename_locals(struct sl_function *f,
                                          struct sl_compilation_unit *cu) {
  struct used_name *used = NULL;
  struct local_rename *head = NULL;
  struct sl_variable *v, *first;
  size_t i;

  if (cu && cu->global_frame_.variables_) {
    first = cu->global_frame_.variables_;
    v = first;
    do {
      v = v->chain_;
      if (v->name_) remember_name(&used, v->name_);
    } while (v != first);
  }
  for (i = 0; i < f->num_parameters_; i++) {
    if (f->parameters_[i].name_) remember_name(&used, f->parameters_[i].name_);
  }
  if (f->frame_.variables_) {
    first = f->frame_.variables_;
    v = first;
    do {
      struct local_rename *r;
      char *unique;

      v = v->chain_;
      if (v->is_parameter_ || !v->name_) continue;
      if (!name_is_used(used, v->name_)) {
        remember_name(&used, v->name_);
        continue;
      }
      unique = make_unique_name(v->name_, used);
      if (!unique) continue;
      r = (struct local_rename *) malloc(sizeof(*r));
      if (!r) { free(unique); continue; }
      r->v_ = v;
      r->old_name_ = v->name_;
      r->new_name_ = unique;
      r->next_ = head;
      head = r;
      v->name_ = unique;
      remember_name(&used, unique);
    } while (v != first);
  }
  while (used) {
    struct used_name *next = used->next_;
    free(used);
    used = next;
  }
  return head;
}

static void restore_locals(struct local_rename *r) {
  while (r) {
    struct local_rename *next = r->next_;
    r->v_->name_ = r->old_name_;
    free(r->new_name_);
    free(r);
    r = next;
  }
}

/* Emit a function (non-main) from its AST body. */
/* Emit the declarations of a function's local variables (everything in its frame
 * that is not a parameter). The GLSL AST lowers "vec4 c = expr;" to an assignment
 * "(c = expr);" with "c" declared implicitly in a scope; the frame holds every
 * such variable. Declaring them at the top of the body makes the emitted
 * assignments valid HLSL. Parameters are already in the signature. */
static void emit_local_decls(struct source_gen *sg, struct sl_function *f) {
  struct sl_variable *v = f->frame_.variables_;
  if (v) {
    do {
      v = v->chain_;
      if (!v->is_parameter_ && v->name_) {
        sg_printf(sg, "%s %s;\n", hlsl_type_name(v->type_), v->name_);
      }
    } while (v != f->frame_.variables_);
  }
}

/* Emit a function body block: open brace, local declarations, statements, close. */
static void emit_function_body(struct source_gen *sg, struct sl_type_base *tb, struct sl_function *f) {
  sg_printf(sg, "{\n");
  emit_local_decls(sg, f);
  if (f->body_ && f->body_->kind_ == slsk_compound && f->body_->true_branch_) {
    const struct sl_stmt *s = f->body_->true_branch_;
    do {
      emit_stmt(sg, tb, s);
      s = s->next_;
    } while (s && s != f->body_->true_branch_);
  }
  sg_printf(sg, "}\n");
}

static void emit_function(struct source_gen *sg, struct sl_type_base *tb,
                          struct sl_compilation_unit *cu, struct sl_function *f) {
  struct local_rename *renames;
  size_t i;

  sg_printf(sg, "%s %s(", hlsl_type_name(f->return_type_), f->name_ ? f->name_ : "fn");
  for (i = 0; i < f->num_parameters_; i++) {
    struct sl_parameter *p = &f->parameters_[i];
    if (i) sg_printf(sg, ", ");
    sg_printf(sg, "%s %s", hlsl_type_name(p->type_), p->name_ ? p->name_ : "_p");
  }
  sg_printf(sg, ") ");
  renames = rename_locals(f, cu);
  emit_function_body(sg, tb, f);
  restore_locals(renames);
}

static int is_varying(struct sl_variable *v) {
  struct sl_type *t = v->type_;
  int q = 0;
  while (t && t->kind_ == sltk_qualifier) { q |= t->qualifiers_; t = t->derived_type_; }
  return (q & SL_TYPE_QUALIFIER_VARYING) != 0;
}

/* Emit the shared varying struct. Both stages must agree on the layout, so it is
 * derived only from the varying globals in declaration order, with TEXCOORD<n>
 * semantics. The vertex output struct adds gl_Position as SV_Position. */
static void emit_varying_struct(struct source_gen *sg, struct sl_compilation_unit *cu,
                                aex_hlsl_stage_t stage) {
  struct sl_variable *v = cu->global_frame_.variables_;
  int n = 0;
  if (stage == aex_hlsl_stage_vertex) {
    sg_printf(sg, "struct AexVSOut {\n");
    sg_printf(sg, "  float4 pos : SV_Position;\n");
  } else {
    sg_printf(sg, "struct AexFSIn {\n");
    sg_printf(sg, "  float4 pos : SV_Position;\n");
  }
  if (v) {
    do {
      if (!skip_prologue_global(v) && is_varying(v) && v->name_) {
        sg_printf(sg, "  %s %s : TEXCOORD%d;\n", hlsl_type_name(v->type_), v->name_, n);
        n++;
      }
      v = v->chain_;
    } while (v != cu->global_frame_.variables_);
  }
  sg_printf(sg, "};\n");
}

/* Emit main() with stage-appropriate signature.
 *
 * Vertex: attributes become parameters with TEXCOORD<n> semantics (n is the
 * declaration order among attributes, matching the input layout the backend
 * builds). The parameter name equals the attribute name, so it shadows the
 * (unemitted) attribute global and the body's references just work. Varyings are
 * written to globals by the body and copied into the returned AexVSOut struct,
 * whose first member is gl_Position as SV_Position.
 *
 * Fragment: takes AexFSIn (same layout), copies its varyings into the varying
 * globals at entry, and returns gl_FragColor through SV_Target.
 */
static void emit_main(struct source_gen *sg, struct sl_type_base *tb,
                      struct sl_compilation_unit *cu, struct sl_function *main_fn,
                      aex_hlsl_stage_t stage) {
  struct sl_variable *v;
  struct local_rename *renames;
  int nattr = 0;
  int first = 1;

  if (stage == aex_hlsl_stage_vertex) {
    /* Attribute parameters, in declaration order, semantic TEXCOORD<n>. */
    v = cu->global_frame_.variables_;
    sg_printf(sg, "AexVSOut main(");
    if (v) {
      do {
        struct sl_type *t = v->type_;
        int q = 0;
        while (t && t->kind_ == sltk_qualifier) { q |= t->qualifiers_; t = t->derived_type_; }
        if (!skip_prologue_global(v) && (q & SL_TYPE_QUALIFIER_ATTRIBUTE) && v->name_) {
          if (!first) sg_printf(sg, ", ");
          first = 0;
          sg_printf(sg, "%s %s : TEXCOORD%d", hlsl_type_name(v->type_), v->name_, nattr);
          nattr++;
        }
        v = v->chain_;
      } while (v != cu->global_frame_.variables_);
    }
    sg_printf(sg, ") ");
  } else {
    sg_printf(sg, "float4 main(AexFSIn aex_in) : SV_Target ");
  }

  if (!(main_fn->body_ && main_fn->body_->kind_ == slsk_compound)) {
    if (stage == aex_hlsl_stage_vertex) {
      sg_printf(sg, "{ AexVSOut o; o.pos = 0; return o; }\n");
    } else {
      sg_printf(sg, "{ return 0; }\n");
    }
    return;
  }

  sg_printf(sg, "{\n");
  renames = rename_locals(main_fn, cu);
  emit_local_decls(sg, main_fn);

  /* Fragment: bring the incoming varyings into the varying globals. */
  if (stage == aex_hlsl_stage_fragment) {
    v = cu->global_frame_.variables_;
    if (v) {
      do {
        if (!skip_prologue_global(v) && is_varying(v) && v->name_) {
          sg_printf(sg, "%s = aex_in.%s;\n", v->name_, v->name_);
        }
        v = v->chain_;
      } while (v != cu->global_frame_.variables_);
    }
  }

  if (main_fn->body_->true_branch_) {
    const struct sl_stmt *s = main_fn->body_->true_branch_;
    do {
      emit_stmt(sg, tb, s);
      s = s->next_;
    } while (s && s != main_fn->body_->true_branch_);
  }

  if (stage == aex_hlsl_stage_vertex) {
    /* Pack gl_Position and the varying globals into the output struct. */
    /* GL clip-space Z is [-w, w]; D3D is [0, w]. Remap so NDC z in [-1,1] maps to
     * [0,1] (the standard GL->D3D depth conversion). This is monotonic, so depth
     * ordering — and therefore depth testing — is preserved, and geometry with
     * negative z (which D3D would otherwise clip) renders like it does in GL. */
    sg_printf(sg, "gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n");
    sg_printf(sg, "AexVSOut aex_out;\n");
    sg_printf(sg, "aex_out.pos = gl_Position;\n");
    v = cu->global_frame_.variables_;
    if (v) {
      do {
        if (!skip_prologue_global(v) && is_varying(v) && v->name_) {
          sg_printf(sg, "aex_out.%s = %s;\n", v->name_, v->name_);
        }
        v = v->chain_;
      } while (v != cu->global_frame_.variables_);
    }
    sg_printf(sg, "return aex_out;\n");
  } else {
    sg_printf(sg, "return gl_FragColor;\n");
  }
  restore_locals(renames);
  sg_printf(sg, "}\n");
}

/* -------------------------------------------------------------------------
 * Program-level cbuffer.
 *
 * The cbuffer is a program property, not a per-shader one: a uniform may be
 * declared in the vertex shader and read only by the fragment shader (or shared),
 * and glUniform* writes them by location. So the cbuffer members must appear in
 * uniform-table *location* order, identical in both stages, and the CPU constant
 * buffer is packed in that same order. We derive the type of each location from
 * sl_uniform_get_location_info()'s sl_reg_alloc_kind_t.
 * ------------------------------------------------------------------------- */

/* HLSL type name for a uniform location kind, or NULL for kinds we cannot yet
 * place in a cbuffer (matrices need row padding; structs/arrays-of-structs need
 * a member layout). A NULL return makes the caller decline the draw. */
static const char *hlsl_uniform_kind_name(sl_reg_alloc_kind_t kind) {
  switch (kind) {
    case slrak_float: return "float";
    case slrak_int: return "int";
    case slrak_bool: return "bool";
    case slrak_vec2: return "float2";
    case slrak_vec3: return "float3";
    case slrak_vec4: return "float4";
    case slrak_ivec2: return "int2";
    case slrak_ivec3: return "int3";
    case slrak_ivec4: return "int4";
    case slrak_bvec2: return "bool2";
    case slrak_bvec3: return "bool3";
    case slrak_bvec4: return "bool4";
    /* Matrices: packed column-major in the cbuffer (see pack_cbuffer), matching
     * GLSL's column-major storage. Declared column_major so HLSL's logical
     * M[i][j] = GLSL m[j][i]; then GLSL m[i] == HLSL M[i] (row i = GLSL column i)
     * and GLSL m*v == HLSL mul(M,v). See the multiply handling in emit_expr. */
    case slrak_mat2: return "column_major float2x2";
    case slrak_mat3: return "column_major float3x3";
    case slrak_mat4: return "column_major float4x4";
    default: return NULL;
  }
}

/* Number of 32-bit words the GLSL slab holds for a location kind. A matrix is
 * stored column-major (mat3 = 3 columns of 3 floats = 9 words). */
static size_t uniform_kind_words(sl_reg_alloc_kind_t kind) {
  switch (kind) {
    case slrak_float: case slrak_int: case slrak_bool: return 1;
    case slrak_vec2: case slrak_ivec2: case slrak_bvec2: return 2;
    case slrak_vec3: case slrak_ivec3: case slrak_bvec3: return 3;
    case slrak_vec4: case slrak_ivec4: case slrak_bvec4: return 4;
    case slrak_mat2: return 4;
    case slrak_mat3: return 9;
    case slrak_mat4: return 16;
    default: return 0;
  }
}

/* Number of columns (rows of 16 bytes) a location kind occupies in the cbuffer.
 * Scalars and vectors take one 16-byte slot; a matrix takes one slot per column,
 * each column padded to 16 bytes (HLSL constant-buffer matrices are
 * column-major by default, which matches GLSL's column-major storage). */
static size_t uniform_kind_slots(sl_reg_alloc_kind_t kind) {
  switch (kind) {
    case slrak_mat2: return 2;
    case slrak_mat3: return 3;
    case slrak_mat4: return 4;
    default: return 1;
  }
}

/* Public bridge so the backend packs the cbuffer with the same per-kind rules the
 * emitter uses to declare it. `kind` is a sl_reg_alloc_kind_t passed as int (the
 * header cannot name that enum). Returns 0 and fills the words, slots and name
 * out-params, or -1 if the kind cannot be placed in a cbuffer. */
int aex_hlsl_uniform_kind_info(int kind, size_t *pwords, size_t *pslots,
                               const char **pname) {
  sl_reg_alloc_kind_t k = (sl_reg_alloc_kind_t) kind;
  const char *name = hlsl_uniform_kind_name(k);
  if (!name) return -1;
  if (pname) *pname = name;
  if (pwords) *pwords = uniform_kind_words(k);
  if (pslots) *pslots = uniform_kind_slots(k);
  return 0;
}

/* Emit the sampler declarations (Texture2D + SamplerState) from the uniform table
 * in location order, so both stages declare the same samplers at the same
 * t<n>/s<n> registers and the backend can bind them in that same order. Returns
 * the number of samplers emitted (>= 0), or -1 on error. */
static int emit_samplers_from_table(struct source_gen *sg, struct sl_uniform_table *ut) {
  size_t num_locations = 0;
  size_t max_name_length = 0;
  char *name_buf;
  size_t loc;
  int nsampler = 0;

  if (!ut) return 0;
  if (sl_uniform_table_num_locations(ut, &num_locations)) return -1;
  if (!num_locations) return 0;
  if (sl_uniform_table_max_name_length(ut, &max_name_length)) return -1;

  name_buf = (char *) malloc(max_name_length + 1);
  if (!name_buf) return -1;

  for (loc = 0; loc < num_locations; loc++) {
    sl_reg_alloc_kind_t kind = slrak_void;
    size_t name_length = 0;
    if (sl_uniform_get_location_info(ut, loc, NULL, &kind, &name_length, name_buf, NULL, NULL)) {
      free(name_buf);
      return -1;
    }
    name_buf[name_length] = 0;
    if (!strncmp(name_buf, "gl_", 3)) continue;
    if (kind == slrak_sampler2D || kind == slrak_samplerCube) {
      /* Sampler arrays would need per-element t/s registers and indexing; decline
       * (the draw falls back to software) rather than emit an invalid name. */
      if (strchr(name_buf, '[')) { free(name_buf); return -1; }
    }
    if (kind == slrak_sampler2D) {
      sg_printf(sg, "Texture2D %s : register(t%d);\n", name_buf, nsampler);
      sg_printf(sg, "SamplerState %s_sampler : register(s%d);\n", name_buf, nsampler);
      nsampler++;
    } else if (kind == slrak_samplerCube) {
      sg_printf(sg, "TextureCube %s : register(t%d);\n", name_buf, nsampler);
      sg_printf(sg, "SamplerState %s_sampler : register(s%d);\n", name_buf, nsampler);
      nsampler++;
    }
  }
  free(name_buf);
  return nsampler;
}

/* Emit `cbuffer AexGlobals : register(b0) { ... };` with one member per uniform
 * location, in location order. Returns 0 on success, -1 if a location has a kind
 * this emitter cannot yet place (the caller then declines the draw). Emits
 * nothing (and returns 0) when the table is empty. */
static int emit_cbuffer(struct source_gen *sg, struct sl_uniform_table *ut) {
  size_t num_locations = 0;
  size_t max_name_length = 0;
  char *name_buf;
  size_t loc;
  int r;

  if (!ut) return 0;
  if (sl_uniform_table_num_locations(ut, &num_locations)) return -1;
  if (!num_locations) return 0;
  if (sl_uniform_table_max_name_length(ut, &max_name_length)) return -1;

  name_buf = (char *) malloc(max_name_length + 1);
  if (!name_buf) return -1;

  /* Validate every user location first so we never emit a partial cbuffer, and
   * count how many user members there are (skip builtin gl_* uniforms, whose
   * names are struct fields like "gl_DepthRange.near"; the prologue defines
   * them). If there are none, emit no cbuffer at all. */
  {
    size_t nuser = 0;
    for (loc = 0; loc < num_locations; loc++) {
      sl_reg_alloc_kind_t kind = slrak_void;
      size_t name_length = 0;
      if (sl_uniform_get_location_info(ut, loc, NULL, &kind, &name_length, name_buf, NULL, NULL)) {
        free(name_buf);
        return -1;
      }
      name_buf[name_length] = 0;
      if (!strncmp(name_buf, "gl_", 3)) continue;
      /* Samplers are Texture2D/SamplerState globals, not cbuffer members. */
      if (kind == slrak_sampler2D || kind == slrak_samplerCube) continue;
      /* Struct-field locations arrive as "s.field" names (a struct uniform is
       * flattened to per-field locations); a dotted name is not a valid HLSL
       * cbuffer member, so decline to software until struct layout is wired. */
      if (strchr(name_buf, '.')) {
        free(name_buf);
        return -1;
      }
      if (!hlsl_uniform_kind_name(kind)) {
        free(name_buf);
        return -1;
      }
      nuser++;
    }
    if (!nuser) {
      free(name_buf);
      return 0;
    }
  }

  sg_printf(sg, "cbuffer AexGlobals : register(b0) {\n");
  {
    char prev_base[256];
    prev_base[0] = 0;
    for (loc = 0; loc < num_locations; loc++) {
      sl_reg_alloc_kind_t kind = slrak_void;
      size_t name_length = 0;
      size_t array_size = 0;
      size_t array_entry = 0;
      char *bracket;
      r = sl_uniform_get_location_info(ut, loc, NULL, &kind, &name_length, name_buf,
                                       &array_size, &array_entry);
      if (r) { free(name_buf); return -1; }
      name_buf[name_length] = 0;
      if (!strncmp(name_buf, "gl_", 3)) continue;
      if (kind == slrak_sampler2D || kind == slrak_samplerCube) continue;
      bracket = strchr(name_buf, '[');
      if (bracket) {
        /* Array uniform: elements are consecutive locations named base[i]. Emit
         * a single HLSL array declaration at the first element and skip the rest;
         * pack_cbuffer lays the elements out contiguously in location order. */
        *bracket = 0;
        if (!strcmp(name_buf, prev_base)) continue; /* already declared */
        sg_printf(sg, "%s %s[%zu];\n", hlsl_uniform_kind_name(kind), name_buf, array_size);
        strncpy(prev_base, name_buf, sizeof(prev_base) - 1);
        prev_base[sizeof(prev_base) - 1] = 0;
      } else {
        prev_base[0] = 0;
        sg_printf(sg, "%s %s;\n", hlsl_uniform_kind_name(kind), name_buf);
      }
    }
  }
  sg_printf(sg, "};\n");
  free(name_buf);
  return 0;
}

/* -------------------------------------------------------------------------
 * Entry point.
 * ------------------------------------------------------------------------- */

static int emit_shader_impl(struct source_gen *sg,
                            struct sl_shader *shader,
                            aex_hlsl_stage_t stage,
                            struct sl_uniform_table *uniform_table) {
  struct sl_compilation_unit *cu;
  struct sl_function *main_fn;
  struct sl_variable *v;

  if (!sg || !shader) return -1;
  cu = &shader->cu_;
  main_fn = sl_compilation_unit_find_function(cu, "main");

  sg_printf(sg, "// HLSL emitted by mulle-aex-gl (%s shader)\n",
            stage == aex_hlsl_stage_vertex ? "vertex" : "fragment");

  /* Pass 1: struct definitions. */
  /* Functions and their bodies are reached through the global symbol table
   * (cu->global_scope_.seq_ is a cyclic list of all symbols); a function symbol
   * holds a tail-cyclic chain of overloads. We do not emit function bodies in
   * this pass; struct definitions come from globals below. */
  /* Emit struct definitions referenced by globals. To keep it simple and
   * correct, we emit any struct type used by a global variable before the
   * globals. Duplicate emission is harmless only if guarded, so we track by tag
   * name with a simple seen-list. */
  {
    struct sl_type *seen[64];
    int nseen = 0;
    v = cu->global_frame_.variables_;
    if (v) {
      do {
        struct sl_type *t = v->type_;
        if (skip_prologue_global(v)) { v = v->chain_; continue; }
        while (t && t->kind_ == sltk_qualifier) t = t->derived_type_;
        if (t && t->kind_ == sltk_struct) {
          int already = 0, i;
          for (i = 0; i < nseen; i++) if (seen[i] == t) { already = 1; break; }
          if (!already && nseen < 64) {
            seen[nseen++] = t;
            sg_printf(sg, "struct %s {\n", t->tag_ ? t->tag_ : "struct_t");
            emit_struct_fields(sg, t);
            sg_printf(sg, "};\n");
          }
        }
        v = v->chain_;
      } while (v != cu->global_frame_.variables_);
    }
  }

  /* Pass 2: uniforms in a cbuffer.
   *
   * When a program uniform table is supplied, the cbuffer is emitted at the
   * program level in location order (emit_cbuffer) so both stages share an
   * identical layout and the CPU constant buffer can be packed against it; the
   * per-shader uniform declarations are then skipped in pass 3 because they are
   * already members of that shared cbuffer. Without a table (the standalone
   * translate path) we keep the original per-shader declaration-order cbuffer. */
  if (uniform_table) {
    if (emit_cbuffer(sg, uniform_table)) return -1;
    /* Samplers from the same table, in the same location order, so both stages
     * and the backend agree on t<n>/s<n>. */
    if (emit_samplers_from_table(sg, uniform_table) < 0) return -1;
  } else {
    int have_uniform = 0;
    v = cu->global_frame_.variables_;
    if (v) {
      do {
        struct sl_type *t = v->type_;
        int q = 0;
        if (skip_prologue_global(v)) { v = v->chain_; continue; }
        while (t && t->kind_ == sltk_qualifier) { q |= t->qualifiers_; t = t->derived_type_; }
        if ((q & SL_TYPE_QUALIFIER_UNIFORM) && !type_is_sampler(v->type_)) have_uniform = 1;
        v = v->chain_;
      } while (v != cu->global_frame_.variables_);
    }
    if (have_uniform) {
      sg_printf(sg, "cbuffer AexGlobals : register(b0) {\n");
      v = cu->global_frame_.variables_;
      if (v) {
        do {
          struct sl_type *t = v->type_;
          int q = 0;
          if (skip_prologue_global(v)) { v = v->chain_; continue; }
          while (t && t->kind_ == sltk_qualifier) { q |= t->qualifiers_; t = t->derived_type_; }
          if ((q & SL_TYPE_QUALIFIER_UNIFORM) && !type_is_sampler(v->type_)) {
            sg_printf(sg, "%s %s;\n", hlsl_type_name(v->type_), v->name_);
          }
          v = v->chain_;
        } while (v != cu->global_frame_.variables_);
      }
      sg_printf(sg, "};\n");
    }
  }

  /* Pass 3: samplers and other globals (attributes/varyings/plain). */
  v = cu->global_frame_.variables_;
  if (v) {
    do {
      struct sl_type *t = v->type_;
      int q = 0;
      if (skip_prologue_global(v)) { v = v->chain_; continue; }
      while (t && t->kind_ == sltk_qualifier) { q |= t->qualifiers_; t = t->derived_type_; }
      if (q & SL_TYPE_QUALIFIER_UNIFORM) {
        /* already emitted (cbuffer, or samplers from the table); only emit a
         * sampler global here in the standalone (no-table) path. */
        if (type_is_sampler(v->type_) && !uniform_table) emit_global_var(sg, &shader->tb_, v, stage);
      } else {
        emit_global_var(sg, &shader->tb_, v, stage);
      }
      v = v->chain_;
    } while (v != cu->global_frame_.variables_);
  }

  /* Pass 4: function definitions (skip main). Walk the global symbol table's
   * insertion-order list; each SK_FUNCTION symbol holds a tail-cyclic chain of
   * overloads (functions with the same name but different signatures). */
  {
    struct sym *s = cu->global_scope_.seq_;
    if (s) {
      do {
        if (s->kind_ == SK_FUNCTION) {
          struct sl_function *fo = s->v_.function_;
          if (fo) {
            do {
              if (!fo->is_dump_fn_ &&
                  !(fo->name_ && !strcmp(fo->name_, "main")) &&
                  fo->body_) {
                emit_function(sg, &shader->tb_, cu, fo);
              }
              fo = fo->overload_chain_;
            } while (fo && fo != s->v_.function_);
          }
        }
        s = s->next_;
      } while (s && s != cu->global_scope_.seq_);
    }
  }

  /* Pass 5: main. */
  if (!main_fn) {
    sg_printf(sg, "// no main() found\n");
    return -1;
  }
  /* Varying interface struct, then main. Both stages emit the same member list. */
  emit_varying_struct(sg, cu, stage);
  emit_main(sg, &shader->tb_, cu, main_fn, stage);

  sg_finish(sg);
  return sg->error_ ? -1 : 0;
}

int aex_hlsl_emit_shader(struct source_gen *sg,
                         struct sl_shader *shader,
                         aex_hlsl_stage_t stage) {
  return emit_shader_impl(sg, shader, stage, NULL);
}

int aex_hlsl_emit_program_shader(struct source_gen *sg,
                                 struct sl_shader *shader,
                                 aex_hlsl_stage_t stage,
                                 struct sl_uniform_table *uniform_table) {
  return emit_shader_impl(sg, shader, stage, uniform_table);
}

/* Convenience wrapper: GLSL source in, malloc'd HLSL string out. Compiles the
 * shader with the same front-end the interpreter uses, then emits. This is the
 * function the backend calls at device init and the acceptance test drives. */
int aex_hlsl_translate_shader(struct sl_shader *shader,
                              int is_vertex,
                              char **out_hlsl) {
  struct source_gen sg;
  FILE *fp;
  long size;
  int r;

  if (out_hlsl) *out_hlsl = NULL;
  if (!shader || !out_hlsl) return -1;

  fp = tmpfile();
  if (!fp) return -1;
  sg_init(&sg);
  sg.fp_ = fp;
  r = aex_hlsl_emit_shader(&sg, shader, is_vertex ? aex_hlsl_stage_vertex
                                                  : aex_hlsl_stage_fragment);
  sg_cleanup(&sg);
  if (r) {
    fclose(fp);
    return -1;
  }

  fflush(fp);
  size = ftell(fp);
  if (size < 0) {
    fclose(fp);
    return -1;
  }
  *out_hlsl = (char *) malloc((size_t)size + 1);
  if (!*out_hlsl) {
    fclose(fp);
    return -1;
  }
  rewind(fp);
  if (fread(*out_hlsl, 1, (size_t)size, fp) != (size_t)size) {
    free(*out_hlsl);
    *out_hlsl = NULL;
    fclose(fp);
    return -1;
  }
  (*out_hlsl)[size] = 0;
  fclose(fp);
  return 0;
}

int aex_hlsl_translate_program_shader(struct sl_shader *shader,
                                      int is_vertex,
                                      struct sl_uniform_table *uniform_table,
                                      char **out_hlsl) {
  struct source_gen sg;
  FILE *fp;
  long size;
  int r;

  if (out_hlsl) *out_hlsl = NULL;
  if (!shader || !out_hlsl) return -1;

  fp = tmpfile();
  if (!fp) return -1;
  sg_init(&sg);
  sg.fp_ = fp;
  r = aex_hlsl_emit_program_shader(&sg, shader, is_vertex ? aex_hlsl_stage_vertex
                                                          : aex_hlsl_stage_fragment,
                                   uniform_table);
  sg_cleanup(&sg);
  if (r) {
    fclose(fp);
    return -1;
  }

  fflush(fp);
  size = ftell(fp);
  if (size < 0) {
    fclose(fp);
    return -1;
  }
  *out_hlsl = (char *) malloc((size_t)size + 1);
  if (!*out_hlsl) {
    fclose(fp);
    return -1;
  }
  rewind(fp);
  if (fread(*out_hlsl, 1, (size_t)size, fp) != (size_t)size) {
    free(*out_hlsl);
    *out_hlsl = NULL;
    fclose(fp);
    return -1;
  }
  (*out_hlsl)[size] = 0;
  fclose(fp);
  return 0;
}

int aex_hlsl_translate(const char *glsl_source,
                       int is_vertex,
                       char **out_hlsl) {
  struct sl_shader sh;
  struct source_gen sg;
  FILE *fp;
  const char *strings[1];
  long size;
  int r;

  if (out_hlsl) *out_hlsl = NULL;
  if (!glsl_source || !out_hlsl) return -1;

  sl_shader_init(&sh);
  sl_shader_set_type(&sh, is_vertex ? SLST_VERTEX_SHADER : SLST_FRAGMENT_SHADER);
  strings[0] = glsl_source;
  if (sl_shader_set_source(&sh, 1, strings, NULL)) {
    sl_shader_cleanup(&sh);
    return -1;
  }
  if (sl_shader_compile(&sh)) {
    sl_shader_cleanup(&sh);
    return -1;
  }

  fp = tmpfile();
  if (!fp) {
    sl_shader_cleanup(&sh);
    return -1;
  }
  sg_init(&sg);
  sg.fp_ = fp;
  r = aex_hlsl_emit_shader(&sg, &sh, is_vertex ? aex_hlsl_stage_vertex
                                               : aex_hlsl_stage_fragment);
  sg_cleanup(&sg);
  sl_shader_cleanup(&sh);
  if (r) {
    fclose(fp);
    return -1;
  }

  fflush(fp);
  size = ftell(fp);
  if (size < 0) {
    fclose(fp);
    return -1;
  }
  *out_hlsl = (char *) malloc((size_t)size + 1);
  if (!*out_hlsl) {
    fclose(fp);
    return -1;
  }
  rewind(fp);
  if (fread(*out_hlsl, 1, (size_t)size, fp) != (size_t)size) {
    free(*out_hlsl);
    *out_hlsl = NULL;
    fclose(fp);
    return -1;
  }
  (*out_hlsl)[size] = 0;
  fclose(fp);
  return 0;
}

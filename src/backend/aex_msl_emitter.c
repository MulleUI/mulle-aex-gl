/* Copyright (c) 2026 Nat! - Mulle kybernetiK.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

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
#include "aex_msl_emitter.h"

/* Set while emitting the program's main(), so a bare `return;` (GLSL main is
 * void) becomes a value return for the MSL entry point. NULL elsewhere. */
static const char   *g_msl_main_return = NULL;

static const char *msl_type_name( const struct sl_type *t)
{
   while( t && (t->kind_ == sltk_qualifier || t->kind_ == sltk_array))
      t = t->derived_type_;
   if( ! t) return( "float");
   switch( t->kind_)
   {
   case sltk_void:      return( "void");
   case sltk_float:     return( "float");
   case sltk_int:       return( "int");
   case sltk_bool:      return( "bool");
   case sltk_vec2:      return( "float2");
   case sltk_vec3:      return( "float3");
   case sltk_vec4:      return( "float4");
   case sltk_bvec2:     return( "bool2");
   case sltk_bvec3:     return( "bool3");
   case sltk_bvec4:     return( "bool4");
   case sltk_ivec2:     return( "int2");
   case sltk_ivec3:     return( "int3");
   case sltk_ivec4:     return( "int4");
   case sltk_mat2:      return( "float2x2");
   case sltk_mat3:      return( "float3x3");
   case sltk_mat4:      return( "float4x4");
   case sltk_sampler2D: return( "texture2d<float>");
   case sltk_samplerCube:return( "texturecube<float>");
   case sltk_struct:    return( t->tag_ ? t->tag_ : "struct_t");
   default:             return( "float");
   }
}

static const struct sl_type *type_strip( const struct sl_type *t)
{
   while( t && (t->kind_ == sltk_qualifier || t->kind_ == sltk_array))
      t = t->derived_type_;
   return( t);
}

static int type_is_sampler( const struct sl_type *t)
{
   t = type_strip( t);
   return( t && (t->kind_ == sltk_sampler2D || t->kind_ == sltk_samplerCube));
}

static int type_is_sampler_cube( const struct sl_type *t)
{
   t = type_strip( t);
   return( t && t->kind_ == sltk_samplerCube);
}

/* Metal Shading Language keywords that can collide with GLSL identifiers (e.g.
 * NanoVG declares an attribute named "vertex"). A colliding identifier gets a
 * trailing underscore, applied at every declaration and reference so they stay
 * consistent. Returns a rotating static buffer, so use at most a few names per
 * sg_printf() call. */
static int   msl_is_reserved( const char *name)
{
   static const char *kw[] = {
      "kernel", "vertex", "fragment", "constant", "device", "threadgroup",
      "thread", "threadgroup_imageblock", "ray_data", "object_data", "texture",
      "sampler", "buffer", "stage_in", "position", "main", "struct", "union",
      "enum", "typedef", "static", "const", "inline", "void", "bool", "int",
      "float", "namespace", "using", "template", "class", "public", "private",
      "protected", "switch", "case", "default", "true", "false", "new",
      "delete", "this", "operator", "sizeof", "inline", "volatile", "extern",
      NULL
   };
   int i;

   if( ! name)
      return( 0);
   for( i = 0; kw[ i]; i++)
      if( ! strcmp( name, kw[ i]))
         return( 1);
   return( 0);
}

static const char   *msl_ident( const char *name)
{
   static char   bufs[ 16][ 256];
   static int    idx;
   char         *out = bufs[ idx++ & 15];

   if( ! name)
      name = "v";
   if( msl_is_reserved( name))
      snprintf( out, 256, "%s_", name);
   else
      snprintf( out, 256, "%s", name);
   return( out);
}

static void emit_expr( struct source_gen *sg, struct sl_type_base *tb, const struct sl_expr *x);
static int var_is_uniform( const struct sl_variable *v);
static int var_is_attribute( const struct sl_variable *v);
static int var_is_varying( const struct sl_variable *v);

static void emit_float_const( struct source_gen *sg, double d)
{
   if( d == (double)(long long) d && d > -1e12 && d < 1e12)
      sg_printf( sg, "%.1f", d);
   else
      sg_printf( sg, "%gf", d);
}

static void emit_literal( struct source_gen *sg, const struct sl_expr_temp *v)
{
   if( ! v) { sg_printf( sg, "0"); return; }
   switch( v->kind_)
   {
   case sletk_int:   sg_printf( sg, "%d", (int) v->v_.i_); break;
   case sletk_bool:  sg_printf( sg, "%s", v->v_.b_ ? "true" : "false"); break;
   case sletk_float: emit_float_const( sg, (double) v->v_.f_); break;
   case sletk_vec2:
      sg_printf( sg, "float2(");
      emit_float_const( sg, v->v_.v_[ 0]); sg_printf( sg, ", ");
      emit_float_const( sg, v->v_.v_[ 1]); sg_printf( sg, ")");
      break;
   case sletk_vec3:
      sg_printf( sg, "float3(");
      emit_float_const( sg, v->v_.v_[ 0]); sg_printf( sg, ", ");
      emit_float_const( sg, v->v_.v_[ 1]); sg_printf( sg, ", ");
      emit_float_const( sg, v->v_.v_[ 2]); sg_printf( sg, ")");
      break;
   case sletk_vec4:
      sg_printf( sg, "float4(");
      emit_float_const( sg, v->v_.v_[ 0]); sg_printf( sg, ", ");
      emit_float_const( sg, v->v_.v_[ 1]); sg_printf( sg, ", ");
      emit_float_const( sg, v->v_.v_[ 2]); sg_printf( sg, ", ");
      emit_float_const( sg, v->v_.v_[ 3]); sg_printf( sg, ")");
      break;
   case sletk_ivec2:
      sg_printf( sg, "int2(%d, %d)", (int) v->v_.iv_[ 0], (int) v->v_.iv_[ 1]); break;
   case sletk_ivec3:
      sg_printf( sg, "int3(%d, %d, %d)", (int) v->v_.iv_[ 0], (int) v->v_.iv_[ 1],
                 (int) v->v_.iv_[ 2]); break;
   case sletk_ivec4:
      sg_printf( sg, "int4(%d, %d, %d, %d)", (int) v->v_.iv_[ 0], (int) v->v_.iv_[ 1],
                 (int) v->v_.iv_[ 2], (int) v->v_.iv_[ 3]); break;
   case sletk_bvec2:
      sg_printf( sg, "bool2(%s, %s)", v->v_.bv_[ 0] ? "true" : "false",
                 v->v_.bv_[ 1] ? "true" : "false"); break;
   case sletk_bvec3:
      sg_printf( sg, "bool3(%s, %s, %s)", v->v_.bv_[ 0] ? "true" : "false",
                 v->v_.bv_[ 1] ? "true" : "false",
                 v->v_.bv_[ 2] ? "true" : "false"); break;
   case sletk_bvec4:
      sg_printf( sg, "bool4(%s, %s, %s, %s)", v->v_.bv_[ 0] ? "true" : "false",
                 v->v_.bv_[ 1] ? "true" : "false",
                 v->v_.bv_[ 2] ? "true" : "false",
                 v->v_.bv_[ 3] ? "true" : "false"); break;
   default:
      /* Matrices / structs / arrays of a folded constant are not supported for
       * inlining; the caller marks the shader as un-emittable in that case. */
      sg_printf( sg, "0");
      break;
   }
}

/* A variable that the compiler folded to a compile-time constant (a `const`
 * local or global): its value lives in value_ and no runtime assignment was
 * emitted for it, so it must be inlined at every use. Detected by the `const`
 * qualifier, not by value_: uniforms, attributes, varyings and builtins also
 * carry a (zero) value_ but are runtime variables, not constants. */
static int   var_is_const_value( const struct sl_variable *v)
{
   const struct sl_type   *t;

   if( ! v || v->is_parameter_)
      return( 0);
   for( t = v->type_; t && t->kind_ == sltk_qualifier; t = t->derived_type_)
   {
      if( t->qualifiers_ & SL_TYPE_QUALIFIER_CONST)
         return( v->value_.kind_ != sletk_void);
   }
   return( 0);
}

static int   const_value_inlinable( const struct sl_variable *v)
{
   switch( v->value_.kind_)
   {
   case sletk_int: case sletk_bool: case sletk_float:
   case sletk_vec2: case sletk_vec3: case sletk_vec4:
   case sletk_ivec2: case sletk_ivec3: case sletk_ivec4:
   case sletk_bvec2: case sletk_bvec3: case sletk_bvec4:
      return( 1);
   default:
      return( 0);
   }
}

static void emit_expr_list( struct source_gen *sg, struct sl_type_base *tb,
                            const struct sl_expr *const *children, size_t n)
{
   size_t i;
   for( i = 0; i < n; i++)
   {
      if( i) sg_printf( sg, ", ");
      emit_expr( sg, tb, children[ i]);
   }
}

static void emit_function_call( struct source_gen *sg, struct sl_type_base *tb, const struct sl_expr *x)
{
   const char   *name = x->function_ && x->function_->name_ ? x->function_->name_ : "fn";
   size_t        n = x->num_children_;

   if( ! strcmp( name, "texture2D") && n == 2)
   {
      emit_expr( sg, tb, x->children_[ 0]);
      sg_printf( sg, ".sample(");
      emit_expr( sg, tb, x->children_[ 0]);
      sg_printf( sg, "_sampler, ");
      emit_expr( sg, tb, x->children_[ 1]);
      sg_printf( sg, ")");
      return;
   }
   if( ! strcmp( name, "mod") && n == 2)
   {
      sg_printf( sg, "(");
      emit_expr( sg, tb, x->children_[ 0]);
      sg_printf( sg, " - ");
      emit_expr( sg, tb, x->children_[ 1]);
      sg_printf( sg, " * floor(");
      emit_expr( sg, tb, x->children_[ 0]);
      sg_printf( sg, " / ");
      emit_expr( sg, tb, x->children_[ 1]);
      sg_printf( sg, "))");
      return;
   }
   if( ! strcmp( name, "inversesqrt")) name = "rsqrt";
   if( ! strcmp( name, "dFdx")) name = "dfdx";
   if( ! strcmp( name, "dFdy")) name = "dfdy";

   /* A user-defined function: pass the uniform struct as the leading argument
    * (see emit_user_function). Builtins have no body. */
   if( x->function_ && x->function_->body_)
   {
      sg_printf( sg, "%s(u, g", msl_ident( name));
      if( n)
         sg_printf( sg, ", ");
      emit_expr_list( sg, tb, x->children_, n);
      sg_printf( sg, ")");
      return;
   }

   sg_printf( sg, "%s(", name);
   emit_expr_list( sg, tb, x->children_, n);
   sg_printf( sg, ")");
}

static void emit_expr( struct source_gen *sg, struct sl_type_base *tb, const struct sl_expr *x)
{
   const char   *op = NULL;

   if( ! x) { sg_printf( sg, "0"); return; }
   switch( x->op_)
   {
   case exop_variable:
   {
      struct sl_variable *v = x->variable_;
      const char *n = msl_ident( (v && v->name_) ? v->name_ : "v");
      if( var_is_const_value( v))
      {
         /* Compile-time constant: inline its value (no declaration exists). */
         if( const_value_inlinable( v))
            emit_literal( sg, &v->value_);
         else
         {
            sg->error_ = 1;
            sg_printf( sg, "0");
         }
         return;
      }
      if( v && type_is_sampler( v->type_)) sg_printf( sg, "%s", n);
      else if( v && var_is_attribute( v)) sg_printf( sg, "in.%s", n);
      else if( v && var_is_uniform( v)) sg_printf( sg, "u.%s", n);
      else if( v && v->frame_ && v->frame_->function_) sg_printf( sg, "%s", n);
      else sg_printf( sg, "g.%s", n); /* shader global (varying, gl_*) */
      return;
   }
   case exop_literal:
      emit_literal( sg, &x->literal_value_);
      return;
   case exop_add: op = "+"; break;
   case exop_subtract: op = "-"; break;
   case exop_multiply: op = "*"; break;
   case exop_divide: op = "/"; break;
   case exop_lt: op = "<"; break;
   case exop_le: op = "<="; break;
   case exop_gt: op = ">"; break;
   case exop_ge: op = ">="; break;
   case exop_eq: op = "=="; break;
   case exop_ne: op = "!="; break;
   case exop_logical_and: op = "&&"; break;
   case exop_logical_or: op = "||"; break;
   case exop_assign: op = "="; break;
   case exop_add_assign: op = "+="; break;
   case exop_sub_assign: op = "-="; break;
   case exop_mul_assign: op = "*="; break;
   case exop_div_assign: op = "/="; break;
   default: op = NULL; break;
   }

   if( op && x->num_children_ == 2)
   {
      sg_printf( sg, "(");
      emit_expr( sg, tb, x->children_[ 0]);
      sg_printf( sg, " %s ", op);
      emit_expr( sg, tb, x->children_[ 1]);
      sg_printf( sg, ")");
      return;
   }
   if( (x->op_ == exop_negate || x->op_ == exop_logical_not) && x->num_children_ == 1)
   {
      sg_printf( sg, "(%s", x->op_ == exop_logical_not ? "!" : "-");
      emit_expr( sg, tb, x->children_[ 0]);
      sg_printf( sg, ")");
      return;
   }
   if( x->op_ == exop_function_call)
   {
      emit_function_call( sg, tb, x);
      return;
   }
   if( x->op_ == exop_constructor)
   {
      sg_printf( sg, "%s(", msl_type_name( x->constructor_type_));
      emit_expr_list( sg, tb, x->children_, x->num_children_);
      sg_printf( sg, ")");
      return;
   }
   if( x->op_ == exop_array_subscript && x->num_children_ == 2)
   {
      emit_expr( sg, tb, x->children_[ 0]);
      sg_printf( sg, "[");
      emit_expr( sg, tb, x->children_[ 1]);
      sg_printf( sg, "]");
      return;
   }
   if( x->op_ == exop_field_selection && x->num_children_ == 1)
   {
      emit_expr( sg, tb, x->children_[ 0]);
      sg_printf( sg, ".%s", x->field_selection_ && x->field_selection_->ident_ ? x->field_selection_->ident_ : "x");
      return;
   }
   if( x->op_ == exop_component_selection && x->num_children_ == 1)
   {
      int i;
      emit_expr( sg, tb, x->children_[ 0]);
      sg_printf( sg, ".");
      for( i = 0; i < x->num_components_; i++)
         sg_printf( sg, "%c", x->component_selection_[ i]);
      return;
   }
   if( x->op_ == exop_conditional && x->num_children_ == 3)
   {
      sg_printf( sg, "(");
      emit_expr( sg, tb, x->children_[ 0]);
      sg_printf( sg, " ? ");
      emit_expr( sg, tb, x->children_[ 1]);
      sg_printf( sg, " : ");
      emit_expr( sg, tb, x->children_[ 2]);
      sg_printf( sg, ")");
      return;
   }
   if( x->op_ == exop_pre_inc || x->op_ == exop_pre_dec ||
       x->op_ == exop_post_inc || x->op_ == exop_post_dec)
   {
      const char *inc = (x->op_ == exop_pre_inc || x->op_ == exop_post_inc) ? "++" : "--";
      int pre = (x->op_ == exop_pre_inc || x->op_ == exop_pre_dec);
      sg_printf( sg, "(");
      if( pre) sg_printf( sg, "%s", inc);
      emit_expr( sg, tb, x->children_[ 0]);
      if( ! pre) sg_printf( sg, "%s", inc);
      sg_printf( sg, ")");
      return;
   }
   if( x->num_children_ == 1)
   {
      sg_printf( sg, "(");
      emit_expr( sg, tb, x->children_[ 0]);
      sg_printf( sg, ")");
      return;
   }
   sg_printf( sg, "/*unsupported expr*/0");
}
static void emit_stmt( struct source_gen *sg, struct sl_type_base *tb, const struct sl_stmt *s);

static void emit_block( struct source_gen *sg, struct sl_type_base *tb, const struct sl_stmt *s)
{
   const struct sl_stmt  *c;
   sg_printf( sg, "{\n");
   if( s)
   {
      c = s;
      do
      {
         emit_stmt( sg, tb, c);
         c = c->next_;
      } while( c != s);
   }
   sg_printf( sg, "}\n");
}

static void emit_stmt( struct source_gen *sg, struct sl_type_base *tb, const struct sl_stmt *s)
{
   if( ! s) return;
   switch( s->kind_)
   {
   case slsk_expression:
      if( s->expr_)
      {
         sg_printf( sg, "  ");
         emit_expr( sg, tb, s->expr_);
         sg_printf( sg, ";\n");
      }
      break;
   case slsk_return:
      if( s->expr_)
      {
         sg_printf( sg, "  return ");
         emit_expr( sg, tb, s->expr_);
         sg_printf( sg, ";\n");
      }
      else if( g_msl_main_return)
      {
         /* A bare `return;` in main(): main is void in GLSL, but the MSL entry
          * point returns a value, so return that instead. */
         sg_printf( sg, "  return %s;\n", g_msl_main_return);
      }
      else
         sg_printf( sg, "  return;\n");
      break;
   case slsk_if:
      sg_printf( sg, "  if(");
      emit_expr( sg, tb, s->condition_);
      sg_printf( sg, ") ");
      if( s->true_branch_) emit_block( sg, tb, s->true_branch_); else sg_printf( sg, "{}\n");
      if( s->false_branch_)
      {
         sg_printf( sg, "  else ");
         emit_block( sg, tb, s->false_branch_);
      }
      break;
   case slsk_while:
      sg_printf( sg, "  while(");
      emit_expr( sg, tb, s->condition_);
      sg_printf( sg, ") ");
      if( s->true_branch_) emit_block( sg, tb, s->true_branch_); else sg_printf( sg, "{}\n");
      break;
   case slsk_do:
      sg_printf( sg, "  do ");
      if( s->true_branch_) emit_block( sg, tb, s->true_branch_); else sg_printf( sg, "{}");
      sg_printf( sg, "  while(");
      emit_expr( sg, tb, s->condition_);
      sg_printf( sg, ");\n");
      break;
   case slsk_for:
      sg_printf( sg, "  for(");
      if( s->prep_ && s->prep_->kind_ == slsk_expression && s->prep_->expr_)
         emit_expr( sg, tb, s->prep_->expr_);
      sg_printf( sg, ";");
      if( s->condition_) { sg_printf( sg, " "); emit_expr( sg, tb, s->condition_); }
      sg_printf( sg, ";");
      if( s->post_) emit_expr( sg, tb, s->post_);
      sg_printf( sg, ") ");
      if( s->true_branch_) emit_block( sg, tb, s->true_branch_); else sg_printf( sg, "{}\n");
      break;
   case slsk_compound:
      /* Locals are hoisted to the function top (emit_frame_locals); here we only
       * need the brace-enclosed statement list. */
      emit_block( sg, tb, s->true_branch_);
      break;
   case slsk_break:    sg_printf( sg, "  break;\n"); break;
   case slsk_continue: sg_printf( sg, "  continue;\n"); break;
   case slsk_discard:  sg_printf( sg, "  discard_fragment();\n"); break;
   default: break;
   }
}

static int var_is_uniform( const struct sl_variable *v)
{
   const struct sl_type *t = v->type_;
   while( t && t->kind_ == sltk_qualifier) { if( t->qualifiers_ & SL_TYPE_QUALIFIER_UNIFORM) return( 1); t = t->derived_type_; }
   return( 0);
}
static int var_is_attribute( const struct sl_variable *v)
{
   const struct sl_type *t = v->type_;
   while( t && t->kind_ == sltk_qualifier) { if( t->qualifiers_ & SL_TYPE_QUALIFIER_ATTRIBUTE) return( 1); t = t->derived_type_; }
   return( 0);
}
static int var_is_varying( const struct sl_variable *v)
{
   const struct sl_type *t = v->type_;
   while( t && t->kind_ == sltk_qualifier) { if( t->qualifiers_ & SL_TYPE_QUALIFIER_VARYING) return( 1); t = t->derived_type_; }
   return( 0);
}
static int is_builtin_interface_global( const char *name)
{
   static const char *keep[] = {"gl_Position","gl_FragColor","gl_FragData","gl_FragCoord","gl_FrontFacing","gl_PointCoord","gl_PointSize",NULL};
   int i;
   if( ! name || strncmp( name, "gl_", 3)) return( 0);
   for( i = 0; keep[i]; i++) if( ! strcmp( name, keep[i])) return( 1);
   return( 0);
}
static int skip_prologue_global( struct sl_variable *v)
{
   if( ! v->name_) return( 1);
   if( ! strncmp( v->name_, "gl_", 3)) return( ! is_builtin_interface_global( v->name_));
   return( 0);
}

/* The MSL type that occupies exactly one 16-byte uniform slot for a location
 * kind, plus an optional padding member that pads a scalar/vec2 member out to
 * 16 bytes. Metal's constant-address-space layout is natural alignment, but the
 * CPU packer (aex_pack_uniform_block) and the HLSL/SPIR-V emitters use one
 * 16-byte slot per location, so the MSL struct must match by padding. Matrices
 * already occupy whole 16-byte columns. Returns NULL for a kind we cannot yet
 * place (the caller declines the draw). */
static const char *msl_uniform_slot( sl_reg_alloc_kind_t kind, const char **ppad)
{
   *ppad = NULL;
   switch( kind)
   {
   case slrak_float:  *ppad = "packed_float3"; return( "float");
   case slrak_int:    *ppad = "packed_int3";   return( "int");
   case slrak_vec2:   *ppad = "packed_float2"; return( "float2");
   case slrak_vec3:   return( "float3");
   case slrak_vec4:   return( "float4");
   case slrak_ivec2:  *ppad = "packed_int2";   return( "int2");
   case slrak_ivec3:  return( "int3");
   case slrak_ivec4:  return( "int4");
   case slrak_mat2:   return( "float2x2");
   case slrak_mat3:   return( "float3x3");
   case slrak_mat4:   return( "float4x4");
   default: return( NULL);
   }
}

static sl_reg_alloc_kind_t type_to_uniform_kind( const struct sl_type *t)
{
   t = type_strip( t);
   if( ! t)
      return( slrak_void);
   switch( t->kind_)
   {
   case sltk_float: return( slrak_float);
   case sltk_int:   return( slrak_int);
   case sltk_bool:  return( slrak_bool);
   case sltk_vec2:  return( slrak_vec2);
   case sltk_vec3:  return( slrak_vec3);
   case sltk_vec4:  return( slrak_vec4);
   case sltk_mat2:  return( slrak_mat2);
   case sltk_mat3:  return( slrak_mat3);
   case sltk_mat4:  return( slrak_mat4);
   default: return( slrak_void);
   }
}

static int emit_uniform_member( struct source_gen *sg, const char *name,
                                sl_reg_alloc_kind_t kind)
{
   const char   *pad;
   const char   *tname = msl_uniform_slot( kind, &pad);

   if( ! tname)
      return( -1);
   sg_printf( sg, "  %s %s;\n", tname, msl_ident( name));
   if( pad)
      sg_printf( sg, "  %s _p_%s;\n", pad, msl_ident( name));
   return( 0);
}

/* Emit `struct AexUniforms { ... };` with one padded member per non-sampler
 * uniform. When a program uniform table is supplied it is emitted in location
 * order (the order both stages and the CPU packing use); otherwise the shader's
 * own uniform globals are used in declaration order. Returns -1 if a uniform
 * kind cannot be expressed (the caller declines the draw). */
static int emit_uniform_struct( struct source_gen *sg, struct sl_shader *shader,
                                struct sl_uniform_table *ut)
{
   int   nmember = 0;

   sg_printf( sg, "struct AexUniforms {\n");
   if( ut)
   {
      size_t   num_locations = 0;
      size_t   max_name_length = 0;
      char    *name_buf;
      size_t   loc;

      if( sl_uniform_table_num_locations( ut, &num_locations))
         return( -1);
      if( num_locations)
      {
         char   prev_base[ 256];

         prev_base[ 0] = 0;
         if( sl_uniform_table_max_name_length( ut, &max_name_length))
            return( -1);
         name_buf = (char *) malloc( max_name_length + 1);
         if( ! name_buf)
            return( -1);
         for( loc = 0; loc < num_locations; loc++)
         {
            sl_reg_alloc_kind_t   kind = slrak_void;
            size_t                name_length = 0;
            size_t                array_size = 0;
            size_t                array_entry = 0;
            char                 *bracket;
            if( sl_uniform_get_location_info( ut, loc, NULL, &kind, &name_length,
                                              name_buf, &array_size, &array_entry))
            {
               free( name_buf);
               return( -1);
            }
            name_buf[ name_length] = 0;
            if( ! strncmp( name_buf, "gl_", 3))
               continue;
            if( kind == slrak_sampler2D || kind == slrak_samplerCube)
               continue;
            if( strchr( name_buf, '.'))
            {
               free( name_buf);
               return( -1); /* struct uniforms not yet placed */
            }
            bracket = strchr( name_buf, '[');
            if( bracket)
            {
               /* Array uniform: locations are named base[i]. Emit one array
                * declaration at the first element (element type must occupy a
                * whole number of 16-byte slots, which vec4/ivec4/mat4 do). */
               const char   *elem;
               *bracket = 0;
               if( ! strcmp( name_buf, prev_base))
                  continue;
               switch( kind)
               {
               case slrak_vec4: elem = "float4"; break;
               case slrak_ivec4: elem = "int4"; break;
               case slrak_mat4: elem = "float4x4"; break;
               default: free( name_buf); return( -1);
               }
               sg_printf( sg, "  %s %s[%u];\n", elem, msl_ident( name_buf), (unsigned) array_size);
               strncpy( prev_base, name_buf, sizeof( prev_base) - 1);
               prev_base[ sizeof( prev_base) - 1] = 0;
               nmember++;
            }
            else
            {
               prev_base[ 0] = 0;
               if( emit_uniform_member( sg, name_buf, kind))
               {
                  free( name_buf);
                  return( -1);
               }
               nmember++;
            }
         }
         free( name_buf);
      }
   }
   else if( shader && shader->cu_.global_frame_.variables_)
   {
      struct sl_variable   *v = shader->cu_.global_frame_.variables_;
      do
      {
         if( ! skip_prologue_global( v) && var_is_uniform( v) && ! type_is_sampler( v->type_))
         {
            if( emit_uniform_member( sg, v->name_ ? v->name_ : "u",
                                     type_to_uniform_kind( v->type_)))
               return( -1);
            nmember++;
         }
         v = v->chain_;
      } while( v != shader->cu_.global_frame_.variables_);
   }
   if( ! nmember)
      sg_printf( sg, "  float4 _aex_empty;\n");
   sg_printf( sg, "};\n");
   return( 0);
}

static void emit_one_sampler_arg( struct source_gen *sg, const char *name, int cube, int idx)
{
   const char   *safe = msl_ident( name);

   sg_printf( sg, ", %s %s [[texture(%d)]], sampler %s_sampler [[sampler(%d)]]",
              cube ? "texturecube<float>" : "texture2d<float>",
              safe, idx, safe, idx);
}

/* Emit the sampler arguments for the entry function (texture + sampler pairs).
 * Both stages declare the same samplers in the same location order, so the
 * backend can bind them at matching indices. Uses the program uniform table when
 * present (location order, matching the binding), else the shader's globals. */
static int emit_sampler_args( struct source_gen *sg, struct sl_shader *shader,
                              struct sl_uniform_table *ut)
{
   int   tex_idx = 0;

   if( ut)
   {
      size_t   num_locations = 0;
      size_t   max_name_length = 0;
      char    *name_buf;
      size_t   loc;

      if( sl_uniform_table_num_locations( ut, &num_locations))
         return( -1);
      if( ! num_locations)
         return( 0);
      if( sl_uniform_table_max_name_length( ut, &max_name_length))
         return( -1);
      name_buf = (char *) malloc( max_name_length + 1);
      if( ! name_buf)
         return( -1);
      for( loc = 0; loc < num_locations; loc++)
      {
         sl_reg_alloc_kind_t   kind = slrak_void;
         size_t                name_length = 0;
         if( sl_uniform_get_location_info( ut, loc, NULL, &kind, &name_length,
                                           name_buf, NULL, NULL))
         {
            free( name_buf);
            return( -1);
         }
         name_buf[ name_length] = 0;
         if( kind != slrak_sampler2D && kind != slrak_samplerCube)
            continue;
         if( strchr( name_buf, '['))
         {
            free( name_buf);
            return( -1);
         }
         emit_one_sampler_arg( sg, name_buf, kind == slrak_samplerCube, tex_idx++);
      }
      free( name_buf);
      return( 0);
   }

   if( shader && shader->cu_.global_frame_.variables_)
   {
      struct sl_variable   *v = shader->cu_.global_frame_.variables_;
      do
      {
         if( type_is_sampler( v->type_))
            emit_one_sampler_arg( sg, v->name_ ? v->name_ : "tex",
                                  type_is_sampler_cube( v->type_), tex_idx++);
         v = v->chain_;
      } while( v != shader->cu_.global_frame_.variables_);
   }
   return( 0);
}

/* The shader globals that are not uniforms, attributes or samplers: the
 * varyings and the built-in interface variables (gl_Position, gl_FragColor,
 * ...). They live in one struct so both the entry point and the helper
 * functions can reach them (GLSL helpers see globals; MSL has no mutable program
 * scope), passed to every function as `g`. */
static void emit_globals_struct( struct source_gen *sg, struct sl_compilation_unit *cu)
{
   struct sl_variable *v = cu->global_frame_.variables_;

   sg_printf( sg, "struct AexGlobals {\n");
   if( v)
   {
      do
      {
         if( ! skip_prologue_global( v) && ! var_is_uniform( v) && ! var_is_attribute( v) &&
             ! type_is_sampler( v->type_) && ! var_is_const_value( v))
            sg_printf( sg, "  %s %s;\n", msl_type_name( v->type_), msl_ident( v->name_ ? v->name_ : "g"));
         v = v->chain_;
      } while( v != cu->global_frame_.variables_);
   }
   sg_printf( sg, "};\n");
}

static int has_global_named( struct sl_compilation_unit *cu, const char *name)
{
   struct sl_variable *v = cu->global_frame_.variables_;
   if( ! v)
      return( 0);
   do
   {
      if( v->name_ && ! strcmp( v->name_, name))
         return( 1);
      v = v->chain_;
   } while( v != cu->global_frame_.variables_);
   return( 0);
}

/* Declare the function's locals at the top of the body. The GLSL AST lowers a
 * local declaration to an assignment with the variable held in the function
 * frame, so declaring them up front makes the assignments valid MSL. Parameters
 * arrive in the signature and are skipped. */
static void emit_frame_locals( struct source_gen *sg, struct sl_function *f)
{
   struct sl_variable *v = f->frame_.variables_;

   if( ! v)
      return;
   do
   {
      v = v->chain_;
      if( v && ! v->is_parameter_ && v->name_ && ! var_is_const_value( v))
         sg_printf( sg, "  %s %s;\n", msl_type_name( v->type_), msl_ident( v->name_));
   } while( v != f->frame_.variables_);
}

/* The GLSL AST hoists every local into one function frame, so two locals with
 * the same source name from different GLSL scopes would collide when declared
 * together (NanoVG declares `pt` in several if/else branches). Rename the later
 * ones for the duration of emission; references go through the sl_variable
 * pointer, so the assignments follow. Same trick as the HLSL emitter. */
struct msl_local_rename
{
   struct sl_variable        *v_;
   char                      *old_name_;
   char                      *new_name_;
   struct msl_local_rename   *next_;
};

struct msl_used_name
{
   const char            *name_;
   struct msl_used_name  *next_;
};

static int   msl_name_is_used( struct msl_used_name *u, const char *name)
{
   for( ; u; u = u->next_)
      if( ! strcmp( u->name_, name))
         return( 1);
   return( 0);
}

static int   msl_remember_name( struct msl_used_name **u, const char *name)
{
   struct msl_used_name   *n = (struct msl_used_name *) malloc( sizeof( *n));
   if( ! n)
      return( -1);
   n->name_ = name;
   n->next_ = *u;
   *u = n;
   return( 0);
}

static char   *msl_make_unique_name( const char *name, struct msl_used_name *used)
{
   size_t   n = strlen( name), suffix;

   for( suffix = 2; ; suffix++)
   {
      char     suffix_buf[ 32];
      size_t   slen;
      char    *candidate;

      snprintf( suffix_buf, sizeof( suffix_buf), "_%lu", (unsigned long) suffix);
      slen = strlen( suffix_buf);
      candidate = (char *) malloc( n + slen + 1);
      if( ! candidate)
         return( NULL);
      memcpy( candidate, name, n);
      memcpy( candidate + n, suffix_buf, slen + 1);
      if( ! msl_name_is_used( used, candidate))
         return( candidate);
      free( candidate);
   }
}

static struct msl_local_rename   *msl_rename_locals( struct sl_function *f,
                                                     struct sl_compilation_unit *cu)
{
   struct msl_used_name        *used = NULL;
   struct msl_local_rename     *head = NULL;
   struct sl_variable          *v, *first;
   size_t                       i;

   if( cu && cu->global_frame_.variables_)
   {
      first = cu->global_frame_.variables_;
      v = first;
      do
      {
         v = v->chain_;
         if( v->name_)
            msl_remember_name( &used, v->name_);
      } while( v != first);
   }
   for( i = 0; i < f->num_parameters_; i++)
      if( f->parameters_[ i].name_)
         msl_remember_name( &used, f->parameters_[ i].name_);
   if( f->frame_.variables_)
   {
      first = f->frame_.variables_;
      v = first;
      do
      {
         struct msl_local_rename   *r;
         char                      *unique;

         v = v->chain_;
         if( v->is_parameter_ || ! v->name_)
            continue;
         if( ! msl_name_is_used( used, v->name_))
         {
            msl_remember_name( &used, v->name_);
            continue;
         }
         unique = msl_make_unique_name( v->name_, used);
         if( ! unique)
            continue;
         r = (struct msl_local_rename *) malloc( sizeof( *r));
         if( ! r)
         {
            free( unique);
            continue;
         }
         r->v_ = v;
         r->old_name_ = v->name_;
         r->new_name_ = unique;
         r->next_ = head;
         head = r;
         v->name_ = unique;
         msl_remember_name( &used, unique);
      } while( v != first);
   }
   while( used)
   {
      struct msl_used_name   *next = used->next_;
      free( used);
      used = next;
   }
   return( head);
}

static void   msl_restore_locals( struct msl_local_rename *r)
{
   while( r)
   {
      struct msl_local_rename   *next = r->next_;
      r->v_->name_ = r->old_name_;
      free( r->new_name_);
      free( r);
      r = next;
   }
}

static void emit_main_body( struct source_gen *sg, struct sl_type_base *tb,
                            struct sl_function *main_fn, struct sl_compilation_unit *cu)
{
   struct msl_local_rename   *renames;

   if( ! main_fn || ! main_fn->body_)
      return;
   renames = msl_rename_locals( main_fn, cu);
   emit_frame_locals( sg, main_fn);
   if( main_fn->body_->kind_ == slsk_compound && main_fn->body_->true_branch_)
   {
      const struct sl_stmt *c = main_fn->body_->true_branch_;
      do { emit_stmt( sg, tb, c); c = c->next_; } while( c != main_fn->body_->true_branch_);
   }
   else
      emit_stmt( sg, tb, main_fn->body_);
   msl_restore_locals( renames);
}

/* Emit one user-defined (non-main) function. GLSL helper functions become MSL
 * functions with the same signature. */
static void emit_user_function( struct source_gen *sg, struct sl_type_base *tb,
                                struct sl_compilation_unit *cu, struct sl_function *f)
{
   struct msl_local_rename   *renames;
   size_t                     i;

   /* Uniforms and shader globals live in structs passed to the entry point;
    * helper functions get both as extra leading reference parameters so they can
    * read them (a GLSL helper sees them as globals). */
   sg_printf( sg, "%s %s(constant AexUniforms& u, thread AexGlobals& g",
              msl_type_name( f->return_type_),
              msl_ident( f->name_ ? f->name_ : "fn"));
   for( i = 0; i < f->num_parameters_; i++)
   {
      struct sl_parameter   *p = &f->parameters_[ i];
      sg_printf( sg, ", %s %s", msl_type_name( p->type_),
                 msl_ident( p->name_ ? p->name_ : "p"));
   }
   sg_printf( sg, ") {\n");
   renames = msl_rename_locals( f, cu);
   emit_frame_locals( sg, f);
   if( f->body_ && f->body_->kind_ == slsk_compound && f->body_->true_branch_)
   {
      const struct sl_stmt *c = f->body_->true_branch_;
      do { emit_stmt( sg, tb, c); c = c->next_; } while( c != f->body_->true_branch_);
   }
   else if( f->body_)
      emit_stmt( sg, tb, f->body_);
   msl_restore_locals( renames);
   sg_printf( sg, "}\n");
}

static void emit_user_functions( struct source_gen *sg, struct sl_type_base *tb,
                                 struct sl_compilation_unit *cu)
{
   struct sym   *s = cu->global_scope_.seq_;

   if( ! s)
      return;
   do
   {
      if( s->kind_ == SK_FUNCTION)
      {
         struct sl_function   *fo = s->v_.function_;
         if( fo)
         {
            do
            {
               if( ! fo->is_dump_fn_ && fo->name_ && strcmp( fo->name_, "main") && fo->body_)
                  emit_user_function( sg, tb, cu, fo);
               fo = fo->overload_chain_;
            } while( fo && fo != s->v_.function_);
         }
      }
      s = s->next_;
   } while( s && s != cu->global_scope_.seq_);
}

static int emit_shader_impl( struct source_gen *sg,
                             struct sl_shader *shader,
                             aex_msl_stage_t stage,
                             struct sl_uniform_table *uniform_table)
{
   struct sl_compilation_unit *cu = &shader->cu_;
   struct sl_type_base        *tb = &shader->tb_;
   struct sl_variable         *v;
   int                         attr_idx = 0;
   int                         var_idx = 0;
   struct sl_function         *main_fn = NULL;

   sg_printf( sg, "#include <metal_stdlib>\nusing namespace metal;\n");

   if( emit_uniform_struct( sg, shader, uniform_table))
      return( -1);

   emit_globals_struct( sg, cu);

   sg_printf( sg, "struct AexVSIn {\n");
   if( stage == aex_msl_stage_vertex && cu->global_frame_.variables_)
   {
      v = cu->global_frame_.variables_;
      do
      {
         if( ! skip_prologue_global(v) && var_is_attribute( v) && ! type_is_sampler( v->type_))
            sg_printf( sg, "  %s %s [[attribute(%d)]];\n", msl_type_name( v->type_), msl_ident( v->name_ ? v->name_ : "a"), attr_idx++);
         v = v->chain_;
      } while( v != cu->global_frame_.variables_);
   }
   sg_printf( sg, "};\n");

   sg_printf( sg, "struct AexVaryings {\n");
   sg_printf( sg, "  float4 aex_position [[position]];\n");
   if( cu->global_frame_.variables_)
   {
      v = cu->global_frame_.variables_;
      do
      {
         if( ! skip_prologue_global(v) && var_is_varying( v))
            sg_printf( sg, "  %s %s [[user(loc%d)]];\n", msl_type_name( v->type_), msl_ident( v->name_ ? v->name_ : "v"), var_idx++);
         v = v->chain_;
      } while( v != cu->global_frame_.variables_);
   }
   sg_printf( sg, "};\n");

   /* Helper functions come after AexGlobals (they take `g`) and before main. */
   emit_user_functions( sg, tb, cu);

   main_fn = sl_compilation_unit_find_function( cu, "main");

   if( stage == aex_msl_stage_vertex)
   {
      sg_printf( sg, "vertex AexVaryings aex_vertex_main(AexVSIn in [[stage_in]], constant AexUniforms& u [[buffer(0)]]");
      if( emit_sampler_args( sg, shader, uniform_table))
         return( -1);
      sg_printf( sg, ") {\n");
      sg_printf( sg, "  AexGlobals g;\n");
      sg_printf( sg, "  AexVaryings out;\n");
      g_msl_main_return = "out";
      emit_main_body( sg, tb, main_fn, cu);
      g_msl_main_return = NULL;
      /* GL clip-space Z is [-w, w]; Metal's is [0, w]. Remap so NDC z in [-1,1]
       * maps to [0,1] (the standard GL->Metal depth conversion, as D3D does). */
      sg_printf( sg, "  g.gl_Position.z = (g.gl_Position.z + g.gl_Position.w) * 0.5;\n");
      sg_printf( sg, "  out.aex_position = g.gl_Position;\n");
      if( cu->global_frame_.variables_)
      {
         v = cu->global_frame_.variables_;
         do
         {
            if( ! skip_prologue_global(v) && var_is_varying( v))
               sg_printf( sg, "  out.%s = g.%s;\n", msl_ident( v->name_), msl_ident( v->name_));
            v = v->chain_;
         } while( v != cu->global_frame_.variables_);
      }
      sg_printf( sg, "  return out;\n}\n");
   }
   else
   {
      sg_printf( sg, "fragment float4 aex_fragment_main(AexVaryings in [[stage_in]], constant AexUniforms& u [[buffer(0)]]");
      if( emit_sampler_args( sg, shader, uniform_table))
         return( -1);
      sg_printf( sg, ") {\n");
      sg_printf( sg, "  AexGlobals g;\n");
      if( has_global_named( cu, "gl_FragCoord"))
         sg_printf( sg, "  g.gl_FragCoord = in.aex_position;\n");
      if( cu->global_frame_.variables_)
      {
         v = cu->global_frame_.variables_;
         do
         {
            if( ! skip_prologue_global(v) && var_is_varying( v))
               sg_printf( sg, "  g.%s = in.%s;\n", msl_ident( v->name_), msl_ident( v->name_));
            v = v->chain_;
         } while( v != cu->global_frame_.variables_);
      }
      g_msl_main_return = "g.gl_FragColor";
      emit_main_body( sg, tb, main_fn, cu);
      g_msl_main_return = NULL;
      sg_printf( sg, "  return g.gl_FragColor;\n}\n");
   }

   return( sg->error_ ? -1 : 0);
}

int aex_msl_emit_shader( struct source_gen *sg, struct sl_shader *shader, aex_msl_stage_t stage)
{
   if( ! sg || ! shader) return( -1);
   return( emit_shader_impl( sg, shader, stage, NULL));
}

int aex_msl_emit_program_shader( struct source_gen *sg, struct sl_shader *shader,
                                 aex_msl_stage_t stage, struct sl_uniform_table *uniform_table)
{
   if( ! sg || ! shader) return( -1);
   return( emit_shader_impl( sg, shader, stage, uniform_table));
}

/* Emit into a temporary file and read it back as a malloc'd, NUL-terminated
 * string, the same capture the HLSL emitter uses (source_gen writes to a FILE). */
static int   emit_to_string( struct sl_shader *shader, int is_vertex,
                             struct sl_uniform_table *uniform_table, char **out_msl)
{
   struct source_gen   sg;
   FILE               *fp;
   long                size;
   int                 r;

   *out_msl = NULL;
   fp = tmpfile();
   if( ! fp)
      return( -1);
   sg_init( &sg);
   sg.fp_ = fp;
   r = emit_shader_impl( &sg, shader,
                         is_vertex ? aex_msl_stage_vertex : aex_msl_stage_fragment,
                         uniform_table);
   sg_cleanup( &sg);
   if( r)
   {
      fclose( fp);
      return( -1);
   }

   fflush( fp);
   size = ftell( fp);
   if( size < 0)
   {
      fclose( fp);
      return( -1);
   }
   *out_msl = (char *) malloc((size_t) size + 1);
   if( ! *out_msl)
   {
      fclose( fp);
      return( -1);
   }
   rewind( fp);
   if( fread( *out_msl, 1, (size_t) size, fp) != (size_t) size)
   {
      free( *out_msl);
      *out_msl = NULL;
      fclose( fp);
      return( -1);
   }
   (*out_msl)[ size] = 0;
   fclose( fp);
   return( 0);
}

int aex_msl_translate_shader( struct sl_shader *shader, int is_vertex, char **out_msl)
{
   if( ! shader || ! out_msl) return( -1);
   return( emit_to_string( shader, is_vertex, NULL, out_msl));
}

int aex_msl_translate_program_shader( struct sl_shader *shader, int is_vertex,
                                      struct sl_uniform_table *uniform_table, char **out_msl)
{
   if( ! shader || ! out_msl) return( -1);
   return( emit_to_string( shader, is_vertex, uniform_table, out_msl));
}

int aex_msl_translate( const char *glsl_source, int is_vertex, char **out_msl)
{
   struct sl_shader   sh;
   const char        *srcs[ 1];
   int                r;

   if( ! glsl_source || ! out_msl) return( -1);
   *out_msl = NULL;
   sl_shader_init( &sh);
   sl_shader_set_type( &sh, is_vertex ? SLST_VERTEX_SHADER : SLST_FRAGMENT_SHADER );
   srcs[ 0] = glsl_source;
   if( sl_shader_set_source( &sh, 1, srcs, NULL)) goto fail;
   if( sl_shader_compile( &sh)) goto fail;
   r = aex_msl_translate_shader( &sh, is_vertex, out_msl);
   sl_shader_cleanup( &sh);
   return( r);
fail:
   sl_shader_cleanup( &sh);
   return( -1);
}

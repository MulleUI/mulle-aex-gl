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

/* Modified by Nat: recorded linked shaders at link time and used them for
 * uniform loading so detach/relink keeps valid references; completed the
 * circular program ring when a second program attaches the same shader; reset
 * the link-derived uniform, attribute-routing and attribute-binding state on a
 * relink; rejected a fragment varying that is statically used but not declared
 * in the vertex shader; compared uniform precision between the two shaders; and
 * added sl_program_set_builtin_depth_range(); added `default: break;` to
 * the attribute-binding switches so -Wswitch does not fire (2026). */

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

#ifndef SL_DEFS_H_INCLUDED
#define SL_DEFS_H_INCLUDED
#include "sl_defs.h"
#endif

#ifndef SL_PROGRAM_H_INCLUDED
#define SL_PROGRAM_H_INCLUDED
#include "sl_program.h"
#endif

#ifndef SL_SHADER_H_INCLUDED
#define SL_SHADER_H_INCLUDED
#include "sl_shader.h"
#endif

#ifndef SL_TYPES_H_INCLUDED
#define SL_TYPES_H_INCLUDED
#include "sl_types.h"
#endif

#ifndef REF_RANGE_ALLOCATOR_H_INCLUDED
#define REF_RANGE_ALLOCATOR_H_INCLUDED
#include "ref_range_allocator.h"
#endif

#ifndef SL_UNIFORMS_H_INCLUDED
#define SL_UNIFORMS_H_INCLUDED
#include "sl_uniforms.h"
#endif


void sl_program_init(struct sl_program *prog) {
  sl_info_log_init(&prog->log_);
  primitive_assembly_init(&prog->pa_);
  clipping_stage_init(&prog->cs_);
  fragment_buffer_init(&prog->fragbuf_);

  prog->next_program_using_vertex_shader_ = NULL;
  prog->prev_program_using_vertex_shader_ = NULL;
  prog->vertex_shader_ = NULL;
  prog->next_program_using_fragment_shader_ = NULL;
  prog->prev_program_using_fragment_shader_ = NULL;
  prog->fragment_shader_ = NULL;
  prog->next_program_using_debug_shader_ = NULL;
  prog->prev_program_using_debug_shader_ = NULL;
  prog->debug_shader_ = NULL;
  prog->linked_vertex_shader_ = NULL;
  prog->linked_fragment_shader_ = NULL;
  prog->linked_debug_shader_ = NULL;
  abt_init(&prog->abt_);
  attrib_routing_init(&prog->ar_);
  sl_uniform_table_init(&prog->uniforms_);
  prog->gl_last_link_status_ = 0;
  prog->gl_validate_status_ = 0;
}

void sl_program_cleanup(struct sl_program *prog) {
  sl_info_log_cleanup(&prog->log_);
  primitive_assembly_cleanup(&prog->pa_);
  clipping_stage_cleanup(&prog->cs_);
  fragment_buffer_cleanup(&prog->fragbuf_);
  sl_program_detach_shader(prog, prog->fragment_shader_);
  sl_program_detach_shader(prog, prog->vertex_shader_);
  sl_program_detach_shader(prog, prog->debug_shader_);
  prog->linked_vertex_shader_ = NULL;
  prog->linked_fragment_shader_ = NULL;
  prog->linked_debug_shader_ = NULL;
  abt_cleanup(&prog->abt_);
  attrib_routing_cleanup(&prog->ar_);
  sl_uniform_table_cleanup(&prog->uniforms_);
}

void sl_program_attach_shader(struct sl_program *prog, struct sl_shader *sh) {
  if (!sh) return;
  if (sh->type_ == SLST_VERTEX_SHADER) {
    if (prog->vertex_shader_) sl_program_detach_shader(prog, prog->vertex_shader_);
    if (sh->programs_) {
      /* Insert before the head, keeping the ring intact. Without updating the
       * neighbours the second program using a shader is invisible to the ring,
       * and detaching either program writes into a stale or freed program. */
      prog->next_program_using_vertex_shader_ = sh->programs_;
      prog->prev_program_using_vertex_shader_ = sh->programs_->prev_program_using_vertex_shader_;
      sh->programs_->prev_program_using_vertex_shader_->next_program_using_vertex_shader_ = prog;
      sh->programs_->prev_program_using_vertex_shader_ = prog;
    }
    else {
      sh->programs_ = prog;
      prog->next_program_using_vertex_shader_ = prog->prev_program_using_vertex_shader_ = prog;
    }
    prog->vertex_shader_ = sh;
  }
  else if (sh->type_ == SLST_FRAGMENT_SHADER) {
    if (prog->fragment_shader_) sl_program_detach_shader(prog, prog->fragment_shader_);
    if (sh->programs_) {
      prog->next_program_using_fragment_shader_ = sh->programs_;
      prog->prev_program_using_fragment_shader_ = sh->programs_->prev_program_using_fragment_shader_;
      sh->programs_->prev_program_using_fragment_shader_->next_program_using_fragment_shader_ = prog;
      sh->programs_->prev_program_using_fragment_shader_ = prog;
    }
    else {
      sh->programs_ = prog;
      prog->next_program_using_fragment_shader_ = prog->prev_program_using_fragment_shader_ = prog;
    }
    prog->fragment_shader_ = sh;
  }
  else if (sh->type_ == SLST_DEBUG_SHADER) {
    if (prog->debug_shader_) sl_program_detach_shader(prog, prog->debug_shader_);
    if (sh->programs_) {
      prog->next_program_using_debug_shader_ = sh->programs_;
      prog->prev_program_using_debug_shader_ = sh->programs_->prev_program_using_debug_shader_;
      sh->programs_->prev_program_using_debug_shader_->next_program_using_debug_shader_ = prog;
      sh->programs_->prev_program_using_debug_shader_ = prog;
    }
    else {
      sh->programs_ = prog;
      prog->next_program_using_debug_shader_ = prog->prev_program_using_debug_shader_ = prog;
    }
    prog->debug_shader_ = sh;
  }
  else {
    assert(0 && "Unknown shader type, cannot attach to program.");
  }
}

/* Two declarations of the same uniform are only compatible if their types have
 * the same shape *and* the same precision qualifier on every component: a
 * uniform declared "highp float" in one shader and "mediump float" in the other
 * does not link (OpenGL ES 2.0 4.3.5). sl_are_variables_compatible() compares
 * register allocations, which record the shape but not the precision, so a
 * precision conflict slips past it. Storage and parameter qualifiers are not
 * compared: both sides are uniforms by the time this runs, and varyings have a
 * laxer rule of their own (a varying may be declared at different precisions in
 * the two shaders and still link). */
static int sl_types_have_same_precision(const struct sl_type *a, const struct sl_type *b) {
  if (a == b) return 1;
  if (!a || !b) return 0;

  int precision_mask = SL_TYPE_QUALIFIER_HIGH_PRECISION |
                       SL_TYPE_QUALIFIER_MEDIUM_PRECISION |
                       SL_TYPE_QUALIFIER_LOW_PRECISION;
  if ((sl_type_qualifiers(a) & precision_mask) !=
      (sl_type_qualifiers(b) & precision_mask)) {
    return 0;
  }

  a = sl_type_unqualified(a);
  b = sl_type_unqualified(b);
  if (a->kind_ != b->kind_) return 0;

  switch (a->kind_) {
    case sltk_array:
      if (a->array_size_ != b->array_size_) return 0;
      return sl_types_have_same_precision(a->derived_type_, b->derived_type_);
    case sltk_struct: {
      struct sl_type_field *af = a->fields_;
      struct sl_type_field *bf = b->fields_;
      if (!af || !bf) return af == bf;
      do {
        if (!sl_types_have_same_precision(af->type_, bf->type_)) return 0;
        af = af->chain_;
        bf = bf->chain_;
      } while ((af != a->fields_) && (bf != b->fields_));
      /* Both chains must have wrapped at the same time; if they did not, one
       * structure has more fields than the other. */
      return (af == a->fields_) && (bf == b->fields_);
    }
    default:
      return 1;
  }
}

static int sl_program_num_attribs_for_var(struct sl_variable *v) {
  if (!v) return 0;
  struct sl_type *t = sl_type_unqualified(v->type_);
  int num_attribs_needed = 0;
  switch (t->kind_) {
    case sltk_float:
    case sltk_vec2:
    case sltk_vec3:
    case sltk_vec4:
      num_attribs_needed = 1;
      break;
    /* For matrices, each column is an attribute */
    case sltk_mat2:
      num_attribs_needed = 2;
      break;
    case sltk_mat3:
      num_attribs_needed = 3;
      break;
    case sltk_mat4:
      num_attribs_needed = 4;
      break;
    default:
      /* Cannot bind to attribute that's not float, vec2, vec3, vec4, mat2, mat3, mat4 (see GLSL v1 page 30 4.3.3. Attribute) */
      num_attribs_needed = 0;
      break;
  }
  return num_attribs_needed;
}

void sl_program_detach_shader(struct sl_program *prog, struct sl_shader *sh) {
  if (!sh) return;
  if (sh == prog->vertex_shader_) {
    if (prog->next_program_using_vertex_shader_ == prog) {
      sh->programs_ = NULL;
    }
    else {
      if (sh->programs_ == prog) sh->programs_ = prog->next_program_using_vertex_shader_;
      prog->next_program_using_vertex_shader_->prev_program_using_vertex_shader_ = prog->prev_program_using_vertex_shader_;
      prog->prev_program_using_vertex_shader_->next_program_using_vertex_shader_ = prog->next_program_using_vertex_shader_;
    }
    prog->next_program_using_vertex_shader_ = prog->prev_program_using_vertex_shader_ = NULL;
    prog->vertex_shader_ = NULL;
  }
  else if (sh == prog->fragment_shader_) {
    assert(sh == prog->fragment_shader_);
    if (prog->next_program_using_fragment_shader_ == prog) {
      sh->programs_ = NULL;
    }
    else {
      if (sh->programs_ == prog) sh->programs_ = prog->next_program_using_fragment_shader_;
      prog->next_program_using_fragment_shader_->prev_program_using_fragment_shader_ = prog->prev_program_using_fragment_shader_;
      prog->prev_program_using_fragment_shader_->next_program_using_fragment_shader_ = prog->next_program_using_fragment_shader_;
    }
    prog->next_program_using_fragment_shader_ = prog->prev_program_using_fragment_shader_ = NULL;
    prog->fragment_shader_ = NULL;
  }
  else /* (sh == prog->debug_shader_) */ {
    assert(sh == prog->debug_shader_);
    if (prog->next_program_using_debug_shader_ == prog) {
      sh->programs_ = NULL;
    }
    else {
      if (sh->programs_ == prog) sh->programs_ = prog->next_program_using_debug_shader_;
      prog->next_program_using_debug_shader_->prev_program_using_debug_shader_ = prog->prev_program_using_debug_shader_;
      prog->prev_program_using_debug_shader_->next_program_using_debug_shader_ = prog->next_program_using_debug_shader_;
    }
    prog->next_program_using_debug_shader_ = prog->prev_program_using_debug_shader_ = NULL;
    prog->debug_shader_ = NULL;
  }
}

int sl_program_link(struct sl_program *prog) {
  int r;

  prog->gl_last_link_status_ = 0;
  prog->gl_validate_status_ = 0;

  if (!prog) return SL_ERR_INVALID_ARG;
  int fail_invalid_arg = 0;
  if (!prog->debug_shader_) {
    if (!prog->vertex_shader_) {
      dx_error(&prog->log_.dx_, "Program has no vertex shader attached\n");
      fail_invalid_arg = 1;
    }
    else if (!prog->vertex_shader_->gl_last_compile_status_) {
      dx_error(&prog->log_.dx_, "Program's vertex shader has not successfully been compiled\n");
      fail_invalid_arg = 1;
    }
    if (!prog->fragment_shader_) {
      dx_error(&prog->log_.dx_, "Program has no fragment shader attached\n");
      fail_invalid_arg = 1;
    }
    else if (!prog->fragment_shader_->gl_last_compile_status_) {
      dx_error(&prog->log_.dx_, "Program's fragment shader has not successfully been compiled\n");
      fail_invalid_arg = 1;
    }
  }
  else {
    /* Have a debug shader, special case */
    if (!prog->debug_shader_->gl_last_compile_status_) {
      dx_error(&prog->log_.dx_, "Program's debug shader has not successfully been compiled\n");
      fail_invalid_arg = 1;
    }
  }
  if (fail_invalid_arg) {
    return SL_ERR_INVALID_ARG;
  }

  /* A program can be linked more than once (glLinkProgram after recompiling an
   * attached shader). Discard the state derived by a previous link first: the
   * uniform table and attribute routings would otherwise be appended to, and
   * would still point into the previous (now replaced) compilation units.
   * Deliberately kept: the attrib_binding_table, because it also holds the
   * application's glBindAttribLocation() bindings, which survive relinking. */
  sl_uniform_table_cleanup(&prog->uniforms_);
  sl_uniform_table_init(&prog->uniforms_);
  attrib_routing_cleanup(&prog->ar_);
  attrib_routing_init(&prog->ar_);

  /* The binding table outlives the link, but the link-derived state in it does
   * not: var_ points into the vertex shader's compilation unit (the shaders
   * may since have been detached, and their names deleted), and active_index_
   * is only correct for the program that was just linked. Clearing both makes
   * "var_ != NULL" mean "active attribute of the current link", and keeps
   * glGetAttribLocation() from reporting a stale location for an attribute that
   * is no longer in the program. The application's bound_index_ is untouched. */
  struct sl_variable *v, *fv;
  struct attrib_binding *ab;
  ab = prog->abt_.seq_;
  if (ab) {
    do {
      ab->var_ = NULL;
      ab->active_index_ = -1;
      ab = ab->next_;
    } while (ab != prog->abt_.seq_);
  }

  struct ref_range_allocator rra;
  ref_range_allocator_init(&rra);

  /* First run through all manually bound attributes and lock their ranges */
  if (prog->vertex_shader_ && prog->fragment_shader_) {
    /* note that attributes and varyings won't work in debug shaders */

    ab = prog->abt_.seq_;
    if (ab) {
      do {
        if (ab->bound_index_ != -1) {
          /* Have a bound index, lock that range and set it as the active index */
          struct sym *s = aex_st_find(&prog->vertex_shader_->cu_.global_scope_, ab->name_, ab->name_len_);
          if (s && s->kind_ == SK_VARIABLE) {
            struct sl_variable *v;
            v = s->v_.variable_;
            assert(v);
            int qualifier = sl_type_qualifiers(v->type_);
            if (qualifier & SL_TYPE_QUALIFIER_ATTRIBUTE) {
              int num_attribs_needed = sl_program_num_attribs_for_var(v);
              if (!num_attribs_needed) {
                /* Cannot bind to this type, compiler should have issued an error and we 
                 * shouldn't be getting this far.. */
                ref_range_allocator_cleanup(&rra);
                return SL_ERR_INTERNAL;
              }
              if (ab->bound_index_ < 0) {
                ref_range_allocator_cleanup(&rra);
                return SL_ERR_INVALID_ARG;
              }
              if (ref_range_mark_range_allocated(&rra, (uintptr_t)ab->bound_index_, (uintptr_t)ab->bound_index_ + num_attribs_needed)) {
                /* Should always succeed unless it could not get the memory */
                ref_range_allocator_cleanup(&rra);
                return SL_ERR_NO_MEM;
              }
              ab->active_index_ = ab->bound_index_;
              ab->var_ = v;
            }
          }
        }

        ab = ab->next_;
      } while (ab != prog->abt_.seq_);
    }

    /* Next, run through all attributes that have not yet been bound to any range, this is the
     * complement to the loop above, however, we cannot join loops as we don't want allocations
     * to overlap bound attributes */
    v = prog->vertex_shader_->cu_.global_frame_.variables_;
    if (v) {
      do {
        v = v->chain_;

        int qualifiers = sl_type_qualifiers(v->type_);
        if (qualifiers & SL_TYPE_QUALIFIER_ATTRIBUTE) {
          attrib_binding_table_result_t abtr;
          struct attrib_binding *ab = NULL;
          abtr = abt_find_or_insert(&prog->abt_, v->name_, strlen(v->name_), &ab);
          if (abtr == ABT_NOMEM) {
            ref_range_allocator_cleanup(&rra);
            return SL_ERR_NO_MEM;
          }
          assert(ab && "no other return code should lead to failure");
          if (ab->bound_index_ == -1) {
            /* No bound index, so we have to find one */
            int num_attribs_needed = sl_program_num_attribs_for_var(v);
            if (!num_attribs_needed) {
              /* invalid type for use as attribute, compiler should already have issued an error */
              return SL_ERR_INTERNAL;
            }
            uintptr_t base_of_range = 0;
            if (ref_range_alloc(&rra, (uintptr_t)num_attribs_needed, &base_of_range)) {
              ref_range_allocator_cleanup(&rra);
              return SL_ERR_NO_MEM;
            }
            if (base_of_range > INT_MAX) {
              return SL_ERR_OVERFLOW;
            }
            ab->active_index_ = (int)base_of_range;
            ab->var_ = v;
          }
          else {
            /* already locked in the loop above.. */
          }
        }
      } while (v != prog->vertex_shader_->cu_.global_frame_.variables_);
    }

    /* Allocate and route varyings */
    fv = prog->fragment_shader_->cu_.global_frame_.variables_;
    if (fv) {
      do {
        fv = fv->chain_;

        int qualifiers = sl_type_qualifiers(fv->type_);
        if (qualifiers & SL_TYPE_QUALIFIER_VARYING) {
          /* Varying on the side of the fragment shader, if we can find a varying of the
           * same name (and type) on the side of the vertex shader, we can route. */
          struct sl_variable *vv = sl_compilation_unit_find_variable(&prog->vertex_shader_->cu_, fv->name_);
          if (vv) {
            int vv_qualifiers = sl_type_qualifiers(vv->type_);
            if (vv_qualifiers & SL_TYPE_QUALIFIER_VARYING) {
              /* Have matching varying on the vertex shader side, and it is also a varying, route. */
              if (!sl_are_variables_compatible(vv, fv)) {
                dx_error(&prog->log_.dx_, "Incompatible types for \"%s\" varyings", vv->name_);
                return SL_ERR_INVALID_ARG;
              }
              else {
                r = attrib_routing_add_variables(&prog->ar_, fv, vv);
                if (r) {
                  dx_error(&prog->log_.dx_, "Failed adding \"%s\" varyings", vv->name_);
                  return r;
                }
              }
            }
          }
          else if (fv->is_statically_used_) {
            /* A varying declared in the fragment shader must also be declared in
             * the vertex shader if the fragment shader statically uses it; an
             * unused one may be declared on only one side (GLSL ES 1.00 4.5.3).
             * deqp's linkage.varying_1 leaves the fragment varying unused and
             * expects a successful link, linkage.varying_illegal_usage_1 uses it
             * and expects the link to fail. */
            dx_error(&prog->log_.dx_, "Varying \"%s\" is used in the fragment shader but not declared in the vertex shader", fv->name_);
            return SL_ERR_INVALID_ARG;
          }
        }
      } while (fv != prog->fragment_shader_->cu_.global_frame_.variables_);
    }
  }

  /* Run through all variables in all the shaders, check if they are uniforms.
   * If they are, we need to add these uniforms to the program's uniform table
   * so the front-end can set them. */
  if (prog->vertex_shader_) {
    v = prog->vertex_shader_->cu_.global_frame_.variables_;
    if (v) {
      do {
        v = v->chain_;

        int qualifiers = sl_type_qualifiers(v->type_);
        if (qualifiers & SL_TYPE_QUALIFIER_UNIFORM) {
          /* Locate the fragment_shader equivalent (the uniform might appear in both shaders..) */
          struct sl_variable *fv = sl_compilation_unit_find_variable(&prog->fragment_shader_->cu_, v->name_);

          if (fv) {
            int fv_qualifiers = sl_type_qualifiers(fv->type_);
            if (!(fv_qualifiers & SL_TYPE_QUALIFIER_UNIFORM)) {
              /* Fragment shader variable of the same name is not a uniform, discard. */
              fv = NULL;
            }
            else if (!sl_types_have_same_precision(v->type_, fv->type_)) {
              /* A uniform declared in both shaders must be declared the same in
               * both, precision included (GLSL ES 1.00 4.3.5). The register
               * allocation comparison behind sl_uniform_table_add_uniform()
               * catches a shape difference but not a precision one. */
              dx_error(&prog->log_.dx_, "Uniform \"%s\" is declared with incompatible types", v->name_);
              return SL_ERR_INVALID_ARG;
            }
          }
          struct sl_uniform *new_uniform = NULL;
          r = sl_uniform_table_add_uniform(&prog->uniforms_, &new_uniform, v, fv, NULL);
          if (r) return r;
        }
      } while (v != prog->vertex_shader_->cu_.global_frame_.variables_);
    }
  }

  /* We just added all uniforms in the vertex shader, and if there was an identical uniform
   * in the fragment shader, they're both linked up to the same uniform.
   * What remains is to add the uniforms that are in the fragment shader but do not appear
   * in the vertex shader */
  if (prog->fragment_shader_) {
    fv = prog->fragment_shader_->cu_.global_frame_.variables_;
    if (fv) {
      do {
        fv = fv->chain_;

        int qualifiers = sl_type_qualifiers(fv->type_);
        if (qualifiers & SL_TYPE_QUALIFIER_UNIFORM) {
          /* Locate the vertex_shader equivalent */
          struct sl_variable *v = sl_compilation_unit_find_variable(&prog->vertex_shader_->cu_, fv->name_);
          if (v) {
            int v_qualifiers = sl_type_qualifiers(v->type_);
            if (v_qualifiers & SL_TYPE_QUALIFIER_UNIFORM) {
              /* Fragment shader uniform was already added as a uniform as part of the vertex shader, discard
               * it from consideration here. */
              continue;
            }
          }
          /* Fragment shader uniform has no vertex shader counterpart and still needs to be added as uniform. */
          struct sl_uniform *new_uniform = NULL;
          r = sl_uniform_table_add_uniform(&prog->uniforms_, &new_uniform, NULL, fv, NULL);
          if (r) return r;
        }
      } while (fv != prog->fragment_shader_->cu_.global_frame_.variables_);
    }
  }

  /* If there are uniforms in the debug shader, they'll be the only uniform around (as debug shaders
   * exist in isolation from any other shader.) */
  if (prog->debug_shader_) {
    v = prog->debug_shader_->cu_.global_frame_.variables_;
    if (v) {
      do {
        v = v->chain_;

        int qualifiers = sl_type_qualifiers(v->type_);
        if (qualifiers & SL_TYPE_QUALIFIER_UNIFORM) {
          struct sl_uniform *new_uniform = NULL;
          r = sl_uniform_table_add_uniform(&prog->uniforms_, &new_uniform, NULL, NULL, v);
          if (r) return r;
        }
      } while (v != prog->debug_shader_->cu_.global_frame_.variables_);
    }
  }

  /* We now allocate the various buffers that do not rely on the user-defined attributes. */
  if (clipping_stage_alloc_varyings(&prog->cs_, prog->ar_.num_attribs_routed_) ||
      fragment_buffer_alloc_buffers(&prog->fragbuf_)) {
    dx_no_memory(&prog->log_.dx_);
    return SL_ERR_NO_MEM;
  }

  /* Allocate register banks */
  r = 0;
  if (prog->vertex_shader_) {
    r = r ? r : sl_exec_prep(&prog->vertex_shader_->exec_, &prog->vertex_shader_->cu_);
    r = r ? r : sl_exec_allocate_registers_by_slab(&prog->vertex_shader_->exec_, SL_EXEC_CHAIN_MAX_NUM_ROWS);
  }
  if (prog->fragment_shader_) {
    r = r ? r : sl_exec_prep(&prog->fragment_shader_->exec_, &prog->fragment_shader_->cu_);
    r = r ? r : sl_exec_allocate_registers_by_slab(&prog->fragment_shader_->exec_, SL_EXEC_CHAIN_MAX_NUM_ROWS);
  }
  if (prog->debug_shader_) {
    r = r ? r : sl_exec_prep(&prog->debug_shader_->exec_, &prog->debug_shader_->cu_);
    r = r ? r : sl_exec_allocate_registers_by_slab(&prog->debug_shader_->exec_, SL_EXEC_CHAIN_MAX_NUM_ROWS);
  }
  if (r) return r;

  /* Reset primitive assembly as we'll be (re)building the columns */
  primitive_assembly_reset(&prog->pa_);

  /* All attribute variables have a corresponding attrib_binding in prog->abt_, furthermore,
   * they all have an appropriately configured active_index_.
   * Note that there still may be attrib_bindings with no corresponding sl_variable, these
   * should be skipped (they are attributes bound with no source equivalent.) */
  ab = prog->abt_.seq_;
  if (ab) {
    do {
      if (ab->var_) {
        struct sl_variable *v = ab->var_;
        switch (v->reg_alloc_.kind_) {
          case slrak_void:
          case slrak_array:
          case slrak_struct:
            /* Cannot handle these .. */
            dx_error(&prog->log_.dx_, "Cannot bind attribute variable \"%s\" due to incorrect type.", v->name_);
            return SL_ERR_INVALID_ARG;
          case slrak_float:
          case slrak_vec2:
          case slrak_vec3:
          case slrak_vec4:
          case slrak_mat2:
          case slrak_mat3:
          case slrak_mat4: {
            size_t num_attribs = 1;
            size_t num_components = 1;
            switch (v->reg_alloc_.kind_) {
              case slrak_float:
                num_attribs = 1;
                num_components = 1;
                break;
              case slrak_vec2:
                num_attribs = 1;
                num_components = 2;
                break;
              case slrak_vec3:
                num_attribs = 1;
                num_components = 3;
                break;
              case slrak_vec4:
                num_attribs = 1;
                num_components = 4;
                break;
              case slrak_mat2:
                num_attribs = 2;
                num_components = 2;
                break;
              case slrak_mat3:
                num_attribs = 3;
                num_components = 3;
                break;
              case slrak_mat4:
                num_attribs = 4;
                num_components = 4;
                break;
              default: break;
            }
            size_t attrib_index;
            for (attrib_index = 0; attrib_index < num_attribs; ++attrib_index) {
              size_t component_index;
              for (component_index = 0; component_index < num_components; ++component_index) {
                int column_index;
                /* We're adding a column for primitive assembly to reflect fetching this attribute. */
                column_index = primitive_assembly_add_column(&prog->pa_, PADT_FLOAT, (int)(ab->active_index_ + attrib_index), (int)component_index, v->reg_alloc_.v_.regs_[component_index + num_components * attrib_index]);
                if (column_index < 0) {
                  dx_no_memory(&prog->log_.dx_);
                }
              }
            }
            break;
          }
          case slrak_int:
          case slrak_ivec2:
          case slrak_ivec3:
          case slrak_ivec4:
            dx_error(&prog->log_.dx_, "Integer types in primitive assembly for attribute binding not supported");
            break;
          case slrak_bool:
          case slrak_bvec2:
          case slrak_bvec3:
          case slrak_bvec4:
            dx_error(&prog->log_.dx_, "Boolean types in primitive assembly for attribute binding not supported");
            break;
          default: break;
        }
      }

      ab = ab->next_;
    } while (ab != prog->abt_.seq_);
  }

  /* Done with allocator for attribute indices, clean up */
  ref_range_allocator_cleanup(&rra);

  /* The linked executable now refers to these shaders, independent of whether
   * they remain attached to the program. */
  prog->linked_vertex_shader_ = prog->vertex_shader_;
  prog->linked_fragment_shader_ = prog->fragment_shader_;
  prog->linked_debug_shader_ = prog->debug_shader_;

  prog->gl_last_link_status_ = 1;

  return 0;
}

int sl_program_load_uniform_for_execution(struct sl_program *prog, struct sl_uniform *u,
                                          size_t loading_table_size,
                                          void **sampler_2D_uniform_loading_table,
                                          void **sampler_Cube_uniform_loading_table) {
  struct { struct sl_variable *v_;
           struct sl_shader *s_;
  } vs[] = {
    { u->vertex_variable_, prog->linked_vertex_shader_ },
    { u->fragment_variable_, prog->linked_fragment_shader_ }
  };
  size_t n;
  int r;
  for (n = 0; n < (sizeof(vs) / sizeof(*vs)); ++n) {
    size_t num_bytes_consumed;
    if (!vs[n].s_ || !vs[n].v_) continue;
    r = sl_uniform_load_ra_for_execution(&vs[n].s_->exec_, u->slab_, 0, 0, &num_bytes_consumed, &vs[n].v_->reg_alloc_,
                                         loading_table_size, sampler_2D_uniform_loading_table, sampler_Cube_uniform_loading_table);
    if (r) return r;
  }
  return 0;
}

int sl_program_load_uniforms_for_execution(struct sl_program *prog,
                                           size_t loading_table_size,
                                           void **sampler_2D_uniform_loading_table,
                                           void **sampler_Cube_uniform_loading_table) {
  int r;
  struct sl_uniform *u;
  u = prog->uniforms_.uniforms_;
  if (u) {
    do {
      u = u->chain_;

      r = sl_program_load_uniform_for_execution(prog, u, loading_table_size, sampler_2D_uniform_loading_table, sampler_Cube_uniform_loading_table);
      if (r) return r;

    } while (u != prog->uniforms_.uniforms_);
  }

  return 0;
}

int sl_program_set_builtin_depth_range(struct sl_program *prog, float near, float far) {
  /* gl_DepthRange has no glUniform* entry point; its value is glDepthRangef()
   * state. The struct is a uniform like any other, so the state goes straight
   * into its slab, which sl_program_load_uniforms_for_execution() copies to the
   * shader's registers at draw time. A program that never reads gl_DepthRange
   * has no such uniform and is left untouched. */
  static const char *field_names[3] = {
    "gl_DepthRange.near", "gl_DepthRange.far", "gl_DepthRange.diff"
  };
  float field_values[3];
  int n;
  field_values[0] = near;
  field_values[1] = far;
  field_values[2] = far - near;
  for (n = 0; n < 3; ++n) {
    size_t location;
    int r;
    r = sl_uniform_get_named_location(&prog->uniforms_, field_names[n], &location);
    if (r == SL_ERR_INVALID_ARG) {
      /* No gl_DepthRange in this program. */
      return 0;
    }
    if (r) return r;
    void *mem = NULL;
    sl_reg_alloc_kind_t location_type = slrak_void;
    r = sl_uniform_get_location_info(&prog->uniforms_, location, &mem, &location_type, NULL, NULL, NULL, NULL);
    if (r) return r;
    if (location_type != slrak_float) return SL_ERR_INVALID_ARG;
    if (mem) *(float *)mem = field_values[n];
  }
  return 0;
}

int sl_program_set_attrib_binding_index(struct sl_program *prog, const char *name, int index) {
  attrib_binding_table_result_t abtr;
  struct attrib_binding *ab;
  abtr = abt_find_or_insert(&prog->abt_, name, strlen(name), &ab);
  if (abtr == ABT_NOMEM) {
    dx_no_memory(&prog->log_.dx_);
    return SL_ERR_NO_MEM;
  }
  else if ((abtr != ABT_OK) && (abtr != ABT_DUPLICATE)) {
    assert(0 && "Not expecting any other return values");
    dx_error(&prog->log_.dx_, "unexpected internal error");
    return SL_ERR_INTERNAL;
  }
  ab->bound_index_ = index;

  return SL_ERR_OK;
}

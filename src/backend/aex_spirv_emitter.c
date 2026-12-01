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
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#include "sl_types.h"
#include "sl_expr.h"
#include "sl_stmt.h"
#include "sl_frame.h"
#include "sl_shader.h"
#include "sl_compilation_unit.h"
#include "sym_table.h"
#include "sl_expr_temp.h"
#include "sl_uniforms.h"
#include "sl_reg_alloc.h"
#include "aex_spirv_emitter.h"

/* The SPIR-V emitter: AST -> SPIR-V 1.0 binary.
 *
 * Vulkan takes SPIR-V binary, so this is a code generator (not the HLSL
 * emitter's pretty-printer). It builds an SSA-free instruction stream where
 * every local/global is an OpVariable and every read/write is OpLoad/OpStore
 * (exactly what glslang emits for locals), which keeps it simple and correct for
 * straight-line and simple-if shaders.
 *
 * Binding model (matches the D3D11 backend, so the CPU side is shared):
 *  - Uniforms: one block, set 0 binding 0; members in uniform-table location
 *    order, Offset = slot*16 (the analogue of cbuffer b0).
 *  - Samplers: combined image samplers, set 0 binding 1 + sampler index (the
 *    index among the program's samplers in location order, matching the MSL
 *    emitter's texture slot).
 *  - Attributes (vertex in) and varyings (vertex out / frag in): Location =
 *    declaration order.
 *  - gl_Position: BuiltIn Position output; gl_FragColor: Location 0 output.
 *
 * Scope: the GLSL ES 1.00 subset NanoVG and the suite use. Anything else returns
 * -1 so the caller declines to software.
 */

#define SPV_MAGIC 0x07230203u
#define SPV_VERSION_1_0 0x00010000u

#define OpUndef 1u
#define OpName 5u
#define OpExtInstImport 11u
#define OpExtInst 12u
#define OpMemoryModel 14u
#define OpEntryPoint 15u
#define OpExecutionMode 16u
#define OpCapability 17u
#define OpTypeVoid 19u
#define OpTypeBool 20u
#define OpTypeInt 21u
#define OpTypeFloat 22u
#define OpTypeVector 23u
#define OpTypeMatrix 24u
#define OpTypeImage 25u
#define OpTypeSampledImage 27u
#define OpTypeArray 28u
#define OpTypeStruct 30u
#define OpTypePointer 32u
#define OpTypeFunction 33u
#define OpConstant 43u
#define OpFunction 54u
#define OpFunctionParameter 55u
#define OpFunctionEnd 56u
#define OpFunctionCall 57u
#define OpVariable 59u
#define OpLoad 61u
#define OpStore 62u
#define OpAccessChain 65u
#define OpDecorate 71u
#define OpMemberDecorate 72u
#define OpCompositeConstruct 80u
#define OpCompositeExtract 81u
#define OpCompositeInsert 82u
#define OpImageSampleImplicitLod 87u
#define OpSNegate 126u
#define OpConvertFToS 110u
#define OpConvertSToF 111u
#define OpFNegate 127u
#define OpIAdd 128u
#define OpFAdd 129u
#define OpISub 130u
#define OpFSub 131u
#define OpIMul 132u
#define OpFMul 133u
#define OpSDiv 135u
#define OpFDiv 136u
#define OpVectorTimesScalar 142u
#define OpMatrixTimesScalar 143u
#define OpVectorTimesMatrix 144u
#define OpMatrixTimesVector 145u
#define OpMatrixTimesMatrix 146u
#define OpLogicalOr 166u
#define OpLogicalAnd 167u
#define OpLogicalNot 168u
#define OpIEqual 170u
#define OpINotEqual 171u
#define OpSLessThan 177u
#define OpSGreaterThan 173u
#define OpSLessThanEqual 179u
#define OpSGreaterThanEqual 175u
#define OpFOrdEqual 180u
#define OpFUnordNotEqual 191u
#define OpFOrdLessThan 184u
#define OpFOrdGreaterThan 186u
#define OpFOrdLessThanEqual 188u
#define OpFOrdGreaterThanEqual 190u
#define OpSelect 169u
#define OpPhi 245u
#define OpLoopMerge 246u
#define OpSelectionMerge 247u
#define OpLabel 248u
#define OpBranch 249u
#define OpBranchConditional 250u
#define OpDPdx 207u
#define OpDPdy 208u
#define OpFwidth 209u
#define OpKill 252u
#define OpReturn 253u
#define OpReturnValue 254u

#define CapabilityShader 1u
#define StorageClassUniformConstant 0u
#define StorageClassInput 1u
#define StorageClassUniform 2u
#define StorageClassOutput 3u
#define StorageClassFunction 7u
#define ExecutionModelVertex 0u
#define ExecutionModelFragment 4u
#define ExecutionModeOriginUpperLeft 7u
#define DecorationBlock 2u
#define DecorationColMajor 5u
#define DecorationArrayStride 6u
#define DecorationMatrixStride 7u
#define DecorationBuiltIn 11u
#define DecorationLocation 30u
#define DecorationBinding 33u
#define DecorationDescriptorSet 34u
#define DecorationOffset 35u
#define BuiltInPosition 0u
#define BuiltInFragCoord 15u
#define BuiltInFrontFacing 17u

/* -------------------------------------------------------------------------
 * Sectioned word buffers.
 * ------------------------------------------------------------------------- */

struct spv_words {
  uint32_t *w_;
  size_t n_;
  size_t cap_;
};

static int spv_reserve(struct spv_words *s, size_t n) {
  if (s->n_ + n > s->cap_) {
    size_t cap = s->cap_ ? s->cap_ : 64;
    uint32_t *p;
    while (cap < s->n_ + n) cap *= 2;
    p = (uint32_t *) realloc(s->w_, cap * sizeof(uint32_t));
    if (!p) return -1;
    s->w_ = p;
    s->cap_ = cap;
  }
  return 0;
}

static int spv_emit(struct spv_words *s, uint16_t opcode, const uint32_t *ops, size_t nops) {
  if (spv_reserve(s, 1 + nops)) return -1;
  s->w_[s->n_++] = (uint32_t) (((1 + nops) << 16) | opcode);
  if (nops) memcpy(s->w_ + s->n_, ops, nops * sizeof(uint32_t));
  s->n_ += nops;
  return 0;
}

static size_t spv_str_words(const char *str, uint32_t *out, size_t max_words) {
  size_t len = strlen(str) + 1;
  size_t words = (len + 3) / 4;
  if (words > max_words) words = max_words;
  memset(out, 0, words * sizeof(uint32_t));
  memcpy(out, str, len < words * 4 ? len : words * 4);
  return words;
}

static void spv_name(struct spv_words *dbg, uint32_t id, const char *name) {
  uint32_t nops[1 + 16];
  size_t nw;
  if (!name) return;
  nw = spv_str_words(name, nops + 1, 16);
  nops[0] = id;
  spv_emit(dbg, OpName, nops, 1 + nw);
}

/* -------------------------------------------------------------------------
 * Emitter context.
 * ------------------------------------------------------------------------- */

#define SPV_MAX_IO 32

struct spv_var {
  struct sl_variable *v;
  uint32_t id;
  uint32_t ptr_type;
  uint32_t value_type;
  int storage;
};

struct spv_ctx {
  struct spv_words caps_, exts_, memmodel_, entry_, execmode_, debug_, annot_, types_, func_;
  uint32_t next_id_;
  int error_;
  uint32_t t_void_, t_bool_, t_float_, t_int_, t_uint_;
  uint32_t t_fn_void_;
  uint32_t glsl450_;
  uint32_t c_int_0_, c_int_1_;
  uint32_t t_uniform_struct_;
  uint32_t uniform_var_;
  int num_uniform_members_;
  struct spv_var attrs_[SPV_MAX_IO];
  int num_attrs_;
  struct spv_var vary_out_[SPV_MAX_IO];
  struct spv_var vary_in_[SPV_MAX_IO];
  int num_varyings_;
  uint32_t position_var_;
  uint32_t fragcolor_var_;
  uint32_t fragcoord_var_;
  uint32_t frontfacing_var_;
  struct spv_var samplers_[SPV_MAX_IO];
  int num_samplers_;
  uint32_t interface_ids_[SPV_MAX_IO * 3];
  int num_interface_;
  struct spv_var locals_[256];
  int num_locals_;
  struct sl_type_base *tb_;
  struct sl_uniform_table *ut_;

  /* Type dedup cache: SPIR-V forbids duplicate type declarations, so every
   * distinct (kind, a, b) maps to one id. */
  struct { int kind; uint32_t a, b, id; } tcache_[512];
  int num_tcache_;

  /* Uniform block member names + types (for the standalone, no-table path). */
  struct { char name[256]; uint32_t type; } umembers_[256];
  int num_umembers_;

  /* Uniform arrays: base name -> block member index, element count, element type.
   * The block member is an OpTypeArray covering all elements. */
  struct { char base[256]; int member_index; int array_size; uint32_t elem_type; } uarrays_[16];
  int num_uarrays_;

  /* User-defined functions: emitted ids, keyed by sl_function pointer. */
  struct { struct sl_function *fn; uint32_t id; } funcs_[64];
  int num_funcs_;
};

static uint32_t tcache_lookup(struct spv_ctx *c, int kind, uint32_t a, uint32_t b) {
  int i;
  for (i = 0; i < c->num_tcache_; i++)
    if (c->tcache_[i].kind == kind && c->tcache_[i].a == a && c->tcache_[i].b == b)
      return c->tcache_[i].id;
  return 0;
}
static void tcache_add(struct spv_ctx *c, int kind, uint32_t a, uint32_t b, uint32_t id) {
  if (c->num_tcache_ < 512) {
    c->tcache_[c->num_tcache_].kind = kind;
    c->tcache_[c->num_tcache_].a = a;
    c->tcache_[c->num_tcache_].b = b;
    c->tcache_[c->num_tcache_].id = id;
    c->num_tcache_++;
  }
}

static uint32_t spv_id(struct spv_ctx *c) { return c->next_id_++; }

/* ---- type emission ---- */
static uint32_t spv_type_void(struct spv_ctx *c) {
  if (!c->t_void_) { uint32_t id = spv_id(c); c->t_void_ = id; spv_emit(&c->types_, OpTypeVoid, (uint32_t[]){id}, 1); }
  return c->t_void_;
}
static uint32_t spv_type_bool(struct spv_ctx *c) {
  if (!c->t_bool_) { uint32_t id = spv_id(c); c->t_bool_ = id; spv_emit(&c->types_, OpTypeBool, (uint32_t[]){id}, 1); }
  return c->t_bool_;
}
static uint32_t spv_type_float(struct spv_ctx *c) {
  if (!c->t_float_) { uint32_t id = spv_id(c); c->t_float_ = id; spv_emit(&c->types_, OpTypeFloat, (uint32_t[]){id, 32}, 2); }
  return c->t_float_;
}
static uint32_t spv_type_int(struct spv_ctx *c) {
  if (!c->t_int_) { uint32_t id = spv_id(c); c->t_int_ = id; spv_emit(&c->types_, OpTypeInt, (uint32_t[]){id, 32, 1}, 3); }
  return c->t_int_;
}
static uint32_t spv_type_vec(struct spv_ctx *c, uint32_t comp, int n) {
  uint32_t id;
  if (n == 1) return comp;
  id = tcache_lookup(c, 1, comp, (uint32_t) n);
  if (id) return id;
  id = spv_id(c);
  spv_emit(&c->types_, OpTypeVector, (uint32_t[]){id, comp, (uint32_t) n}, 3);
  tcache_add(c, 1, comp, (uint32_t) n, id);
  return id;
}
static uint32_t spv_type_mat(struct spv_ctx *c, int n) {
  uint32_t col = spv_type_vec(c, spv_type_float(c), n);
  uint32_t id = tcache_lookup(c, 2, col, (uint32_t) n);
  if (id) return id;
  id = spv_id(c);
  spv_emit(&c->types_, OpTypeMatrix, (uint32_t[]){id, col, (uint32_t) n}, 3);
  tcache_add(c, 2, col, (uint32_t) n, id);
  return id;
}
static uint32_t spv_type_ptr(struct spv_ctx *c, uint32_t pointee, int storage) {
  uint32_t id = tcache_lookup(c, 3, pointee, (uint32_t) storage);
  if (id) return id;
  id = spv_id(c);
  spv_emit(&c->types_, OpTypePointer, (uint32_t[]){id, (uint32_t) storage, pointee}, 3);
  tcache_add(c, 3, pointee, (uint32_t) storage, id);
  return id;
}
static uint32_t spv_type_image(struct spv_ctx *c, int cube) {
  uint32_t id = tcache_lookup(c, 4, (uint32_t) cube, 0);
  if (id) return id;
  id = spv_id(c);
  spv_emit(&c->types_, OpTypeImage,
           (uint32_t[]){id, spv_type_float(c), cube ? 3u : 1u, 0, 0, 0, 1, 0}, 8);
  tcache_add(c, 4, (uint32_t) cube, 0, id);
  return id;
}
static uint32_t spv_type_sampled(struct spv_ctx *c, uint32_t img) {
  uint32_t id = tcache_lookup(c, 5, img, 0);
  if (id) return id;
  id = spv_id(c);
  spv_emit(&c->types_, OpTypeSampledImage, (uint32_t[]){id, img}, 2);
  tcache_add(c, 5, img, 0, id);
  return id;
}
static uint32_t spv_type_function(struct spv_ctx *c, uint32_t ret, const uint32_t *params, int np) {
  uint32_t ops[16];
  uint32_t id = spv_id(c);
  int i;
  ops[0] = id; ops[1] = ret;
  for (i = 0; i < np; i++) ops[2 + i] = params[i];
  spv_emit(&c->types_, OpTypeFunction, ops, 2 + np);
  return id;
}
static uint32_t spv_const_float(struct spv_ctx *c, float f) {
  uint32_t bits, id;
  memcpy(&bits, &f, 4);
  id = spv_id(c);
  spv_emit(&c->types_, OpConstant, (uint32_t[]){spv_type_float(c), id, bits}, 3);
  return id;
}
static uint32_t spv_const_int(struct spv_ctx *c, int32_t v) {
  uint32_t id = spv_id(c);
  spv_emit(&c->types_, OpConstant, (uint32_t[]){spv_type_int(c), id, (uint32_t) v}, 3);
  return id;
}

/* Scalar constant 1 matching the (scalar) kind, for ++/--. */
static uint32_t emit_constant_one(struct spv_ctx *c, sl_type_kind_t k) {
  if (k == sltk_int) return spv_const_int(c, 1);
  if (k == sltk_float) return spv_const_float(c, 1.0f);
  return 0;
}

/* ---- GLSL type -> SPIR-V type ---- */
static const struct sl_type *type_strip(const struct sl_type *t) {
  while (t && (t->kind_ == sltk_qualifier || t->kind_ == sltk_array)) t = t->derived_type_;
  return t;
}
static int type_qualifiers(const struct sl_type *t) {
  int q = 0;
  while (t && t->kind_ == sltk_qualifier) { q |= t->qualifiers_; t = t->derived_type_; }
  return q;
}
static uint32_t spv_type_for(struct spv_ctx *c, const struct sl_type *t) {
  t = type_strip(t);
  if (!t) return spv_type_float(c);
  switch (t->kind_) {
    case sltk_void:   return spv_type_void(c);
    case sltk_int:    return spv_type_int(c);
    case sltk_bool:   return spv_type_bool(c);
    case sltk_vec2:   return spv_type_vec(c, spv_type_float(c), 2);
    case sltk_vec3:   return spv_type_vec(c, spv_type_float(c), 3);
    case sltk_vec4:   return spv_type_vec(c, spv_type_float(c), 4);
    case sltk_ivec2:  return spv_type_vec(c, spv_type_int(c), 2);
    case sltk_ivec3:  return spv_type_vec(c, spv_type_int(c), 3);
    case sltk_ivec4:  return spv_type_vec(c, spv_type_int(c), 4);
    case sltk_bvec2:  return spv_type_vec(c, spv_type_bool(c), 2);
    case sltk_bvec3:  return spv_type_vec(c, spv_type_bool(c), 3);
    case sltk_bvec4:  return spv_type_vec(c, spv_type_bool(c), 4);
    case sltk_mat2:   return spv_type_mat(c, 2);
    case sltk_mat3:   return spv_type_mat(c, 3);
    case sltk_mat4:   return spv_type_mat(c, 4);
    default:          return spv_type_float(c);
  }
}
static uint32_t spv_type_for_kind(struct spv_ctx *c, sl_type_kind_t k) {
  switch (k) {
    case sltk_int:   return spv_type_int(c);
    case sltk_bool:  return spv_type_bool(c);
    case sltk_vec2:  return spv_type_vec(c, spv_type_float(c), 2);
    case sltk_vec3:  return spv_type_vec(c, spv_type_float(c), 3);
    case sltk_vec4:  return spv_type_vec(c, spv_type_float(c), 4);
    case sltk_ivec2: return spv_type_vec(c, spv_type_int(c), 2);
    case sltk_ivec3: return spv_type_vec(c, spv_type_int(c), 3);
    case sltk_ivec4: return spv_type_vec(c, spv_type_int(c), 4);
    case sltk_bvec2: return spv_type_vec(c, spv_type_bool(c), 2);
    case sltk_bvec3: return spv_type_vec(c, spv_type_bool(c), 3);
    case sltk_bvec4: return spv_type_vec(c, spv_type_bool(c), 4);
    case sltk_mat2:  return spv_type_mat(c, 2);
    case sltk_mat3:  return spv_type_mat(c, 3);
    case sltk_mat4:  return spv_type_mat(c, 4);
    case sltk_float:
    default:         return spv_type_float(c);
  }
}
static int type_ncomp(const struct sl_type *t) {
  t = type_strip(t);
  if (!t) return 1;
  switch (t->kind_) {
    case sltk_vec2: case sltk_ivec2: case sltk_bvec2: return 2;
    case sltk_vec3: case sltk_ivec3: case sltk_bvec3: return 3;
    case sltk_vec4: case sltk_ivec4: case sltk_bvec4: return 4;
    default: return 1;
  }
}
static int kind_is_float(sl_type_kind_t k) {
  return k == sltk_float || k == sltk_vec2 || k == sltk_vec3 || k == sltk_vec4 ||
         k == sltk_mat2 || k == sltk_mat3 || k == sltk_mat4;
}

/* -------------------------------------------------------------------------
 * Interface discovery.
 * ------------------------------------------------------------------------- */

static void add_interface(struct spv_ctx *c, uint32_t id) {
  if (c->num_interface_ < SPV_MAX_IO * 3) c->interface_ids_[c->num_interface_++] = id;
}

static uint32_t declare_io_var(struct spv_ctx *c, const char *name, uint32_t value_type, int storage) {
  uint32_t ptr = spv_type_ptr(c, value_type, storage);
  uint32_t id = spv_id(c);
  spv_emit(&c->types_, OpVariable, (uint32_t[]){ptr, id, (uint32_t) storage}, 3);
  spv_name(&c->debug_, id, name);
  return id;
}

static int skip_builtin(const char *name) {
  return !name || !strncmp(name, "gl_", 3);
}

static int is_varying_var(struct sl_variable *v) {
  return (type_qualifiers(v->type_) & SL_TYPE_QUALIFIER_VARYING) != 0;
}
static int is_attr_var(struct sl_variable *v) {
  return (type_qualifiers(v->type_) & SL_TYPE_QUALIFIER_ATTRIBUTE) != 0;
}

/* Build the uniform block and samplers from the program uniform table. */
/* Emit the uniform block (set 0 binding 0) and samplers (set 0 binding 1+loc).
 * When a program uniform table is given, members come from it in location order.
 * Otherwise (standalone translate) members come from the shader's own uniform
 * globals in declaration order, which is what the HLSL emitter's no-table path
 * does. */
static int build_uniforms(struct spv_ctx *c, struct sl_compilation_unit *cu) {
  uint32_t member_types[256];
  uint32_t member_offsets[256];
  int member_mat[256]; /* 0 = not a matrix, else matrix dimension (2,3,4) */
  int n = 0;
  int si = 0;

  if (c->ut_) {
    size_t location, num_locations = 0;
    size_t slot = 0;
    if (sl_uniform_table_num_locations(c->ut_, &num_locations)) return -1;
    for (location = 0; location < num_locations; location++) {
      void *slab = NULL;
      sl_reg_alloc_kind_t kind;
      size_t name_len = 0;
      char name_buf[256];
      size_t final_array_size = 0, entry_in_array = 0;
      uint32_t t;
      if (sl_uniform_get_location_info(c->ut_, location, &slab, &kind, &name_len,
                                       name_buf, &final_array_size,
                                       &entry_in_array))
        continue;
      /* Skip builtin gl_* uniforms, matching aex_pack_uniform_block so the GPU
       * block layout and the CPU-packed data agree. */
      if (!strncmp(name_buf, "gl_", 3)) continue;
      if (kind == slrak_sampler2D || kind == slrak_samplerCube) {
        uint32_t img = spv_type_image(c, kind == slrak_samplerCube);
        uint32_t sampled = spv_type_sampled(c, img);
        uint32_t ptr = spv_type_ptr(c, sampled, StorageClassUniformConstant);
        uint32_t id = spv_id(c);
        spv_emit(&c->types_, OpVariable, (uint32_t[]){ptr, id, StorageClassUniformConstant}, 3);
        spv_emit(&c->annot_, OpDecorate, (uint32_t[]){id, DecorationDescriptorSet, 0}, 3);
        spv_emit(&c->annot_, OpDecorate, (uint32_t[]){id, DecorationBinding, 1 + (uint32_t) si}, 3);
        spv_name(&c->debug_, id, name_buf);
        if (si < SPV_MAX_IO) {
          c->samplers_[si].v = NULL;
          c->samplers_[si].id = id;
          c->samplers_[si].value_type = sampled;
          si++;
        }
        continue;
      }
      /* Uniform array (e.g. NanoVG's `vec4 frag[11]`): the table has one
       * location per element named base[i], all with the same final_array_size.
       * Emit a single OpTypeArray member at the first element covering all
       * final_array_size contiguous 16-byte slots, matching aex_pack_uniform_block
       * (which packs each element location contiguously). Skip the rest. */
      {
        char *bracket = strchr(name_buf, '[');
        if (bracket && final_array_size > 0) {
          uint32_t elem_t, len_const, arr_t;
          size_t aslots;
          if (entry_in_array != 0) continue;
          *bracket = 0;
          switch (kind) {
            case slrak_float: elem_t = spv_type_float(c); break;
            case slrak_int:   elem_t = spv_type_int(c); break;
            case slrak_vec2:  elem_t = spv_type_vec(c, spv_type_float(c), 2); break;
            case slrak_vec3:  elem_t = spv_type_vec(c, spv_type_float(c), 3); break;
            case slrak_vec4:  elem_t = spv_type_vec(c, spv_type_float(c), 4); break;
            default: return -1;
          }
          aslots = final_array_size; /* each element is one 16-byte slot */
          len_const = spv_const_int(c, (int32_t) final_array_size);
          arr_t = spv_id(c);
          spv_emit(&c->types_, OpTypeArray, (uint32_t[]){arr_t, elem_t, len_const}, 3);
          spv_emit(&c->annot_, OpDecorate, (uint32_t[]){arr_t, DecorationArrayStride, 16}, 3);
          if (n < 256) {
            member_types[n] = arr_t;
            member_mat[n] = 0;
            member_offsets[n] = (uint32_t) (slot * 16);
            if (c->num_uarrays_ < 16) {
              snprintf(c->uarrays_[c->num_uarrays_].base, sizeof(c->uarrays_[0].base), "%s", name_buf);
              c->uarrays_[c->num_uarrays_].member_index = n;
              c->uarrays_[c->num_uarrays_].array_size = (int) final_array_size;
              c->uarrays_[c->num_uarrays_].elem_type = elem_t;
              c->num_uarrays_++;
            }
            if (c->num_umembers_ < 256) {
              snprintf(c->umembers_[c->num_umembers_].name, sizeof(c->umembers_[0].name), "%s", name_buf);
              c->umembers_[c->num_umembers_].type = arr_t;
              c->num_umembers_++;
            }
            n++;
            slot += aslots;
          }
          continue;
        }
      }
      {
        int matdim = 0;
        size_t mslots = 0;
        switch (kind) {
          case slrak_float: t = spv_type_float(c); break;
          case slrak_int:   t = spv_type_int(c); break;
          case slrak_vec2:  t = spv_type_vec(c, spv_type_float(c), 2); break;
          case slrak_vec3:  t = spv_type_vec(c, spv_type_float(c), 3); break;
          case slrak_vec4:  t = spv_type_vec(c, spv_type_float(c), 4); break;
          case slrak_mat2:  t = spv_type_mat(c, 2); matdim = 2; break;
          case slrak_mat3:  t = spv_type_mat(c, 3); matdim = 3; break;
          case slrak_mat4:  t = spv_type_mat(c, 4); matdim = 4; break;
          default: return -1;
        }
        /* A matrix takes one 16-byte slot per column; track that so offsets and
         * the MatrixStride/ColMajor decorations match aex_pack_uniform_block. */
        mslots = matdim ? (size_t) matdim : 1;
        if (n < 256) {
          member_types[n] = t;
          member_mat[n] = matdim;
          member_offsets[n] = (uint32_t) (slot * 16);
          if (c->num_umembers_ < 256) {
            snprintf(c->umembers_[c->num_umembers_].name, sizeof(c->umembers_[0].name), "%s", name_buf);
            c->umembers_[c->num_umembers_].type = t;
            c->num_umembers_++;
          }
          n++;
          slot += mslots;
        }
      }
    }
  } else {
    /* Standalone: uniform globals in declaration order. */
    struct sl_variable *v = cu->global_frame_.variables_;
    size_t slot = 0;
    if (v) {
      do {
        uint32_t t;
        int q = type_qualifiers(v->type_);
        const struct sl_type *st;
        if (skip_builtin(v->name_) || !(q & SL_TYPE_QUALIFIER_UNIFORM)) { v = v->chain_; continue; }
        st = type_strip(v->type_);
        if (st && (st->kind_ == sltk_sampler2D || st->kind_ == sltk_samplerCube)) {
          uint32_t img = spv_type_image(c, st->kind_ == sltk_samplerCube);
          uint32_t sampled = spv_type_sampled(c, img);
          uint32_t ptr = spv_type_ptr(c, sampled, StorageClassUniformConstant);
          uint32_t id = spv_id(c);
          spv_emit(&c->types_, OpVariable, (uint32_t[]){ptr, id, StorageClassUniformConstant}, 3);
          spv_emit(&c->annot_, OpDecorate, (uint32_t[]){id, DecorationDescriptorSet, 0}, 3);
          spv_emit(&c->annot_, OpDecorate, (uint32_t[]){id, DecorationBinding, 1 + (uint32_t) si}, 3);
          spv_name(&c->debug_, id, v->name_);
          if (si < SPV_MAX_IO) {
            c->samplers_[si].v = v;
            c->samplers_[si].id = id;
            c->samplers_[si].value_type = sampled;
            si++;
          }
          v = v->chain_;
          continue;
        }
        /* Uniform array in the standalone path: a single global of array type.
         * Emit an OpTypeArray member and record it so frag[i] can index it. */
        {
          const struct sl_type *at = v->type_;
          while (at && at->kind_ == sltk_qualifier) at = at->derived_type_;
          if (at && at->kind_ == sltk_array && at->array_size_ > 0) {
            uint32_t elem_t = spv_type_for(c, at->derived_type_);
            uint32_t len_const, arr_t;
            size_t aslots = (size_t) at->array_size_;
            if (!elem_t) return -1;
            len_const = spv_const_int(c, (int32_t) at->array_size_);
            arr_t = spv_id(c);
            spv_emit(&c->types_, OpTypeArray, (uint32_t[]){arr_t, elem_t, len_const}, 3);
            spv_emit(&c->annot_, OpDecorate, (uint32_t[]){arr_t, DecorationArrayStride, 16}, 3);
            if (n < 256) {
              member_types[n] = arr_t;
              member_mat[n] = 0;
              member_offsets[n] = (uint32_t) (slot * 16);
              if (c->num_uarrays_ < 16) {
                snprintf(c->uarrays_[c->num_uarrays_].base, sizeof(c->uarrays_[0].base), "%s", v->name_);
                c->uarrays_[c->num_uarrays_].member_index = n;
                c->uarrays_[c->num_uarrays_].array_size = (int) at->array_size_;
                c->uarrays_[c->num_uarrays_].elem_type = elem_t;
                c->num_uarrays_++;
              }
              if (c->num_umembers_ < 256) {
                snprintf(c->umembers_[c->num_umembers_].name, sizeof(c->umembers_[0].name), "%s", v->name_);
                c->umembers_[c->num_umembers_].type = arr_t;
                c->num_umembers_++;
              }
              n++;
              slot += aslots;
            }
            v = v->chain_;
            continue;
          }
        }
        t = spv_type_for(c, v->type_);
        if (n < 256) {
          int matdim = 0;
          size_t mslots = 1;
          if (st) {
            if (st->kind_ == sltk_mat2) matdim = 2;
            else if (st->kind_ == sltk_mat3) matdim = 3;
            else if (st->kind_ == sltk_mat4) matdim = 4;
            if (matdim) mslots = (size_t) matdim;
          }
          member_types[n] = t;
          member_mat[n] = matdim;
          member_offsets[n] = (uint32_t) (slot * 16);
          if (c->num_umembers_ < 256) {
            snprintf(c->umembers_[c->num_umembers_].name, sizeof(c->umembers_[0].name), "%s", v->name_);
            c->umembers_[c->num_umembers_].type = t;
            c->num_umembers_++;
          }
          n++;
          slot += mslots;
        }
        v = v->chain_;
      } while (v != cu->global_frame_.variables_);
    }
  }
  c->num_samplers_ = si;
  if (n > 0) {
    uint32_t ops[1 + 256];
    uint32_t struct_id = spv_id(c);
    int i;
    ops[0] = struct_id;
    for (i = 0; i < n; i++) ops[1 + i] = member_types[i];
    spv_emit(&c->types_, OpTypeStruct, ops, 1 + n);
    c->t_uniform_struct_ = struct_id;
    spv_emit(&c->annot_, OpDecorate, (uint32_t[]){struct_id, DecorationBlock}, 2);
    for (i = 0; i < n; i++) {
      spv_emit(&c->annot_, OpMemberDecorate,
               (uint32_t[]){struct_id, (uint32_t) i, DecorationOffset, member_offsets[i]}, 4);
      if (member_mat[i]) {
        spv_emit(&c->annot_, OpMemberDecorate,
                 (uint32_t[]){struct_id, (uint32_t) i, DecorationColMajor}, 3);
        spv_emit(&c->annot_, OpMemberDecorate,
                 (uint32_t[]){struct_id, (uint32_t) i, DecorationMatrixStride, 16}, 4);
      }
    }
    c->num_uniform_members_ = n;
    {
      uint32_t ptr = spv_type_ptr(c, struct_id, StorageClassUniform);
      uint32_t var = spv_id(c);
      spv_emit(&c->types_, OpVariable, (uint32_t[]){ptr, var, StorageClassUniform}, 3);
      spv_emit(&c->annot_, OpDecorate, (uint32_t[]){var, DecorationDescriptorSet, 0}, 3);
      spv_emit(&c->annot_, OpDecorate, (uint32_t[]){var, DecorationBinding, 0}, 3);
      c->uniform_var_ = var;
    }
  }
  return 0;
}

/* -------------------------------------------------------------------------
 * Codegen.
 * ------------------------------------------------------------------------- */

struct spv_fctx {
  struct spv_ctx *c;
  struct sl_compilation_unit *cu;
  struct sl_type_base *tb;
  int terminated_; /* a terminator (return/kill) has been emitted */
  /* Parameters of the function currently being emitted: name -> value id. */
  struct { const char *name; uint32_t id; uint32_t type; } params_[32];
  int num_params_;
  /* Loop nesting: labels that break/continue jump to. */
  struct { uint32_t break_label; uint32_t continue_label; } loops_[16];
  int num_loops_;
};

static uint32_t gen_expr(struct spv_fctx *f, const struct sl_expr *x);
static void gen_stmt(struct spv_fctx *f, const struct sl_stmt *s);
static void gen_block(struct spv_fctx *f, const struct sl_stmt *body);

static sl_type_kind_t expr_kind(struct spv_fctx *f, const struct sl_expr *x) {
  struct sl_type *t = sl_expr_type(f->tb, (struct sl_expr *) x);
  t = (struct sl_type *) type_strip(t);
  return t ? t->kind_ : sltk_float;
}
static int expr_ncomp(struct spv_fctx *f, const struct sl_expr *x) {
  return type_ncomp(sl_expr_type(f->tb, (struct sl_expr *) x));
}

static uint32_t emit_load(struct spv_fctx *f, uint32_t ptr, uint32_t vtype) {
  uint32_t id = spv_id(f->c);
  spv_emit(&f->c->func_, OpLoad, (uint32_t[]){vtype, id, ptr}, 3);
  return id;
}
static void emit_store(struct spv_fctx *f, uint32_t ptr, uint32_t val) {
  spv_emit(&f->c->func_, OpStore, (uint32_t[]){ptr, val}, 2);
}

/* Negate the y component of a vec4 value, returning a new vec4 id. Vulkan's
 * clip-space y points down while GL's points up, so gl_Position.y is negated on
 * store to make a GL shader render the same way it does in the software path. */
static uint32_t flip_position_y(struct spv_fctx *f, uint32_t v) {
  struct spv_ctx *c = f->c;
  uint32_t v4 = spv_type_vec(c, spv_type_float(c), 4);
  uint32_t y = spv_id(c);
  uint32_t ny = spv_id(c);
  uint32_t out = spv_id(c);
  spv_emit(&c->func_, OpCompositeExtract, (uint32_t[]){spv_type_float(c), y, v, 1}, 4);
  spv_emit(&c->func_, OpFNegate, (uint32_t[]){spv_type_float(c), ny, y}, 3);
  spv_emit(&c->func_, OpCompositeInsert, (uint32_t[]){v4, out, ny, v, 1}, 5);
  return out;
}

static struct spv_var *find_local(struct spv_fctx *f, const char *name) {
  int i;
  for (i = f->c->num_locals_ - 1; i >= 0; i--)
    if (f->c->locals_[i].v && f->c->locals_[i].v->name_ && !strcmp(f->c->locals_[i].v->name_, name))
      return &f->c->locals_[i];
  return NULL;
}

static int uniform_member_index(struct spv_ctx *c, const char *name, uint32_t *out_type) {
  size_t location, num_locations = 0;
  int idx = 0;
  if (!c->ut_) {
    /* standalone path: look up the member name table */
    int i;
    for (i = 0; i < c->num_umembers_; i++) {
      if (!strcmp(c->umembers_[i].name, name)) {
        *out_type = c->umembers_[i].type;
        return i;
      }
    }
    return -1;
  }
  if (sl_uniform_table_num_locations(c->ut_, &num_locations)) return -1;
  for (location = 0; location < num_locations; location++) {
    void *slab = NULL;
    sl_reg_alloc_kind_t kind;
    size_t name_len = 0;
    char name_buf[256];
    size_t fas = 0, eia = 0;
    if (sl_uniform_get_location_info(c->ut_, location, &slab, &kind, &name_len,
                                     name_buf, &fas, &eia))
      continue;
    if (kind == slrak_sampler2D || kind == slrak_samplerCube) continue;
    /* Skip builtin gl_* uniforms, matching build_uniforms and the CPU packer. */
    if (!strncmp(name_buf, "gl_", 3)) continue;
    /* An array contributes a single block member at its first element; the
     * remaining element locations must not advance the member index. */
    if (strchr(name_buf, '[') && fas > 0) {
      if (eia != 0) continue;
      if (!strcmp(name, name_buf)) return -1;
      idx++;
      continue;
    }
    if (!strcmp(name_buf, name)) {
      switch (kind) {
        case slrak_float: *out_type = spv_type_float(c); break;
        case slrak_int:   *out_type = spv_type_int(c); break;
        case slrak_vec2:  *out_type = spv_type_vec(c, spv_type_float(c), 2); break;
        case slrak_vec3:  *out_type = spv_type_vec(c, spv_type_float(c), 3); break;
        case slrak_vec4:  *out_type = spv_type_vec(c, spv_type_float(c), 4); break;
        case slrak_mat2:  *out_type = spv_type_mat(c, 2); break;
        case slrak_mat3:  *out_type = spv_type_mat(c, 3); break;
        case slrak_mat4:  *out_type = spv_type_mat(c, 4); break;
        default: return -1;
      }
      return idx;
    }
    idx++;
  }
  return -1;
}

static uint32_t find_sampler(struct spv_ctx *c, const char *name) {
  size_t location, num_locations = 0;
  int si = 0;
  if (!c->ut_) {
    int i;
    for (i = 0; i < c->num_samplers_; i++)
      if (c->samplers_[i].v && c->samplers_[i].v->name_ &&
          !strcmp(c->samplers_[i].v->name_, name))
        return c->samplers_[i].id;
    return 0;
  }
  if (sl_uniform_table_num_locations(c->ut_, &num_locations)) return 0;
  for (location = 0; location < num_locations; location++) {
    void *slab = NULL;
    sl_reg_alloc_kind_t kind;
    size_t name_len = 0;
    char name_buf[256];
    size_t fas = 0, eia = 0;
    if (sl_uniform_get_location_info(c->ut_, location, &slab, &kind, &name_len,
                                     name_buf, &fas, &eia))
      continue;
    if (kind != slrak_sampler2D && kind != slrak_samplerCube) continue;
    if (!strcmp(name_buf, name)) return (si < c->num_samplers_) ? c->samplers_[si].id : 0;
    si++;
  }
  return 0;
}

/* Uniform member: OpAccessChain + OpLoad. */
static uint32_t gen_uniform(struct spv_fctx *f, const char *name) {
  struct spv_ctx *c = f->c;
  uint32_t vtype = 0;
  uint32_t ptr_type, ptr;
  uint32_t index_const;
  int idx = uniform_member_index(c, name, &vtype);
  if (idx < 0 || !c->uniform_var_) return 0;
  ptr_type = spv_type_ptr(c, vtype, StorageClassUniform);
  ptr = spv_id(c);
  index_const = spv_const_int(c, idx);
  spv_emit(&c->func_, OpAccessChain, (uint32_t[]){ptr_type, ptr, c->uniform_var_, index_const}, 4);
  return emit_load(f, ptr, vtype);
}

static uint32_t gen_variable(struct spv_fctx *f, struct sl_variable *v) {
  struct spv_ctx *c = f->c;
  const char *name = v->name_;
  struct spv_var *lv;
  int i;
  if (!name) return 0;
  /* Function parameters are value ids, not pointers: return directly. */
  for (i = 0; i < f->num_params_; i++)
    if (f->params_[i].name && !strcmp(f->params_[i].name, name))
      return f->params_[i].id;
  lv = find_local(f, name);
  if (lv) return emit_load(f, lv->id, lv->value_type);
  for (i = 0; i < c->num_attrs_; i++)
    if (c->attrs_[i].v && c->attrs_[i].v->name_ && !strcmp(c->attrs_[i].v->name_, name))
      return emit_load(f, c->attrs_[i].id, c->attrs_[i].value_type);
  for (i = 0; i < c->num_varyings_; i++) {
    if (c->vary_out_[i].v && c->vary_out_[i].v->name_ && !strcmp(c->vary_out_[i].v->name_, name))
      return emit_load(f, c->vary_out_[i].id, c->vary_out_[i].value_type);
    if (c->vary_in_[i].v && c->vary_in_[i].v->name_ && !strcmp(c->vary_in_[i].v->name_, name))
      return emit_load(f, c->vary_in_[i].id, c->vary_in_[i].value_type);
  }
  if (!strcmp(name, "gl_Position") && c->position_var_) {
    uint32_t vt = spv_type_vec(c, spv_type_float(c), 4);
    return emit_load(f, c->position_var_, vt);
  }
  if (!strcmp(name, "gl_FragColor") && c->fragcolor_var_) {
    uint32_t vt = spv_type_vec(c, spv_type_float(c), 4);
    return emit_load(f, c->fragcolor_var_, vt);
  }
  if (!strcmp(name, "gl_FragCoord") && c->fragcoord_var_) {
    uint32_t vt = spv_type_vec(c, spv_type_float(c), 4);
    return emit_load(f, c->fragcoord_var_, vt);
  }
  if (!strcmp(name, "gl_FrontFacing") && c->frontfacing_var_)
    return emit_load(f, c->frontfacing_var_, spv_type_bool(c));
  {
    uint32_t u = gen_uniform(f, name);
    if (!u) { c->error_ = 1; } /* unknown variable -> decline */
    return u;
  }
}

static uint32_t gen_lvalue(struct spv_fctx *f, const struct sl_expr *x) {
  struct spv_ctx *c = f->c;
  const char *name;
  struct spv_var *lv;
  int i;
  if (!x || x->op_ != exop_variable || !x->variable_ || !x->variable_->name_) return 0;
  name = x->variable_->name_;
  lv = find_local(f, name);
  if (lv) return lv->id;
  for (i = 0; i < c->num_attrs_; i++)
    if (c->attrs_[i].v && c->attrs_[i].v->name_ && !strcmp(c->attrs_[i].v->name_, name))
      return c->attrs_[i].id;
  for (i = 0; i < c->num_varyings_; i++) {
    if (c->vary_out_[i].v && c->vary_out_[i].v->name_ && !strcmp(c->vary_out_[i].v->name_, name))
      return c->vary_out_[i].id;
    if (c->vary_in_[i].v && c->vary_in_[i].v->name_ && !strcmp(c->vary_in_[i].v->name_, name))
      return c->vary_in_[i].id;
  }
  if (!strcmp(name, "gl_Position") && c->position_var_) return c->position_var_;
  if (!strcmp(name, "gl_FragColor") && c->fragcolor_var_) return c->fragcolor_var_;
  if (c->uniform_var_) {
    uint32_t vtype = 0;
    if (uniform_member_index(c, name, &vtype) >= 0) {
      uint32_t ptr_type = spv_type_ptr(c, vtype, StorageClassUniform);
      uint32_t ptr = spv_id(c);
      spv_emit(&c->func_, OpAccessChain, (uint32_t[]){ptr_type, ptr, c->uniform_var_, c->c_int_0_}, 4);
      return ptr;
    }
  }
  return 0;
}

static int glsl450_op(const char *name) {
  static const struct { const char *n; int op; } tbl[] = {
    { "radians", 11 }, { "degrees", 12 }, { "sin", 13 }, { "cos", 14 }, { "tan", 15 },
    { "asin", 16 }, { "acos", 17 }, { "atan", 18 }, { "pow", 26 }, { "exp", 27 },
    { "log", 28 }, { "exp2", 29 }, { "log2", 30 }, { "sqrt", 31 }, { "inversesqrt", 32 },
    { "abs", 4 }, { "sign", 6 }, { "floor", 8 }, { "ceil", 9 }, { "fract", 10 },
    { "min", 37 }, { "max", 40 }, { "clamp", 43 }, { "mix", 46 }, { "step", 48 },
    { "smoothstep", 49 }, { "length", 66 }, { "distance", 67 }, { "dot", 68 },
    { "cross", 69 }, { "normalize", 70 }, { "reflect", 71 }, { "refract", 72 },
    { "faceforward", 74 }, { NULL, 0 }
  };
  int i;
  for (i = 0; tbl[i].n; i++) if (!strcmp(name, tbl[i].n)) return tbl[i].op;
  return 0;
}

static uint32_t gen_texture(struct spv_fctx *f, const struct sl_expr *x) {
  struct spv_ctx *c = f->c;
  uint32_t sampler_id = 0, sampled, coord, v4, result;
  int si;
  if (x->num_children_ < 2) return 0;
  if (x->children_[0]->op_ == exop_variable && x->children_[0]->variable_->name_)
    sampler_id = find_sampler(c, x->children_[0]->variable_->name_);
  if (!sampler_id) return 0;
  {
    uint32_t vtype = 0;
    for (si = 0; si < c->num_samplers_; si++)
      if (c->samplers_[si].id == sampler_id) { vtype = c->samplers_[si].value_type; break; }
    sampled = emit_load(f, sampler_id, vtype);
  }
  coord = gen_expr(f, x->children_[1]);
  v4 = spv_type_vec(c, spv_type_float(c), 4);
  if (!sampled || !coord) return 0;
  result = spv_id(c);
  spv_emit(&c->func_, OpImageSampleImplicitLod, (uint32_t[]){v4, result, sampled, coord}, 4);
  return result;
}

static uint32_t gen_function_call(struct spv_fctx *f, const struct sl_expr *x) {
  struct spv_ctx *c = f->c;
  const char *name = (x->function_ && x->function_->name_) ? x->function_->name_ : "";
  int op;
  /* User-defined function: emit OpFunctionCall to its (already emitted) id. */
  if (x->function_) {
    int fi;
    for (fi = 0; fi < c->num_funcs_; fi++) {
      if (c->funcs_[fi].fn == x->function_) {
        uint32_t rtype = spv_type_for_kind(c, expr_kind(f, x));
        uint32_t id;
        uint32_t ops[2 + 16];
        size_t i;
        if (!rtype) return 0;
        id = spv_id(c);
        ops[0] = rtype; ops[1] = id; ops[2] = c->funcs_[fi].id;
        for (i = 0; i < x->num_children_ && i < 16; i++) {
          uint32_t a = gen_expr(f, x->children_[i]);
          if (!a) return 0;
          ops[3 + i] = a;
        }
        spv_emit(&c->func_, OpFunctionCall, ops, 3 + x->num_children_);
        return id;
      }
    }
  }
  if (!strcmp(name, "texture2D")) return gen_texture(f, x);
  if (!strcmp(name, "dFdx") || !strcmp(name, "dFdy") || !strcmp(name, "fwidth")) {
    uint16_t opc = !strcmp(name, "dFdx") ? OpDPdx : !strcmp(name, "dFdy") ? OpDPdy : OpFwidth;
    uint32_t rtype = spv_type_for_kind(c, expr_kind(f, x));
    uint32_t a, id;
    if (x->num_children_ < 1) return 0;
    a = gen_expr(f, x->children_[0]);
    if (!a) return 0;
    id = spv_id(c);
    spv_emit(&c->func_, opc, (uint32_t[]){rtype, id, a}, 3);
    return id;
  }
  op = glsl450_op(name);
  if (op) {
    uint32_t ops[4 + 8];
    uint32_t rtype = spv_type_for_kind(c, expr_kind(f, x));
    uint32_t id = spv_id(c);
    size_t i;
    int r_ncomp = expr_ncomp(f, (struct sl_expr *) x);
    ops[0] = rtype; ops[1] = id; ops[2] = c->glsl450_; ops[3] = (uint32_t) op;
    for (i = 0; i < x->num_children_ && i < 8; i++) {
      uint32_t a = gen_expr(f, x->children_[i]);
      int a_ncomp;
      if (!a) return 0;
      /* GLSL allows a scalar where a vector is expected for min/max/clamp/mix
       * etc.: broadcast the scalar to the result's vector width. */
      a_ncomp = expr_ncomp(f, x->children_[i]);
      if (a_ncomp == 1 && r_ncomp > 1) {
        uint32_t bc = spv_id(c);
        uint32_t cons[2 + 16];
        int j;
        cons[0] = rtype; cons[1] = bc;
        for (j = 0; j < r_ncomp && j < 16; j++) cons[2 + j] = a;
        spv_emit(&c->func_, OpCompositeConstruct, cons, 2 + r_ncomp);
        a = bc;
      }
      ops[4 + i] = a;
    }
    spv_emit(&c->func_, OpExtInst, ops, 4 + x->num_children_);
    return id;
  }
  c->error_ = 1; /* unknown function -> decline */
  return 0;
}

static uint32_t gen_constructor(struct spv_fctx *f, const struct sl_expr *x) {
  struct spv_ctx *c = f->c;
  uint32_t type = spv_type_for(c, x->constructor_type_);
  int ncomp = type_ncomp(x->constructor_type_);
  uint32_t comps[16];
  int n = 0;
  size_t i;
  uint32_t id;
  /* Component kind of the target: float for vecN/matN, int for ivecN. */
  sl_type_kind_t tk = type_strip(x->constructor_type_)->kind_;
  int target_float = (tk == sltk_vec2 || tk == sltk_vec3 || tk == sltk_vec4 ||
                      tk == sltk_mat2 || tk == sltk_mat3 || tk == sltk_mat4);
  int target_int = (tk == sltk_ivec2 || tk == sltk_ivec3 || tk == sltk_ivec4);
  /* Matrix constructor: matN(col0, col1, ..., colN-1). Each argument is one
   * column vector (GLSL). OpCompositeConstruct takes the columns directly.
   * NanoVG builds its paint/scissor matrices this way: mat3(frag[0].xyz, ...). */
  if (tk == sltk_mat2 || tk == sltk_mat3 || tk == sltk_mat4) {
    int cols = (tk == sltk_mat2) ? 2 : (tk == sltk_mat3) ? 3 : 4;
    uint32_t colv = spv_type_vec(c, spv_type_float(c), cols);
    uint32_t mat_id;
    int k = 0;
    int produced = 0;
    /* Collect `cols` columns. A vecN argument contributes as a column; a scalar
     * argument (matN(scalar)) splats to a diagonal-style column of that scalar. */
    uint32_t col_ids[4];
    if (x->num_children_ == 1) {
      /* matN(scalar): diagonal matrix, or matN(matM) copy. Handle scalar -> each
       * column is vec(scalar,0,..) with scalar on its own diagonal component. */
      uint32_t sc = gen_expr(f, x->children_[0]);
      int cc;
      if (!sc) return 0;
      cc = expr_ncomp(f, x->children_[0]);
      if (cc == 1) {
        for (k = 0; k < cols; k++) {
          uint32_t comps[4];
          int j;
          for (j = 0; j < cols; j++) comps[j] = (j == k) ? sc : spv_const_float(c, 0.0f);
          col_ids[k] = spv_id(c);
          spv_emit(&c->func_, OpCompositeConstruct,
                   (uint32_t[]){colv, col_ids[k], comps[0], comps[1], comps[2], comps[3]}, 2 + cols);
        }
        produced = cols;
      } else {
        /* matN(matM): treat as a single-column pass-through is wrong; decline. */
        return 0;
      }
    } else {
      for (; k < (int) x->num_children_ && k < cols; k++) {
        uint32_t v = gen_expr(f, x->children_[k]);
        int vc;
        if (!v) return 0;
        vc = expr_ncomp(f, x->children_[k]);
        if (vc != cols) {
          /* A shorter/longer vector as a column: pad/truncate to cols. */
          uint32_t padded = spv_id(c);
          uint32_t comps[4];
          int j;
          for (j = 0; j < cols; j++) {
            if (j < vc) {
              uint32_t e = spv_id(c);
              spv_emit(&c->func_, OpCompositeExtract, (uint32_t[]){spv_type_float(c), e, v, (uint32_t) j}, 4);
              comps[j] = e;
            } else comps[j] = spv_const_float(c, 0.0f);
          }
          spv_emit(&c->func_, OpCompositeConstruct,
                   (uint32_t[]){colv, padded, comps[0], comps[1], comps[2], comps[3]}, 2 + cols);
          col_ids[k] = padded;
        } else col_ids[k] = v;
        produced++;
      }
    }
    if (produced < cols) return 0;
    mat_id = spv_id(c);
    spv_emit(&c->func_, OpCompositeConstruct,
             (uint32_t[]){type, mat_id, col_ids[0], col_ids[1], col_ids[2], col_ids[3]}, 2 + cols);
    return mat_id;
  }
  /* Scalar constructor = a cast: int(x), float(x), bool(x). type_ncomp returns 1
   * for scalars, so test the kind, not the count. */
  if (tk == sltk_int || tk == sltk_float || tk == sltk_bool) {
    uint32_t v;
    sl_type_kind_t ek;
    if (x->num_children_ < 1) return 0;
    v = gen_expr(f, x->children_[0]);
    if (!v) return 0;
    ek = expr_kind(f, x->children_[0]);
    if (tk == sltk_int && ek == sltk_float) {
      uint32_t cv = spv_id(c);
      spv_emit(&c->func_, OpConvertFToS, (uint32_t[]){spv_type_int(c), cv, v}, 3);
      return cv;
    }
    if (tk == sltk_float && ek == sltk_int) {
      uint32_t cv = spv_id(c);
      spv_emit(&c->func_, OpConvertSToF, (uint32_t[]){spv_type_float(c), cv, v}, 3);
      return cv;
    }
    if (tk == sltk_bool && ek == sltk_int) {
      uint32_t cv = spv_id(c);
      spv_emit(&c->func_, OpINotEqual, (uint32_t[]){spv_type_bool(c), cv, v, c->c_int_0_}, 4);
      return cv;
    }
    /* Already the same scalar type (or unsupported cast): pass through. */
    return v;
  }
  for (i = 0; i < x->num_children_ && n < 16; i++) {
    uint32_t v = gen_expr(f, x->children_[i]);
    sl_type_kind_t ek;
    int vc;
    if (!v) return 0;
    vc = expr_ncomp(f, x->children_[i]);
    ek = expr_kind(f, x->children_[i]);
    /* GLSL constructors convert integer literals/components to float (vec4(...,
     * 0, 1)) and vice versa. Emit the conversion so the components all match. */
    if (target_float && ek == sltk_int) {
      uint32_t cv = spv_id(c);
      spv_emit(&c->func_, OpConvertSToF, (uint32_t[]){spv_type_float(c), cv, v}, 3);
      v = cv;
    } else if (target_int && ek == sltk_float) {
      uint32_t cv = spv_id(c);
      spv_emit(&c->func_, OpConvertFToS, (uint32_t[]){spv_type_int(c), cv, v}, 3);
      v = cv;
    }
    if (vc <= 1) comps[n++] = v;
    else {
      int j;
      for (j = 0; j < vc && n < 16; j++) {
        uint32_t e = spv_id(c);
        spv_emit(&c->func_, OpCompositeExtract, (uint32_t[]){spv_type_float(c), e, v, (uint32_t) j}, 4);
        comps[n++] = e;
      }
    }
  }
  if (n == 1 && ncomp > 1) { int j; for (j = 1; j < ncomp; j++) comps[j] = comps[0]; n = ncomp; }
  if (n < ncomp) return 0;
  id = spv_id(c);
  {
    uint32_t ops[2 + 16];
    int j;
    ops[0] = type; ops[1] = id;
    for (j = 0; j < ncomp; j++) ops[2 + j] = comps[j];
    spv_emit(&c->func_, OpCompositeConstruct, ops, 2 + ncomp);
  }
  return id;
}

static uint32_t gen_swizzle(struct spv_fctx *f, const struct sl_expr *x) {
  struct spv_ctx *c = f->c;
  uint32_t base = gen_expr(f, x->children_[0]);
  int n = x->num_components_;
  uint32_t rtype = spv_type_for(c, sl_expr_type(f->tb, (struct sl_expr *) x));
  int idx[4];
  int i;
  if (!base) return 0;
  for (i = 0; i < n; i++) {
    char ch = x->component_selection_[i];
    int ci;
    switch (ch) {
      case 'x': case 'r': case 's': ci = 0; break;
      case 'y': case 'g': case 't': ci = 1; break;
      case 'z': case 'b': case 'p': ci = 2; break;
      case 'w': case 'a': case 'q': ci = 3; break;
      default: return 0;
    }
    idx[i] = ci;
  }
  if (n == 1) {
    uint32_t e = spv_id(c);
    spv_emit(&c->func_, OpCompositeExtract, (uint32_t[]){rtype, e, base, (uint32_t) idx[0]}, 4);
    return e;
  }
  /* Swizzle of one or more components: extract each then construct. */
  {
    uint32_t comps[4];
    uint32_t id = spv_id(c);
    for (i = 0; i < n; i++) {
      comps[i] = spv_id(c);
      spv_emit(&c->func_, OpCompositeExtract, (uint32_t[]){spv_type_float(c), comps[i], base, (uint32_t) idx[i]}, 4);
    }
    {
      uint32_t ops[2 + 4];
      ops[0] = rtype; ops[1] = id;
      for (i = 0; i < n; i++) ops[2 + i] = comps[i];
      spv_emit(&c->func_, OpCompositeConstruct, ops, 2 + n);
    }
    return id;
  }
}

static uint16_t binop_float(expr_op_t op) {
  switch (op) {
    case exop_add: return OpFAdd;
    case exop_subtract: return OpFSub;
    case exop_multiply: return OpFMul;
    case exop_divide: return OpFDiv;
    case exop_lt: return OpFOrdLessThan;
    case exop_le: return OpFOrdLessThanEqual;
    case exop_gt: return OpFOrdGreaterThan;
    case exop_ge: return OpFOrdGreaterThanEqual;
    default: return 0;
  }
}

static uint32_t gen_binary(struct spv_fctx *f, expr_op_t op, uint32_t a, uint32_t b,
                           sl_type_kind_t k, uint32_t rtype) {
  struct spv_ctx *c = f->c;
  uint16_t opc = 0;
  uint32_t id;
  if (op == exop_logical_and) opc = OpLogicalAnd;
  else if (op == exop_logical_or) opc = OpLogicalOr;
  else if (op == exop_eq) opc = kind_is_float(k) ? OpFOrdEqual : OpIEqual;
  else if (op == exop_ne) opc = kind_is_float(k) ? OpFUnordNotEqual : OpINotEqual;
  else if (kind_is_float(k)) opc = binop_float(op);
  else {
    switch (op) {
      case exop_add: opc = OpIAdd; break;
      case exop_subtract: opc = OpISub; break;
      case exop_multiply: opc = OpIMul; break;
      case exop_divide: opc = OpSDiv; break;
      case exop_lt: opc = OpSLessThan; break;
      case exop_le: opc = OpSLessThanEqual; break;
      case exop_gt: opc = OpSGreaterThan; break;
      case exop_ge: opc = OpSGreaterThanEqual; break;
      default: break;
    }
  }
  if (!opc) return 0;
  /* vector*vector -> componentwise; scalar*vector and matrix cases need special
   * opcodes. For the NanoVG subset, float vecN*vecN and mat*vec are the cases. */
  id = spv_id(c);
  spv_emit(&c->func_, opc, (uint32_t[]){rtype, id, a, b}, 4);
  return id;
}

/* Broadcast a scalar float id to an n-component vector of type vtype via
 * OpCompositeConstruct. Used for GLSL's implicit vec op scalar promotion. */
static uint32_t broadcast_scalar(struct spv_ctx *c, uint32_t v, int ncomp, uint32_t vtype) {
  uint32_t bc = spv_id(c);
  uint32_t cons[2 + 16];
  int j;
  cons[0] = vtype; cons[1] = bc;
  for (j = 0; j < ncomp && j < 16; j++) cons[2 + j] = v;
  spv_emit(&c->func_, OpCompositeConstruct, cons, 2 + ncomp);
  return bc;
}

/* Array subscript on a uniform array (NanoVG's frag[i]): build an OpAccessChain
 * into the block member's OpTypeArray at the (constant) element index, then load
 * the element. Returns the element value id, or 0 if unsupported. */
static uint32_t gen_array_subscript(struct spv_fctx *f, const struct sl_expr *x) {
  struct spv_ctx *c = f->c;
  const struct sl_expr *base = x->children_[0];
  uint32_t index_id, ptr, ptr_type;
  uint32_t elem_type = 0;
  uint32_t member_const;
  int member_index = -1;
  const char *base_name;
  int i;
  if (!base || base->op_ != exop_variable || !base->variable_ || !base->variable_->name_) return 0;
  base_name = base->variable_->name_;
  for (i = 0; i < c->num_uarrays_; i++)
    if (!strcmp(c->uarrays_[i].base, base_name)) {
      member_index = c->uarrays_[i].member_index;
      elem_type = c->uarrays_[i].elem_type;
      break;
    }
  if (member_index < 0 || !c->uniform_var_ || !elem_type) {
    /* Not a uniform array: try a local array or matrix variable. `m[i]` on a
     * local matrix yields column i (a vec of float); `a[i]` on a local array
     * yields element i. Both use OpAccessChain on the local's pointer, which
     * accepts a dynamic index (a constant would also work). */
    int li;
    for (li = 0; li < c->num_locals_; li++) {
      const struct sl_type *vt;
      if (c->locals_[li].v != base->variable_) continue;
      vt = type_strip(c->locals_[li].v->type_);
      if (!vt) return 0;
      if (vt->kind_ == sltk_array) {
        elem_type = spv_type_for(c, vt->derived_type_);
      } else if (vt->kind_ == sltk_mat2 || vt->kind_ == sltk_mat3 || vt->kind_ == sltk_mat4) {
        int dim = (vt->kind_ == sltk_mat2) ? 2 : (vt->kind_ == sltk_mat3) ? 3 : 4;
        elem_type = spv_type_vec(c, spv_type_float(c), dim);
      } else {
        return 0;
      }
      index_id = gen_expr(f, x->children_[1]);
      if (!index_id) return 0;
      ptr_type = spv_type_ptr(c, elem_type, StorageClassFunction);
      ptr = spv_id(c);
      spv_emit(&c->func_, OpAccessChain,
               (uint32_t[]){ptr_type, ptr, c->locals_[li].id, index_id}, 4);
      return emit_load(f, ptr, elem_type);
    }
    return 0;
  }
  index_id = gen_expr(f, x->children_[1]);
  if (!index_id) return 0;
  member_const = spv_const_int(c, member_index);
  ptr_type = spv_type_ptr(c, elem_type, StorageClassUniform);
  ptr = spv_id(c);
  spv_emit(&c->func_, OpAccessChain,
           (uint32_t[]){ptr_type, ptr, c->uniform_var_, member_const, index_id}, 5);
  return emit_load(f, ptr, elem_type);
}

static uint32_t gen_expr(struct spv_fctx *f, const struct sl_expr *x) {
  struct spv_ctx *c = f->c;
  if (!x) return 0;
  switch (x->op_) {
    case exop_literal: {
      const struct sl_expr_temp *t = &x->literal_value_;
      switch (t->kind_) {
        case sletk_float: return spv_const_float(c, t->v_.f_);
        case sletk_int:   return spv_const_int(c, (int32_t) t->v_.i_);
        case sletk_bool:  return t->v_.b_ ? spv_const_int(c, 1) : spv_const_int(c, 0);
        default: return 0;
      }
    }
    case exop_variable: return gen_variable(f, x->variable_);
    case exop_component_selection: return gen_swizzle(f, x);
    case exop_array_subscript: return gen_array_subscript(f, x);
    case exop_field_selection: {
      /* A struct uniform flattens into per-field block members with dotted
       * names (s.a, s.b, a.b.c); build the dotted path and load that member.
       * Non-uniform field selection on a local struct value is not supported
       * here (would need OpCompositeExtract); decline in that case. */
      char path[256];
      const struct sl_expr *b = x;
      size_t off = 0;
      /* Walk down to the base variable, prepending field idents. */
      char fields[8][64];
      int nfields = 0;
      while (b && b->op_ == exop_field_selection && nfields < 8) {
        const char *id = (b->field_selection_ && b->field_selection_->ident_) ? b->field_selection_->ident_ : NULL;
        if (!id) return 0;
        strncpy(fields[nfields], id, sizeof(fields[0]) - 1);
        fields[nfields][sizeof(fields[0]) - 1] = 0;
        nfields++;
        b = b->children_[0];
      }
      if (!b || b->op_ != exop_variable || !b->variable_ || !b->variable_->name_) return 0;
      off = (size_t) snprintf(path, sizeof(path), "%s", b->variable_->name_);
      {
        int k;
        for (k = nfields - 1; k >= 0; k--) {
          size_t l = strlen(fields[k]);
          if (off + 1 + l >= sizeof(path)) return 0;
          path[off++] = '.';
          memcpy(path + off, fields[k], l);
          off += l;
          path[off] = 0;
        }
      }
      {
        uint32_t u = gen_uniform(f, path);
        if (!u) { c->error_ = 1; return 0; }
        return u;
      }
    }
    case exop_constructor: return gen_constructor(f, x);
    case exop_function_call: return gen_function_call(f, x);
    case exop_negate: {
      uint32_t a = gen_expr(f, x->children_[0]);
      uint32_t rtype = spv_type_for_kind(c, expr_kind(f, x));
      uint32_t id;
      if (!a) return 0;
      id = spv_id(c);
      spv_emit(&c->func_, kind_is_float(expr_kind(f, x)) ? OpFNegate : OpSNegate,
               (uint32_t[]){rtype, id, a}, 3);
      return id;
    }
    case exop_logical_not: {
      uint32_t a = gen_expr(f, x->children_[0]);
      uint32_t rtype = spv_type_for_kind(c, expr_kind(f, x));
      uint32_t id;
      if (!a) return 0;
      id = spv_id(c);
      spv_emit(&c->func_, OpLogicalNot, (uint32_t[]){rtype, id, a}, 3);
      return id;
    }
    case exop_add: case exop_subtract: case exop_multiply: case exop_divide:
    case exop_lt: case exop_le: case exop_gt: case exop_ge:
    case exop_eq: case exop_ne: case exop_logical_and: case exop_logical_or: {
      uint32_t a = gen_expr(f, x->children_[0]);
      uint32_t b = gen_expr(f, x->children_[1]);
      sl_type_kind_t lk = expr_kind(f, x->children_[0]);
      sl_type_kind_t rk = expr_kind(f, x->children_[1]);
      uint32_t rtype = spv_type_for_kind(c, expr_kind(f, x));
      if (!a || !b) return 0;
      /* Matrix * vector / matrix * matrix need dedicated opcodes. */
      if (x->op_ == exop_multiply && (lk == sltk_mat2 || lk == sltk_mat3 || lk == sltk_mat4)) {
        uint32_t id = spv_id(c);
        uint16_t opc;
        if (rk == sltk_mat2 || rk == sltk_mat3 || rk == sltk_mat4) opc = OpMatrixTimesMatrix;
        else if (expr_ncomp(f, x->children_[1]) > 1) opc = OpMatrixTimesVector;
        else opc = OpMatrixTimesScalar;
        spv_emit(&c->func_, opc, (uint32_t[]){rtype, id, a, b}, 4);
        return id;
      }
      if (x->op_ == exop_multiply && (rk == sltk_mat2 || rk == sltk_mat3 || rk == sltk_mat4)) {
        uint32_t id = spv_id(c);
        uint16_t opc = (expr_ncomp(f, x->children_[0]) > 1) ? OpVectorTimesMatrix : OpMatrixTimesScalar;
        spv_emit(&c->func_, opc, (uint32_t[]){rtype, id, a, b}, 4);
        return id;
      }
      if (x->op_ == exop_multiply && kind_is_float(lk) && kind_is_float(rk) &&
          (expr_ncomp(f, x->children_[0]) != expr_ncomp(f, x->children_[1]))) {
        uint32_t id = spv_id(c);
        spv_emit(&c->func_, OpVectorTimesScalar, (uint32_t[]){rtype, id, a, b}, 4);
        return id;
      }
      /* Non-multiply vector op scalar (add/sub/div/compare): broadcast the scalar
       * to the result width so all operands match the result type. */
      if (kind_is_float(lk) && kind_is_float(rk) && expr_ncomp(f, x->children_[0]) != expr_ncomp(f, x->children_[1])) {
        int rn = expr_ncomp(f, x->children_[0]);
        if (rn < expr_ncomp(f, x->children_[1])) rn = expr_ncomp(f, x->children_[1]);
        if (expr_ncomp(f, x->children_[0]) == 1) a = broadcast_scalar(c, a, rn, rtype);
        if (expr_ncomp(f, x->children_[1]) == 1) b = broadcast_scalar(c, b, rn, rtype);
      }
      return gen_binary(f, x->op_, a, b, lk, rtype);
    }
    case exop_assign: {
      uint32_t lv = gen_lvalue(f, x->children_[0]);
      uint32_t v = gen_expr(f, x->children_[1]);
      if (!lv || !v) return 0;
      if (lv == c->position_var_) v = flip_position_y(f, v);
      emit_store(f, lv, v);
      return v;
    }
    case exop_mul_assign:
    case exop_div_assign:
    case exop_add_assign:
    case exop_sub_assign: {
      expr_op_t bop = (x->op_ == exop_mul_assign) ? exop_multiply :
                      (x->op_ == exop_div_assign) ? exop_divide :
                      (x->op_ == exop_add_assign) ? exop_add : exop_subtract;
      uint32_t lv = gen_lvalue(f, x->children_[0]);
      sl_type_kind_t lk;
      uint32_t old, rhs, v, rtype;
      if (!lv) return 0;
      lk = expr_kind(f, x->children_[0]);
      old = emit_load(f, lv, spv_type_for_kind(c, lk));
      rhs = gen_expr(f, x->children_[1]);
      if (!old || !rhs) return 0;
      /* Result type: the vector width of the (possibly vector) left side. */
      rtype = spv_type_for_kind(c, lk);
      {
        int ln = expr_ncomp(f, x->children_[0]);
        int rn = expr_ncomp(f, x->children_[1]);
        if (kind_is_float(lk) && ln > 1 && rn == 1) {
          if (bop == exop_multiply) {
            uint32_t id = spv_id(c);
            spv_emit(&c->func_, OpVectorTimesScalar, (uint32_t[]){rtype, id, old, rhs}, 4);
            v = id;
          } else {
            rhs = broadcast_scalar(c, rhs, ln, rtype);
            v = gen_binary(f, bop, old, rhs, lk, rtype);
          }
        } else {
          v = gen_binary(f, bop, old, rhs, lk, rtype);
        }
      }
      if (!v) return 0;
      emit_store(f, lv, v);
      return v;
    }
    case exop_sequence:
      return x->num_children_ ? gen_expr(f, x->children_[x->num_children_ - 1]) : 0;
    case exop_pre_inc: case exop_pre_dec:
    case exop_post_inc: case exop_post_dec: {
      /* ++x / --x / x++ / x-- : load, +/- 1, store; return the new value for
       * pre, the old value for post. */
      uint32_t lv = gen_lvalue(f, x->children_[0]);
      sl_type_kind_t lk;
      uint32_t old, one, nv, rtype;
      int is_dec = (x->op_ == exop_pre_dec || x->op_ == exop_post_dec);
      int is_post = (x->op_ == exop_post_inc || x->op_ == exop_post_dec);
      if (!lv) return 0;
      lk = expr_kind(f, x->children_[0]);
      rtype = spv_type_for_kind(c, lk);
      old = emit_load(f, lv, rtype);
      if (!old) return 0;
      one = emit_constant_one(c, lk);
      if (!one) return 0;
      nv = gen_binary(f, is_dec ? exop_subtract : exop_add, old, one, lk, rtype);
      if (!nv) return 0;
      emit_store(f, lv, nv);
      return is_post ? old : nv;
    }
    case exop_conditional: {
      /* cond ? a : b -> OpSelect. The condition is a scalar bool in GLSL; the
       * result type is the (common) type of a and b. OpSelect wants the
       * condition to match the vector width, so splat a scalar bool when the
       * result is a vector. */
      uint32_t cond = gen_expr(f, x->children_[0]);
      uint32_t a = gen_expr(f, x->children_[1]);
      uint32_t b = gen_expr(f, x->children_[2]);
      uint32_t rtype = spv_type_for_kind(c, expr_kind(f, x));
      int rn = expr_ncomp(f, (struct sl_expr *) x);
      uint32_t id;
      if (!cond || !a || !b) return 0;
      if (rn > 1 && expr_ncomp(f, x->children_[0]) == 1) {
        cond = broadcast_scalar(c, cond, rn, spv_type_vec(c, spv_type_bool(c), rn));
      }
      id = spv_id(c);
      spv_emit(&c->func_, OpSelect, (uint32_t[]){rtype, id, cond, a, b}, 5);
      return id;
    }
    default:
      c->error_ = 1; /* unsupported expression -> decline */
      return 0;
  }
}

/* -------------------------------------------------------------------------
 * Statements.
 * ------------------------------------------------------------------------- */

static void gen_expr_stmt(struct spv_fctx *f, const struct sl_expr *x) {
  (void) gen_expr(f, x);
}

/* Start a new basic block: emit its OpLabel and clear the terminated flag. */
static void new_block(struct spv_fctx *f, uint32_t label) {
  spv_emit(&f->c->func_, OpLabel, (uint32_t[]){label}, 1);
  f->terminated_ = 0;
}

/* Emit an unconditional branch to `label` unless the current block already
 * ended (return/kill/branch). */
static void branch_if_open(struct spv_fctx *f, uint32_t label) {
  if (!f->terminated_) {
    spv_emit(&f->c->func_, OpBranch, (uint32_t[]){label}, 1);
    f->terminated_ = 1;
  }
}

static void gen_stmt(struct spv_fctx *f, const struct sl_stmt *s) {
  struct spv_ctx *c = f->c;
  if (!s) return;
  switch (s->kind_) {
    case slsk_expression:
      if (s->expr_) gen_expr_stmt(f, s->expr_);
      break;
    case slsk_discard:
      spv_emit(&c->func_, OpKill, NULL, 0);
      f->terminated_ = 1;
      break;
    case slsk_return:
      if (s->expr_) {
        uint32_t v = gen_expr(f, s->expr_);
        spv_emit(&c->func_, OpReturnValue, (uint32_t[]){v}, 1);
      } else {
        spv_emit(&c->func_, OpReturn, NULL, 0);
      }
      f->terminated_ = 1;
      break;
    case slsk_compound:
      gen_block(f, s);
      break;
    case slsk_if: {
      uint32_t cond = gen_expr(f, s->condition_);
      uint32_t then_label = spv_id(c);
      uint32_t else_label = spv_id(c);
      uint32_t merge_label = spv_id(c);
      int has_else = (s->false_branch_ != NULL);
      if (!cond) { c->error_ = 1; break; }
      spv_emit(&c->func_, OpSelectionMerge, (uint32_t[]){merge_label, 0}, 2);
      spv_emit(&c->func_, OpBranchConditional,
               (uint32_t[]){cond, then_label, has_else ? else_label : merge_label}, 3);
      f->terminated_ = 1;
      /* then */
      new_block(f, then_label);
      gen_stmt(f, s->true_branch_);
      branch_if_open(f, merge_label);
      /* else */
      if (has_else) {
        new_block(f, else_label);
        gen_stmt(f, s->false_branch_);
        branch_if_open(f, merge_label);
      }
      /* merge */
      new_block(f, merge_label);
      break;
    }
    case slsk_while: {
      uint32_t header = spv_id(c);
      uint32_t body = spv_id(c);
      uint32_t cont = spv_id(c);
      uint32_t merge = spv_id(c);
      branch_if_open(f, header);
      new_block(f, header);
      {
        uint32_t cond = gen_expr(f, s->condition_);
        if (!cond) { c->error_ = 1; break; }
        spv_emit(&c->func_, OpLoopMerge, (uint32_t[]){merge, cont, 0}, 3);
        spv_emit(&c->func_, OpBranchConditional, (uint32_t[]){cond, body, merge}, 3);
        f->terminated_ = 1;
      }
      if (f->num_loops_ < 16) {
        f->loops_[f->num_loops_].break_label = merge;
        f->loops_[f->num_loops_].continue_label = cont;
      }
      f->num_loops_++;
      new_block(f, body);
      gen_stmt(f, s->true_branch_);
      branch_if_open(f, cont);
      new_block(f, cont);
      spv_emit(&c->func_, OpBranch, (uint32_t[]){header}, 1);
      f->terminated_ = 1;
      f->num_loops_--;
      new_block(f, merge);
      break;
    }
    case slsk_do: {
      uint32_t header = spv_id(c);
      uint32_t body = spv_id(c);
      uint32_t cont = spv_id(c);
      uint32_t merge = spv_id(c);
      branch_if_open(f, header);
      new_block(f, header);
      spv_emit(&c->func_, OpLoopMerge, (uint32_t[]){merge, cont, 0}, 3);
      spv_emit(&c->func_, OpBranch, (uint32_t[]){body}, 1);
      f->terminated_ = 1;
      if (f->num_loops_ < 16) {
        f->loops_[f->num_loops_].break_label = merge;
        f->loops_[f->num_loops_].continue_label = cont;
      }
      f->num_loops_++;
      new_block(f, body);
      gen_stmt(f, s->true_branch_);
      branch_if_open(f, cont);
      new_block(f, cont);
      {
        uint32_t cond = gen_expr(f, s->condition_);
        if (!cond) { c->error_ = 1; break; }
        spv_emit(&c->func_, OpBranchConditional, (uint32_t[]){cond, header, merge}, 3);
        f->terminated_ = 1;
      }
      f->num_loops_--;
      new_block(f, merge);
      break;
    }
    case slsk_for: {
      uint32_t header = spv_id(c);
      uint32_t body = spv_id(c);
      uint32_t cont = spv_id(c);
      uint32_t merge = spv_id(c);
      /* prep and prep_cond run once, in the current block. */
      if (s->prep_) gen_stmt(f, s->prep_);
      if (s->prep_cond_) gen_stmt(f, s->prep_cond_);
      branch_if_open(f, header);
      new_block(f, header);
      {
        uint32_t cond = 0;
        if (s->condition_) {
          cond = gen_expr(f, s->condition_);
          if (!cond) { c->error_ = 1; break; }
        }
        spv_emit(&c->func_, OpLoopMerge, (uint32_t[]){merge, cont, 0}, 3);
        if (cond)
          spv_emit(&c->func_, OpBranchConditional, (uint32_t[]){cond, body, merge}, 3);
        else
          spv_emit(&c->func_, OpBranch, (uint32_t[]){body}, 1);
      }
      f->terminated_ = 1;
      if (f->num_loops_ < 16) {
        f->loops_[f->num_loops_].break_label = merge;
        f->loops_[f->num_loops_].continue_label = cont;
      }
      f->num_loops_++;
      new_block(f, body);
      gen_stmt(f, s->true_branch_);
      branch_if_open(f, cont);
      new_block(f, cont);
      if (s->post_) gen_expr_stmt(f, s->post_);
      spv_emit(&c->func_, OpBranch, (uint32_t[]){header}, 1);
      f->terminated_ = 1;
      f->num_loops_--;
      new_block(f, merge);
      break;
    }
    case slsk_break:
      if (f->num_loops_ <= 0) { c->error_ = 1; break; }
      spv_emit(&c->func_, OpBranch,
               (uint32_t[]){f->loops_[f->num_loops_ - 1].break_label}, 1);
      f->terminated_ = 1;
      break;
    case slsk_continue:
      if (f->num_loops_ <= 0) { c->error_ = 1; break; }
      spv_emit(&c->func_, OpBranch,
               (uint32_t[]){f->loops_[f->num_loops_ - 1].continue_label}, 1);
      f->terminated_ = 1;
      break;
    default:
      c->error_ = 1; /* unsupported statement -> decline */
      break;
  }
}

static void gen_block(struct spv_fctx *f, const struct sl_stmt *body) {
  const struct sl_stmt *s;
  if (!body) return;
  if (body->kind_ == slsk_compound) {
    s = body->true_branch_;
    if (s) {
      do {
        gen_stmt(f, s);
        s = s->next_;
      } while (s && s != body->true_branch_);
    }
  } else {
    gen_stmt(f, body);
  }
}

/* -------------------------------------------------------------------------
 * Local declarations.
 * ------------------------------------------------------------------------- */

static void declare_locals(struct spv_fctx *f, struct sl_function *fn) {
  struct spv_ctx *c = f->c;
  struct sl_variable *v;
  if (!fn->frame_.variables_) return;
  v = fn->frame_.variables_;
  do {
    uint32_t vtype, ptr_type, id;
    if (!v->name_ || v->is_parameter_) { v = v->chain_; continue; }
    if (is_attr_var(v) || is_varying_var(v)) { v = v->chain_; continue; }
    vtype = spv_type_for(c, v->type_);
    ptr_type = spv_type_ptr(c, vtype, StorageClassFunction);
    id = spv_id(c);
    spv_emit(&c->func_, OpVariable, (uint32_t[]){ptr_type, id, StorageClassFunction}, 3);
    spv_name(&c->debug_, id, v->name_);
    if (c->num_locals_ < 256) {
      c->locals_[c->num_locals_].v = v;
      c->locals_[c->num_locals_].id = id;
      c->locals_[c->num_locals_].value_type = vtype;
      c->num_locals_++;
    }
    v = v->chain_;
  } while (v != fn->frame_.variables_);
}

/* -------------------------------------------------------------------------
 * Function + module assembly.
 * ------------------------------------------------------------------------- */

/* Declare the vertex attributes / varyings / outputs and fragment inputs. */
/* Does the expression subtree reference a variable named `name`? */
static int expr_uses_name(const struct sl_expr *x, const char *name) {
  size_t i;
  if (!x) return 0;
  if (x->op_ == exop_variable && x->variable_ && x->variable_->name_ &&
      !strcmp(x->variable_->name_, name))
    return 1;
  if (x->children_) {
    for (i = 0; i < x->num_children_; i++)
      if (expr_uses_name(x->children_[i], name)) return 1;
  }
  return 0;
}

/* Does this single statement (not its siblings) use `name`? */
static int stmt_uses_name(const struct sl_stmt *s, const char *name) {
  if (!s) return 0;
  if (expr_uses_name(s->expr_, name) || expr_uses_name(s->condition_, name) ||
      expr_uses_name(s->post_, name))
    return 1;
  if (stmt_uses_name(s->prep_, name) || stmt_uses_name(s->prep_cond_, name) ||
      stmt_uses_name(s->true_branch_, name) || stmt_uses_name(s->false_branch_, name))
    return 1;
  return 0;
}

/* Walk every function body in the compilation unit looking for `name`. */
static int cu_uses_name(struct sl_compilation_unit *cu, const char *name) {
  struct sym *s = cu->global_scope_.seq_;
  if (!s) return 0;
  do {
    if (s->kind_ == SK_FUNCTION && s->v_.function_) {
      struct sl_function *fn = s->v_.function_;
      do {
        const struct sl_stmt *body = fn->body_;
        const struct sl_stmt *st = body;
        if (st) {
          do {
            if (stmt_uses_name(st, name)) return 1;
            st = st->next_;
          } while (st && st != body);
        }
        fn = fn->overload_chain_;
      } while (fn && fn != s->v_.function_);
    }
    s = s->next_;
  } while (s && s != cu->global_scope_.seq_);
  return 0;
}

static int declare_interface(struct spv_ctx *c, struct sl_compilation_unit *cu, aex_spirv_stage_t stage) {
  struct sl_variable *v = cu->global_frame_.variables_;
  int loc = 0;
  uint32_t v4 = spv_type_vec(c, spv_type_float(c), 4);

  if (stage == aex_spirv_stage_vertex) {
    /* Attributes: Location = declaration order. */
    if (v) {
      do {
        if (!skip_builtin(v->name_) && is_attr_var(v)) {
          uint32_t vt = spv_type_for(c, v->type_);
          uint32_t id = declare_io_var(c, v->name_, vt, StorageClassInput);
          spv_emit(&c->annot_, OpDecorate, (uint32_t[]){id, DecorationLocation, (uint32_t) loc}, 3);
          add_interface(c, id);
          if (c->num_attrs_ < SPV_MAX_IO) {
            c->attrs_[c->num_attrs_].v = v;
            c->attrs_[c->num_attrs_].id = id;
            c->attrs_[c->num_attrs_].value_type = vt;
            c->num_attrs_++;
          }
          loc++;
        }
        v = v->chain_;
      } while (v != cu->global_frame_.variables_);
    }
    /* Varyings: Location = order. */
    loc = 0;
    v = cu->global_frame_.variables_;
    if (v) {
      do {
        if (!skip_builtin(v->name_) && is_varying_var(v)) {
          uint32_t vt = spv_type_for(c, v->type_);
          uint32_t id = declare_io_var(c, v->name_, vt, StorageClassOutput);
          spv_emit(&c->annot_, OpDecorate, (uint32_t[]){id, DecorationLocation, (uint32_t) loc}, 3);
          add_interface(c, id);
          if (c->num_varyings_ < SPV_MAX_IO) {
            c->vary_out_[c->num_varyings_].v = v;
            c->vary_out_[c->num_varyings_].id = id;
            c->vary_out_[c->num_varyings_].value_type = vt;
            c->num_varyings_++;
          }
          loc++;
        }
        v = v->chain_;
      } while (v != cu->global_frame_.variables_);
    }
    /* gl_Position output. */
    {
      uint32_t ptr = spv_type_ptr(c, v4, StorageClassOutput);
      uint32_t id = spv_id(c);
      spv_emit(&c->types_, OpVariable, (uint32_t[]){ptr, id, StorageClassOutput}, 3);
      spv_emit(&c->annot_, OpDecorate, (uint32_t[]){id, DecorationBuiltIn, BuiltInPosition}, 3);
      spv_name(&c->debug_, id, "gl_Position");
      add_interface(c, id);
      c->position_var_ = id;
    }
  } else {
    /* Fragment inputs: varyings, Location = order. */
    if (v) {
      do {
        if (!skip_builtin(v->name_) && is_varying_var(v)) {
          uint32_t vt = spv_type_for(c, v->type_);
          uint32_t id = declare_io_var(c, v->name_, vt, StorageClassInput);
          spv_emit(&c->annot_, OpDecorate, (uint32_t[]){id, DecorationLocation, (uint32_t) loc}, 3);
          add_interface(c, id);
          if (c->num_varyings_ < SPV_MAX_IO) {
            c->vary_in_[c->num_varyings_].v = v;
            c->vary_in_[c->num_varyings_].id = id;
            c->vary_in_[c->num_varyings_].value_type = vt;
            c->num_varyings_++;
          }
          loc++;
        }
        v = v->chain_;
      } while (v != cu->global_frame_.variables_);
    }
    /* gl_FragColor output at Location 0. */
    {
      uint32_t ptr = spv_type_ptr(c, v4, StorageClassOutput);
      uint32_t id = spv_id(c);
      spv_emit(&c->types_, OpVariable, (uint32_t[]){ptr, id, StorageClassOutput}, 3);
      spv_emit(&c->annot_, OpDecorate, (uint32_t[]){id, DecorationLocation, 0}, 3);
      spv_name(&c->debug_, id, "gl_FragColor");
      add_interface(c, id);
      c->fragcolor_var_ = id;
    }
    /* gl_FragCoord input (BuiltIn FragCoord, vec4) and gl_FrontFacing
     * (BuiltIn FrontFacing, bool). Both are inputs; declare them only when the
     * shader reads them, so unrelated shaders are unchanged. */
    if (cu_uses_name(cu, "gl_FragCoord")) {
      uint32_t ptr = spv_type_ptr(c, v4, StorageClassInput);
      uint32_t id = spv_id(c);
      spv_emit(&c->types_, OpVariable, (uint32_t[]){ptr, id, StorageClassInput}, 3);
      spv_emit(&c->annot_, OpDecorate, (uint32_t[]){id, DecorationBuiltIn, BuiltInFragCoord}, 3);
      spv_name(&c->debug_, id, "gl_FragCoord");
      add_interface(c, id);
      c->fragcoord_var_ = id;
    }
    if (cu_uses_name(cu, "gl_FrontFacing")) {
      uint32_t ptr = spv_type_ptr(c, spv_type_bool(c), StorageClassInput);
      uint32_t id = spv_id(c);
      spv_emit(&c->types_, OpVariable, (uint32_t[]){ptr, id, StorageClassInput}, 3);
      spv_emit(&c->annot_, OpDecorate, (uint32_t[]){id, DecorationBuiltIn, BuiltInFrontFacing}, 3);
      spv_name(&c->debug_, id, "gl_FrontFacing");
      add_interface(c, id);
      c->frontfacing_var_ = id;
    }
  }
  return 0;
}

/* Emit one user-defined (or main) function into c->func_: OpFunction, the
 * parameter OpFunctionParameters, the entry OpLabel, hoisted locals, the body,
 * and a closing OpReturn if the body falls through. Parameters are by value
 * (GLSL `in`); their value ids go in f->params_ so gen_variable returns them
 * directly. Returns the function id, or 0 on failure (c->error_ set). */
static uint32_t emit_function(struct spv_ctx *c, struct sl_compilation_unit *cu,
                              struct sl_type_base *tb, struct sl_function *fn) {
  struct spv_fctx f;
  uint32_t fn_type, label, ret_type, fn_id;
  uint32_t param_types[32];
  size_t np, i;

  np = fn->num_parameters_;
  if (np > 32) return 0;
  ret_type = spv_type_for(c, fn->return_type_);
  if (!ret_type) return 0;
  for (i = 0; i < np; i++) {
    param_types[i] = spv_type_for(c, fn->parameters_[i].type_);
    if (!param_types[i]) return 0;
  }
  fn_type = spv_type_function(c, ret_type, param_types, (int) np);
  fn_id = spv_id(c);
  spv_emit(&c->func_, OpFunction, (uint32_t[]){ret_type, fn_id, 0, fn_type}, 4);

  memset(&f, 0, sizeof(f));
  f.c = c; f.cu = cu; f.tb = tb;
  /* Parameters: each is an OpFunctionParameter value id. */
  for (i = 0; i < np; i++) {
    uint32_t pid = spv_id(c);
    spv_emit(&c->func_, OpFunctionParameter, (uint32_t[]){param_types[i], pid}, 2);
    if (fn->parameters_[i].variable_ && fn->parameters_[i].variable_->name_) {
      if (f.num_params_ < 32) {
        f.params_[f.num_params_].name = fn->parameters_[i].variable_->name_;
        f.params_[f.num_params_].id = pid;
        f.params_[f.num_params_].type = param_types[i];
        f.num_params_++;
      }
    }
  }
  label = spv_id(c);
  spv_emit(&c->func_, OpLabel, (uint32_t[]){label}, 1);
  if (fn->name_) spv_name(&c->debug_, fn_id, fn->name_);
  declare_locals(&f, fn);
  if (fn->body_) gen_block(&f, fn->body_);
  if (!f.terminated_) spv_emit(&c->func_, OpReturn, NULL, 0);
  spv_emit(&c->func_, OpFunctionEnd, NULL, 0);
  return fn_id;
}

/* Emit every user-defined function in the compilation unit (non-main, with a
 * body) into c->func_, recording its id in c->funcs_ so gen_function_call can
 * find it. main is emitted separately so its id is known for the entry point. */
static void emit_user_functions(struct spv_ctx *c, struct sl_compilation_unit *cu,
                                struct sl_type_base *tb) {
  struct sym *s = cu->global_scope_.seq_;
  if (!s) return;
  do {
    if (s->kind_ == SK_FUNCTION) {
      struct sl_function *fn = s->v_.function_;
      if (fn) {
        do {
          if (fn->body_ && strcmp(fn->name_, "main") && c->num_funcs_ < 64) {
            /* Skip if already emitted (overload chain can visit twice). */
            int fi, seen = 0;
            for (fi = 0; fi < c->num_funcs_; fi++)
              if (c->funcs_[fi].fn == fn) { seen = 1; break; }
            if (!seen) {
              uint32_t id = emit_function(c, cu, tb, fn);
              if (!id) { c->error_ = 1; return; }
              c->funcs_[c->num_funcs_].fn = fn;
              c->funcs_[c->num_funcs_].id = id;
              c->num_funcs_++;
            }
          }
          fn = fn->overload_chain_;
        } while (fn && fn != s->v_.function_);
      }
    }
    s = s->next_;
  } while (s && s != cu->global_scope_.seq_);
}

static int emit_module(struct sl_shader *shader, aex_spirv_stage_t stage,
                       struct sl_uniform_table *ut, uint32_t **out_words, size_t *out_n) {
  struct spv_ctx c;
  struct sl_compilation_unit *cu = &shader->cu_;
  struct sl_function *main_fn;
  struct spv_words out;
  size_t i;
  uint32_t header[5];
  uint32_t entry_ops[1 + 16];
  size_t nw;
  uint32_t main_id;

  memset(&c, 0, sizeof(c));
  memset(&out, 0, sizeof(out));
  c.next_id_ = 1;
  c.tb_ = &shader->tb_;
  c.ut_ = ut;

  main_fn = sl_compilation_unit_find_function(cu, "main");
  if (!main_fn || !main_fn->body_) return -1;

  /* Well-known constants we reference during codegen. */
  c.c_int_0_ = spv_const_int(&c, 0);

  /* GLSL.std.450 import. */
  c.glsl450_ = spv_id(&c);
  {
    uint32_t ops[1 + 16];
    uint32_t sw[16];
    size_t n;
    ops[0] = c.glsl450_;
    n = spv_str_words("GLSL.std.450", sw, 16);
    memcpy(ops + 1, sw, n * sizeof(uint32_t));
    spv_emit(&c.exts_, OpExtInstImport, ops, 1 + n);
  }

  /* Interface + uniforms. */
  if (declare_interface(&c, cu, stage)) return -1;
  if (build_uniforms(&c, cu)) return -1;

  /* Emit user-defined helper functions first (NanoVG's sdroundrect, scissorMask,
   * strokeMask), recording their ids, then main. The function may reference
   * types/constants/globals appended on demand to types_/annot_/debug_, which are
   * assembled before func_ at the end, so on-demand emission during codegen is
   * fine. */
  emit_user_functions(&c, cu, &shader->tb_);
  if (c.error_) return -1;
  main_id = emit_function(&c, cu, &shader->tb_, main_fn);
  if (!main_id || c.error_) return -1;

  /* Capability + memory model. */
  spv_emit(&c.caps_, OpCapability, (uint32_t[]){CapabilityShader}, 1);
  spv_emit(&c.memmodel_, OpMemoryModel, (uint32_t[]){0, 1}, 2); /* Logical, GLSL450 */

  /* Entry point: ExecutionModel, id, name, interface ids. */
  entry_ops[0] = main_id;
  nw = spv_str_words("main", entry_ops + 1, 16);
  {
    uint32_t ops[1 + 16 + SPV_MAX_IO * 3];
    size_t k;
    ops[0] = (stage == aex_spirv_stage_vertex) ? ExecutionModelVertex : ExecutionModelFragment;
    ops[1] = main_id;
    memcpy(ops + 2, entry_ops + 1, nw * sizeof(uint32_t));
    k = 2 + nw;
    for (i = 0; i < (size_t) c.num_interface_; i++) ops[k++] = c.interface_ids_[i];
    spv_emit(&c.entry_, OpEntryPoint, ops, k);
  }
  if (stage == aex_spirv_stage_fragment)
    spv_emit(&c.execmode_, OpExecutionMode, (uint32_t[]){main_id, ExecutionModeOriginUpperLeft}, 2);

  /* Concatenate: header, caps, exts, memmodel, entry, execmode, debug, annot,
   * types, func. */
  spv_reserve(&out, 5 + c.caps_.n_ + c.exts_.n_ + c.memmodel_.n_ + c.entry_.n_ +
                    c.execmode_.n_ + c.debug_.n_ + c.annot_.n_ + c.types_.n_ + c.func_.n_);
  header[0] = SPV_MAGIC;
  header[1] = SPV_VERSION_1_0;
  header[2] = 0; /* generator (0 = unknown) */
  header[3] = c.next_id_; /* bound */
  header[4] = 0; /* schema */
  memcpy(out.w_, header, 5 * sizeof(uint32_t));
  out.n_ = 5;
  {
    struct spv_words *secs[] = { &c.caps_, &c.exts_, &c.memmodel_, &c.entry_, &c.execmode_,
                                 &c.debug_, &c.annot_, &c.types_, &c.func_ };
    size_t s;
    for (s = 0; s < sizeof(secs)/sizeof(secs[0]); s++) {
      if (secs[s]->n_) {
        memcpy(out.w_ + out.n_, secs[s]->w_, secs[s]->n_ * sizeof(uint32_t));
        out.n_ += secs[s]->n_;
      }
    }
  }

  *out_words = out.w_;
  *out_n = out.n_;

  /* Free section buffers (out.w_ is the merged copy). */
  {
    struct spv_words *secs[] = { &c.caps_, &c.exts_, &c.memmodel_, &c.entry_, &c.execmode_,
                                 &c.debug_, &c.annot_, &c.types_, &c.func_ };
    size_t s;
    for (s = 0; s < sizeof(secs)/sizeof(secs[0]); s++) free(secs[s]->w_);
  }
  return 0;
}

/* -------------------------------------------------------------------------
 * Public entry points.
 * ------------------------------------------------------------------------- */

int aex_spirv_emit_shader(struct sl_shader *shader, aex_spirv_stage_t stage,
                          struct sl_uniform_table *uniform_table,
                          uint32_t **out_words, size_t *out_num_words) {
  if (!shader || !out_words || !out_num_words) return -1;
  return emit_module(shader, stage, uniform_table, out_words, out_num_words);
}

int aex_spirv_translate(const char *glsl_source, int is_vertex,
                        uint32_t **out_words, size_t *out_num_words) {
  struct sl_shader sh;
  const char *strings[1];
  int r;

  if (out_words) *out_words = NULL;
  if (out_num_words) *out_num_words = 0;
  if (!glsl_source || !out_words || !out_num_words) return -1;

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

  r = aex_spirv_emit_shader(&sh, is_vertex ? aex_spirv_stage_vertex
                                           : aex_spirv_stage_fragment,
                            NULL, out_words, out_num_words);
  sl_shader_cleanup(&sh);
  return r;
}

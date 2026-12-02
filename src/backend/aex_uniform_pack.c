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

#include "sl_uniforms.h"
#include "sl_reg_alloc.h"
#include "aex_hlsl_emitter.h" /* aex_hlsl_uniform_kind_info: the block layout */
#include "aex_uniform_pack.h"

/* One exported uniform-block member: where its words come from (the table slab),
 * how many 16-byte slots it occupies, and where it lands in the block image. */
struct aex_uniform_plan_entry {
  const void *slab_;
  size_t      words_per_slot_;
  size_t      slots_;
  size_t      dst_slot_;
};

/* Build (once) and cache the block plan on the uniform table, so the per-draw
 * pack is a plain copy instead of re-walking the uniform table's locations.
 * Returns 0 on success, -1 on failure. */
static int aex_uniform_plan_build(struct sl_uniform_table *ut) {
  size_t num_locations = 0;
  size_t max_name_length = 0;
  char *name_buf;
  struct aex_uniform_plan_entry *plan;
  size_t plan_num = 0;
  size_t slot = 0;
  size_t loc;

  if (sl_uniform_table_num_locations(ut, &num_locations)) return -1;
  if (sl_uniform_table_max_name_length(ut, &max_name_length)) return -1;

  if (!num_locations) {
    ut->block_plan_built_ = 1;
    return 0;
  }

  name_buf = (char *) malloc(max_name_length + 1);
  if (!name_buf) return -1;
  plan = (struct aex_uniform_plan_entry *) malloc(num_locations * sizeof(*plan));
  if (!plan) { free(name_buf); return -1; }

  /* Iteration/skip rule must match the emitters, so member N in the block is at
   * byte N*16: skip builtin gl_* uniforms and sampler bindings. A matrix is
   * column-major; each column is one 16-byte slot. */
  for (loc = 0; loc < num_locations; loc++) {
    void *slab = NULL;
    sl_reg_alloc_kind_t kind = slrak_void;
    size_t name_length = 0;
    size_t words = 0;
    size_t slots = 0;
    if (sl_uniform_get_location_info(ut, loc, &slab, &kind, &name_length, name_buf, NULL, NULL)) {
      free(plan); free(name_buf); return -1;
    }
    name_buf[name_length] = 0;
    if (!strncmp(name_buf, "gl_", 3)) continue;
    if (kind == slrak_sampler2D || kind == slrak_samplerCube) continue;
    if (aex_hlsl_uniform_kind_info((int) kind, &words, &slots, NULL)) {
      free(plan); free(name_buf); return -1;
    }
    plan[plan_num].slab_ = slab;
    plan[plan_num].slots_ = slots;
    plan[plan_num].words_per_slot_ = slots ? words / slots : 0;
    plan[plan_num].dst_slot_ = slot;
    plan_num++;
    slot += slots;
  }
  free(name_buf);

  ut->block_plan_ = plan;
  ut->block_plan_num_ = plan_num;
  ut->block_bytes_ = slot * 16;
  ut->block_plan_built_ = 1;
  return 0;
}

/* Pack the program uniform table into a GPU uniform-block image. See the header
 * for the layout contract. This is the one definition shared by the D3D11,
 * Vulkan and Metal backends. The block layout is cached on the table (see
 * sl_uniform_table); only the values are copied per draw. */
uint8_t *aex_pack_uniform_block(struct sl_uniform_table *ut, size_t *pbytes) {
  const struct aex_uniform_plan_entry *plan;
  uint8_t *data;
  size_t i;

  *pbytes = 0;
  if (!ut) return NULL;

  if (!ut->block_plan_built_) {
    if (aex_uniform_plan_build(ut)) return NULL;
  }
  if (!ut->block_bytes_) return NULL;

  data = (uint8_t *) calloc(ut->block_bytes_, 1);
  if (!data) return NULL;

  plan = (const struct aex_uniform_plan_entry *) ut->block_plan_;
  for (i = 0; i < ut->block_plan_num_; i++) {
    size_t col;
    for (col = 0; col < plan[i].slots_; col++) {
      size_t w;
      for (w = 0; w < plan[i].words_per_slot_; w++) {
        ((uint32_t *) (data + (plan[i].dst_slot_ + col) * 16))[w] =
          ((const uint32_t *) plan[i].slab_)[col * plan[i].words_per_slot_ + w];
      }
    }
  }
  *pbytes = ut->block_bytes_;
  return data;
}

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

/* Pack the program uniform table into a GPU uniform-block image. See the header
 * for the layout contract. This is the one definition shared by the D3D11 and
 * Vulkan backends (the D3D11 backend used to carry its own copy). */
uint8_t *aex_pack_uniform_block(struct sl_uniform_table *ut, size_t *pbytes) {
  size_t num_locations = 0;
  size_t max_name_length = 0;
  char *name_buf;
  uint8_t *data;
  size_t loc;
  size_t slot = 0;
  size_t total_slots = 0;
  int r;

  *pbytes = 0;
  if (!ut) return NULL;
  if (sl_uniform_table_num_locations(ut, &num_locations)) return NULL;
  if (!num_locations) return NULL;
  if (sl_uniform_table_max_name_length(ut, &max_name_length)) return NULL;

  name_buf = (char *) malloc(max_name_length + 1);
  if (!name_buf) return NULL;

  /* First pass: total number of 16-byte slots (a matrix takes one per column),
   * skipping builtin gl_* uniforms, so we allocate exactly once. */
  for (loc = 0; loc < num_locations; loc++) {
    sl_reg_alloc_kind_t kind = slrak_void;
    size_t name_length = 0;
    size_t slots = 0;
    r = sl_uniform_get_location_info(ut, loc, NULL, &kind, &name_length, name_buf, NULL, NULL);
    if (r) { free(name_buf); return NULL; }
    name_buf[name_length] = 0;
    if (!strncmp(name_buf, "gl_", 3)) continue;
    /* Samplers are texture/sampler bindings, not uniform-block members. */
    if (kind == slrak_sampler2D || kind == slrak_samplerCube) continue;
    if (aex_hlsl_uniform_kind_info((int) kind, NULL, &slots, NULL)) { free(name_buf); return NULL; }
    total_slots += slots;
  }
  if (!total_slots) { free(name_buf); return NULL; }

  data = (uint8_t *) calloc(total_slots, 16);
  if (!data) { free(name_buf); return NULL; }

  /* Second pass: fill. Same iteration/skip rule as the emitters, so member N in
   * the block is at byte N*16 here. A matrix is column-major: each column
   * occupies one 16-byte slot, the column's words first, the rest zero. */
  for (loc = 0; loc < num_locations; loc++) {
    void *slab = NULL;
    sl_reg_alloc_kind_t kind = slrak_void;
    size_t name_length = 0;
    size_t words = 0;
    size_t slots = 0;
    size_t col;
    r = sl_uniform_get_location_info(ut, loc, &slab, &kind, &name_length, name_buf, NULL, NULL);
    if (r) { free(data); free(name_buf); return NULL; }
    name_buf[name_length] = 0;
    if (!strncmp(name_buf, "gl_", 3)) continue;
    /* Samplers are texture/sampler bindings, not uniform-block members. */
    if (kind == slrak_sampler2D || kind == slrak_samplerCube) continue;
    if (aex_hlsl_uniform_kind_info((int) kind, &words, &slots, NULL)) { free(data); free(name_buf); return NULL; }
    {
      size_t words_per_slot = words / slots;
      for (col = 0; col < slots; col++) {
        size_t w;
        for (w = 0; w < words_per_slot; w++) {
          ((uint32_t *) (data + (slot + col) * 16))[w] =
            ((const uint32_t *) slab)[col * words_per_slot + w];
        }
      }
    }
    slot += slots;
  }
  free(name_buf);
  *pbytes = slot * 16;
  return data;
}

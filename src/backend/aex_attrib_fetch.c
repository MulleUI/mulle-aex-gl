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

#include "attrib_set.h"
#include "data_buffer.h"
#include "aex_attrib_fetch.h"

/* One component of one attribute for one vertex, as a float. Mirrors the switch
 * in primitive_assembly_gather_attribs (primitive_assembly.c) case for case:
 * same element offset, same stride handling (stride_==sizeof(type) means tight),
 * same index lookup, same normalize formulas, same generic-value fallback. Keep
 * these two in lockstep; the GPU test compares against the software oracle. */
float aex_attrib_fetch_component(const struct attrib *attr,
                                 int element_index,
                                 size_t row,
                                 const uint32_t *indices) {
  uint32_t index;
  uint8_t *base;

  if (!attr->enabled_ || attr->size_ <= element_index) {
    return attr->generic_values_[element_index];
  }

  index = indices ? indices[row] : (uint32_t) row;
  if (attr->buf_) {
    base = ((uint8_t *) attr->buf_->data_) + (uintptr_t) attr->ptr_;
  } else {
    base = (uint8_t *) attr->ptr_;
  }

  switch (attr->data_type_) {
    case ADT_BYTE: {
      const int8_t *p = (const int8_t *) base + element_index;
      int8_t v;
      if (attr->stride_ != sizeof(int8_t)) {
        v = *(const int8_t *) (((const uint8_t *) p) + attr->stride_ * index);
      } else {
        v = p[index];
      }
      if (!attr->normalize_) return (float) v;
      return (((float) v) + 128.f) * (2.f / 255) - 1.f;
    }
    case ADT_UNSIGNED_BYTE: {
      const uint8_t *p = (const uint8_t *) base + element_index;
      uint8_t v;
      if (attr->stride_ != sizeof(uint8_t)) {
        v = *(const uint8_t *) (((const uint8_t *) p) + attr->stride_ * index);
      } else {
        v = p[index];
      }
      if (!attr->normalize_) return (float) v;
      return ((float) v) * (1.f / 255);
    }
    case ADT_SHORT: {
      const int16_t *p = (const int16_t *) base + element_index;
      int16_t v;
      if (attr->stride_ != sizeof(int16_t)) {
        v = *(const int16_t *) (((const uint8_t *) p) + attr->stride_ * index);
      } else {
        v = p[index];
      }
      if (!attr->normalize_) return (float) v;
      return (((float) v) + 32768.f) * (2.f / 65535) - 1.f;
    }
    case ADT_UNSIGNED_SHORT: {
      const uint16_t *p = (const uint16_t *) base + element_index;
      uint16_t v;
      if (attr->stride_ != sizeof(uint16_t)) {
        v = *(const uint16_t *) (((const uint8_t *) p) + attr->stride_ * index);
      } else {
        v = p[index];
      }
      if (!attr->normalize_) return (float) v;
      return ((float) v) * (1.f / 65535);
    }
    case ADT_INT: {
      const int32_t *p = (const int32_t *) base + element_index;
      int32_t v;
      if (attr->stride_ != sizeof(int32_t)) {
        v = *(const int32_t *) (((const uint8_t *) p) + attr->stride_ * index);
      } else {
        v = p[index];
      }
      if (!attr->normalize_) return (float) v;
      return (((float) v) + 2147483648.f) * (2.f / 65535) - 1.f;
    }
    case ADT_UNSIGNED_INT: {
      const uint32_t *p = (const uint32_t *) base + element_index;
      uint32_t v;
      if (attr->stride_ != sizeof(uint32_t)) {
        v = *(const uint32_t *) (((const uint8_t *) p) + attr->stride_ * index);
      } else {
        v = p[index];
      }
      if (!attr->normalize_) return (float) v;
      return ((float) v) * (1.f / 4294967295.f);
    }
    case ADT_FIXED: {
      const int32_t *p = (const int32_t *) base + element_index;
      int32_t v;
      if (attr->stride_ != sizeof(int32_t)) {
        v = *(const int32_t *) (((const uint8_t *) p) + attr->stride_ * index);
      } else {
        v = p[index];
      }
      return ((float) v) / 65536.f;
    }
    case ADT_FLOAT: {
      const float *p = (const float *) base + element_index;
      if (attr->stride_ != sizeof(float)) {
        return *(const float *) (((const uint8_t *) p) + attr->stride_ * index);
      }
      return p[index];
    }
  }
  return 0.f;
}

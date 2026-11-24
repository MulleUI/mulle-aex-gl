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

#ifndef AEX_ATTRIB_FETCH_H
#define AEX_ATTRIB_FETCH_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

struct attrib;

/* Fetch one component of one attribute value for one vertex, converted to a
 * float exactly as the software rasterizer does (primitive_assembly.c,
 * primitive_assembly_gather_attribs). This is the single definition of "what
 * value does attribute element `element_index` of vertex `row` have" so the GPU
 * packing path and the software path cannot drift.
 *
 * attr:          the attribute (buffer or client pointer, data type, stride,
 *                normalize, enabled, generic values).
 * element_index: which component (0..size_-1) of the attribute value.
 * row:           the vertex index into `indices` (or the raw index if
 *                indices is NULL).
 * indices:       the index buffer as uint32, or NULL for a non-indexed draw.
 *
 * Returns the component as a float. If the attribute is disabled or the element
 * is beyond size_, the generic value for that element is returned, matching the
 * software path. */
float aex_attrib_fetch_component(const struct attrib *attr,
                                 int element_index,
                                 size_t row,
                                 const uint32_t *indices);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* AEX_ATTRIB_FETCH_H */

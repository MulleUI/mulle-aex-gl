/* Copyright 2023-2024 Kinglet B.V.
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

/* Modified by Nat: free every function in the compilation unit at cleanup,
 * walking each symbol's overload chain; before that each compiled shader leaked
 * its functions, their parameter arrays, their bodies and their frames (2026). */

#ifndef SL_COMPILATION_UNIT_H_INCLUDED
#define SL_COMPILATION_UNIT_H_INCLUDED
#include "sl_compilation_unit.h"
#endif

#ifndef STRING_H_INCLUDED
#define STRING_H_INCLUDED
#include <string.h>
#endif

void sl_compilation_unit_init(struct sl_compilation_unit *cu) {
  aex_st_init(&cu->global_scope_, NULL);
  sl_frame_init(&cu->global_frame_);
  sl_exec_call_graph_results_init(&cu->register_counts_);
}

/* Frees every function in the scope, including all overloads of each name.
 * Functions are reachable only through their symbol's overload chain; the
 * sl_function::chain_ / sl_frame::functions_ list described in sl_frame.h was
 * never maintained, so the symbol table is the authoritative list. Without
 * this, each compiled shader leaked its own functions, their parameter arrays,
 * their bodies and their frames. */
static void sl_compilation_unit_free_functions(struct sym_table *st) {
  struct sym *s = st->seq_;
  if (!s) return;
  do {
    if ((s->kind_ == SK_FUNCTION) && s->v_.function_) {
      struct sl_function *head = s->v_.function_;
      struct sl_function *f = head;
      do {
        struct sl_function *next = f->overload_chain_;
        sl_frame_free_function(f);
        f = next;
      } while (f != head);
      /* The payload is gone; leave the symbol itself for aex_st_cleanup(). */
      s->v_.function_ = NULL;
    }
    s = s->next_;
  } while (s != st->seq_);
}

void sl_compilation_unit_cleanup(struct sl_compilation_unit *cu) {
  sl_exec_call_graph_results_cleanup(&cu->register_counts_);
  sl_compilation_unit_free_functions(&cu->global_scope_);
  sl_frame_cleanup(&cu->global_frame_);
  aex_st_cleanup(&cu->global_scope_);
}

struct sl_function *sl_compilation_unit_find_function(struct sl_compilation_unit *cu, const char *name) {
  struct sym *s;
  s = aex_st_find(&cu->global_scope_, name, strlen(name));
  if (s && (s->kind_ == SK_FUNCTION)) return s->v_.function_;
  return NULL;
}

struct sl_variable *sl_compilation_unit_find_variable(struct sl_compilation_unit *cu, const char *name) {
  struct sym *s;
  s = aex_st_find(&cu->global_scope_, name, strlen(name));
  if (s && (s->kind_ == SK_VARIABLE)) return s->v_.variable_;
  return NULL;
}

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

#ifndef DEMO_COMMON_H
#define DEMO_COMMON_H

#include <SDL3/SDL.h>

#include "gl_es2_impl.h"


int   demo_check_shader( gl_es2_uint shader);
int   demo_check_program( gl_es2_uint program);
int   demo_present( SDL_Window *window, unsigned char *pixels);
void  demo_gradient_background( int width, int height);

/* Parse `--backend software|metal|vulkan` from argv and install the chosen
 * backend on the current context (software is the default, i.e. no backend).
 * Returns 0 on success, 1 on error (a message is printed). Call after the
 * context exists (init_aex). Free it with demo_destroy_backend before exiting. */
int   demo_set_backend_from_argv( int argc, char *argv[]);
void  demo_destroy_backend( void);

#endif

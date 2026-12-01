/* Copyright 2024 Kinglet B.V.
 * Copyright (c) 2026 Nat! - Mulle kybernetiK.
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

/* Modified by Nat: rewrote the upstream Windows-only EGL stub as a narrow,
 * headless EGL. Compile it with -DHAVE_AEX_EGL (CMake option AEX_EGL). The
 * default build compiles an empty translation unit, so nothing is exported and
 * no L0 presentation path is implied (2026).
 *
 * The whole point is eglGetProcAddress: piglit and deqp load almost every GL
 * entry point at startup and abort on a NULL for a core name. The table below
 * is written by hand, one row per gl* name in src/GLES2/gl2.h -- the same list
 * that maps gl* onto aex_gl_es2_* at compile time -- so adding an entry point
 * means editing gl2.h and this table. Nothing generates the table, so
 * test/113-egl-proc-table reads gl2.h at run time and fails when a name in it
 * has no row here; that test, not the compiler, is what keeps the two aligned.
 *
 * Object model in one paragraph: there is one display, one fixed config and
 * any number of contexts and pbuffer surfaces. A surface is a size; the pixels
 * live in the context's default framebuffer, so eglMakeCurrent just sizes that
 * framebuffer to the draw surface (or 1x1 when surfaceless) and binds the
 * context into the existing thread-local slot. eglSwapBuffers has nothing to
 * present and is a successful no-op, which is what a pbuffer promises.
 *
 * It advertises EGL_KHR_get_all_proc_addresses, and the client-side
 * EGL_KHR_client_get_all_proc_addresses before a display exists, so deqp does
 * not fall back to dlopen("libGLESv2.so"); it accepts EGL_CONTEXT_FLAGS_KHR
 * only as zero, starts the thread error state at EGL_SUCCESS, and advertises an
 * 8 bit stencil in its one config (2026).
 *
 * Threading assumption, stated because it is a sharp edge rather than a
 * feature: the binding of a context is thread-local, and one context is
 * current on at most one thread at a time, exactly as EGL requires. The GL
 * context lock serializes GL calls, but eglMakeCurrent releases it before
 * calling into GL (aex_egl_size_framebuffer) because context_set_framebuffer_
 * storage takes the lock itself; that unlock/relock window is only safe under
 * the one-thread-per-context rule. eglTerminate and eglReleaseThread also
 * detach only the *calling* thread's binding: a context that another thread
 * made current stays current there. There is no cross-thread bookkeeping of
 * current contexts, so making the same context current on two threads at once
 * is the one thing this shim will not defend against. */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <mulle-core/mulle-core.h>

#include "thread_context.h"
#include "sl_defs.h"
#include "gl_es2_context.h"
#include "gl_es2_impl.h"
#include "egl_impl.h"

#if defined( HAVE_AEX_EGL)

#define AEX_EGL_MAGIC_DISPLAY 0x45474C44u /* "EGLD" */
#define AEX_EGL_MAGIC_CONFIG  0x45474C43u /* "EGLC" */
#define AEX_EGL_MAGIC_CONTEXT 0x45474C58u /* "EGLX" */
#define AEX_EGL_MAGIC_SURFACE 0x45474C53u /* "EGLS" */

/* One display, one config. Both are static objects, so their addresses are
 * stable handles and there is nothing to allocate or free for them. */
struct aex_egl_display {
   unsigned int magic_;
   int initialized_;
};

struct aex_egl_config {
   unsigned int magic_;
   EGLint config_id_;
};

/* A context owns a real gl_es2_context. gl_es2_ctx_ is deliberately the last
 * member: EGL->GL conversion is pointer arithmetic on this offset. */
struct aex_egl_context {
   unsigned int magic_;
   EGLint config_id_;
   unsigned int was_current_before_:1;
   struct gl_es2_context gl_es2_ctx_;
};

/* A pbuffer is a size. There is no separate pixel store: the drawable is the
 * context's default framebuffer, sized at eglMakeCurrent. */
struct aex_egl_surface {
   unsigned int magic_;
   EGLint width_;
   EGLint height_;
};

/* Error state, the current display/surface and the swap interval are
 * per-thread, as EGL requires. The context itself lives in the thread slot
 * that thread_context.c already provides. */
struct aex_egl_thread_state {
   struct aex_egl_display *display_;
   struct aex_egl_surface *draw_;
   struct aex_egl_surface *read_;
   EGLint error_;
   EGLint swap_interval_;
};

static struct aex_egl_display   g_aex_egl_display_ = { AEX_EGL_MAGIC_DISPLAY, 0 };
static struct aex_egl_config    g_aex_egl_config_  = { AEX_EGL_MAGIC_CONFIG, 1 };

static mulle_thread_once_t      g_aex_egl_tls_initialization_ = MULLE_THREAD_ONCE_INIT;
static mulle_thread_tss_t       g_aex_egl_tls_key_;
static int                      g_aex_egl_tls_valid_;
/* error_ starts at EGL_SUCCESS, not at zero: 0x3000 is the success code, and a
 * caller that asks eglGetError before anything failed must not see 0. */
static struct aex_egl_thread_state g_aex_egl_fallback_state_ = { 0, 0, 0, EGL_SUCCESS, 0 };

typedef void (*aex_egl_proc_t)(void);

struct aex_egl_proc {
   const char *name_;
   aex_egl_proc_t proc_;
};


static void   aex_egl_initialize_tls( void)
{
   if( mulle_thread_tss_create( NULL, &g_aex_egl_tls_key_))
      return;
   g_aex_egl_tls_valid_ = 1;
}


static struct aex_egl_thread_state   *aex_egl_thread_state( void)
{
   struct aex_egl_thread_state   *state;

   mulle_thread_once( &g_aex_egl_tls_initialization_, aex_egl_initialize_tls);
   if( ! g_aex_egl_tls_valid_)
      return( &g_aex_egl_fallback_state_);

   state = (struct aex_egl_thread_state *) mulle_thread_tss_get( g_aex_egl_tls_key_);
   if( ! state)
   {
      state = (struct aex_egl_thread_state *) calloc( 1, sizeof( struct aex_egl_thread_state));
      if( ! state)
         return( &g_aex_egl_fallback_state_);
      state->swap_interval_ = 1;
      state->error_ = EGL_SUCCESS;
      mulle_thread_tss_set( g_aex_egl_tls_key_, state);
   }
   return( state);
}


/* eglTerminate and eglReleaseThread call this, so the per-thread block does not
 * outlive the EGL session (and valgrind stays quiet). A later eglGetError in
 * the same thread simply allocates a fresh block. */
static void   aex_egl_thread_state_release( void)
{
   struct aex_egl_thread_state   *state;

   mulle_thread_once( &g_aex_egl_tls_initialization_, aex_egl_initialize_tls);
   if( ! g_aex_egl_tls_valid_)
   {
      memset( &g_aex_egl_fallback_state_, 0, sizeof( g_aex_egl_fallback_state_));
      g_aex_egl_fallback_state_.swap_interval_ = 1;
      g_aex_egl_fallback_state_.error_ = EGL_SUCCESS;
      return;
   }
   state = (struct aex_egl_thread_state *) mulle_thread_tss_get( g_aex_egl_tls_key_);
   if( state)
   {
      free( state);
      mulle_thread_tss_set( g_aex_egl_tls_key_, NULL);
   }
}


static EGLBoolean   aex_egl_fail( EGLint error)
{
   aex_egl_thread_state()->error_ = error;
   return( EGL_FALSE);
}


static EGLDisplay   aex_egl_fail_display( EGLint error)
{
   aex_egl_thread_state()->error_ = error;
   return( EGL_NO_DISPLAY);
}


static EGLContext   aex_egl_fail_context( EGLint error)
{
   aex_egl_thread_state()->error_ = error;
   return( EGL_NO_CONTEXT);
}


static EGLSurface   aex_egl_fail_surface( EGLint error)
{
   aex_egl_thread_state()->error_ = error;
   return( EGL_NO_SURFACE);
}


static const char   *aex_egl_fail_string( EGLint error)
{
   aex_egl_thread_state()->error_ = error;
   return( NULL);
}


/* Both display checks in the order the spec wants them: a pointer that is not
 * our display is BAD_DISPLAY, ours before eglInitialize is NOT_INITIALIZED. */
static EGLBoolean   aex_egl_display_ready( EGLDisplay dpy)
{
   if( dpy != &g_aex_egl_display_)
      return( aex_egl_fail( EGL_BAD_DISPLAY));
   if( ! g_aex_egl_display_.initialized_)
      return( aex_egl_fail( EGL_NOT_INITIALIZED));
   return( EGL_TRUE);
}


static int   aex_egl_is_config( EGLConfig config)
{
   return( config && ((struct aex_egl_config *) config)->magic_ == AEX_EGL_MAGIC_CONFIG);
}


static int   aex_egl_is_context( EGLContext ctx)
{
   return( ctx && ((struct aex_egl_context *) ctx)->magic_ == AEX_EGL_MAGIC_CONTEXT);
}


static int   aex_egl_is_surface( EGLSurface surface)
{
   return( surface && ((struct aex_egl_surface *) surface)->magic_ == AEX_EGL_MAGIC_SURFACE);
}


static struct aex_egl_context   *aex_egl_context_from_gl( struct gl_es2_context *c)
{
   return( (struct aex_egl_context *) ((char *) c -
               offsetof( struct aex_egl_context, gl_es2_ctx_)));
}


/* Every config attribute this implementation answers. The values describe the
 * one config truthfully: no multisample, no window/pixmap surface, no bind to
 * texture, and depth/stencil sizes that match what
 * gl_es2_context_set_framebuffer_storage() actually allocates. */
static int   aex_egl_config_attrib( EGLint attribute, EGLint *value)
{
   EGLint   v;

   switch( attribute)
   {
      case EGL_BUFFER_SIZE:            v = 32; break;
      case EGL_RED_SIZE:               v = 8; break;
      case EGL_GREEN_SIZE:             v = 8; break;
      case EGL_BLUE_SIZE:              v = 8; break;
      case EGL_ALPHA_SIZE:             v = 8; break;
      case EGL_DEPTH_SIZE:             v = 32; break;
      case EGL_STENCIL_SIZE:           v = 8; break;
      case EGL_CONFIG_CAVEAT:          v = EGL_NONE; break;
      case EGL_CONFIG_ID:              v = g_aex_egl_config_.config_id_; break;
      case EGL_LEVEL:                  v = 0; break;
      case EGL_MAX_PBUFFER_WIDTH:      v = GL_ES2_IMPL_MAX_VIEWPORT_DIMS; break;
      case EGL_MAX_PBUFFER_HEIGHT:     v = GL_ES2_IMPL_MAX_VIEWPORT_DIMS; break;
      case EGL_MAX_PBUFFER_PIXELS:     v = INT32_MAX; break;
      case EGL_NATIVE_RENDERABLE:      v = EGL_FALSE; break;
      case EGL_NATIVE_VISUAL_ID:       v = 0; break;
      case EGL_NATIVE_VISUAL_TYPE:     v = EGL_NONE; break;
      case EGL_SAMPLES:                v = 0; break;
      case EGL_SAMPLE_BUFFERS:         v = 0; break;
      case EGL_SURFACE_TYPE:           v = EGL_PBUFFER_BIT; break;
      case EGL_TRANSPARENT_TYPE:       v = EGL_NONE; break;
      case EGL_TRANSPARENT_RED_VALUE:  v = 0; break;
      case EGL_TRANSPARENT_GREEN_VALUE: v = 0; break;
      case EGL_TRANSPARENT_BLUE_VALUE: v = 0; break;
      case EGL_BIND_TO_TEXTURE_RGB:    v = EGL_FALSE; break;
      case EGL_BIND_TO_TEXTURE_RGBA:   v = EGL_FALSE; break;
      case EGL_MIN_SWAP_INTERVAL:      v = 0; break;
      case EGL_MAX_SWAP_INTERVAL:      v = 0; break;
      case EGL_LUMINANCE_SIZE:         v = 0; break;
      case EGL_ALPHA_MASK_SIZE:        v = 0; break;
      case EGL_COLOR_BUFFER_TYPE:      v = EGL_RGB_BUFFER; break;
      case EGL_RENDERABLE_TYPE:        v = EGL_OPENGL_ES2_BIT; break;
      case EGL_CONFORMANT:             v = EGL_OPENGL_ES2_BIT; break;
      default:
         return( 0);
   }

   if( value)
      *value = v;
   return( 1);
}


/* Returns 1 for a match, 0 for a mismatch and -1 for an attribute this
 * implementation does not know (eglChooseConfig turns that into
 * EGL_BAD_ATTRIBUTE). EGL_DONT_CARE matches everything. Size attributes are
 * minimums; the two type masks and the caveat are the only special cases. */
static int   aex_egl_config_matches( EGLint attribute, EGLint requested)
{
   EGLint   config_value;

   if( requested == EGL_DONT_CARE)
      return( 1);
   if( ! aex_egl_config_attrib( attribute, &config_value))
      return( -1);

   switch( attribute)
   {
      case EGL_SURFACE_TYPE:
      case EGL_RENDERABLE_TYPE:
      case EGL_CONFORMANT:
         return( (config_value & requested) == requested);

      case EGL_CONFIG_CAVEAT:
         return( (requested == EGL_NONE) || (config_value == requested));

      case EGL_TRANSPARENT_TYPE:
      case EGL_COLOR_BUFFER_TYPE:
      case EGL_CONFIG_ID:
         return( config_value == requested);

      default:
         return( config_value >= requested);
   }
}


/* Sets the default framebuffer to draw_width x draw_height. EGL allows a zero
 * sized pbuffer, and GL_ES2 also allows a zero sized framebuffer, but the
 * renderbuffer allocation divides by the row stride, so a zero width is not
 * usable here. A surfaceless context therefore gets a 1x1 backing store. */
static EGLBoolean   aex_egl_size_framebuffer( struct aex_egl_context *ctx,
                                              EGLint width, EGLint height)
{
   struct gl_es2_context   *c;
   int                      needed;
   int                      r;

   if( width < 1)
      width = 1;
   if( height < 1)
      height = 1;

   c = gl_es2_ctx();
   if( c != &ctx->gl_es2_ctx_)
   {
      gl_es2_ctx_release( c);
      return( aex_egl_fail( EGL_CONTEXT_LOST));
   }

   needed = ! ctx->was_current_before_;
   if( ! needed)
   {
      struct gl_es2_framebuffer   *fb;
      int                          fb_width;
      int                          fb_height;

      fb = (struct gl_es2_framebuffer *) not_find( &c->framebuffer_not_, 0);
      if( ! fb || ! gl_es2_framebuffer_get_dims( fb, &fb_width, &fb_height))
         needed = 1;
      else
         needed = (fb_width != width) || (fb_height != height);
   }

   if( needed)
   {
      /* A real EGL implementation does not reset the GL viewport when the
       * drawable is resized; the application owns that state. But this shim
       * creates a brand new default framebuffer at (or resizes) this point, so
       * the initial viewport/scissor of the context are sized to match exactly
       * once, as the upstream EGL stub did. */
      c->vp_x_ = 0;
      c->vp_y_ = 0;
      c->vp_width_ = width;
      c->vp_height_ = height;
      c->scissor_left_ = 0;
      c->scissor_bottom_counted_from_bottom_ = 0;
      c->scissor_width_ = width;
      c->scissor_height_ = height;
      ctx->was_current_before_ = 1;
   }
   gl_es2_ctx_release( c);

   if( ! needed)
      return( EGL_TRUE);

   r = GL_ES2_FUNCTION_ID( context_set_framebuffer_storage)( 32, 8, 32, width, height);
   switch( r)
   {
      case SL_ERR_OK:
         return( EGL_TRUE);
      case SL_ERR_INVALID_ARG:
         return( aex_egl_fail( EGL_BAD_PARAMETER));
      case SL_ERR_OVERFLOW:
      case SL_ERR_NO_MEM:
         return( aex_egl_fail( EGL_BAD_ALLOC));
      default:
         return( aex_egl_fail( EGL_CONTEXT_LOST));
   }
}


EGLAPI EGLDisplay EGLAPIENTRY eglGetDisplay( EGLNativeDisplayType display_id)
{
   /* Only the default display exists. It is a static object, so the same
    * handle comes back on every call. */
   if( display_id != EGL_DEFAULT_DISPLAY)
      return( aex_egl_fail_display( EGL_BAD_DISPLAY));
   return( &g_aex_egl_display_);
}


EGLAPI EGLBoolean EGLAPIENTRY eglInitialize( EGLDisplay dpy, EGLint *major, EGLint *minor)
{
   if( dpy != &g_aex_egl_display_)
      return( aex_egl_fail( EGL_BAD_DISPLAY));

   g_aex_egl_display_.initialized_ = 1;
   if( major)
      *major = 1;
   if( minor)
      *minor = 4;
   return( EGL_TRUE);
}


EGLAPI EGLBoolean EGLAPIENTRY eglTerminate( EGLDisplay dpy)
{
   struct gl_es2_context   *c;

   if( dpy != &g_aex_egl_display_)
      return( aex_egl_fail( EGL_BAD_DISPLAY));

   /* A current context of this display goes away with it.
    *
    * Only this thread's binding is dropped: contexts that other threads made
    * current are not tracked and are left bound there. This is a known sharp
    * edge of the shim, not EGL behaviour (see the threading note at the top of
    * this file); the headless test harnesses this targets are single-threaded. */
   c = tc_get_context();
   if( c && c->is_egl_context_)
      tc_set_context( NULL);

   g_aex_egl_display_.initialized_ = 0;
   aex_egl_thread_state_release();
   return( EGL_TRUE);
}


EGLAPI const char *EGLAPIENTRY eglQueryString( EGLDisplay dpy, EGLint name)
{
   if( dpy == EGL_NO_DISPLAY)
   {
      /* Without a display, only the client API list (and, with
       * EGL_EXT_client_extensions, the client extension list) can be queried.
       *
       * EGL_KHR_get_all_proc_addresses is defined twice: once as a display
       * extension, and once as EGL_KHR_client_get_all_proc_addresses, for
       * callers that ask before a display exists. Both names must be exposed
       * when either is. deqp's surfaceless platform asks exactly here, so
       * answering "no client extensions" would send it down the
       * dlopen("libGLESv2.so") path that this shim exists to replace. */
      if( name == EGL_CLIENT_APIS)
         return( "OpenGL_ES");
      if( name == EGL_EXTENSIONS)
         return( "EGL_EXT_client_extensions "
                 "EGL_KHR_client_get_all_proc_addresses");
      return( aex_egl_fail_string( EGL_BAD_PARAMETER));
   }

   if( ! aex_egl_display_ready( dpy))
      return( NULL);

   switch( name)
   {
      case EGL_VENDOR:
         return( "Mulle kybernetiK");
      case EGL_VERSION:
         return( "1.4 Mulle kybernetiK");
      case EGL_EXTENSIONS:
         /* Both are true of this implementation: no surface is needed for a
          * context, and eglGetProcAddress resolves every core GLES2 entry
          * point, not just extensions. The second one matters: dEQP uses
          * eglGetProcAddress for all core functions when it sees this name,
          * and only falls back to dlopen("libGLESv2.so") when it does not. */
         return( "EGL_KHR_surfaceless_context EGL_KHR_get_all_proc_addresses");
      case EGL_CLIENT_APIS:
         return( "OpenGL_ES");
      default:
         return( aex_egl_fail_string( EGL_BAD_PARAMETER));
   }
}


EGLAPI EGLBoolean EGLAPIENTRY eglGetConfigs( EGLDisplay dpy, EGLConfig *configs,
                                             EGLint config_size, EGLint *num_config)
{
   if( ! aex_egl_display_ready( dpy))
      return( EGL_FALSE);
   if( ! num_config)
      return( aex_egl_fail( EGL_BAD_PARAMETER));

   *num_config = 1;
   if( configs && config_size > 0)
      configs[ 0] = (EGLConfig) &g_aex_egl_config_;
   return( EGL_TRUE);
}


EGLAPI EGLBoolean EGLAPIENTRY eglChooseConfig( EGLDisplay dpy, const EGLint *attrib_list,
                                               EGLConfig *configs, EGLint config_size,
                                               EGLint *num_config)
{
   EGLint   matches;

   if( ! aex_egl_display_ready( dpy))
      return( EGL_FALSE);
   if( ! num_config)
      return( aex_egl_fail( EGL_BAD_PARAMETER));

   matches = 1;
   if( attrib_list)
   {
      while( attrib_list[ 0] != EGL_NONE)
      {
         EGLint   attribute;
         EGLint   requested;
         int      r;

         attribute = attrib_list[ 0];
         requested = attrib_list[ 1];
         attrib_list += 2;

         r = aex_egl_config_matches( attribute, requested);
         if( r < 0)
            return( aex_egl_fail( EGL_BAD_ATTRIBUTE));
         if( ! r)
            matches = 0;
      }
   }

   *num_config = matches;
   if( matches && configs && config_size > 0)
      configs[ 0] = (EGLConfig) &g_aex_egl_config_;
   return( EGL_TRUE);
}


EGLAPI EGLBoolean EGLAPIENTRY eglGetConfigAttrib( EGLDisplay dpy, EGLConfig config,
                                                  EGLint attribute, EGLint *value)
{
   if( ! aex_egl_display_ready( dpy))
      return( EGL_FALSE);
   if( ! aex_egl_is_config( config))
      return( aex_egl_fail( EGL_BAD_CONFIG));
   if( ! value)
      return( aex_egl_fail( EGL_BAD_PARAMETER));
   if( ! aex_egl_config_attrib( attribute, value))
      return( aex_egl_fail( EGL_BAD_ATTRIBUTE));
   return( EGL_TRUE);
}


EGLAPI EGLContext EGLAPIENTRY eglCreateContext( EGLDisplay dpy, EGLConfig config,
                                                EGLContext share_context,
                                                const EGLint *attrib_list)
{
   struct aex_egl_context   *ctx;

   if( ! aex_egl_display_ready( dpy))
      return( EGL_NO_CONTEXT);
   if( ! aex_egl_is_config( config))
      return( aex_egl_fail_context( EGL_BAD_CONFIG));

   /* No share groups: aex-gl contexts are independent by design, and the
    * surface half of the WebGL host is the place where sharing, if ever
    * wanted, would be expressed. */
   if( share_context != EGL_NO_CONTEXT)
      return( aex_egl_fail_context( EGL_BAD_PARAMETER));

   if( attrib_list)
   {
      while( attrib_list[ 0] != EGL_NONE)
      {
         EGLint   attribute;
         EGLint   requested;

         attribute = attrib_list[ 0];
         requested = attrib_list[ 1];
         attrib_list += 2;

         switch( attribute)
         {
            /* EGL_CONTEXT_CLIENT_VERSION and EGL_CONTEXT_MAJOR_VERSION are the
             * same value; only the ES2 version is implemented. */
            case EGL_CONTEXT_CLIENT_VERSION:
               if( requested != 2)
                  return( aex_egl_fail_context( EGL_BAD_MATCH));
               break;

            case EGL_CONTEXT_MINOR_VERSION:
               if( requested != 0)
                  return( aex_egl_fail_context( EGL_BAD_MATCH));
               break;

            /* deqp always sends EGL_CONTEXT_FLAGS_KHR; with no flags it asks
             * for nothing this shim cannot provide. Debug, robust-access and
             * forward-compatible contexts do not exist here, so a non-zero
             * value is a real mismatch and is refused rather than ignored. */
            case EGL_CONTEXT_FLAGS_KHR:
               if( requested != 0)
                  return( aex_egl_fail_context( EGL_BAD_ATTRIBUTE));
               break;

            default:
               return( aex_egl_fail_context( EGL_BAD_ATTRIBUTE));
         }
      }
   }

   ctx = (struct aex_egl_context *) calloc( 1, sizeof( struct aex_egl_context));
   if( ! ctx)
      return( aex_egl_fail_context( EGL_BAD_ALLOC));

   gl_es2_ctx_init( &ctx->gl_es2_ctx_);
   if( gl_es2_ctx_complete_initialization( &ctx->gl_es2_ctx_))
   {
      gl_es2_ctx_cleanup( &ctx->gl_es2_ctx_);
      free( ctx);
      return( aex_egl_fail_context( EGL_BAD_ALLOC));
   }

   /* gl_es2_ctx_init clears this, so it has to be set afterwards. It is how
    * eglGetCurrentContext tells an EGL-owned context from the thread's default
    * one (and how this fork keeps the bit for its EGL host). */
   ctx->gl_es2_ctx_.is_egl_context_ = 1;
   ctx->magic_ = AEX_EGL_MAGIC_CONTEXT;
   ctx->config_id_ = g_aex_egl_config_.config_id_;
   return( (EGLContext) ctx);
}


EGLAPI EGLBoolean EGLAPIENTRY eglDestroyContext( EGLDisplay dpy, EGLContext ctx)
{
   struct aex_egl_context   *egl_ctx;
   struct gl_es2_context    *c;

   if( ! aex_egl_display_ready( dpy))
      return( EGL_FALSE);
   if( ! aex_egl_is_context( ctx))
      return( aex_egl_fail( EGL_BAD_CONTEXT));

   egl_ctx = (struct aex_egl_context *) ctx;
   c = tc_get_context();
   if( c == &egl_ctx->gl_es2_ctx_)
   {
      tc_set_context( NULL);
      aex_egl_thread_state()->display_ = NULL;
      aex_egl_thread_state()->draw_ = NULL;
      aex_egl_thread_state()->read_ = NULL;
   }

   egl_ctx->magic_ = 0;
   gl_es2_ctx_cleanup( &egl_ctx->gl_es2_ctx_);
   free( egl_ctx);
   return( EGL_TRUE);
}


EGLAPI EGLBoolean EGLAPIENTRY eglMakeCurrent( EGLDisplay dpy, EGLSurface draw,
                                              EGLSurface read, EGLContext ctx)
{
   struct aex_egl_thread_state   *state;
   struct aex_egl_context        *egl_ctx;
   struct gl_es2_context         *previous_context;
   int                            previous_api;
   EGLint                         width;
   EGLint                         height;

   if( ! aex_egl_display_ready( dpy))
      return( EGL_FALSE);

   state = aex_egl_thread_state();

   /* Releasing the current context. EGL wants EGL_NO_SURFACE for both
    * drawables in this case. */
   if( ctx == EGL_NO_CONTEXT)
   {
      if(( draw != EGL_NO_SURFACE) || ( read != EGL_NO_SURFACE))
         return( aex_egl_fail( EGL_BAD_MATCH));
      tc_set_context( NULL);
      state->display_ = NULL;
      state->draw_ = NULL;
      state->read_ = NULL;
      return( EGL_TRUE);
   }

   if( ! aex_egl_is_context( ctx))
      return( aex_egl_fail( EGL_BAD_CONTEXT));
   if(( draw != EGL_NO_SURFACE) && ! aex_egl_is_surface( draw))
      return( aex_egl_fail( EGL_BAD_SURFACE));
   if(( read != EGL_NO_SURFACE) && ! aex_egl_is_surface( read))
      return( aex_egl_fail( EGL_BAD_SURFACE));

   egl_ctx = (struct aex_egl_context *) ctx;

   previous_context = tc_get_context();
   previous_api = tc_get_api();

   tc_set_api( TC_OPENGL_ES2_API);
   tc_set_context( &egl_ctx->gl_es2_ctx_);

   /* The drawable size is what the default framebuffer must be. A surfaceless
    * context has none of its own, so it gets the 1x1 fallback in the helper.
    *
    * aex_egl_size_framebuffer() takes the GL context lock, releases it again
    * and then re-takes it inside the GL call it makes. That window is
    * deliberate: only the calling thread can touch this context, which is what
    * makes it safe. See the threading note at the top of this file. */
   width = 0;
   height = 0;
   if( draw != EGL_NO_SURFACE)
   {
      width = ((struct aex_egl_surface *) draw)->width_;
      height = ((struct aex_egl_surface *) draw)->height_;
   }
   else if( read != EGL_NO_SURFACE)
   {
      width = ((struct aex_egl_surface *) read)->width_;
      height = ((struct aex_egl_surface *) read)->height_;
   }

   if( ! aex_egl_size_framebuffer( egl_ctx, width, height))
   {
      /* On failure the previously current binding must survive, as EGL
       * specifies. The old context's framebuffer was not touched. */
      tc_set_context( previous_context);
      tc_set_api( previous_api);
      return( EGL_FALSE);
   }

   state->display_ = &g_aex_egl_display_;
   state->draw_ = (struct aex_egl_surface *) draw;
   state->read_ = (struct aex_egl_surface *) read;
   return( EGL_TRUE);
}


EGLAPI EGLContext EGLAPIENTRY eglGetCurrentContext( void)
{
   struct gl_es2_context   *c;

   c = tc_get_context();
   if( ! c || ! c->is_egl_context_)
      return( EGL_NO_CONTEXT);
   return( (EGLContext) aex_egl_context_from_gl( c));
}


EGLAPI EGLDisplay EGLAPIENTRY eglGetCurrentDisplay( void)
{
   if( eglGetCurrentContext() == EGL_NO_CONTEXT)
      return( EGL_NO_DISPLAY);
   return( aex_egl_thread_state()->display_);
}


EGLAPI EGLBoolean EGLAPIENTRY eglQueryContext( EGLDisplay dpy, EGLContext ctx,
                                               EGLint attribute, EGLint *value)
{
   struct aex_egl_context   *egl_ctx;

   if( ! aex_egl_display_ready( dpy))
      return( EGL_FALSE);
   if( ! aex_egl_is_context( ctx))
      return( aex_egl_fail( EGL_BAD_CONTEXT));
   if( ! value)
      return( aex_egl_fail( EGL_BAD_PARAMETER));

   egl_ctx = (struct aex_egl_context *) ctx;
   switch( attribute)
   {
      case EGL_CONFIG_ID:
         *value = egl_ctx->config_id_;
         return( EGL_TRUE);
      case EGL_CONTEXT_CLIENT_TYPE:
         *value = EGL_OPENGL_ES_API;
         return( EGL_TRUE);
      case EGL_CONTEXT_CLIENT_VERSION:
         *value = 2;
         return( EGL_TRUE);
      default:
         return( aex_egl_fail( EGL_BAD_ATTRIBUTE));
   }
}


EGLAPI EGLSurface EGLAPIENTRY eglCreatePbufferSurface( EGLDisplay dpy, EGLConfig config,
                                                       const EGLint *attrib_list)
{
   struct aex_egl_surface   *surface;
   EGLint                    width;
   EGLint                    height;

   if( ! aex_egl_display_ready( dpy))
      return( EGL_NO_SURFACE);
   if( ! aex_egl_is_config( config))
      return( aex_egl_fail_surface( EGL_BAD_CONFIG));

   width = 0;
   height = 0;
   if( attrib_list)
   {
      while( attrib_list[ 0] != EGL_NONE)
      {
         EGLint   attribute;
         EGLint   requested;

         attribute = attrib_list[ 0];
         requested = attrib_list[ 1];
         attrib_list += 2;

         switch( attribute)
         {
            case EGL_WIDTH:
               width = requested;
               break;
            case EGL_HEIGHT:
               height = requested;
               break;
            case EGL_LARGEST_PBUFFER:
               /* Stored nowhere: the allocation is exactly the requested
                * size, so "largest" never has a role to play. */
               break;
            default:
               return( aex_egl_fail_surface( EGL_BAD_ATTRIBUTE));
         }
      }
   }

   if(( width < 0) || (height < 0) ||
      ( width > GL_ES2_IMPL_MAX_VIEWPORT_DIMS) ||
      ( height > GL_ES2_IMPL_MAX_VIEWPORT_DIMS))
      return( aex_egl_fail_surface( EGL_BAD_PARAMETER));

   surface = (struct aex_egl_surface *) calloc( 1, sizeof( struct aex_egl_surface));
   if( ! surface)
      return( aex_egl_fail_surface( EGL_BAD_ALLOC));

   surface->magic_ = AEX_EGL_MAGIC_SURFACE;
   surface->width_ = width;
   surface->height_ = height;
   return( (EGLSurface) surface);
}


/* No L0 presentation exists yet. Accepting a native window and silently
 * pretending it is a pbuffer would be a lie, so both native surface entry
 * points refuse, which is what a test suite needs to see. */
EGLAPI EGLSurface EGLAPIENTRY eglCreateWindowSurface( EGLDisplay dpy, EGLConfig config,
                                                      EGLNativeWindowType win,
                                                      const EGLint *attrib_list)
{
   if( ! aex_egl_display_ready( dpy))
      return( EGL_NO_SURFACE);
   if( ! aex_egl_is_config( config))
      return( aex_egl_fail_surface( EGL_BAD_CONFIG));
   return( aex_egl_fail_surface( EGL_BAD_NATIVE_WINDOW));
}


EGLAPI EGLSurface EGLAPIENTRY eglCreatePixmapSurface( EGLDisplay dpy, EGLConfig config,
                                                      EGLNativePixmapType pixmap,
                                                      const EGLint *attrib_list)
{
   if( ! aex_egl_display_ready( dpy))
      return( EGL_NO_SURFACE);
   if( ! aex_egl_is_config( config))
      return( aex_egl_fail_surface( EGL_BAD_CONFIG));
   return( aex_egl_fail_surface( EGL_BAD_NATIVE_PIXMAP));
}


EGLAPI EGLBoolean EGLAPIENTRY eglDestroySurface( EGLDisplay dpy, EGLSurface surface)
{
   struct aex_egl_thread_state   *state;

   if( ! aex_egl_display_ready( dpy))
      return( EGL_FALSE);
   if( ! aex_egl_is_surface( surface))
      return( aex_egl_fail( EGL_BAD_SURFACE));

   /* Unbinding a destroyed current drawable: the context stays current, the
    * surface becomes EGL_NO_SURFACE. */
   state = aex_egl_thread_state();
   if( state->draw_ == (struct aex_egl_surface *) surface)
      state->draw_ = NULL;
   if( state->read_ == (struct aex_egl_surface *) surface)
      state->read_ = NULL;

   ((struct aex_egl_surface *) surface)->magic_ = 0;
   free( surface);
   return( EGL_TRUE);
}


EGLAPI EGLBoolean EGLAPIENTRY eglQuerySurface( EGLDisplay dpy, EGLSurface surface,
                                               EGLint attribute, EGLint *value)
{
   struct aex_egl_surface   *s;

   if( ! aex_egl_display_ready( dpy))
      return( EGL_FALSE);
   if( ! aex_egl_is_surface( surface))
      return( aex_egl_fail( EGL_BAD_SURFACE));
   if( ! value)
      return( aex_egl_fail( EGL_BAD_PARAMETER));

   s = (struct aex_egl_surface *) surface;
   switch( attribute)
   {
      case EGL_WIDTH:
         *value = s->width_;
         return( EGL_TRUE);
      case EGL_HEIGHT:
         *value = s->height_;
         return( EGL_TRUE);
      case EGL_CONFIG_ID:
         *value = g_aex_egl_config_.config_id_;
         return( EGL_TRUE);
      case EGL_SURFACE_TYPE:
         *value = EGL_PBUFFER_BIT;
         return( EGL_TRUE);
      case EGL_RENDER_BUFFER:
         *value = EGL_BACK_BUFFER;
         return( EGL_TRUE);
      case EGL_SWAP_BEHAVIOR:
         *value = EGL_BUFFER_DESTROYED;
         return( EGL_TRUE);
      case EGL_LARGEST_PBUFFER:
         *value = EGL_FALSE;
         return( EGL_TRUE);
      default:
         return( aex_egl_fail( EGL_BAD_ATTRIBUTE));
   }
}


EGLAPI EGLSurface EGLAPIENTRY eglGetCurrentSurface( EGLint readdraw)
{
   struct aex_egl_thread_state   *state;

   if( eglGetCurrentContext() == EGL_NO_CONTEXT)
      return( EGL_NO_SURFACE);

   state = aex_egl_thread_state();
   switch( readdraw)
   {
      case EGL_DRAW:
         return( (EGLSurface) state->draw_);
      case EGL_READ:
         return( (EGLSurface) state->read_);
      default:
         return( aex_egl_fail_surface( EGL_BAD_PARAMETER));
   }
}


EGLAPI EGLBoolean EGLAPIENTRY eglSwapBuffers( EGLDisplay dpy, EGLSurface surface)
{
   if( ! aex_egl_display_ready( dpy))
      return( EGL_FALSE);
   if( ! aex_egl_is_surface( surface))
      return( aex_egl_fail( EGL_BAD_SURFACE));

   /* A pbuffer has no presentation and no back buffer copy semantics; the
    * pixels are already in the default framebuffer that ReadPixels reads. */
   if( aex_egl_thread_state()->draw_ != (struct aex_egl_surface *) surface)
      return( aex_egl_fail( EGL_BAD_CURRENT_SURFACE));
   return( EGL_TRUE);
}


EGLAPI EGLBoolean EGLAPIENTRY eglSwapInterval( EGLDisplay dpy, EGLint interval)
{
   if( ! aex_egl_display_ready( dpy))
      return( EGL_FALSE);
   if( interval < 0)
      return( aex_egl_fail( EGL_BAD_PARAMETER));

   aex_egl_thread_state()->swap_interval_ = interval;
   return( EGL_TRUE);
}


EGLAPI EGLint EGLAPIENTRY eglGetError( void)
{
   struct aex_egl_thread_state   *state;
   EGLint                         error;

   state = aex_egl_thread_state();
   error = state->error_;
   state->error_ = EGL_SUCCESS;
   return( error);
}


EGLAPI EGLBoolean EGLAPIENTRY eglBindAPI( EGLenum api)
{
   if( api != EGL_OPENGL_ES_API)
      return( aex_egl_fail( EGL_BAD_PARAMETER));

   tc_set_api( TC_OPENGL_ES2_API);
   return( EGL_TRUE);
}


EGLAPI EGLenum EGLAPIENTRY eglQueryAPI( void)
{
   /* ES is the only client API and the default one. */
   return( EGL_OPENGL_ES_API);
}


EGLAPI EGLBoolean EGLAPIENTRY eglReleaseThread( void)
{
   tc_set_context( NULL);
   tc_set_api( TC_OPENGL_NO_API);
   aex_egl_thread_state_release();
   return( EGL_TRUE);
}


/* Rendering is synchronous in aex-gl, so the three wait entry points have
 * nothing to flush or block on. */
EGLAPI EGLBoolean EGLAPIENTRY eglWaitGL( void)
{
   return( EGL_TRUE);
}


EGLAPI EGLBoolean EGLAPIENTRY eglWaitClient( void)
{
   return( EGL_TRUE);
}


EGLAPI EGLBoolean EGLAPIENTRY eglWaitNative( EGLint engine)
{
   return( EGL_TRUE);
}


/* The GLES2 core entry point table. Every gl* name from src/GLES2/gl2.h appears
 * exactly once, and the address is the aex_gl_es2_* function with the same
 * signature, so a suite that resolves glClear through eglGetProcAddress calls
 * the driver directly. A host that links libGLESv2.so can use the same list to
 * generate forwarders. test/113-egl-proc-table checks the "every gl* name" part
 * against gl2.h itself. */
static const struct aex_egl_proc   aex_egl_procs_[] =
{
  { "glActiveTexture", (aex_egl_proc_t) aex_gl_es2_ActiveTexture },
  { "glAttachShader", (aex_egl_proc_t) aex_gl_es2_AttachShader },
  { "glBindAttribLocation", (aex_egl_proc_t) aex_gl_es2_BindAttribLocation },
  { "glBindBuffer", (aex_egl_proc_t) aex_gl_es2_BindBuffer },
  { "glBindFramebuffer", (aex_egl_proc_t) aex_gl_es2_BindFramebuffer },
  { "glBindRenderbuffer", (aex_egl_proc_t) aex_gl_es2_BindRenderbuffer },
  { "glBindTexture", (aex_egl_proc_t) aex_gl_es2_BindTexture },
  { "glBlendColor", (aex_egl_proc_t) aex_gl_es2_BlendColor },
  { "glBlendEquation", (aex_egl_proc_t) aex_gl_es2_BlendEquation },
  { "glBlendEquationSeparate", (aex_egl_proc_t) aex_gl_es2_BlendEquationSeparate },
  { "glBlendFunc", (aex_egl_proc_t) aex_gl_es2_BlendFunc },
  { "glBlendFuncSeparate", (aex_egl_proc_t) aex_gl_es2_BlendFuncSeparate },
  { "glBufferData", (aex_egl_proc_t) aex_gl_es2_BufferData },
  { "glBufferSubData", (aex_egl_proc_t) aex_gl_es2_BufferSubData },
  { "glCheckFramebufferStatus", (aex_egl_proc_t) aex_gl_es2_CheckFramebufferStatus },
  { "glClear", (aex_egl_proc_t) aex_gl_es2_Clear },
  { "glClearColor", (aex_egl_proc_t) aex_gl_es2_ClearColor },
  { "glClearDepthf", (aex_egl_proc_t) aex_gl_es2_ClearDepthf },
  { "glClearStencil", (aex_egl_proc_t) aex_gl_es2_ClearStencil },
  { "glColorMask", (aex_egl_proc_t) aex_gl_es2_ColorMask },
  { "glCompileShader", (aex_egl_proc_t) aex_gl_es2_CompileShader },
  { "glCompressedTexImage2D", (aex_egl_proc_t) aex_gl_es2_CompressedTexImage2D },
  { "glCompressedTexSubImage2D", (aex_egl_proc_t) aex_gl_es2_CompressedTexSubImage2D },
  { "glCopyTexImage2D", (aex_egl_proc_t) aex_gl_es2_CopyTexImage2D },
  { "glCopyTexSubImage2D", (aex_egl_proc_t) aex_gl_es2_CopyTexSubImage2D },
  { "glCreateProgram", (aex_egl_proc_t) aex_gl_es2_CreateProgram },
  { "glCreateShader", (aex_egl_proc_t) aex_gl_es2_CreateShader },
  { "glCullFace", (aex_egl_proc_t) aex_gl_es2_CullFace },
  { "glDeleteBuffers", (aex_egl_proc_t) aex_gl_es2_DeleteBuffers },
  { "glDeleteFramebuffers", (aex_egl_proc_t) aex_gl_es2_DeleteFramebuffers },
  { "glDeleteProgram", (aex_egl_proc_t) aex_gl_es2_DeleteProgram },
  { "glDeleteRenderbuffers", (aex_egl_proc_t) aex_gl_es2_DeleteRenderbuffers },
  { "glDeleteShader", (aex_egl_proc_t) aex_gl_es2_DeleteShader },
  { "glDeleteTextures", (aex_egl_proc_t) aex_gl_es2_DeleteTextures },
  { "glDepthFunc", (aex_egl_proc_t) aex_gl_es2_DepthFunc },
  { "glDepthMask", (aex_egl_proc_t) aex_gl_es2_DepthMask },
  { "glDepthRangef", (aex_egl_proc_t) aex_gl_es2_DepthRangef },
  { "glDetachShader", (aex_egl_proc_t) aex_gl_es2_DetachShader },
  { "glDisable", (aex_egl_proc_t) aex_gl_es2_Disable },
  { "glDisableVertexAttribArray", (aex_egl_proc_t) aex_gl_es2_DisableVertexAttribArray },
  { "glDrawArrays", (aex_egl_proc_t) aex_gl_es2_DrawArrays },
  { "glDrawElements", (aex_egl_proc_t) aex_gl_es2_DrawElements },
  { "glEnable", (aex_egl_proc_t) aex_gl_es2_Enable },
  { "glEnableVertexAttribArray", (aex_egl_proc_t) aex_gl_es2_EnableVertexAttribArray },
  { "glFinish", (aex_egl_proc_t) aex_gl_es2_Finish },
  { "glFlush", (aex_egl_proc_t) aex_gl_es2_Flush },
  { "glFramebufferRenderbuffer", (aex_egl_proc_t) aex_gl_es2_FramebufferRenderbuffer },
  { "glFramebufferTexture2D", (aex_egl_proc_t) aex_gl_es2_FramebufferTexture2D },
  { "glFrontFace", (aex_egl_proc_t) aex_gl_es2_FrontFace },
  { "glGenBuffers", (aex_egl_proc_t) aex_gl_es2_GenBuffers },
  { "glGenFramebuffers", (aex_egl_proc_t) aex_gl_es2_GenFramebuffers },
  { "glGenRenderbuffers", (aex_egl_proc_t) aex_gl_es2_GenRenderbuffers },
  { "glGenTextures", (aex_egl_proc_t) aex_gl_es2_GenTextures },
  { "glGenerateMipmap", (aex_egl_proc_t) aex_gl_es2_GenerateMipmap },
  { "glGetActiveAttrib", (aex_egl_proc_t) aex_gl_es2_GetActiveAttrib },
  { "glGetActiveUniform", (aex_egl_proc_t) aex_gl_es2_GetActiveUniform },
  { "glGetAttachedShaders", (aex_egl_proc_t) aex_gl_es2_GetAttachedShaders },
  { "glGetAttribLocation", (aex_egl_proc_t) aex_gl_es2_GetAttribLocation },
  { "glGetBooleanv", (aex_egl_proc_t) aex_gl_es2_GetBooleanv },
  { "glGetBufferParameteriv", (aex_egl_proc_t) aex_gl_es2_GetBufferParameteriv },
  { "glGetError", (aex_egl_proc_t) aex_gl_es2_GetError },
  { "glGetFloatv", (aex_egl_proc_t) aex_gl_es2_GetFloatv },
  { "glGetFramebufferAttachmentParameteriv", (aex_egl_proc_t) aex_gl_es2_GetFramebufferAttachmentParameteriv },
  { "glGetIntegerv", (aex_egl_proc_t) aex_gl_es2_GetIntegerv },
  { "glGetProgramInfoLog", (aex_egl_proc_t) aex_gl_es2_GetProgramInfoLog },
  { "glGetProgramiv", (aex_egl_proc_t) aex_gl_es2_GetProgramiv },
  { "glGetRenderbufferParameteriv", (aex_egl_proc_t) aex_gl_es2_GetRenderbufferParameteriv },
  { "glGetShaderInfoLog", (aex_egl_proc_t) aex_gl_es2_GetShaderInfoLog },
  { "glGetShaderPrecisionFormat", (aex_egl_proc_t) aex_gl_es2_GetShaderPrecisionFormat },
  { "glGetShaderSource", (aex_egl_proc_t) aex_gl_es2_GetShaderSource },
  { "glGetShaderiv", (aex_egl_proc_t) aex_gl_es2_GetShaderiv },
  { "glGetString", (aex_egl_proc_t) aex_gl_es2_GetString },
  { "glGetTexParameterfv", (aex_egl_proc_t) aex_gl_es2_GetTexParameterfv },
  { "glGetTexParameteriv", (aex_egl_proc_t) aex_gl_es2_GetTexParameteriv },
  { "glGetUniformLocation", (aex_egl_proc_t) aex_gl_es2_GetUniformLocation },
  { "glGetUniformfv", (aex_egl_proc_t) aex_gl_es2_GetUniformfv },
  { "glGetUniformiv", (aex_egl_proc_t) aex_gl_es2_GetUniformiv },
  { "glGetVertexAttribPointerv", (aex_egl_proc_t) aex_gl_es2_GetVertexAttribPointerv },
  { "glGetVertexAttribfv", (aex_egl_proc_t) aex_gl_es2_GetVertexAttribfv },
  { "glGetVertexAttribiv", (aex_egl_proc_t) aex_gl_es2_GetVertexAttribiv },
  { "glHint", (aex_egl_proc_t) aex_gl_es2_Hint },
  { "glIsBuffer", (aex_egl_proc_t) aex_gl_es2_IsBuffer },
  { "glIsEnabled", (aex_egl_proc_t) aex_gl_es2_IsEnabled },
  { "glIsFramebuffer", (aex_egl_proc_t) aex_gl_es2_IsFramebuffer },
  { "glIsProgram", (aex_egl_proc_t) aex_gl_es2_IsProgram },
  { "glIsRenderbuffer", (aex_egl_proc_t) aex_gl_es2_IsRenderbuffer },
  { "glIsShader", (aex_egl_proc_t) aex_gl_es2_IsShader },
  { "glIsTexture", (aex_egl_proc_t) aex_gl_es2_IsTexture },
  { "glLineWidth", (aex_egl_proc_t) aex_gl_es2_LineWidth },
  { "glLinkProgram", (aex_egl_proc_t) aex_gl_es2_LinkProgram },
  { "glPixelStorei", (aex_egl_proc_t) aex_gl_es2_PixelStorei },
  { "glPolygonOffset", (aex_egl_proc_t) aex_gl_es2_PolygonOffset },
  { "glReadPixels", (aex_egl_proc_t) aex_gl_es2_ReadPixels },
  { "glReleaseShaderCompiler", (aex_egl_proc_t) aex_gl_es2_ReleaseShaderCompiler },
  { "glRenderbufferStorage", (aex_egl_proc_t) aex_gl_es2_RenderbufferStorage },
  { "glSampleCoverage", (aex_egl_proc_t) aex_gl_es2_SampleCoverage },
  { "glScissor", (aex_egl_proc_t) aex_gl_es2_Scissor },
  { "glShaderBinary", (aex_egl_proc_t) aex_gl_es2_ShaderBinary },
  { "glShaderSource", (aex_egl_proc_t) aex_gl_es2_ShaderSource },
  { "glStencilFunc", (aex_egl_proc_t) aex_gl_es2_StencilFunc },
  { "glStencilFuncSeparate", (aex_egl_proc_t) aex_gl_es2_StencilFuncSeparate },
  { "glStencilMask", (aex_egl_proc_t) aex_gl_es2_StencilMask },
  { "glStencilMaskSeparate", (aex_egl_proc_t) aex_gl_es2_StencilMaskSeparate },
  { "glStencilOp", (aex_egl_proc_t) aex_gl_es2_StencilOp },
  { "glStencilOpSeparate", (aex_egl_proc_t) aex_gl_es2_StencilOpSeparate },
  { "glTexImage2D", (aex_egl_proc_t) aex_gl_es2_TexImage2D },
  { "glTexParameterf", (aex_egl_proc_t) aex_gl_es2_TexParameterf },
  { "glTexParameterfv", (aex_egl_proc_t) aex_gl_es2_TexParameterfv },
  { "glTexParameteri", (aex_egl_proc_t) aex_gl_es2_TexParameteri },
  { "glTexParameteriv", (aex_egl_proc_t) aex_gl_es2_TexParameteriv },
  { "glTexSubImage2D", (aex_egl_proc_t) aex_gl_es2_TexSubImage2D },
  { "glUniform1f", (aex_egl_proc_t) aex_gl_es2_Uniform1f },
  { "glUniform1fv", (aex_egl_proc_t) aex_gl_es2_Uniform1fv },
  { "glUniform1i", (aex_egl_proc_t) aex_gl_es2_Uniform1i },
  { "glUniform1iv", (aex_egl_proc_t) aex_gl_es2_Uniform1iv },
  { "glUniform2f", (aex_egl_proc_t) aex_gl_es2_Uniform2f },
  { "glUniform2fv", (aex_egl_proc_t) aex_gl_es2_Uniform2fv },
  { "glUniform2i", (aex_egl_proc_t) aex_gl_es2_Uniform2i },
  { "glUniform2iv", (aex_egl_proc_t) aex_gl_es2_Uniform2iv },
  { "glUniform3f", (aex_egl_proc_t) aex_gl_es2_Uniform3f },
  { "glUniform3fv", (aex_egl_proc_t) aex_gl_es2_Uniform3fv },
  { "glUniform3i", (aex_egl_proc_t) aex_gl_es2_Uniform3i },
  { "glUniform3iv", (aex_egl_proc_t) aex_gl_es2_Uniform3iv },
  { "glUniform4f", (aex_egl_proc_t) aex_gl_es2_Uniform4f },
  { "glUniform4fv", (aex_egl_proc_t) aex_gl_es2_Uniform4fv },
  { "glUniform4i", (aex_egl_proc_t) aex_gl_es2_Uniform4i },
  { "glUniform4iv", (aex_egl_proc_t) aex_gl_es2_Uniform4iv },
  { "glUniformMatrix2fv", (aex_egl_proc_t) aex_gl_es2_UniformMatrix2fv },
  { "glUniformMatrix3fv", (aex_egl_proc_t) aex_gl_es2_UniformMatrix3fv },
  { "glUniformMatrix4fv", (aex_egl_proc_t) aex_gl_es2_UniformMatrix4fv },
  { "glUseProgram", (aex_egl_proc_t) aex_gl_es2_UseProgram },
  { "glValidateProgram", (aex_egl_proc_t) aex_gl_es2_ValidateProgram },
  { "glVertexAttrib1f", (aex_egl_proc_t) aex_gl_es2_VertexAttrib1f },
  { "glVertexAttrib1fv", (aex_egl_proc_t) aex_gl_es2_VertexAttrib1fv },
  { "glVertexAttrib2f", (aex_egl_proc_t) aex_gl_es2_VertexAttrib2f },
  { "glVertexAttrib2fv", (aex_egl_proc_t) aex_gl_es2_VertexAttrib2fv },
  { "glVertexAttrib3f", (aex_egl_proc_t) aex_gl_es2_VertexAttrib3f },
  { "glVertexAttrib3fv", (aex_egl_proc_t) aex_gl_es2_VertexAttrib3fv },
  { "glVertexAttrib4f", (aex_egl_proc_t) aex_gl_es2_VertexAttrib4f },
  { "glVertexAttrib4fv", (aex_egl_proc_t) aex_gl_es2_VertexAttrib4fv },
  { "glVertexAttribPointer", (aex_egl_proc_t) aex_gl_es2_VertexAttribPointer },
  { "glViewport", (aex_egl_proc_t) aex_gl_es2_Viewport },

  /* The core EGL entry points are resolvable through eglGetProcAddress too.
   * This is legal and saves a host a second lookup table. */
  { "eglGetDisplay", (aex_egl_proc_t) eglGetDisplay },
  { "eglInitialize", (aex_egl_proc_t) eglInitialize },
  { "eglTerminate", (aex_egl_proc_t) eglTerminate },
  { "eglQueryString", (aex_egl_proc_t) eglQueryString },
  { "eglGetConfigs", (aex_egl_proc_t) eglGetConfigs },
  { "eglChooseConfig", (aex_egl_proc_t) eglChooseConfig },
  { "eglGetConfigAttrib", (aex_egl_proc_t) eglGetConfigAttrib },
  { "eglCreateContext", (aex_egl_proc_t) eglCreateContext },
  { "eglDestroyContext", (aex_egl_proc_t) eglDestroyContext },
  { "eglMakeCurrent", (aex_egl_proc_t) eglMakeCurrent },
  { "eglGetCurrentContext", (aex_egl_proc_t) eglGetCurrentContext },
  { "eglGetCurrentDisplay", (aex_egl_proc_t) eglGetCurrentDisplay },
  { "eglGetCurrentSurface", (aex_egl_proc_t) eglGetCurrentSurface },
  { "eglQueryContext", (aex_egl_proc_t) eglQueryContext },
  { "eglCreatePbufferSurface", (aex_egl_proc_t) eglCreatePbufferSurface },
  { "eglCreateWindowSurface", (aex_egl_proc_t) eglCreateWindowSurface },
  { "eglCreatePixmapSurface", (aex_egl_proc_t) eglCreatePixmapSurface },
  { "eglDestroySurface", (aex_egl_proc_t) eglDestroySurface },
  { "eglQuerySurface", (aex_egl_proc_t) eglQuerySurface },
  { "eglSwapBuffers", (aex_egl_proc_t) eglSwapBuffers },
  { "eglSwapInterval", (aex_egl_proc_t) eglSwapInterval },
  { "eglGetError", (aex_egl_proc_t) eglGetError },
  { "eglBindAPI", (aex_egl_proc_t) eglBindAPI },
  { "eglQueryAPI", (aex_egl_proc_t) eglQueryAPI },
  { "eglReleaseThread", (aex_egl_proc_t) eglReleaseThread },
  { "eglWaitGL", (aex_egl_proc_t) eglWaitGL },
  { "eglWaitClient", (aex_egl_proc_t) eglWaitClient },
  { "eglWaitNative", (aex_egl_proc_t) eglWaitNative },
  { "eglGetProcAddress", (aex_egl_proc_t) eglGetProcAddress },

  { NULL, NULL }
};


EGLAPI __eglMustCastToProperFunctionPointerType EGLAPIENTRY
eglGetProcAddress( const char *procname)
{
   const struct aex_egl_proc   *proc;

   if( ! procname)
      return( NULL);

   for( proc = aex_egl_procs_; proc->name_; proc++)
   {
      if( ! strcmp( proc->name_, procname))
         return( (__eglMustCastToProperFunctionPointerType) proc->proc_);
   }

   /* Unknown names are not an error, they are the extension mechanism. */
   return( NULL);
}

#else

/* Keep the translation unit non-empty when the shim is compiled out, without
 * emitting any symbol. */
typedef int   aex_egl_not_compiled_in_t;

#endif /* HAVE_AEX_EGL */
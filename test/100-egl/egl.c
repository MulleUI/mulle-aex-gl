/* Narrow EGL shim test.
 *
 * The shim (src/egl/egl_impl.c) is opt-in: it is compiled only when the CMake
 * option AEX_EGL is ON, which defines HAVE_AEX_EGL. A default build exports no
 * egl* symbols. This test therefore probes weakly for eglGetDisplay and, when
 * it is absent, reports a skip and passes. The Windows leg is skipped wholesale
 * by egl.skip.windows: the shim targets the headless Linux path and PE/COFF has
 * no weak undefined symbols.
 *
 * When the shim is present it walks the whole narrow contract:
 *
 *   1. display lifetime and the initialized/not-initialized error states,
 *   2. the one fixed config: choose-config matching, all reported attributes,
 *      and the attributes the config deliberately does not have,
 *   3. context creation (ES2 only, no share groups) and context queries,
 *   4. pbuffer surfaces (size, attributes, refused window/pixmap surfaces),
 *   5. make-current: pbuffer, surfaceless, release, and destroy-while-current,
 *   6. real rendering through eglGetProcAddress, including ReadPixels of the
 *      clear colour out of the surface-backed default framebuffer,
 *   7. the entry point table: every gl* name from src/GLES2/gl2.h resolves,
 *      and unknown names return NULL without raising an EGL error,
 *   8. error state being per-call, cleared on read, and the API binding.
 *
 * Output policy: the only stdout is "egl: OK" on success, in both the built and
 * the skipped case, so one golden covers the opt-in build and the default
 * build. A failure prints diagnostics to stdout (which mismatches the golden)
 * and exits nonzero. The skip-vs-ran distinction goes to stderr, which the
 * harness shows in the log but does not compare.
 */

#include <mulle-aex-gl/egl_impl.h>
#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Weak references, so this file links against a library that was built without
 * AEX_EGL. Every entry point the test calls directly needs a pragma. */
#if defined( __GNUC__)
# pragma weak eglGetDisplay
# pragma weak eglInitialize
# pragma weak eglTerminate
# pragma weak eglQueryString
# pragma weak eglGetConfigs
# pragma weak eglChooseConfig
# pragma weak eglGetConfigAttrib
# pragma weak eglCreateContext
# pragma weak eglDestroyContext
# pragma weak eglMakeCurrent
# pragma weak eglGetCurrentContext
# pragma weak eglGetCurrentDisplay
# pragma weak eglGetCurrentSurface
# pragma weak eglQueryContext
# pragma weak eglCreatePbufferSurface
# pragma weak eglCreateWindowSurface
# pragma weak eglDestroySurface
# pragma weak eglQuerySurface
# pragma weak eglSwapBuffers
# pragma weak eglSwapInterval
# pragma weak eglGetError
# pragma weak eglBindAPI
# pragma weak eglQueryAPI
# pragma weak eglReleaseThread
# pragma weak eglGetProcAddress
#endif


static int   g_checks;
static int   g_failures;


static void   check( int condition, const char *what)
{
   ++g_checks;
   if( ! condition)
   {
      ++g_failures;
      printf( "FAIL %s\n", what);
   }
}


static void   check_int( EGLint actual, EGLint expected, const char *what)
{
   ++g_checks;
   if( actual != expected)
   {
      ++g_failures;
      printf( "FAIL %s: expected %d, got %d\n",
              what, (int) expected, (int) actual);
   }
}


static void   check_string( const char *actual, const char *expected, const char *what)
{
   ++g_checks;
   if( ! actual || strcmp( actual, expected))
   {
      ++g_failures;
      printf( "FAIL %s: expected \"%s\", got \"%s\"\n",
              what, expected, actual ? actual : "(null)");
   }
}


/* Reads the pending EGL error, checks it and then checks that reading cleared
 * it. Every failure path in the shim is exercised this way. */
static void   check_error( EGLint expected, const char *what)
{
   EGLint   error;

   ++g_checks;
   error = eglGetError();
   if( error != expected)
   {
      ++g_failures;
      printf( "FAIL %s: expected EGL error 0x%04X, got 0x%04X\n",
              what, (unsigned int) expected, (unsigned int) error);
   }

   ++g_checks;
   error = eglGetError();
   if( error != EGL_SUCCESS)
   {
      ++g_failures;
      printf( "FAIL %s: error state not cleared (0x%04X)\n",
              what, (unsigned int) error);
   }
}


/* The GL entry points arrive as void pointers, so the test spells out the
 * three signatures it actually calls. */
typedef void (*aex_egl_clear_color_t)( float, float, float, float);
typedef void (*aex_egl_clear_t)( unsigned int);
typedef void (*aex_egl_read_pixels_t)( int, int, int, int, unsigned int,
                                       unsigned int, void *);
typedef const unsigned char *(*aex_egl_get_string_t)( unsigned int);
typedef unsigned int (*aex_egl_gl_get_error_t)( void);


static void   check_rendering( void)
{
   aex_egl_clear_color_t       clear_color;
   aex_egl_clear_t             clear;
   aex_egl_read_pixels_t       read_pixels;
   aex_egl_get_string_t        get_string;
   aex_egl_gl_get_error_t      gl_get_error;
   const unsigned char        *version;
   unsigned char               rgba[ 4];

   clear_color = (aex_egl_clear_color_t) eglGetProcAddress( "glClearColor");
   clear = (aex_egl_clear_t) eglGetProcAddress( "glClear");
   read_pixels = (aex_egl_read_pixels_t) eglGetProcAddress( "glReadPixels");
   get_string = (aex_egl_get_string_t) eglGetProcAddress( "glGetString");
   gl_get_error = (aex_egl_gl_get_error_t) eglGetProcAddress( "glGetError");
   check( clear_color && clear && read_pixels && get_string && gl_get_error,
          "the rendering entry points resolve");

   if( ! (clear_color && clear && read_pixels && get_string && gl_get_error))
      return;

   version = get_string( GL_ES2_VERSION);
   check( version && ! strncmp( (const char *) version, "OpenGL ES 2.0", 13),
          "glGetString(GL_VERSION) reports GLES2");

   memset( rgba, 0, sizeof( rgba));
   clear_color( 0.25f, 0.5f, 0.75f, 1.0f);
   clear( GL_ES2_COLOR_BUFFER_BIT);
   read_pixels( 0, 0, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, rgba);

   check( gl_get_error() == 0, "glGetError stays clean across clear/ReadPixels");

   /* The clear colour must arrive in the pbuffer-backed default framebuffer.
    * aex rounds to nearest when it stores, and 0.25/0.5/0.75 map to 64/128/191,
    * so allow one unit of slack rather than pinning an exact byte. */
   check(( abs((int) rgba[ 0] - 64) <= 1) &&
         ( abs((int) rgba[ 1] - 128) <= 1) &&
         ( abs((int) rgba[ 2] - 191) <= 1) &&
         ( rgba[ 3] == 255),
         "ReadPixels sees the cleared colour");
}


static void   check_entry_points( void)
{
   static const char *const   core_names_[] =
   {
      "glActiveTexture", "glAttachShader", "glBindAttribLocation",
      "glBindBuffer", "glBindFramebuffer", "glBindRenderbuffer",
      "glBindTexture", "glBlendColor", "glBlendEquation",
      "glBlendEquationSeparate", "glBlendFunc", "glBlendFuncSeparate",
      "glBufferData", "glBufferSubData", "glCheckFramebufferStatus",
      "glClear", "glClearColor", "glClearDepthf", "glClearStencil",
      "glColorMask", "glCompileShader", "glCompressedTexImage2D",
      "glCompressedTexSubImage2D", "glCopyTexImage2D", "glCopyTexSubImage2D",
      "glCreateProgram", "glCreateShader", "glCullFace", "glDeleteBuffers",
      "glDeleteFramebuffers", "glDeleteProgram", "glDeleteRenderbuffers",
      "glDeleteShader", "glDeleteTextures", "glDepthFunc", "glDepthMask",
      "glDepthRangef", "glDetachShader", "glDisable",
      "glDisableVertexAttribArray", "glDrawArrays", "glDrawElements",
      "glEnable", "glEnableVertexAttribArray", "glFinish", "glFlush",
      "glFramebufferRenderbuffer", "glFramebufferTexture2D", "glFrontFace",
      "glGenBuffers", "glGenFramebuffers", "glGenRenderbuffers", "glGenTextures",
      "glGenerateMipmap", "glGetActiveAttrib", "glGetActiveUniform",
      "glGetAttachedShaders", "glGetAttribLocation", "glGetBooleanv",
      "glGetBufferParameteriv", "glGetError", "glGetFloatv",
      "glGetFramebufferAttachmentParameteriv", "glGetIntegerv",
      "glGetProgramInfoLog", "glGetProgramiv", "glGetRenderbufferParameteriv",
      "glGetShaderInfoLog", "glGetShaderPrecisionFormat", "glGetShaderSource",
      "glGetShaderiv", "glGetString", "glGetTexParameterfv",
      "glGetTexParameteriv", "glGetUniformLocation", "glGetUniformfv",
      "glGetUniformiv", "glGetVertexAttribPointerv", "glGetVertexAttribfv",
      "glGetVertexAttribiv", "glHint", "glIsBuffer", "glIsEnabled",
      "glIsFramebuffer", "glIsProgram", "glIsRenderbuffer", "glIsShader",
      "glIsTexture", "glLineWidth", "glLinkProgram", "glPixelStorei",
      "glPolygonOffset", "glReadPixels", "glReleaseShaderCompiler",
      "glRenderbufferStorage", "glSampleCoverage", "glScissor",
      "glShaderBinary", "glShaderSource", "glStencilFunc",
      "glStencilFuncSeparate", "glStencilMask", "glStencilMaskSeparate",
      "glStencilOp", "glStencilOpSeparate", "glTexImage2D", "glTexParameterf",
      "glTexParameterfv", "glTexParameteri", "glTexParameteriv",
      "glTexSubImage2D", "glUniform1f", "glUniform1fv", "glUniform1i",
      "glUniform1iv", "glUniform2f", "glUniform2fv", "glUniform2i",
      "glUniform2iv", "glUniform3f", "glUniform3fv", "glUniform3i",
      "glUniform3iv", "glUniform4f", "glUniform4fv", "glUniform4i",
      "glUniform4iv", "glUniformMatrix2fv", "glUniformMatrix3fv",
      "glUniformMatrix4fv", "glUseProgram", "glValidateProgram",
      "glVertexAttrib1f", "glVertexAttrib1fv", "glVertexAttrib2f",
      "glVertexAttrib2fv", "glVertexAttrib3f", "glVertexAttrib3fv",
      "glVertexAttrib4f", "glVertexAttrib4fv", "glVertexAttribPointer",
      "glViewport"
   };

   size_t   i;

   for( i = 0; i < sizeof( core_names_) / sizeof( core_names_[ 0]); ++i)
   {
      if( ! eglGetProcAddress( core_names_[ i]))
      {
         ++g_checks;
         ++g_failures;
         printf( "FAIL core entry point %s does not resolve\n", core_names_[ i]);
      }
   }
   ++g_checks;

   check( eglGetProcAddress( "glNotAnEntryPoint") == NULL,
          "an unknown name returns NULL");
   check( eglGetProcAddress( NULL) == NULL, "a NULL name returns NULL");
   check_error( EGL_SUCCESS, "eglGetProcAddress does not raise EGL errors");

   /* The EGL entry points are resolvable the same way. */
   check( eglGetProcAddress( "eglMakeCurrent") != NULL,
          "eglMakeCurrent resolves through eglGetProcAddress");
}


static int   run_checks( void)
{
   static const EGLint   pbuffer_attribs_[] =
   {
      EGL_WIDTH, 4,
      EGL_HEIGHT, 4,
      EGL_LARGEST_PBUFFER, EGL_FALSE,
      EGL_NONE
   };
   static const EGLint   es2_attribs_[] =
   {
      EGL_CONTEXT_CLIENT_VERSION, 2,
      EGL_NONE
   };
   static const EGLint   es3_attribs_[] =
   {
      EGL_CONTEXT_CLIENT_VERSION, 3,
      EGL_NONE
   };
   /* deqp's surfaceless platform always sends this pair, with a zero mask when
    * no special context is wanted. */
   static const EGLint   deqp_attribs_[] =
   {
      EGL_CONTEXT_MAJOR_VERSION, 2,
      EGL_CONTEXT_MINOR_VERSION, 0,
      EGL_CONTEXT_FLAGS_KHR, 0,
      EGL_NONE
   };
   static const EGLint   debug_attribs_[] =
   {
      EGL_CONTEXT_CLIENT_VERSION, 2,
      EGL_CONTEXT_FLAGS_KHR, 0x00000001, /* EGL_CONTEXT_OPENGL_DEBUG_BIT_KHR */
      EGL_NONE
   };
   static const EGLint   config_attribs_[] =
   {
      EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
      EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
      EGL_RED_SIZE, 8,
      EGL_GREEN_SIZE, 8,
      EGL_BLUE_SIZE, 8,
      EGL_ALPHA_SIZE, 8,
      EGL_DEPTH_SIZE, 16,
      EGL_STENCIL_SIZE, 8,
      EGL_NONE
   };
   static const EGLint   window_config_attribs_[] =
   {
      EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
      EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
      EGL_NONE
   };
   static const EGLint   bad_config_attribs_[] =
   {
      0x1234, 1,
      EGL_NONE
   };
   EGLDisplay            dpy;
   EGLConfig             configs[ 2];
   EGLConfig             config;
   EGLContext            ctx;
   EGLContext            other_ctx;
   EGLSurface            surface;
   EGLSurface            other_surface;
   EGLint                value;
   EGLint                num_config;
   EGLint                major;
   EGLint                minor;

   /* --- display lifetime ------------------------------------------------ */

   /* Before anything fails, eglGetError reports success. EGL_SUCCESS is 0x3000,
    * not zero, and a zero-initialized thread block gets this wrong. */
   check_error( EGL_SUCCESS, "a fresh thread state reports EGL_SUCCESS");

   dpy = eglGetDisplay( EGL_DEFAULT_DISPLAY);
   check( dpy == eglGetDisplay( EGL_DEFAULT_DISPLAY),
          "eglGetDisplay is stable across calls");
   check( dpy != EGL_NO_DISPLAY, "the default display exists");
   check( eglGetDisplay( (EGLNativeDisplayType) 0x1) == EGL_NO_DISPLAY,
          "a native display is refused");
   check_error( EGL_BAD_DISPLAY, "refused native display");

   value = 0;
   check( eglGetConfigs( dpy, configs, 2, &num_config) == EGL_FALSE,
          "configs cannot be queried before eglInitialize");
   check_error( EGL_NOT_INITIALIZED, "uninitialized display");

   major = 0;
   minor = 0;
   check( eglInitialize( dpy, &major, &minor), "eglInitialize succeeds");
   check_int( major, 1, "EGL major version");
   check_int( minor, 4, "EGL minor version");
   check( eglInitialize( dpy, &major, &minor),
          "eglInitialize on an initialized display is still TRUE");

   /* --- strings ---------------------------------------------------------- */

   check_string( eglQueryString( dpy, EGL_VENDOR), "Mulle kybernetiK", "EGL_VENDOR");
   check_string( eglQueryString( dpy, EGL_VERSION), "1.4 Mulle kybernetiK", "EGL_VERSION");
   check_string( eglQueryString( dpy, EGL_EXTENSIONS),
                "EGL_KHR_surfaceless_context EGL_KHR_get_all_proc_addresses",
                "EGL_EXTENSIONS");
   check_string( eglQueryString( dpy, EGL_CLIENT_APIS), "OpenGL_ES", "EGL_CLIENT_APIS");
   check_string( eglQueryString( EGL_NO_DISPLAY, EGL_CLIENT_APIS), "OpenGL_ES",
                "client API list without a display");
   /* The client half of EGL_KHR_get_all_proc_addresses. deqp asks here before
    * it looks at the display string, so this is what keeps it from falling
    * back to dlopen("libGLESv2.so"). */
   check_string( eglQueryString( EGL_NO_DISPLAY, EGL_EXTENSIONS),
                "EGL_EXT_client_extensions "
                "EGL_KHR_client_get_all_proc_addresses",
                "client extension list without a display");
   check( eglQueryString( EGL_NO_DISPLAY, EGL_VENDOR) == NULL,
          "a display-only string is refused without a display");
   check_error( EGL_BAD_PARAMETER, "display-only string without a display");
   check( eglQueryString( dpy, 0x1234) == NULL, "an unknown string name returns NULL");
   check_error( EGL_BAD_PARAMETER, "unknown EGL string name");

   /* --- configs ---------------------------------------------------------- */

   num_config = 0;
   check( eglGetConfigs( dpy, configs, 2, &num_config), "eglGetConfigs succeeds");
   check_int( num_config, 1, "there is exactly one config");
   config = configs[ 0];
   check( config != NULL, "the config handle is returned");

   num_config = 0;
   check( eglChooseConfig( dpy, config_attribs_, configs, 2, &num_config),
          "eglChooseConfig accepts the RGBA8/depth/stencil request");
   check_int( num_config, 1, "the pbuffer config matches");
   check( configs[ 0] == config, "the same config comes back");
   check( eglChooseConfig( dpy, window_config_attribs_, configs, 2, &num_config),
          "eglChooseConfig succeeds for a window request");
   check_int( num_config, 0, "there is no window config");
   check( eglChooseConfig( dpy, bad_config_attribs_, configs, 2, &num_config) == EGL_FALSE,
          "an unknown choose-config attribute is refused");
   check_error( EGL_BAD_ATTRIBUTE, "unknown choose-config attribute");
   check( eglChooseConfig( dpy, NULL, configs, 2, &num_config),
          "a NULL attribute list matches everything");
   check_int( num_config, 1, "NULL attribute list selects the config");
   check( eglChooseConfig( dpy, config_attribs_, NULL, 0, NULL) == EGL_FALSE,
          "a NULL num_config is refused");
   check_error( EGL_BAD_PARAMETER, "NULL num_config");

   check_int( eglGetConfigAttrib( dpy, config, EGL_BUFFER_SIZE, &value) ? value : -1,
              32, "EGL_BUFFER_SIZE");
   check_int( eglGetConfigAttrib( dpy, config, EGL_RED_SIZE, &value) ? value : -1,
              8, "EGL_RED_SIZE");
   check_int( eglGetConfigAttrib( dpy, config, EGL_GREEN_SIZE, &value) ? value : -1,
              8, "EGL_GREEN_SIZE");
   check_int( eglGetConfigAttrib( dpy, config, EGL_BLUE_SIZE, &value) ? value : -1,
              8, "EGL_BLUE_SIZE");
   check_int( eglGetConfigAttrib( dpy, config, EGL_ALPHA_SIZE, &value) ? value : -1,
              8, "EGL_ALPHA_SIZE");
   check_int( eglGetConfigAttrib( dpy, config, EGL_DEPTH_SIZE, &value) ? value : -1,
              32, "EGL_DEPTH_SIZE");
   /* 8 bits, not the 16 the core library can also do: deqp's canonical
    * rgba8888d24s8ms0 config, and what real-world ES2 devices expose. */
   check_int( eglGetConfigAttrib( dpy, config, EGL_STENCIL_SIZE, &value) ? value : -1,
              8, "EGL_STENCIL_SIZE");
   check_int( eglGetConfigAttrib( dpy, config, EGL_SURFACE_TYPE, &value) ? value : -1,
              EGL_PBUFFER_BIT, "EGL_SURFACE_TYPE");
   check_int( eglGetConfigAttrib( dpy, config, EGL_RENDERABLE_TYPE, &value) ? value : -1,
              EGL_OPENGL_ES2_BIT, "EGL_RENDERABLE_TYPE");
   check_int( eglGetConfigAttrib( dpy, config, EGL_CONFORMANT, &value) ? value : -1,
              EGL_OPENGL_ES2_BIT, "EGL_CONFORMANT");
   check_int( eglGetConfigAttrib( dpy, config, EGL_SAMPLES, &value) ? value : -1,
              0, "EGL_SAMPLES");
   check_int( eglGetConfigAttrib( dpy, config, EGL_SAMPLE_BUFFERS, &value) ? value : -1,
              0, "EGL_SAMPLE_BUFFERS");
   check_int( eglGetConfigAttrib( dpy, config, EGL_COLOR_BUFFER_TYPE, &value) ? value : -1,
              EGL_RGB_BUFFER, "EGL_COLOR_BUFFER_TYPE");
   check( eglGetConfigAttrib( dpy, config, 0x1234, &value) == EGL_FALSE,
          "an unknown config attribute is refused");
   check_error( EGL_BAD_ATTRIBUTE, "unknown config attribute");
   check( eglGetConfigAttrib( dpy, NULL, EGL_BUFFER_SIZE, &value) == EGL_FALSE,
          "a NULL config is refused");
   check_error( EGL_BAD_CONFIG, "NULL config");

   /* --- contexts --------------------------------------------------------- */

   ctx = eglCreateContext( dpy, NULL, EGL_NO_CONTEXT, es2_attribs_);
   check( ctx == EGL_NO_CONTEXT, "a NULL config cannot create a context");
   check_error( EGL_BAD_CONFIG, "NULL config context");

   other_ctx = eglCreateContext( dpy, config, (EGLContext) &value, es2_attribs_);
   check( other_ctx == EGL_NO_CONTEXT, "share contexts are refused");
   check_error( EGL_BAD_PARAMETER, "unsupported share context");

   other_ctx = eglCreateContext( dpy, config, EGL_NO_CONTEXT, es3_attribs_);
   check( other_ctx == EGL_NO_CONTEXT, "an ES3 context is refused");
   check_error( EGL_BAD_MATCH, "unsupported context version");

   other_ctx = eglCreateContext( dpy, config, EGL_NO_CONTEXT, debug_attribs_);
   check( other_ctx == EGL_NO_CONTEXT, "a debug context is refused");
   check_error( EGL_BAD_ATTRIBUTE, "unsupported context flag");

   /* The attribute list deqp builds: major/minor plus a zero flags mask. */
   other_ctx = eglCreateContext( dpy, config, EGL_NO_CONTEXT, deqp_attribs_);
   check( other_ctx != EGL_NO_CONTEXT, "deqp's context attribute list is accepted");
   check( eglDestroyContext( dpy, other_ctx), "the deqp-style context is destroyed");

   ctx = eglCreateContext( dpy, config, EGL_NO_CONTEXT, es2_attribs_);
   check( ctx != EGL_NO_CONTEXT, "an ES2 context is created");
   check( eglGetCurrentContext() == EGL_NO_CONTEXT,
          "creating a context does not make it current");

   check_int( eglGetConfigAttrib( dpy, config, EGL_CONFIG_ID, &value) ? value : -1,
              1, "EGL_CONFIG_ID of the config");

   check_int( eglQueryContext( dpy, ctx, EGL_CONFIG_ID, &value) ? value : -1,
              1, "EGL_CONFIG_ID of the context");
   check_int( eglQueryContext( dpy, ctx, EGL_CONTEXT_CLIENT_TYPE, &value) ? value : -1,
              EGL_OPENGL_ES_API, "EGL_CONTEXT_CLIENT_TYPE");
   check_int( eglQueryContext( dpy, ctx, EGL_CONTEXT_CLIENT_VERSION, &value) ? value : -1,
              2, "EGL_CONTEXT_CLIENT_VERSION");
   check( eglQueryContext( dpy, ctx, 0x1234, &value) == EGL_FALSE,
          "an unknown context attribute is refused");
   check_error( EGL_BAD_ATTRIBUTE, "unknown context attribute");

   /* --- surfaces --------------------------------------------------------- */

   surface = eglCreatePbufferSurface( dpy, config, pbuffer_attribs_);
   check( surface != EGL_NO_SURFACE, "a 4x4 pbuffer is created");
   check_int( eglQuerySurface( dpy, surface, EGL_WIDTH, &value) ? value : -1,
              4, "pbuffer width");
   check_int( eglQuerySurface( dpy, surface, EGL_HEIGHT, &value) ? value : -1,
              4, "pbuffer height");
   check_int( eglQuerySurface( dpy, surface, EGL_SURFACE_TYPE, &value) ? value : -1,
              EGL_PBUFFER_BIT, "pbuffer surface type");
   check_int( eglQuerySurface( dpy, surface, EGL_RENDER_BUFFER, &value) ? value : -1,
              EGL_BACK_BUFFER, "pbuffer render buffer");
   check( eglQuerySurface( dpy, surface, 0x1234, &value) == EGL_FALSE,
          "an unknown surface attribute is refused");
   check_error( EGL_BAD_ATTRIBUTE, "unknown surface attribute");

   other_surface = eglCreateWindowSurface( dpy, config, (EGLNativeWindowType) 0x1,
                                           NULL);
   check( other_surface == EGL_NO_SURFACE, "a window surface is refused");
   check_error( EGL_BAD_NATIVE_WINDOW, "window surface");

   /* --- make-current ----------------------------------------------------- */

   check( eglMakeCurrent( dpy, surface, surface, ctx), "make-current succeeds");
   check( eglGetCurrentContext() == ctx, "the context is current");
   check( eglGetCurrentDisplay() == dpy, "the display is current");
   check( eglGetCurrentSurface( EGL_DRAW) == surface, "the draw surface is current");
   check( eglGetCurrentSurface( EGL_READ) == surface, "the read surface is current");

   check_rendering();

   check( eglSwapBuffers( dpy, surface), "SwapBuffers on a pbuffer succeeds");
   check( eglSwapInterval( dpy, 1), "SwapInterval accepts 1");
   check( eglSwapInterval( dpy, -1) == EGL_FALSE, "SwapInterval refuses a negative interval");
   check_error( EGL_BAD_PARAMETER, "negative swap interval");

   check( eglBindAPI( EGL_OPENGL_ES_API), "BindAPI accepts the ES API");
   check( eglBindAPI( EGL_OPENGL_API) == EGL_FALSE, "BindAPI refuses desktop GL");
   check_error( EGL_BAD_PARAMETER, "desktop GL API");
   check_int( eglQueryAPI(), EGL_OPENGL_ES_API, "QueryAPI reports ES");

   /* Surfaceless: EGL_KHR_surfaceless_context. */
   check( eglMakeCurrent( dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx),
          "surfaceless make-current succeeds");
   check( eglGetCurrentSurface( EGL_DRAW) == EGL_NO_SURFACE,
          "surfaceless has no draw surface");
   check( eglSwapBuffers( dpy, surface) == EGL_FALSE,
          "SwapBuffers on a non-current surface is refused");
   check_error( EGL_BAD_CURRENT_SURFACE, "non-current surface");

   check( eglMakeCurrent( dpy, surface, surface, ctx),
          "make-current recovers after surfaceless");

   /* Destroy while current: the context stays, the surface does not. */
   check( eglDestroySurface( dpy, surface), "a current surface can be destroyed");
   check( eglGetCurrentContext() == ctx, "destroying the surface keeps the context");
   check( eglGetCurrentSurface( EGL_DRAW) == EGL_NO_SURFACE,
          "destroying the surface clears the draw surface");

   check( eglMakeCurrent( dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT),
          "releasing the current context succeeds");
   check( eglGetCurrentContext() == EGL_NO_CONTEXT, "no context is current");
   check( eglGetCurrentDisplay() == EGL_NO_DISPLAY, "no display is current");
   check( eglGetCurrentSurface( EGL_DRAW) == EGL_NO_SURFACE, "no draw surface is current");

   /* A surface without a context is a BAD_MATCH, not a silent release. */
   other_surface = eglCreatePbufferSurface( dpy, config, pbuffer_attribs_);
   check( other_surface != EGL_NO_SURFACE, "a second pbuffer is created");
   check( eglMakeCurrent( dpy, other_surface, other_surface, EGL_NO_CONTEXT) == EGL_FALSE,
          "surfaces without a context are refused");
   check_error( EGL_BAD_MATCH, "surfaces without a context");

   /* Destroy a context while it is current. */
   check( eglMakeCurrent( dpy, other_surface, other_surface, ctx),
          "the context is current again");
   check( eglDestroyContext( dpy, ctx), "a current context can be destroyed");
   check( eglGetCurrentContext() == EGL_NO_CONTEXT,
          "destroying the current context releases it");
   check( eglDestroySurface( dpy, other_surface), "the second pbuffer is destroyed");

   /* --- entry points ----------------------------------------------------- */

   check_entry_points();

   /* --- release ---------------------------------------------------------- */

   check( eglReleaseThread(), "eglReleaseThread succeeds");
   check( eglGetCurrentContext() == EGL_NO_CONTEXT, "ReleaseThread clears the context");

   check( eglTerminate( dpy), "eglTerminate succeeds");
   check( eglQueryString( dpy, EGL_VENDOR) == NULL,
          "a terminated display cannot be queried");
   check_error( EGL_NOT_INITIALIZED, "terminated display");

   check( eglTerminate( (EGLDisplay) &value) == EGL_FALSE,
          "terminating a foreign display is refused");
   check_error( EGL_BAD_DISPLAY, "foreign display");

   /* Free the per-thread block that the checks above just re-created, so the
    * test is valgrind clean without relying on a TLS destructor. */
   check( eglReleaseThread(), "eglReleaseThread after terminate succeeds");

   return( g_failures);
}


int   main( void)
{
   /* The shim is compiled out of the default build. The weak reference is NULL
    * in that case, and the test passes without pretending it ran. */
   if( ! eglGetDisplay)
   {
      fprintf( stderr,
               "note: HAVE_AEX_EGL is off; build with -DAEX_EGL=ON to run the EGL checks\n");
      printf( "egl: OK\n");
      return( 0);
   }

   fprintf( stderr, "egl: shim present, running the checks\n");

   if( run_checks())
   {
      fprintf( stderr, "egl: %d of %d checks failed\n", g_failures, g_checks);
      printf( "egl: FAILED\n");
      return( 1);
   }

   fprintf( stderr, "egl: %d checks passed\n", g_checks);
   printf( "egl: OK\n");
   return( 0);
}
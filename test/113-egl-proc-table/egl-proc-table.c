/* EGL proc table coverage.
 *
 * 100-egl/egl.c checks that a hand-written list of gl* names resolves through
 * eglGetProcAddress. That list is a hand-copied duplicate of the 142 gl* names
 * in src/GLES2/gl2.h, so if an entry point is added to the header and to the
 * library but not to the shim's aex_egl_procs_ table, the copy stays green and
 * the drift goes unnoticed. The table is hand-written too (see the note at the
 * top of src/egl/egl_impl.c), so nothing else would catch it either.
 *
 * This test closes that gap by reading the mapping out of the source tree at
 * run time and demanding that eglGetProcAddress resolve every name in it. The
 * name list is the compiler's own source of truth, so it cannot go stale: add a
 * `#define glFoo aex_gl_es2_Foo` to gl2.h without a matching table row and this
 * test fails.
 *
 * The shim is off by default. Like 100-egl, this probes weakly for it and
 * reports a skip on stderr when it is absent, so one golden covers both the
 * opt-in and the default build. The Windows leg is skipped by
 * egl-proc-table.skip.windows: the shim targets the headless Linux path, and
 * PE/COFF has no weak undefined symbols.
 *
 * Output policy: the only stdout is "egl-proc-table: OK" on success, in both
 * the built and the skipped case. Diagnostics go to stderr, which the harness
 * shows but does not compare. A failure prints to stdout (mismatching the
 * golden) and exits nonzero.
 */

#include <mulle-aex-gl/egl_impl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Weak references, so this file links against a library built without AEX_EGL. */
#if defined( __GNUC__)
# pragma weak eglGetDisplay
# pragma weak eglGetProcAddress
#endif


/* Override the header lookup, for an unusual layout. */
#define AEX_GL2_H_ENV   "AEX_GL2_H"

/* The test runner runs each test with the test's own directory as the working
 * directory, so the source tree is a few levels up. The same tree is also
 * reachable through the test project's stash symlink. */
static const char *const   g_prefixes_[] =
{
   "", "../", "../../", "../../../", "../../../../"
};

static const char *const   g_tails_[] =
{
   "src/GLES2/gl2.h",
   "stash/mulle-aex-gl/src/GLES2/gl2.h"
};

static char   g_gl2_h_path_[ 4096];


static FILE   *open_gl2_h( void)
{
   const char   *env;
   char          candidate[ 4096];
   FILE         *f;
   size_t        i;
   size_t        j;

   env = getenv( AEX_GL2_H_ENV);
   if( env && *env)
   {
      f = fopen( env, "r");
      if( f)
      {
         snprintf( g_gl2_h_path_, sizeof( g_gl2_h_path_), "%s", env);
         return( f);
      }
      fprintf( stderr, "egl-proc-table: %s=\"%s\" does not open\n",
               AEX_GL2_H_ENV, env);
   }

   for( i = 0; i < sizeof( g_prefixes_) / sizeof( g_prefixes_[ 0]); ++i)
   {
      for( j = 0; j < sizeof( g_tails_) / sizeof( g_tails_[ 0]); ++j)
      {
         snprintf( candidate, sizeof( candidate), "%s%s",
                   g_prefixes_[ i], g_tails_[ j]);

         f = fopen( candidate, "r");
         if( f)
         {
            snprintf( g_gl2_h_path_, sizeof( g_gl2_h_path_), "%s", candidate);
            return( f);
         }
      }
   }

   return( NULL);
}


/* Reads every `#define gl<Name> aex_gl_es2_<Name>` line. That define is what
 * the compiler turns a GL call into, so it is exactly the set the runtime table
 * has to cover. Returns 0 when every mapping resolves. */
static int   check_gl2_h( FILE *f, const char *path)
{
   char          line[ 512];
   char         *end;
   unsigned int  mappings;
   unsigned int  missing;

   mappings = 0;
   missing = 0;

   while( fgets( line, sizeof( line), f))
   {
      char   name[ 128];
      char   symbol[ 128];

      /* Drop the newline; a checkout may also carry a CR. */
      end = strpbrk( line, "\r\n");
      if( end)
         *end = 0;

      if( strncmp( line, "#define gl", 10))
         continue;

      if( sscanf( line, "#define %127s %127s", name, symbol) != 2)
         continue;

      /* The include guard and GL_GLES_PROTOTYPES do not map a gl* name onto an
       * aex_gl_es2_* entry point, so they are not entry points. */
      if( strncmp( symbol, "aex_gl_es2_", 11))
         continue;

      ++mappings;
      if( ! eglGetProcAddress( name))
      {
         ++missing;
         printf( "FAIL %s is mapped by %s but does not resolve through "
                 "eglGetProcAddress\n", name, path);
      }
   }

   if( ! mappings)
   {
      printf( "FAIL no entry point mappings in %s (wrong file?)\n", path);
      return( -1);
   }

   fprintf( stderr, "egl-proc-table: %u mappings in %s, %u unresolved\n",
            mappings, path, missing);

   return( missing ? -1 : 0);
}


int   main( void)
{
   FILE   *f;
   int     r;

   /* The shim is compiled out of the default build: the weak references are
    * NULL, and the test passes without pretending it ran. */
   if( ! eglGetDisplay || ! eglGetProcAddress)
   {
      fprintf( stderr, "note: HAVE_AEX_EGL is off; build with -DAEX_EGL=ON to "
                       "run the proc-table check\n");
      printf( "egl-proc-table: OK\n");
      return( 0);
   }

   f = open_gl2_h();
   if( ! f)
   {
      fprintf( stderr, "egl-proc-table: no src/GLES2/gl2.h in reach of the "
                       "working directory; set %s to its path\n", AEX_GL2_H_ENV);
      printf( "egl-proc-table: FAILED\n");
      return( 1);
   }

   fprintf( stderr, "egl-proc-table: checking against %s\n", g_gl2_h_path_);

   r = check_gl2_h( f, g_gl2_h_path_);
   fclose( f);

   if( r)
   {
      printf( "egl-proc-table: FAILED\n");
      return( 1);
   }

   printf( "egl-proc-table: OK\n");
   return( 0);
}

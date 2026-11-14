/* Headless version of the demo regression scene.
 *
 * The checks live in demo/src/regression-checks-private.h so the SDL demo and this test
 * exercise exactly the same code. Each check runs in its own process so a
 * crash (the pre-fix detach-after-link bug) does not hide the other results.
 *
 * Reproducing the original bugs:
 *
 * The reviewed fixes stay behind the AEX_SHOW_ORIGINAL_BUG switch in src/
 * (blend.c, blitter.c, gl_es2_context.c, gl_es2_impl.c, primitive_assembly.c,
 * sampler_2d.c). Run the test with the define to build the pre-fix code
 * instead. From the "test" directory:
 *
 *    mulle-sde test run 88-regressions/regressions.c
 *    mulle-sde -DCFLAGS="-DAEX_SHOW_ORIGINAL_BUG" test run 88-regressions/regressions.c
 *
 * The first command reports "headless GLES2 regressions OK" against the current
 * tree: all 20 checks pass. The framebuffer-attachment bugs are fixed: a 2D or
 * renderbuffer attachment reports NONE for the cube face instead of a garbage
 * one, level-N 2D and cube attachments use the attached level for dimensions,
 * format, clear and copy, CopyTexImage2D and CopyTexSubImage2D use the source
 * mip level, deleting a bound 2D or cube texture restores the per-unit default
 * binding, an attachment query reports the attached level, and RGB render
 * targets keep a usable pixel layout for drawing and readback.
 *
 * The second command builds the pre-fix code behind the switch and reports
 * the original failures: truncated unorm8 colours (254 instead of 255), masked
 * subtract clobbering the destination, the 32-bit depth clear writing
 * 0x00008000, the binding queries returning -1, negative repeat sampling
 * landing on the first column, the stencil-only clear raising an error, the
 * detach-after-link draw crashing with SIGSEGV, the 4-fragment sampler chain
 * stopping early and leaving stale texels, cube framebuffer attachment
 * using the bound texture instead of the named one, and RGB render targets
 * drawing with the wrong pixel stride. The stencil
 * read-modify-write check also fails, because the pre-fix stencil-only clear
 * did not take; it still cannot isolate its own fix, since a batch never
 * contains overlapping fragments in this engine. The framebuffer-attachment
 * checks are plain fixes (not behind the switch), so they pass in both builds.
 * Rebuild without the define for the fixed behaviour; demo/README.md documents
 * the same switch for the SDL scene.
 */

#define AEX_REGRESSION_HEADLESS 1

#include "../../demo/src/regression-checks-private.h"

#if defined( _WIN32) || defined( __CYGWIN__)
/* No fork() on Windows. The context is a process-wide singleton, so running
 * every check in one process would let one check's enabled state leak into the
 * next (the POSIX build avoids this because fork() gives each check a fresh
 * copy). Mirror fork by re-executing ourselves with a single-check range: each
 * child is a new process with pristine context state. */
#include <process.h>


static char   *g_self;


static int   run_check( int index)
{
   char   arg[ 32];
   const char *argv[ 3];

   sprintf( arg, "%d", index);
   argv[ 0] = g_self;
   argv[ 1] = arg;
   argv[ 2] = NULL;

   return( _spawnv( _P_WAIT, g_self, argv) != 0);
}
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>


static int   run_check( int index)
{
   pid_t  pid;
   int    status;

   pid = fork();
   if( pid == 0)
      _exit( regression_checks[ index]());

   if( pid < 0)
   {
      fprintf( stderr, "fork failed\n");
      return( 1);
   }

   if( waitpid( pid, &status, 0) < 0)
   {
      fprintf( stderr, "waitpid failed\n");
      return( 1);
   }

   if( WIFEXITED( status))
      return( WEXITSTATUS( status) != 0);

   if( WIFSIGNALED( status))
      fprintf( stderr, "check crashed with signal %d\n", WTERMSIG( status));
   return( 1);
}
#endif


int   main( int argc, char *argv[])
{
   int   failed;
   int   i;
   int   first;
   int   last;

#if defined( _WIN32) || defined( __CYGWIN__)
   /* Child mode: we were re-executed with a single index, run just that check
    * in this fresh process and use its result as the exit status. */
   if( argc == 2)
      return( regression_checks[ atoi( argv[ 1])]() != 0);
   g_self = argv[ 0];
#endif

   first = 0;
   last  = NUM_REGRESSION_CHECKS - 1;

#if ! defined( _WIN32) && ! defined( __CYGWIN__)
   if( argc > 1)
   {
      first = atoi( argv[ 1]);
      last  = first;
      if( argc > 2)
         last = atoi( argv[ 2]);
   }
#endif

   failed = 0;
   for( i = first; i <= last; i++)
   {
      if( run_check( i))
      {
         fprintf( stderr, "[FAIL] %s\n", regression_check_names[ i]);
         failed++;
      }
   }

   if( failed)
   {
      fprintf( stderr, "%d of %d regression checks failed\n",
               failed, last - first + 1);
      return( 1);
   }

   printf( "headless GLES2 regressions OK\n");
   return( 0);
}

/* Two gl_es2_contexts on one thread, driven through the public context
 * lifetime API.
 *
 * This is the "advanced embedding" contract documented in gl_es2_context.h
 * and thread_context.h: a caller allocates a struct gl_es2_context, initializes
 * it, binds it into the thread's TLS slot with tc_set_context(), and later
 * cleans it up. Until this test existed nothing exercised that path, so a
 * regression in the init/cleanup split or in the TLS binding would only show
 * up in a downstream consumer.
 *
 * The checks, in order:
 *
 *   1. tc_set_context()/tc_get_context() round-trip the pointer.
 *   2. Two contexts keep their own viewport and their own framebuffer: after
 *      each is initialized to a different size and cleared to a different
 *      colour, neither readback sees the other's pixels.
 *   3. Re-binding a context after using the other one still reads its own
 *      pixels, so binding does not reload or reset state.
 *   4. Unbinding (tc_set_context(NULL)) falls back to the process wide default
 *      context for gl_es2_ctx(), and leaves tc_get_context() NULL.
 *   5. gl_es2_ctx_cleanup() releases the per-context allocations - run this
 *      test under valgrind to prove it.
 *
 * The contexts are calloc'd because gl_es2_ctx_init() initializes the fields
 * it knows about but does not zero the whole struct; zeroed memory is the safe
 * starting point. gl_es2_ctx_cleanup() empties the context but does not free
 * the struct, so both are freed here.
 */

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/gl_es2_context.h>
#include <mulle-aex-gl/thread_context.h>

#include <stdio.h>
#include <stdlib.h>


static int   check( int condition, char *message)
{
   if( condition)
      return( 0);

   fprintf( stderr, "FAILED: %s\n", message);
   return( 1);
}


static int   check_color( unsigned char *pixel,
                          unsigned char r,
                          unsigned char g,
                          unsigned char b,
                          char *message)
{
   if( pixel[ 0] == r && pixel[ 1] == g && pixel[ 2] == b)
      return( 0);

   fprintf( stderr,
            "FAILED: %s: got %u/%u/%u, expected %u/%u/%u\n",
            message, pixel[ 0], pixel[ 1], pixel[ 2], r, g, b);
   return( 1);
}


int   main( int argc, char *argv[])
{
   struct gl_es2_context   *a;
   struct gl_es2_context   *b;
   struct gl_es2_context   *dflt;
   unsigned char           pixel[ 4];
   gl_es2_int              viewport[ 4];
   int                     r;
   int                     failed;

   a = calloc( 1, sizeof( *a));
   b = calloc( 1, sizeof( *b));
   if( ! a || ! b)
   {
      fprintf( stderr, "calloc failed\n");
      return( 1);
   }

   gl_es2_ctx_init( a);
   gl_es2_ctx_init( b);

   r = gl_es2_ctx_complete_initialization( a);
   failed = check( r == 0, "gl_es2_ctx_complete_initialization( a)");
   r = gl_es2_ctx_complete_initialization( b);
   failed |= check( r == 0, "gl_es2_ctx_complete_initialization( b)");

   /* 1. the TLS slot round-trips the pointer */
   tc_set_context( a);
   failed |= check( tc_get_context() == a, "tc_get_context() returns a");
   tc_set_context( b);
   failed |= check( tc_get_context() == b, "tc_get_context() returns b");

   /* 2. each context gets its own viewport and framebuffer */
   tc_set_context( a);
   r = aex_gl_es2_context_init( 32, 0, 0, 16, 16);
   failed |= check( r == 0, "aex_gl_es2_context_init( a)");
   aex_gl_es2_ClearColor( 1.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);

   tc_set_context( b);
   r = aex_gl_es2_context_init( 32, 0, 0, 8, 8);
   failed |= check( r == 0, "aex_gl_es2_context_init( b)");
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 1.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);

   tc_set_context( a);
   aex_gl_es2_GetIntegerv( GL_ES2_VIEWPORT, viewport);
   failed |= check( viewport[ 2] == 16 && viewport[ 3] == 16,
                    "a still has a 16x16 viewport");
   aex_gl_es2_ReadPixels( 0, 0, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);
   failed |= check_color( pixel, 255, 0, 0, "a reads back red");

   tc_set_context( b);
   aex_gl_es2_GetIntegerv( GL_ES2_VIEWPORT, viewport);
   failed |= check( viewport[ 2] == 8 && viewport[ 3] == 8,
                    "b still has an 8x8 viewport");
   aex_gl_es2_ReadPixels( 0, 0, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);
   failed |= check_color( pixel, 0, 0, 255, "b reads back blue");

   /* 3. re-binding a context keeps its own state */
   tc_set_context( a);
   aex_gl_es2_ClearColor( 0.0f, 1.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   tc_set_context( b);
   aex_gl_es2_ReadPixels( 0, 0, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);
   failed |= check_color( pixel, 0, 0, 255, "b is unaffected by a's clear");
   tc_set_context( a);
   aex_gl_es2_ReadPixels( 0, 0, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);
   failed |= check_color( pixel, 0, 255, 0, "a reads back its own clear");

   /* 4. unbinding falls back to the default context */
   tc_set_context( NULL);
   failed |= check( tc_get_context() == NULL, "tc_get_context() is NULL");
   dflt = gl_es2_ctx();
   failed |= check( dflt == tc_get_default_context(),
                    "gl_es2_ctx() returns the default context");
   gl_es2_ctx_release( dflt);

   /* 5. cleanup releases the per-context allocations */
   gl_es2_ctx_cleanup( a);
   gl_es2_ctx_cleanup( b);
   free( a);
   free( b);

   if( failed)
      return( 1);

   printf( "multi-context OK\n");
   return( 0);
}

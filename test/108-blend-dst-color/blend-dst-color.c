/* GL_DST_COLOR as the destination RGB factor.
 *
 * blend() (blend.c) turns a blend function into a per-channel weight and then
 * computes, per channel, src * src_weight + dst * dst_weight. The weight for
 * GL_DST_COLOR is the destination colour, so the weight of each channel must
 * come from that same channel of the destination: the red weight from the
 * destination red, the green weight from the destination green, the blue weight
 * from the destination blue.
 *
 * It read the destination red for the blue weight. The destination blue is then
 * blended against the destination red instead of against itself, which is what
 * dEQP reports for every fragment_ops.blend.equation_src_func_dst_func.* case
 * whose destination factor is dst_color: a blue channel that is off whenever the
 * destination is not grey.
 *
 * This test drives blend() directly, with a zero source weight, so the result is
 * purely the destination colour weighted by itself and the only thing that can
 * be wrong is which destination channel feeds which weight. It varies one
 * destination channel at a time and requires that exactly the matching output
 * channel follows - the identity map the spec asks for. The bug shows up as
 * destination red moving both the red and the blue output. No arithmetic is
 * assumed beyond that: the test does not care how the weight is rounded.
 *
 * It runs on the software path; no GPU backend is installed. */

#include <stddef.h>
#include <string.h>

#include <mulle-aex-gl/blend.h>

#include <stdio.h>


static int   failed;


/* The destination is (17, 94, 200, 130); changing a channel to 255 - value
 * moves it far enough that the rounded output cannot coincide by accident. */
static const unsigned char   base_dst[ 4] = { 17, 94, 200, 130 };


/* Blends one fragment where the source contributes nothing (zero source
 * weight) and the destination RGB factor is GL_DST_COLOR, which isolates the
 * destination colour weighting. */
static void   run_blend( blend_eq_t eq,
                         const unsigned char *src,
                         const unsigned char *dst_in,
                         unsigned char *dst_out)
{
   unsigned char   src_red[ 1], src_grn[ 1], src_blu[ 1], src_alp[ 1];
   unsigned char   dst_buf[ 4];
   unsigned char  *dstp[ 1];
   unsigned char   mask[ 1];
   unsigned char   sw_r, sw_g, sw_b, sw_a;
   unsigned char   dw_r, dw_g, dw_b, dw_a;

   src_red[ 0] = src[ 0];
   src_grn[ 0] = src[ 1];
   src_blu[ 0] = src[ 2];
   src_alp[ 0] = src[ 3];

   dst_buf[ 0] = dst_in[ 0];
   dst_buf[ 1] = dst_in[ 1];
   dst_buf[ 2] = dst_in[ 2];
   dst_buf[ 3] = dst_in[ 3];
   dstp[ 0]    = dst_buf;

   mask[ 0] = 0xff;

   blend( 1, mask,
          src_red, src_grn, src_blu, src_alp, dstp,
          1, 1, 1, 1,
          eq, BEQ_FUNC_ADD,
          BF_ZERO, BF_ZERO, BF_DST_COLOR, BF_ZERO,
          0, 0, 0, 0,
          &sw_r, &sw_g, &sw_b, &sw_a,
          &dw_r, &dw_g, &dw_b, &dw_a);

   memcpy( dst_out, dst_buf, 4);
}


static void   report( const char *what,
                      const unsigned char *got,
                      const unsigned char *want)
{
   fprintf( stderr, "%s: got %u,%u,%u,%u but %u,%u,%u,%u\n",
            what,
            (unsigned int) got[ 0], (unsigned int) got[ 1],
            (unsigned int) got[ 2], (unsigned int) got[ 3],
            (unsigned int) want[ 0], (unsigned int) want[ 1],
            (unsigned int) want[ 2], (unsigned int) want[ 3]);
   failed = 1;
}


static void   check_dependency( const char *eq_name, blend_eq_t eq)
{
   static const unsigned char   src[ 4] = { 11, 22, 33, 44};
   unsigned char                out_base[ 4];
   int                          in_channel;
   int                          out_channel;

   run_blend( eq, src, base_dst, out_base);

   for( in_channel = 0; in_channel < 3; ++in_channel)
   {
      unsigned char   probe[ 4];
      unsigned char   out_probe[ 4];

      memcpy( probe, base_dst, 4);
      probe[ in_channel] = (unsigned char) (255 - base_dst[ in_channel]);
      run_blend( eq, src, probe, out_probe);

      for( out_channel = 0; out_channel < 4; ++out_channel)
      {
         int   changed = out_probe[ out_channel] != out_base[ out_channel];
         int   want    = (out_channel == in_channel);
         char  what[ 128];

         if( changed == want)
            continue;

         snprintf( what, sizeof( what),
                   "%s: destination channel %d %s output channel %d",
                   eq_name, in_channel,
                   changed ? "moved" : "did not move", out_channel);
         report( what, out_probe, out_base);
      }
   }
}


int   main( int argc, char *argv[])
{
   static const unsigned char   src[ 4]     = { 11, 22, 33, 44};
   static const unsigned char   black[ 4]   = { 0, 0, 0, 255};
   static const unsigned char   white[ 4]   = { 255, 255, 255, 255};
   static const unsigned char   expect_lo[ 4] = { 0, 0, 0, 0};
   static const unsigned char   expect_hi[ 4] = { 255, 255, 255, 0};
   unsigned char                out[ 4];

   /* Nothing to weight: a black destination stays black. */
   run_blend( BEQ_FUNC_ADD, src, black, out);
   if( memcmp( out, expect_lo, 4))
      report( "black destination", out, expect_lo);

   /* A white destination weighted by itself saturates, and the source still
    * weighs nothing. */
   run_blend( BEQ_FUNC_ADD, src, white, out);
   if( memcmp( out, expect_hi, 4))
      report( "white destination", out, expect_hi);

   /* Each destination channel drives exactly its own output channel. */
   check_dependency( "add", BEQ_FUNC_ADD);
   check_dependency( "reverse_subtract", BEQ_FUNC_REVERSE_SUBTRACT);

   if( failed)
      return( 1);

   printf( "headless GLES2 blend dst_color factor OK\n");
   return( 0);
}

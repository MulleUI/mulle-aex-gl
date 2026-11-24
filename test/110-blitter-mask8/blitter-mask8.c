/* blitter_blit_apply_mask8() byte-exactness.
 *
 * This is the 8 bit sibling of blitter_blit_apply_mask16(), used to clear the
 * 8 bit stencil plane (and a readback path). It writes the rectangle
 *
 *     bitmap[ y * stride + x ], width bytes wide, height rows tall
 *
 * with `(old & ~mask) | (value & mask)`, and leaves everything else alone. The
 * function has a fast path for an 8-aligned buffer and stride that works on
 * whole and partial 64 bit words and a scalar slow path otherwise; both must
 * agree with the formula, and the fast path is where the 8 bit clear went
 * wrong.
 *
 * The bug: the fast path built the left and right mask words inverted with
 * respect to each other (`rmask` shifted left where the 16 bit sibling shifts
 * right) and passed the single-byte `value` where a value replicated across the
 * word was needed. The result was that a run only landed on the byte at the
 * start of each 8 byte word and the intervening bytes kept their old contents,
 * which deqp's depth_stencil_clear.stencil* cases see as a striped image.
 *
 * The test sweeps every x/width pair on a row, for both the aligned and the
 * misaligned path, and checks the whole row byte for byte against the formula.
 * It also checks a partial write mask and a multi-row blit.
 *
 * The blitter helpers are not exported from the Windows DLL (unlike blend(),
 * which was made a public seam on purpose), so this white-box test is skipped
 * there - see `blitter-mask8.skip.windows`. test/109-stencil8 drives the same
 * clear through glClear() and glScissor() on every platform.
 *
 * It runs on the software path; no GPU backend is installed. */

#include <mulle-aex-gl/blitter.h>

#include <stdio.h>
#include <string.h>


#define ROW     40      /* stride in bytes                                          */
#define FILL    0x55    /* the byte every cell starts as                            */
#define MARK    0xAB    /* value used by the containing-width sweeps                */


static int   failures;


static void   report( const char *what, int x, int width, const unsigned char *got)
{
   int   i;

   if( failures > 8)
      return;
   fprintf( stderr, "%s x=%d width=%d:", what, x, width);
   for( i = 0; i < ROW; ++i)
      fprintf( stderr, " %02X", got[ i]);
   fprintf( stderr, "\n");
}


/* Every x/width pair in a row: the bytes in [x, x+width) become value and the
 * rest keep FILL. `offset` shifts the buffer off an 8 byte boundary to select
 * the scalar path; stride stays a multiple of 8 so only the pointer decides. */
static void   sweep( const char *what, size_t offset)
{
   unsigned char   storage[ ROW * 4 + 8];
   unsigned char  *bitmap;
   int             x, width, i;

   bitmap = storage + offset;

   for( x = 0; x < ROW; x += 1)
   {
      for( width = 1; x + width <= ROW; width += 1)
      {
         unsigned char   want[ ROW];

         memset( storage, 0, sizeof( storage));
         memset( bitmap, FILL, ROW);

         memset( want, FILL, ROW);
         for( i = 0; i < width; ++i)
            want[ x + i] = MARK;

         blitter_blit_apply_mask8( bitmap, ROW, 0xFF, MARK,
                                   (size_t) x, 0, (size_t) width, 1);

         if( memcmp( bitmap, want, ROW) != 0)
         {
            report( what, x, width, bitmap);
            ++failures;
         }
      }
   }
}


/* A partial write mask: only the low nibble is written, so the high nibble of
 * every touched byte keeps the old fill and the written nibble is value&mask. */
static void   check_mask( void)
{
   unsigned char   storage[ ROW + 16];
   unsigned char  *bitmap;
   unsigned char   want[ ROW];
   int             i;

   bitmap = storage + 0;
   memset( storage, 0, sizeof( storage));
   memset( bitmap, FILL, ROW);
   for( i = 0; i < ROW; ++i)
      want[ i] = (unsigned char) ((FILL & ~0x0F) | (MARK & 0x0F));

   blitter_blit_apply_mask8( bitmap, ROW, 0x0F, MARK, 0, 0, ROW, 1);
   if( memcmp( bitmap, want, ROW) != 0)
   {
      fprintf( stderr, "partial mask (0x0F) mismatch\n");
      ++failures;
   }
}


/* Rows must advance by `stride`, and only the requested height is touched. */
static void   check_rows( void)
{
   unsigned char   storage[ ROW * 4];
   unsigned char   want[ ROW * 4];
   int             i;

   memset( storage, FILL, sizeof( storage));
   memset( want, FILL, sizeof( want));

   /* Rows 1 and 2 only, the whole width, x offset 3 to cross the word again. */
   for( i = 1; i <= 2; ++i)
      memset( want + i * ROW + 3, MARK, ROW - 3);

   blitter_blit_apply_mask8( storage, ROW, 0xFF, MARK, 3, 1, ROW - 3, 2);
   if( memcmp( storage, want, sizeof( want)) != 0)
   {
      fprintf( stderr, "multi-row blit mismatch\n");
      ++failures;
   }
}


int   main( int argc, char *argv[])
{
   sweep( "aligned", 0);
   sweep( "misaligned", 3);
   check_mask();
   check_rows();

   if( failures)
      return( 1);

   printf( "blitter apply_mask8 OK\n");
   return( 0);
}

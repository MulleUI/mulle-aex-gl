/* The 8-wide bilinear sampler at the REPEAT seam.
 *
 * sampler_2d.c hands a block of eight contiguous fragments whose texture uses
 * REPEAT wrap on both axes, RGBA8 texels and a single mipmap level to
 * aex_simd_sample_bilinear_rgba8() (aex_simd_sample.h). That kernel turns a
 * texture coordinate into an 8.8 fixed point sub-texel position, and that
 * position must be folded back into the image when it comes out negative: a
 * coordinate a hair below the u = 0 / v = 0 seam is not in front of the first
 * texel, it is just past the last one, so the sampler blends the last and the
 * first texel there (sampler_2d_texel_position_fp8() in sampler_2d.c does
 * exactly that for the scalar path). Clamping the position to zero instead
 * drops the blend and hands back the first texel unblended.
 *
 * That single wrong texel shows up as a one-fragment-wide line along the seam,
 * which is easy to miss and is what dEQP reports for
 * texture.filtering.2d.linear_linear_repeat_{rgba4444,rgba8888}_pot.
 *
 * The texture here is 4x4 RGBA8 with red = 40 * column and green = 40 * row, so
 * a seam sample is a clean average: column 3 and column 0 average to 60, as do
 * row 3 and row 0, and the bug shows up as 0 instead of 60 in the channel that
 * should have been blended.
 *
 * The kernel addresses texel column i at s = (i + 0.5) / 4 and texel row j at
 * t = 1 - (j + 0.5) / 4, matching the data layout it is given (row 0 of the
 * bitmap sits at t = 1).
 *
 * This runs on the software path only; no GPU backend is installed. */

#include <mulle-aex-gl/aex_simd_sample.h>

#include <stdio.h>


#define TEX_W      4
#define TEX_H      4
#define TEX_STRIDE (TEX_W * 4)

/* A sample is a ratio of small integers, so the float the kernel returns is
 * within a fraction of one 8-bit step of the value expected here. One step is
 * generous enough for that and far tighter than the texel-sized error the bug
 * produces. */
#define TOLERANCE  (1.0 / 255.0)


static int   failed;


/* red = 40 * column, green = 40 * row, blue 0, alpha 255. */
static void   make_bitmap( unsigned char *bitmap)
{
   int   col;
   int   row;

   for( row = 0; row < TEX_H; ++row)
      for( col = 0; col < TEX_W; ++col)
      {
         unsigned char  *texel = bitmap + row * TEX_STRIDE + col * 4;

         texel[ 0] = (unsigned char) (40 * col);
         texel[ 1] = (unsigned char) (40 * row);
         texel[ 2] = 0;
         texel[ 3] = 255;
      }
}


static int   close_enough( double value, int expected)
{
   double   difference = value - (double) expected / 255.0;

   if( difference < 0.0)
      difference = -difference;
   return( difference <= TOLERANCE);
}


/* Samples with all eight fragments on the same coordinate - the kernel must not
 * care which lane a fragment lands in - and checks the resulting colour. */
static int   sample_is( const unsigned char *bitmap,
                        const char *what,
                        double s, double t,
                        int r, int g, int b, int a)
{
   float   sv[ 8];
   float   tv[ 8];
   float   out[ 32];
   int     i;
   int     bad = 0;

   for( i = 0; i < 8; ++i)
   {
      sv[ i] = (float) s;
      tv[ i] = (float) t;
   }

   aex_simd_sample_bilinear_rgba8( out, sv, tv, TEX_W, TEX_H,
                                   TEX_W - 1, TEX_H - 1, TEX_STRIDE, bitmap);

   for( i = 0; i < 8; ++i)
   {
      if( close_enough( out[ i * 4 + 0], r) &&
          close_enough( out[ i * 4 + 1], g) &&
          close_enough( out[ i * 4 + 2], b) &&
          close_enough( out[ i * 4 + 3], a))
         continue;

      fprintf( stderr, "%s: lane %d gave %u,%u,%u,%u but %u,%u,%u,%u\n",
               what, i,
               (unsigned int) (out[ i * 4 + 0] * 255.0 + 0.5),
               (unsigned int) (out[ i * 4 + 1] * 255.0 + 0.5),
               (unsigned int) (out[ i * 4 + 2] * 255.0 + 0.5),
               (unsigned int) (out[ i * 4 + 3] * 255.0 + 0.5),
               (unsigned int) r, (unsigned int) g,
               (unsigned int) b, (unsigned int) a);
      bad = 1;
   }

   failed |= bad;
   return( bad);
}


int   main( int argc, char *argv[])
{
   static const double   tiny = 0.000001;
   unsigned char         bitmap[ TEX_W * TEX_H * 4];

   make_bitmap( bitmap);

   /* Texel centres: the sample is exactly that texel, no blending involved. */
   sample_is( bitmap, "texel (0,3) centre", 0.125, 0.125,   0, 120, 0, 255);
   sample_is( bitmap, "texel (3,3) centre", 0.875, 0.125, 120, 120, 0, 255);
   sample_is( bitmap, "texel (0,0) centre", 0.125, 0.875,   0,   0, 0, 255);
   sample_is( bitmap, "texel (3,0) centre", 0.875, 0.875, 120,   0, 0, 255);
   sample_is( bitmap, "texel (1,1) centre", 0.375, 0.625,  40,  40, 0, 255);

   /* Halfway between two centres, well inside the image. */
   sample_is( bitmap, "midway col 0/1 of row 1", 0.25, 0.625, 20, 40, 0, 255);

   /* The u seam: half the last column, half the first. These are the cases the
    * clamp gets wrong - the fold is what makes the sample continuous through
    * s = 0 instead of jumping from column 0 to column 3. */
   sample_is( bitmap, "u seam at s = 0",           0.0, 0.625,      60, 40, 0, 255);
   sample_is( bitmap, "u seam at s = 1",           1.0, 0.625,      60, 40, 0, 255);
   sample_is( bitmap, "u seam just above s = 0",   tiny, 0.625,     60, 40, 0, 255);
   sample_is( bitmap, "u seam just below s = 0",  -tiny, 0.625,     60, 40, 0, 255);
   sample_is( bitmap, "u seam just below s = 1", 1.0 - tiny, 0.625, 60, 40, 0, 255);

   /* The v seam: half the last row, half the first. */
   sample_is( bitmap, "v seam at t = 0",         0.375, 0.0,       40, 60, 0, 255);
   sample_is( bitmap, "v seam at t = 1",         0.375, 1.0,       40, 60, 0, 255);
   sample_is( bitmap, "v seam just below t = 0", 0.375, -tiny,     40, 60, 0, 255);
   sample_is( bitmap, "v seam just below t = 1", 0.375, 1.0 - tiny, 40, 60, 0, 255);

   /* Both seams: the average of the four corner texels. */
   sample_is( bitmap, "u and v seam",             0.0, 1.0 - tiny, 60, 60, 0, 255);

   if( failed)
      return( 1);

   printf( "headless GLES2 sampler repeat seam OK\n");
   return( 0);
}

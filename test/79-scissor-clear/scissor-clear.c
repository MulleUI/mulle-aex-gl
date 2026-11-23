/* Scissored glClear.
 *
 * For each rectangle in the table the framebuffer is cleared black, the scissor
 * test is enabled and red is cleared through that rectangle. The result is
 * compared against a reference model (the half-open rectangle, clamped to the
 * framebuffer). The rectangles are chosen so that the left edge lands on an odd
 * pixel column and the right edge on an even one; those are the cases where the
 * edge words of the 64-bit blitter path used to write the two pixels of a pixel
 * pair in the wrong order, moving the clear one pixel to the left.
 */
#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>

#define FB     16

struct rect { int x, y, w, h; };

static const struct rect   rects[] =
{
   {  0,  0, 16, 16 },   /* whole framebuffer    */
   {  4,  4,  8,  8 },   /* even left, odd right */
   {  5,  3,  8,  6 },   /* odd left, even right */
   {  1,  1,  1,  1 },   /* single odd pixel     */
   {  2,  2,  2,  2 },
   {  7,  9,  5,  3 },
   { 11,  0,  1, 16 },
   {  3, 13, 10,  2 },
   {  9,  5,  7,  7 },
   {  6,  6,  9,  4 },
   { -3, -2,  8,  6 },   /* partly off screen    */
   { 12, 12,  8,  8 },
};


static void   clamp_rect( const struct rect *r,
                          int *left, int *right, int *top, int *bottom)
{
   *left   = r->x;
   *right  = r->x + r->w;
   *top    = r->y + r->h;
   *bottom = r->y;
   if (*left   < 0)   *left   = 0;
   if (*bottom < 0)   *bottom = 0;
   if (*right  > FB)  *right  = FB;
   if (*top    > FB)  *top    = FB;
}


int   main( int argc, char *argv[])
{
   unsigned char   px[ 4];
   int             i, x, y, failures, mismatch;

   aex_gl_es2_context_init( 32, 0, 32, FB, FB);
   printf( "scissored clear, grid printed top row first:\n");
   failures = 0;

   for( i = 0; i < (int)( sizeof( rects) / sizeof( rects[ 0])); ++i)
   {
      int   left, right, top, bottom;

      clamp_rect( &rects[ i], &left, &right, &top, &bottom);

      aex_gl_es2_Disable( GL_ES2_SCISSOR_TEST);
      aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
      aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);

      aex_gl_es2_Enable( GL_ES2_SCISSOR_TEST);
      aex_gl_es2_Scissor( rects[ i].x, rects[ i].y, rects[ i].w, rects[ i].h);
      aex_gl_es2_ClearColor( 1.0f, 0.0f, 0.0f, 1.0f);
      aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
      aex_gl_es2_Disable( GL_ES2_SCISSOR_TEST);

      mismatch = 0;
      for( y = 0; y < FB; ++y)
         for( x = 0; x < FB; ++x)
         {
            int   expect = (x >= left && x < right && y >= bottom && y < top);
            aex_gl_es2_ReadPixels( x, y, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, px);
            if( !!px[ 0] != expect)
            {
               ++mismatch;
            }
         }

      printf( "rect %2d: scissor(%2d,%2d,%2d,%2d) -> %s (%d bad pixels)\n",
              i, rects[ i].x, rects[ i].y, rects[ i].w, rects[ i].h,
              mismatch ? "FAIL" : "PASS", mismatch);
      if( mismatch)
      {
         ++failures;
         for( y = FB - 1; y >= 0; --y)
         {
            printf( "   ");
            for( x = 0; x < FB; ++x)
            {
               aex_gl_es2_ReadPixels( x, y, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, px);
               printf( "%c", px[ 0] ? 'R' : '.');
            }
            printf( "\n");
         }
      }
   }
   printf( "%d of %d rectangles failed\n", failures,
           (int)( sizeof( rects) / sizeof( rects[ 0])));
   printf( "glGetError = 0x%x\n", (unsigned) aex_gl_es2_GetError());
   return( failures ? 1 : 0);
}

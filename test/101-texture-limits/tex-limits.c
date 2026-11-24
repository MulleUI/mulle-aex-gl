/* Texture image limits test.
 *
 * The image specification entry points have three limits the shim used to
 * enforce too loosely. All three were found by the dEQP-GLES2
 * negative_api.texture.* group:
 *
 *   1. The mipmap level of glTexImage2D, glCopyTexImage2D, glTexSubImage2D and
 *      glCopyTexSubImage2D must not be greater than log_2(GL_MAX_TEXTURE_SIZE),
 *      else GL_INVALID_VALUE (ES 2.0 v2.0.25 3.7.1, 3.7.2, 3.7.4, 3.7.5). The
 *      entry points only bounded the level by the 32 mipmap slots the storage
 *      has, so a level of 22 and up was accepted and then came back as
 *      GL_INVALID_OPERATION ("no image at that level") or silently worked.
 *
 *   2. The width and height of glCopyTexImage2D must not be greater than
 *      maxtexturesize (3.7.2). They were not checked at all, so an over-large
 *      image was attempted and reported as GL_OUT_OF_MEMORY.
 *
 *   3. glGenerateMipmap needs the level 0 array to be a power of two -- the mip
 *      chain of a non-power-of-two texture needs GL_OES_texture_npot, which the
 *      fixed capability table does not advertise -- and a cube map texture to
 *      be cube complete, i.e. to have all six faces defined at level 0 with one
 *      size (3.7.11). Neither was checked, so both generated a chain anyway.
 *
 * All the bounds are exclusive: GL_MAX_TEXTURE_SIZE itself, and the largest
 * legal level log_2 of it, are legal values, only one past them is not. The
 * too-large size used below is GL_MAX_TEXTURE_SIZE + 1, the case dEQP uses.
 *
 * Output policy: like test/99-format-table, failures go to stderr and stdout
 * only ever carries the success line the golden holds.
 */

#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>


#define W 8
#define H 8

/* GL_ES2_IMPL_MAX_TEXTURE_SIZE + 1, and one past the largest legal level. */
#define TOO_LARGE 4194304
#define TOO_DEEP  22


static int   g_failures;

/* glTexSubImage2D() reads the pixels, so the cases that get that far need a
 * real buffer; the ones that fail the level check never look at it. */
static const unsigned char   g_pixel[ 4] = { 1, 2, 3, 4 };


static void   expect_error( const char *what, gl_es2_enum expected)
{
   gl_es2_enum   e;

   e = aex_gl_es2_GetError();
   if( e != expected)
   {
      fprintf( stderr, "%s: expected error 0x%04x, got 0x%04x\n",
               what, (unsigned int) expected, (unsigned int) e);
      ++g_failures;
   }
}


static void   expect_clean( const char *what)
{
   gl_es2_enum   e;

   while( (e = aex_gl_es2_GetError()) != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "%s: unexpected GL error 0x%04x\n",
               what, (unsigned int) e);
      ++g_failures;
   }
}


/* A 1x1 RGBA level, the smallest image there is. */
static void   upload_level( gl_es2_enum target, gl_es2_int level)
{
   aex_gl_es2_TexImage2D( target, level, GL_ES2_RGBA, 1, 1, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
}


static void   check_level_bound( gl_es2_uint texture, gl_es2_uint cube)
{
   /* A 2D texture with a level 0 image. */
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, W, H, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   expect_clean( "TexImage2D level 0");

   upload_level( GL_ES2_TEXTURE_2D, TOO_DEEP);
   expect_error( "TexImage2D level 22", GL_ES2_INVALID_VALUE);

   upload_level( GL_ES2_TEXTURE_2D, TOO_DEEP - 1);
   expect_clean( "TexImage2D level 21");

   /* Above level zero the image has to be a power of two on both axes,
    * "either width or height" (ES 2.0 v2.0.25 3.7.1 page 69). The check found
    * by dEQP-GLES2.functional.texture.completeness.2d.npot_size. Level zero and
    * a power of two at a higher level stay legal. */
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 2, GL_ES2_RGBA, 3, 3, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   expect_error( "TexImage2D level 2 not a power of two", GL_ES2_INVALID_VALUE);

   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 2, GL_ES2_RGBA, 2, 4, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   expect_clean( "TexImage2D level 2 power of two");

   /* A zero sized level above zero is not a power of two either. */
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 3, GL_ES2_RGBA, 0, 0, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   expect_error( "TexImage2D level 3 zero sized", GL_ES2_INVALID_VALUE);

   /* A non-power-of-two level zero array is legal to specify, it just is not
    * mipmap complete. */
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 3, 2, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   expect_clean( "TexImage2D level 0 not a power of two");

   aex_gl_es2_TexSubImage2D( GL_ES2_TEXTURE_2D, TOO_DEEP, 0, 0, 1, 1,
                             GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   expect_error( "TexSubImage2D level 22", GL_ES2_INVALID_VALUE);

   aex_gl_es2_TexSubImage2D( GL_ES2_TEXTURE_2D, TOO_DEEP - 1, 0, 0, 1, 1,
                             GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, g_pixel);
   expect_clean( "TexSubImage2D level 21");

   aex_gl_es2_CopyTexImage2D( GL_ES2_TEXTURE_2D, TOO_DEEP, GL_ES2_RGBA,
                              0, 0, W, H, 0);
   expect_error( "CopyTexImage2D level 22", GL_ES2_INVALID_VALUE);

   aex_gl_es2_CopyTexSubImage2D( GL_ES2_TEXTURE_2D, TOO_DEEP, 0, 0, 0, 0, 1, 1);
   expect_error( "CopyTexSubImage2D level 22", GL_ES2_INVALID_VALUE);

   /* A cube map face takes the same bound; the faces are square, so a level
    * that is too deep is the only thing wrong with the image. */
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_CUBE_MAP, cube);
   upload_level( GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X, TOO_DEEP);
   expect_error( "TexImage2D cube level 22", GL_ES2_INVALID_VALUE);

   aex_gl_es2_TexSubImage2D( GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X, TOO_DEEP,
                             0, 0, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                             NULL);
   expect_error( "TexSubImage2D cube level 22", GL_ES2_INVALID_VALUE);

   upload_level( GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X, TOO_DEEP - 1);
   expect_clean( "TexImage2D cube level 21");
}


static void   check_copy_size_bound(void)
{
   aex_gl_es2_CopyTexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 0, 0,
                              TOO_LARGE, 1, 0);
   expect_error( "CopyTexImage2D too wide", GL_ES2_INVALID_VALUE);

   aex_gl_es2_CopyTexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 0, 0,
                              1, TOO_LARGE, 0);
   expect_error( "CopyTexImage2D too high", GL_ES2_INVALID_VALUE);

   aex_gl_es2_CopyTexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 0, 0,
                              TOO_LARGE, TOO_LARGE, 0);
   expect_error( "CopyTexImage2D too wide and too high", GL_ES2_INVALID_VALUE);

   aex_gl_es2_CopyTexImage2D( GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X, 0,
                              GL_ES2_RGBA, 0, 0, TOO_LARGE, TOO_LARGE, 0);
   expect_error( "CopyTexImage2D cube too large", GL_ES2_INVALID_VALUE);

   /* CopyTexImage2D defines its array in exactly the manner of TexImage2D and
    * inherits the constraints on width and height (3.7.2), so the mipmap level
    * power of two rule applies here too. */
   aex_gl_es2_CopyTexImage2D( GL_ES2_TEXTURE_2D, 1, GL_ES2_RGBA, 0, 0, 3, 3, 0);
   expect_error( "CopyTexImage2D level 1 not a power of two",
                 GL_ES2_INVALID_VALUE);

   aex_gl_es2_CopyTexImage2D( GL_ES2_TEXTURE_2D, 1, GL_ES2_RGBA, 0, 0, 2, 2, 0);
   expect_clean( "CopyTexImage2D level 1 power of two");

   /* The upload path bounded the size all along, it stays that way. */
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, TOO_LARGE, 1, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   expect_error( "TexImage2D too wide", GL_ES2_INVALID_VALUE);
}


static void   check_generate_mipmap( gl_es2_uint cube)
{
   /* A non-power-of-two level 0 array has no mip chain in ES 2.0 proper. */
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 257, 256, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   expect_clean( "TexImage2D 257x256");

   aex_gl_es2_GenerateMipmap( GL_ES2_TEXTURE_2D);
   expect_error( "GenerateMipmap non-power-of-two", GL_ES2_INVALID_OPERATION);

   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, W, H, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   expect_clean( "TexImage2D 8x8");

   aex_gl_es2_GenerateMipmap( GL_ES2_TEXTURE_2D);
   expect_clean( "GenerateMipmap power of two");

   /* Five faces is not a cube complete set. */
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_CUBE_MAP, cube);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X, 0, GL_ES2_RGBA,
                          W, H, 0, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X, 0, GL_ES2_RGBA,
                          W, H, 0, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y, 0, GL_ES2_RGBA,
                          W, H, 0, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y, 0, GL_ES2_RGBA,
                          W, H, 0, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z, 0, GL_ES2_RGBA,
                          W, H, 0, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   expect_clean( "TexImage2D five cube faces");

   aex_gl_es2_GenerateMipmap( GL_ES2_TEXTURE_CUBE_MAP);
   expect_error( "GenerateMipmap cube with a face missing",
                 GL_ES2_INVALID_OPERATION);

   /* All six faces, but not one size: the case dEQP uses. */
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z, 0, GL_ES2_RGBA,
                          2 * W, 2 * H, 0, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                          NULL);
   expect_clean( "TexImage2D sixth cube face, twice the size");

   aex_gl_es2_GenerateMipmap( GL_ES2_TEXTURE_CUBE_MAP);
   expect_error( "GenerateMipmap cube faces of different sizes",
                 GL_ES2_INVALID_OPERATION);

   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z, 0, GL_ES2_RGBA,
                          W, H, 0, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, NULL);
   expect_clean( "TexImage2D sixth cube face, one size again");

   aex_gl_es2_GenerateMipmap( GL_ES2_TEXTURE_CUBE_MAP);
   expect_clean( "GenerateMipmap cube complete");
}


int   main( int argc, char *argv[])
{
   gl_es2_uint   framebuffer;
   gl_es2_uint   color_buffer;
   gl_es2_uint   texture;
   gl_es2_uint   cube;
   int           r;

   r = aex_gl_es2_context_init( 32, 0, 0, W, H);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init failed: %d\n", r);
      return( 1);
   }

   /* glCopyTexImage2D needs something to copy from: a complete framebuffer
    * with a color attachment, like test/99-format-table sets up. */
   aex_gl_es2_GenFramebuffers( 1, &framebuffer);
   aex_gl_es2_BindFramebuffer( GL_ES2_FRAMEBUFFER, framebuffer);
   aex_gl_es2_GenRenderbuffers( 1, &color_buffer);
   aex_gl_es2_BindRenderbuffer( GL_ES2_RENDERBUFFER, color_buffer);
   aex_gl_es2_RenderbufferStorage( GL_ES2_RENDERBUFFER, GL_ES2_RGBA8, W, H);
   aex_gl_es2_FramebufferRenderbuffer( GL_ES2_FRAMEBUFFER,
                                       GL_ES2_COLOR_ATTACHMENT0,
                                       GL_ES2_RENDERBUFFER,
                                       color_buffer);
   aex_gl_es2_Viewport( 0, 0, W, H);
   expect_clean( "framebuffer setup");

   aex_gl_es2_GenTextures( 1, &texture);
   aex_gl_es2_GenTextures( 1, &cube);

   check_level_bound( texture, cube);
   check_copy_size_bound();
   check_generate_mipmap( cube);

   if( g_failures)
   {
      fprintf( stderr, "%d texture limit check(s) failed\n", g_failures);
      return( 1);
   }

   aex_gl_es2_DeleteTextures( 1, &texture);
   aex_gl_es2_DeleteTextures( 1, &cube);
   aex_gl_es2_DeleteRenderbuffers( 1, &color_buffer);
   aex_gl_es2_DeleteFramebuffers( 1, &framebuffer);

   printf( "headless GLES2 texture limits OK\n");
   return( 0);
}

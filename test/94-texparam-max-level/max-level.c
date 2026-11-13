#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>


/* GL_TEXTURE_MAX_LEVEL is a GLint and must be >= 0; a negative value has to
 * raise INVALID_VALUE and leave the sampler alone. aex-gl stored it unchecked,
 * and a negative max level reaches sampler_2d.c as "mipmaps_ + last_mipmap"
 * with last_mipmap = -1, i.e. an out of bounds level index, while
 * sampler_2d_update_completeness() declares the texture complete because
 * "max + 1" is zero levels.
 */

static int   check_level( gl_es2_int expected, const char *when)
{
   gl_es2_int     got;
   gl_es2_float   gotf;

   got = -1;
   aex_gl_es2_GetTexParameteriv( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAX_LEVEL,
                                 &got);
   if( got != expected)
   {
      fprintf( stderr, "%s: GetTexParameteriv gave %d, expected %d\n",
               when, (int) got, (int) expected);
      return( 1);
   }

   gotf = -1.0f;
   aex_gl_es2_GetTexParameterfv( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAX_LEVEL,
                                 &gotf);
   if( (gl_es2_int) gotf != expected)
   {
      fprintf( stderr, "%s: GetTexParameterfv gave %d, expected %d\n",
               when, (int) (gl_es2_int) gotf, (int) expected);
      return( 1);
   }
   return( 0);
}


static int   expect_invalid_value( const char *what)
{
   gl_es2_enum   error;

   error = aex_gl_es2_GetError();
   if( error != GL_ES2_INVALID_VALUE)
   {
      fprintf( stderr, "%s: glGetError gave 0x%x, expected 0x%x\n",
               what, (unsigned int) error,
               (unsigned int) GL_ES2_INVALID_VALUE);
      return( 1);
   }
   return( 0);
}


int   main( int argc, char *argv[])
{
   gl_es2_uint   texture;
   gl_es2_int    iv;
   gl_es2_float  fv;

   texture = 0;
   aex_gl_es2_GenTextures( 1, &texture);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);

   /* A valid level still goes through, so the rejection below is about the
    * sign and not about the pname being refused outright. */
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAX_LEVEL, 2);
   if( check_level( 2, "after setting 2"))
      return( 1);

   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAX_LEVEL, -1);
   if( expect_invalid_value( "TexParameteri( -1)"))
      return( 1);
   if( check_level( 2, "after TexParameteri( -1)"))
      return( 1);

   aex_gl_es2_TexParameterf( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAX_LEVEL,
                             -1.0f);
   if( expect_invalid_value( "TexParameterf( -1)"))
      return( 1);
   if( check_level( 2, "after TexParameterf( -1)"))
      return( 1);

   iv = -5;
   aex_gl_es2_TexParameteriv( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAX_LEVEL,
                              &iv);
   if( expect_invalid_value( "TexParameteriv( -5)"))
      return( 1);
   if( check_level( 2, "after TexParameteriv( -5)"))
      return( 1);

   fv = -5.0f;
   aex_gl_es2_TexParameterfv( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAX_LEVEL,
                              &fv);
   if( expect_invalid_value( "TexParameterfv( -5)"))
      return( 1);
   if( check_level( 2, "after TexParameterfv( -5)"))
      return( 1);

   /* Zero is legal and means "only level 0". */
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAX_LEVEL, 0);
   if( check_level( 0, "after setting 0"))
      return( 1);

   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glGetError reported an error\n");
      return( 1);
   }

   aex_gl_es2_DeleteTextures( 1, &texture);

   printf( "headless GLES2 negative TEXTURE_MAX_LEVEL rejected OK\n");
   return( 0);
}

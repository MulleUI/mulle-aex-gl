#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>
#include <stddef.h>


/* glTexParameteri followed by glGetTexParameteriv/fv must give back what was
 * set, for every sampler parameter, on a fresh texture as well. The mipmap
 * filters used to come back swapped: NEAREST_MIPMAP_LINEAR and
 * LINEAR_MIPMAP_NEAREST were exchanged in the getters, so a renderer that read
 * its own sampler state back saw the other filter. The default min filter is
 * one of the two, so the defaults catch that without setting anything.
 */

static int   check_value( gl_es2_enum target, gl_es2_enum pname,
                          gl_es2_int value, const char *name)
{
   gl_es2_int     got;
   gl_es2_float   gotf;

   got = -1;
   aex_gl_es2_GetTexParameteriv( target, pname, &got);
   if( got != value)
   {
      fprintf( stderr, "%s: GetTexParameteriv gave 0x%x, expected 0x%x\n",
               name, (unsigned int) got, (unsigned int) value);
      return( 1);
   }

   gotf = -1.0f;
   aex_gl_es2_GetTexParameterfv( target, pname, &gotf);
   if( (gl_es2_int) gotf != value)
   {
      fprintf( stderr, "%s: GetTexParameterfv gave 0x%x, expected 0x%x\n",
               name, (unsigned int) (gl_es2_int) gotf, (unsigned int) value);
      return( 1);
   }
   return( 0);
}


/* Defaults per ES 2.0 v2.0.25 3.7.12, read through both getters without
 * setting anything first. */
static int   check_defaults( gl_es2_enum target, const char *target_name)
{
   char   name[ 128];

   snprintf( name, sizeof( name), "%s default MIN_FILTER", target_name);
   if( check_value( target, GL_ES2_TEXTURE_MIN_FILTER,
                    GL_ES2_NEAREST_MIPMAP_LINEAR, name))
      return( 1);

   snprintf( name, sizeof( name), "%s default MAG_FILTER", target_name);
   if( check_value( target, GL_ES2_TEXTURE_MAG_FILTER, GL_ES2_LINEAR, name))
      return( 1);

   snprintf( name, sizeof( name), "%s default WRAP_S", target_name);
   if( check_value( target, GL_ES2_TEXTURE_WRAP_S, GL_ES2_REPEAT, name))
      return( 1);

   snprintf( name, sizeof( name), "%s default WRAP_T", target_name);
   if( check_value( target, GL_ES2_TEXTURE_WRAP_T, GL_ES2_REPEAT, name))
      return( 1);

   snprintf( name, sizeof( name), "%s default MAX_LEVEL", target_name);
   if( check_value( target, GL_ES2_TEXTURE_MAX_LEVEL, 1000, name))
      return( 1);

   return( 0);
}


/* An unknown pname is an INVALID_ENUM in both getters, not a silent zero. */
static int   check_invalid_enum( gl_es2_enum target, const char *target_name)
{
   gl_es2_int     iv;
   gl_es2_float   fv;
   gl_es2_enum    error;

   iv = 0;
   aex_gl_es2_GetTexParameteriv( target, (gl_es2_enum) 0x1234, &iv);
   error = aex_gl_es2_GetError();
   if( error != GL_ES2_INVALID_ENUM)
   {
      fprintf( stderr, "%s: GetTexParameteriv( bad pname) gave 0x%x,"
                       " expected 0x%x\n",
               target_name, (unsigned int) error,
               (unsigned int) GL_ES2_INVALID_ENUM);
      return( 1);
   }

   fv = 0.0f;
   aex_gl_es2_GetTexParameterfv( target, (gl_es2_enum) 0x1234, &fv);
   error = aex_gl_es2_GetError();
   if( error != GL_ES2_INVALID_ENUM)
   {
      fprintf( stderr, "%s: GetTexParameterfv( bad pname) gave 0x%x,"
                       " expected 0x%x\n",
               target_name, (unsigned int) error,
               (unsigned int) GL_ES2_INVALID_ENUM);
      return( 1);
   }
   return( 0);
}


static int   check_target( gl_es2_enum target, const char *target_name)
{
   static const struct { gl_es2_enum value; const char *name; } filters[] =
   {
      { GL_ES2_NEAREST,                "NEAREST" },
      { GL_ES2_LINEAR,                 "LINEAR" },
      { GL_ES2_NEAREST_MIPMAP_NEAREST, "NEAREST_MIPMAP_NEAREST" },
      { GL_ES2_NEAREST_MIPMAP_LINEAR,  "NEAREST_MIPMAP_LINEAR" },
      { GL_ES2_LINEAR_MIPMAP_NEAREST,  "LINEAR_MIPMAP_NEAREST" },
      { GL_ES2_LINEAR_MIPMAP_LINEAR,   "LINEAR_MIPMAP_LINEAR" }
   };
   static const struct { gl_es2_enum value; const char *name; } wraps[] =
   {
      { GL_ES2_CLAMP_TO_EDGE,   "CLAMP_TO_EDGE" },
      { GL_ES2_REPEAT,          "REPEAT" },
      { GL_ES2_MIRRORED_REPEAT, "MIRRORED_REPEAT" }
   };
   static const gl_es2_int   levels[] = { 0, 1, 7 };
   gl_es2_int                iv;
   gl_es2_float              fv;
   char                      name[ 128];
   size_t                    i;

   for( i = 0; i < sizeof( filters) / sizeof( filters[ 0]); i++)
   {
      snprintf( name, sizeof( name), "%s %s", target_name, filters[ i].name);
      aex_gl_es2_TexParameteri( target, GL_ES2_TEXTURE_MIN_FILTER,
                                filters[ i].value);
      if( check_value( target, GL_ES2_TEXTURE_MIN_FILTER,
                       filters[ i].value, name))
         return( 1);
   }

   /* Magnification has no mipmap modes. */
   for( i = 0; i < 2; i++)
   {
      snprintf( name, sizeof( name), "%s %s (mag)", target_name,
                filters[ i].name);
      aex_gl_es2_TexParameteri( target, GL_ES2_TEXTURE_MAG_FILTER,
                                filters[ i].value);
      if( check_value( target, GL_ES2_TEXTURE_MAG_FILTER,
                       filters[ i].value, name))
         return( 1);
   }

   for( i = 0; i < sizeof( wraps) / sizeof( wraps[ 0]); i++)
   {
      snprintf( name, sizeof( name), "%s %s (wrap_s)", target_name,
                wraps[ i].name);
      aex_gl_es2_TexParameteri( target, GL_ES2_TEXTURE_WRAP_S, wraps[ i].value);
      if( check_value( target, GL_ES2_TEXTURE_WRAP_S, wraps[ i].value, name))
         return( 1);

      snprintf( name, sizeof( name), "%s %s (wrap_t)", target_name,
                wraps[ i].name);
      aex_gl_es2_TexParameteri( target, GL_ES2_TEXTURE_WRAP_T, wraps[ i].value);
      if( check_value( target, GL_ES2_TEXTURE_WRAP_T, wraps[ i].value, name))
         return( 1);
   }

   /* TEXTURE_MAX_LEVEL through all four setters. */
   for( i = 0; i < sizeof( levels) / sizeof( levels[ 0]); i++)
   {
      snprintf( name, sizeof( name), "%s MAX_LEVEL %d (i)", target_name,
                (int) levels[ i]);
      aex_gl_es2_TexParameteri( target, GL_ES2_TEXTURE_MAX_LEVEL, levels[ i]);
      if( check_value( target, GL_ES2_TEXTURE_MAX_LEVEL, levels[ i], name))
         return( 1);
   }

   aex_gl_es2_TexParameterf( target, GL_ES2_TEXTURE_MAX_LEVEL, 3.0f);
   if( check_value( target, GL_ES2_TEXTURE_MAX_LEVEL, 3, "MAX_LEVEL 3 (f)"))
      return( 1);

   iv = 4;
   aex_gl_es2_TexParameteriv( target, GL_ES2_TEXTURE_MAX_LEVEL, &iv);
   if( check_value( target, GL_ES2_TEXTURE_MAX_LEVEL, 4, "MAX_LEVEL 4 (iv)"))
      return( 1);

   fv = 5.0f;
   aex_gl_es2_TexParameterfv( target, GL_ES2_TEXTURE_MAX_LEVEL, &fv);
   if( check_value( target, GL_ES2_TEXTURE_MAX_LEVEL, 5, "MAX_LEVEL 5 (fv)"))
      return( 1);

   snprintf( name, sizeof( name), "%s unknown pname", target_name);
   return( check_invalid_enum( target, name));
}


int   main( int argc, char *argv[])
{
   gl_es2_uint   texture_2d;
   gl_es2_uint   texture_cube;

   texture_2d = 0;
   aex_gl_es2_GenTextures( 1, &texture_2d);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture_2d);
   if( check_defaults( GL_ES2_TEXTURE_2D, "TEXTURE_2D"))
      return( 1);
   if( check_target( GL_ES2_TEXTURE_2D, "TEXTURE_2D"))
      return( 1);

   texture_cube = 0;
   aex_gl_es2_GenTextures( 1, &texture_cube);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_CUBE_MAP, texture_cube);
   if( check_defaults( GL_ES2_TEXTURE_CUBE_MAP, "TEXTURE_CUBE_MAP"))
      return( 1);
   if( check_target( GL_ES2_TEXTURE_CUBE_MAP, "TEXTURE_CUBE_MAP"))
      return( 1);

   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glGetError reported an error\n");
      return( 1);
   }

   aex_gl_es2_DeleteTextures( 1, &texture_2d);
   aex_gl_es2_DeleteTextures( 1, &texture_cube);

   printf( "headless GLES2 glGetTexParameter round trip OK\n");
   return( 0);
}

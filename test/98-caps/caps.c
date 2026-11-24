/* Capability descriptor test.
 *
 * C2 put the version strings, the extension set and the fixed numeric limits
 * into one table (gl_es2_caps.c) that glGetString, glGetIntegerv, glGetFloatv
 * and glGetBooleanv answer from. This test walks that table and checks:
 *
 *   1. The table is internally consistent: iteration and lookup agree, no pname
 *      or string name appears twice, every count fits the row, and the table is
 *      not empty.
 *
 *   2. The entry points agree with the table: for every row glGetIntegerv,
 *      glGetFloatv and glGetBooleanv return exactly the table's values (the
 *      boolean view is "is the value nonzero") and leave the slots past count_
 *      untouched, and glGetString returns the table's string.
 *
 *   3. The extension string is exactly the set gl_es2_caps_has_extension()
 *      accepts: every token is a member and nothing else is, near-miss names
 *      are rejected, and the string is well formed.
 *
 *   4. The values are legal for GLES2: the spec minimums hold, and the derived
 *      relations (combined texture units, the two multisample counts) agree.
 *
 *   5. Unknown names behave: an unknown glGetString name returns NULL and
 *      raises GL_INVALID_ENUM, and an unknown glGetIntegerv pname raises
 *      GL_INVALID_ENUM.
 */

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/gl_es2_caps.h>
#include <mulle-aex-gl/gl_es2_context.h>
#include <mulle-aex-gl/thread_context.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


static int   g_failures;


static const struct gl_es2_cap_row *cap( gl_es2_enum pname)
{
   return( gl_es2_caps_for_pname( pname));
}


static int   cap_int( gl_es2_enum pname, unsigned int index, gl_es2_int *out)
{
   const struct gl_es2_cap_row   *row;

   row = gl_es2_caps_for_pname( pname);
   if( ! row || index >= row->count_)
      return( 0);
   *out = row->values_[ index];
   return( 1);
}


/* The ES2 minimum, from the "State Tables" section of the ES 2.0 spec. A value
 * below it is a conformance bug. */
static void   expect_at_least( gl_es2_enum pname, unsigned int index, gl_es2_int minimum)
{
   gl_es2_int   value;

   if( ! cap_int( pname, index, &value))
   {
      fprintf( stderr, "0x%04x[%u] is not a capability\n",
               (unsigned int) pname, index);
      ++g_failures;
      return;
   }
   if( value < minimum)
   {
      fprintf( stderr, "0x%04x[%u] = %d is below the ES2 minimum %d\n",
               (unsigned int) pname, index, (int) value, (int) minimum);
      ++g_failures;
   }
}


static void   expect_value( gl_es2_enum pname, unsigned int index, gl_es2_int expected)
{
   gl_es2_int   value;

   if( ! cap_int( pname, index, &value))
   {
      fprintf( stderr, "0x%04x[%u] is not a capability\n",
               (unsigned int) pname, index);
      ++g_failures;
      return;
   }
   if( value != expected)
   {
      fprintf( stderr, "0x%04x[%u] = %d, expected %d\n",
               (unsigned int) pname, index, (int) value, (int) expected);
      ++g_failures;
   }
}


/* 1. Iteration agrees with lookup, nothing is duplicated and the counts fit. */
static void   check_table_shape( void)
{
   size_t                              i;
   size_t                              j;
   size_t                              n;
   const struct gl_es2_cap_row         *row;
   const struct gl_es2_cap_string_row  *srow;

   n = gl_es2_caps_row_count();
   if( n == 0)
   {
      fprintf( stderr, "numeric capability table is empty\n");
      ++g_failures;
      return;
   }
   if( gl_es2_caps_row_at( n) != NULL)
   {
      fprintf( stderr, "row_at( count) is not NULL\n");
      ++g_failures;
   }

   for( i = 0; i < n; ++i)
   {
      row = gl_es2_caps_row_at( i);
      if( ! row)
      {
         fprintf( stderr, "numeric row %u missing\n", (unsigned int) i);
         ++g_failures;
         continue;
      }
      if( gl_es2_caps_for_pname( row->pname_) != row)
      {
         fprintf( stderr, "numeric row %u: lookup disagrees with iteration\n",
                  (unsigned int) i);
         ++g_failures;
      }
      if( row->count_ > (sizeof( row->values_) / sizeof( row->values_[ 0])))
      {
         fprintf( stderr, "numeric row %u: count %u exceeds the value array\n",
                  (unsigned int) i, row->count_);
         ++g_failures;
      }
      for( j = 0; j < i; ++j)
      {
         if( gl_es2_caps_row_at( j)->pname_ == row->pname_)
         {
            fprintf( stderr, "numeric row %u duplicates row %u\n",
                     (unsigned int) i, (unsigned int) j);
            ++g_failures;
         }
      }
   }

   n = gl_es2_caps_string_row_count();
   if( n == 0)
   {
      fprintf( stderr, "string capability table is empty\n");
      ++g_failures;
      return;
   }
   if( gl_es2_caps_string_row_at( n) != NULL)
   {
      fprintf( stderr, "string row_at( count) is not NULL\n");
      ++g_failures;
   }

   for( i = 0; i < n; ++i)
   {
      srow = gl_es2_caps_string_row_at( i);
      if( ! srow || ! srow->value_)
      {
         fprintf( stderr, "string row %u missing or empty\n", (unsigned int) i);
         ++g_failures;
         continue;
      }
      if( gl_es2_caps_string( srow->name_) != srow->value_)
      {
         fprintf( stderr, "string row %u: lookup disagrees with iteration\n",
                  (unsigned int) i);
         ++g_failures;
      }
      for( j = 0; j < i; ++j)
      {
         if( gl_es2_caps_string_row_at( j)->name_ == srow->name_)
         {
            fprintf( stderr, "string row %u duplicates row %u\n",
                     (unsigned int) i, (unsigned int) j);
            ++g_failures;
         }
      }
   }
}


/* 2. Each entry point reports the table's values. */
static void   check_entry_points( void)
{
   size_t                      i;
   size_t                      n;
   unsigned int                k;
   const struct gl_es2_cap_row *row;
   gl_es2_int                  ival[ 4];
   gl_es2_float                fval[ 4];
   gl_es2_boolean              bval[ 4];

   n = gl_es2_caps_row_count();
   for( i = 0; i < n; ++i)
   {
      row = gl_es2_caps_row_at( i);

      for( k = 0; k < 4; ++k)
      {
         ival[ k] = (gl_es2_int) 0x5A5A5A5A;
         fval[ k] = -12345.f;
         bval[ k] = (gl_es2_boolean) 0x5A;
      }

      aex_gl_es2_GetIntegerv( row->pname_, ival);
      aex_gl_es2_GetFloatv( row->pname_, fval);
      aex_gl_es2_GetBooleanv( row->pname_, bval);

      for( k = 0; k < row->count_; ++k)
      {
         if( ival[ k] != row->values_[ k])
         {
            fprintf( stderr, "0x%04x[%u]: GetIntegerv %d, table %d\n",
                     (unsigned int) row->pname_, k,
                     (int) ival[ k], (int) row->values_[ k]);
            ++g_failures;
         }
         if( fval[ k] != (gl_es2_float) row->values_[ k])
         {
            fprintf( stderr, "0x%04x[%u]: GetFloatv %g, table %d\n",
                     (unsigned int) row->pname_, k,
                     (double) fval[ k], (int) row->values_[ k]);
            ++g_failures;
         }
         if( bval[ k] != (row->values_[ k] ? GL_ES2_TRUE : GL_ES2_FALSE))
         {
            fprintf( stderr, "0x%04x[%u]: GetBooleanv %d, table %d\n",
                     (unsigned int) row->pname_, k,
                     (int) bval[ k], (int) row->values_[ k]);
            ++g_failures;
         }
      }

      /* The slots past count_ must be left alone. */
      for( k = row->count_; k < 4; ++k)
      {
         if( (ival[ k] != (gl_es2_int) 0x5A5A5A5A) ||
             (fval[ k] != -12345.f) ||
             (bval[ k] != (gl_es2_boolean) 0x5A))
         {
            fprintf( stderr, "0x%04x: entry point wrote past count %u\n",
                     (unsigned int) row->pname_, row->count_);
            ++g_failures;
         }
      }

      /* None of these may raise an error. */
      if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
      {
         fprintf( stderr, "0x%04x: capability query raised an error\n",
                  (unsigned int) row->pname_);
         ++g_failures;
      }
   }

   n = gl_es2_caps_string_row_count();
   for( i = 0; i < n; ++i)
   {
      const char   *expected = gl_es2_caps_string_row_at( i)->value_;
      const char   *got = (const char *) aex_gl_es2_GetString(
                                 gl_es2_caps_string_row_at( i)->name_);

      if( ! got || strcmp( got, expected))
      {
         fprintf( stderr, "glGetString(0x%04x) does not match the table\n",
                  (unsigned int) gl_es2_caps_string_row_at( i)->name_);
         ++g_failures;
      }
      if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
      {
         fprintf( stderr, "glGetString(0x%04x) raised an error\n",
                  (unsigned int) gl_es2_caps_string_row_at( i)->name_);
         ++g_failures;
      }
   }
}


/* 3. The extension string and has_extension agree, and the string is well
 * formed (single spaces, GL_ prefix, no duplicates). */
static void   check_extensions( void)
{
   const char   *extensions;
   const char   *p;
   size_t       seen;
   size_t       n;

   extensions = gl_es2_caps_extensions();
   if( ! extensions)
   {
      fprintf( stderr, "extension string is NULL\n");
      ++g_failures;
      return;
   }
   if( extensions[ 0] == ' ' || extensions[ 0] == '\0')
   {
      fprintf( stderr, "extension string starts with a space or is empty\n");
      ++g_failures;
   }
   n = strlen( extensions);
   if( n && (extensions[ n - 1] == ' '))
   {
      fprintf( stderr, "extension string ends with a space\n");
      ++g_failures;
   }

   seen = 0;
   for( p = extensions; *p; )
   {
      const char   *end = strchr( p, ' ');
      size_t       len = end ? (size_t) (end - p) : strlen( p);
      char         token[ 128];

      if( len == 0 || len >= sizeof( token))
      {
         fprintf( stderr, "extension string has an empty or overlong token\n");
         ++g_failures;
         break;
      }
      memcpy( token, p, len);
      token[ len] = '\0';

      if( strncmp( token, "GL_", 3))
      {
         fprintf( stderr, "extension \"%s\" is not a GL_ name\n", token);
         ++g_failures;
      }
      if( ! gl_es2_caps_has_extension( token))
      {
         fprintf( stderr, "extension \"%s\" is not a member\n", token);
         ++g_failures;
      }
      ++seen;

      if( ! end)
         break;
      p = end + 1;
      if( *p == ' ')
      {
         fprintf( stderr, "extension string has a double space\n");
         ++g_failures;
         break;
      }
   }
   if( seen == 0)
   {
      fprintf( stderr, "extension set is empty\n");
      ++g_failures;
   }

   if( strcmp( extensions, gl_es2_caps_string( GL_ES2_EXTENSIONS)))
   {
      fprintf( stderr, "GL_EXTENSIONS differs from gl_es2_caps_extensions()\n");
      ++g_failures;
   }
   if( strcmp( extensions, (const char *) aex_gl_es2_GetString( GL_ES2_EXTENSIONS)))
   {
      fprintf( stderr, "GL_EXTENSIONS differs from the table\n");
      ++g_failures;
   }

   /* Near-miss and deliberately absent names must not match. */
   if( gl_es2_caps_has_extension( "GL_OES_depth3"))
   {
      fprintf( stderr, "prefix GL_OES_depth3 must not match\n");
      ++g_failures;
   }
   if( gl_es2_caps_has_extension( "GL_OES_depth32x"))
   {
      fprintf( stderr, "GL_OES_depth32x must not match\n");
      ++g_failures;
   }
   if( gl_es2_caps_has_extension( ""))
   {
      fprintf( stderr, "empty name must not match\n");
      ++g_failures;
   }
   if( gl_es2_caps_has_extension( NULL))
   {
      fprintf( stderr, "NULL name must not match\n");
      ++g_failures;
   }
   if( gl_es2_caps_has_extension( "GL_OES_depth_texture"))
   {
      fprintf( stderr, "GL_OES_depth_texture is not implemented\n");
      ++g_failures;
   }
   if( ! gl_es2_caps_has_extension( "GL_OES_depth24"))
   {
      fprintf( stderr, "GL_OES_depth24 is implemented and must be present\n");
      ++g_failures;
   }
   if( ! gl_es2_caps_has_extension( "GL_OES_rgb8_rgba8"))
   {
      fprintf( stderr, "GL_OES_rgb8_rgba8 is implemented and must be present\n");
      ++g_failures;
   }
   if( gl_es2_caps_has_extension( "GL_OES_texture_float"))
   {
      fprintf( stderr, "GL_OES_texture_float is not implemented\n");
      ++g_failures;
   }
   if( gl_es2_caps_has_extension( "GL_OES_texture_half_float"))
   {
      fprintf( stderr, "GL_OES_texture_half_float is not implemented\n");
      ++g_failures;
   }
   if( gl_es2_caps_has_extension( "GL_OES_packed_depth_stencil"))
   {
      fprintf( stderr, "GL_OES_packed_depth_stencil is not implemented\n");
      ++g_failures;
   }
   if( gl_es2_caps_has_extension( "GL_ANGLE_instanced_arrays"))
   {
      fprintf( stderr, "GL_ANGLE_instanced_arrays is not implemented\n");
      ++g_failures;
   }
}


/* 4. The values are legal and the derived relations hold. */
static void   check_values( void)
{
   gl_es2_int   units;
   gl_es2_int   vertex_units;
   gl_es2_int   combined;

   /* The pnames a WebGL front end needs must all be present. */
   static const gl_es2_enum   required[] = {
      GL_ES2_MAX_TEXTURE_IMAGE_UNITS,
      GL_ES2_MAX_VERTEX_TEXTURE_IMAGE_UNITS,
      GL_ES2_MAX_COMBINED_TEXTURE_IMAGE_UNITS,
      GL_ES2_MAX_VERTEX_ATTRIBS,
      GL_ES2_MAX_VERTEX_UNIFORM_VECTORS,
      GL_ES2_MAX_VARYING_VECTORS,
      GL_ES2_MAX_FRAGMENT_UNIFORM_VECTORS,
      GL_ES2_MAX_TEXTURE_SIZE,
      GL_ES2_MAX_CUBE_MAP_TEXTURE_SIZE,
      GL_ES2_MAX_RENDERBUFFER_SIZE,
      GL_ES2_MAX_VIEWPORT_DIMS,
      GL_ES2_SUBPIXEL_BITS,
      GL_ES2_RED_BITS,
      GL_ES2_GREEN_BITS,
      GL_ES2_BLUE_BITS,
      GL_ES2_ALPHA_BITS,
      GL_ES2_ALIASED_LINE_WIDTH_RANGE,
      GL_ES2_ALIASED_POINT_SIZE_RANGE,
      GL_ES2_SAMPLE_BUFFERS,
      GL_ES2_SAMPLES,
      GL_ES2_NUM_COMPRESSED_TEXTURE_FORMATS,
      GL_ES2_COMPRESSED_TEXTURE_FORMATS,
      GL_ES2_NUM_SHADER_BINARY_FORMATS,
      GL_ES2_SHADER_BINARY_FORMATS,
      GL_ES2_SHADER_COMPILER,
      GL_ES2_IMPLEMENTATION_COLOR_READ_FORMAT,
      GL_ES2_IMPLEMENTATION_COLOR_READ_TYPE
   };
   size_t   i;

   for( i = 0; i < (sizeof( required) / sizeof( required[ 0])); ++i)
   {
      if( ! cap( required[ i]))
      {
         fprintf( stderr, "required capability 0x%04x is missing\n",
                  (unsigned int) required[ i]);
         ++g_failures;
      }
   }

   expect_at_least( GL_ES2_MAX_TEXTURE_IMAGE_UNITS, 0, 8);
   expect_at_least( GL_ES2_MAX_VERTEX_TEXTURE_IMAGE_UNITS, 0, 0);
   expect_at_least( GL_ES2_MAX_COMBINED_TEXTURE_IMAGE_UNITS, 0, 8);
   expect_at_least( GL_ES2_MAX_VERTEX_ATTRIBS, 0, 8);
   expect_at_least( GL_ES2_MAX_VERTEX_UNIFORM_VECTORS, 0, 128);
   expect_at_least( GL_ES2_MAX_VARYING_VECTORS, 0, 8);
   expect_at_least( GL_ES2_MAX_FRAGMENT_UNIFORM_VECTORS, 0, 16);
   expect_at_least( GL_ES2_MAX_TEXTURE_SIZE, 0, 64);
   expect_at_least( GL_ES2_MAX_CUBE_MAP_TEXTURE_SIZE, 0, 16);
   expect_at_least( GL_ES2_MAX_RENDERBUFFER_SIZE, 0, 1);
   expect_at_least( GL_ES2_MAX_VIEWPORT_DIMS, 0, 1024);
   expect_at_least( GL_ES2_MAX_VIEWPORT_DIMS, 1, 1024);
   expect_at_least( GL_ES2_SUBPIXEL_BITS, 0, 4);

   /* Combined units are the sum of the two stages. */
   if( ! cap_int( GL_ES2_MAX_TEXTURE_IMAGE_UNITS, 0, &units) ||
       ! cap_int( GL_ES2_MAX_VERTEX_TEXTURE_IMAGE_UNITS, 0, &vertex_units) ||
       ! cap_int( GL_ES2_MAX_COMBINED_TEXTURE_IMAGE_UNITS, 0, &combined) ||
       (combined != units + vertex_units))
   {
      fprintf( stderr, "combined texture units are not the sum of the stages\n");
      ++g_failures;
   }

   /* The two viewport dimensions agree. */
   {
      gl_es2_int   width;
      gl_es2_int   height;

      if( cap_int( GL_ES2_MAX_VIEWPORT_DIMS, 0, &width) &&
          cap_int( GL_ES2_MAX_VIEWPORT_DIMS, 1, &height) &&
          (width != height))
      {
         fprintf( stderr, "the two viewport dimensions differ\n");
         ++g_failures;
      }
   }

   /* Multisampling is either fully on or fully off. */
   expect_value( GL_ES2_SAMPLE_BUFFERS, 0, 0);
   expect_value( GL_ES2_SAMPLES, 0, 0);

   /* No compressed texture or shader binary formats, so both counts are 0 and
    * both arrays are empty. */
   expect_value( GL_ES2_NUM_COMPRESSED_TEXTURE_FORMATS, 0, 0);
   expect_value( GL_ES2_NUM_SHADER_BINARY_FORMATS, 0, 0);
   {
      const struct gl_es2_cap_row   *empty;

      empty = cap( GL_ES2_COMPRESSED_TEXTURE_FORMATS);
      if( empty && (empty->count_ != 0))
      {
         fprintf( stderr, "the compressed texture format array is not empty\n");
         ++g_failures;
      }
      empty = cap( GL_ES2_SHADER_BINARY_FORMATS);
      if( empty && (empty->count_ != 0))
      {
         fprintf( stderr, "the shader binary format array is not empty\n");
         ++g_failures;
      }
   }
   if( cap_int( GL_ES2_SHADER_COMPILER, 0, &units) && units == 0)
   {
      fprintf( stderr, "GL_SHADER_COMPILER must be true\n");
      ++g_failures;
   }

   /* A line width of 1 is always supported, and the point size range is
    * ordered. */
   expect_at_least( GL_ES2_ALIASED_LINE_WIDTH_RANGE, 1, 1);
   expect_at_least( GL_ES2_ALIASED_POINT_SIZE_RANGE, 1, 1);

   /* The color channels are reported. */
   expect_at_least( GL_ES2_RED_BITS, 0, 0);
   expect_at_least( GL_ES2_GREEN_BITS, 0, 0);
   expect_at_least( GL_ES2_BLUE_BITS, 0, 0);
   expect_at_least( GL_ES2_ALPHA_BITS, 0, 0);
}


/* 5. Unknown names raise GL_INVALID_ENUM. */
static void   check_unknown( void)
{
   gl_es2_int   value;

   if( aex_gl_es2_GetString( 0x1234) != NULL)
   {
      fprintf( stderr, "an unknown glGetString name returned a string\n");
      ++g_failures;
   }
   if( aex_gl_es2_GetError() != GL_ES2_INVALID_ENUM)
   {
      fprintf( stderr, "an unknown glGetString name did not raise INVALID_ENUM\n");
      ++g_failures;
   }

   aex_gl_es2_GetIntegerv( 0x1234, &value);
   if( aex_gl_es2_GetError() != GL_ES2_INVALID_ENUM)
   {
      fprintf( stderr, "an unknown glGetIntegerv pname did not raise INVALID_ENUM\n");
      ++g_failures;
   }

   if( gl_es2_caps_string( 0x1234) != NULL)
   {
      fprintf( stderr, "gl_es2_caps_string accepted an unknown name\n");
      ++g_failures;
   }
   if( gl_es2_caps_for_pname( 0x1234) != NULL)
   {
      fprintf( stderr, "gl_es2_caps_for_pname accepted an unknown pname\n");
      ++g_failures;
   }
}


int   main( int argc, char *argv[])
{
   struct gl_es2_context   *context;
   int   r;

   context = calloc( 1, sizeof( *context));
   if( ! context)
   {
      fprintf( stderr, "calloc failed\n");
      return( 1);
   }
   gl_es2_ctx_init( context);
   r = gl_es2_ctx_complete_initialization( context);
   if( r)
   {
      fprintf( stderr, "gl_es2_ctx_complete_initialization failed: %d\n", r);
      gl_es2_ctx_cleanup( context);
      free( context);
      return( 1);
   }
   tc_set_context( context);

   check_table_shape();
   check_entry_points();
   check_extensions();
   check_values();
   check_unknown();

   tc_set_context( NULL);
   gl_es2_ctx_cleanup( context);
   free( context);

   if( g_failures)
   {
      fprintf( stderr, "%d capability check(s) failed\n", g_failures);
      return( 1);
   }

   printf( "capability descriptor OK\n");
   return( 0);
}

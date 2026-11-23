/* Format table test.
 *
 * C4 folded the per-entry-point format switches into one table in
 * gl_es2_format.c. This test walks every row of that table and checks three
 * things:
 *
 *   1. The table is internally consistent: lookups agree with iteration, each
 *      row's components/blit/bytes values agree with the helper functions, no
 *      internalformat appears twice, and the error helpers agree with the
 *      upload/readback flags.
 *
 *   2. The entry points agree with the table: every texture row's
 *      internalformat is accepted by glTexImage2D and glCopyTexImage2D, every
 *      renderbuffer row's internalformat is accepted by glRenderbufferStorage,
 *      and every transfer row's (format, type) pair produces exactly the error
 *      the flags predict in glTexImage2D and glReadPixels.
 *
 *   3. The storage unification that motivated the table actually holds: an RGB
 *      texture uploaded through glTexImage2D and one filled through
 *      glCopyTexImage2D read back the same pixels. Before the table the upload
 *      path stored RGB as RGBA and the copy path stored it as RGB, so the two
 *      disagreed and the copy path read back shifted channels.
 */

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/gl_es2_format.h>

#include <stdio.h>
#include <string.h>


#define W 4
#define H 4


static int   g_failures;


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


static void   expect_error( const char *what, gl_es2_enum expected)
{
   gl_es2_enum   e;
   int           seen;

   seen = 0;
   while( (e = aex_gl_es2_GetError()) != GL_ES2_NO_ERROR)
   {
      seen = 1;
      if( e != expected)
      {
         fprintf( stderr, "%s: expected error 0x%04x, got 0x%04x\n",
                  what, (unsigned int) expected, (unsigned int) e);
         ++g_failures;
      }
   }
   if( ! seen)
   {
      fprintf( stderr, "%s: expected error 0x%04x, got none\n",
               what, (unsigned int) expected);
      ++g_failures;
   }
}


/* The internalformat a texture row stores, mapped to the format the caller
 * would use to upload it. Kept here rather than in the library because it is
 * the caller's choice, not a property of the storage. */
static gl_es2_enum   upload_format_for( gl_es2_enum internalformat)
{
   switch( internalformat)
   {
      case GL_ES2_ALPHA:           return( GL_ES2_ALPHA);
      case GL_ES2_LUMINANCE:       return( GL_ES2_LUMINANCE);
      case GL_ES2_LUMINANCE_ALPHA: return( GL_ES2_LUMINANCE_ALPHA);
      case GL_ES2_RGB:
      case GL_ES2_RGB8:            return( GL_ES2_RGB);
      case GL_ES2_RGBA:
      case GL_ES2_RGBA8:           return( GL_ES2_RGBA);
   }
   return( 0);
}


static void   check_texture_table( void)
{
   size_t                          i;
   size_t                          j;
   size_t                          n;
   const struct gl_es2_format_row  *row;

   n = gl_es2_format_texture_row_count();
   if( n == 0)
   {
      fprintf( stderr, "texture table is empty\n");
      ++g_failures;
      return;
   }
   if( gl_es2_format_texture_row_at( n) != NULL)
   {
      fprintf( stderr, "texture row_at( count) is not NULL\n");
      ++g_failures;
   }

   for( i = 0; i < n; ++i)
   {
      row = gl_es2_format_texture_row_at( i);
      if( ! row)
      {
         fprintf( stderr, "texture row %u missing\n", (unsigned int) i);
         ++g_failures;
         continue;
      }
      if( gl_es2_format_for_internalformat( row->internalformat_) != row)
      {
         fprintf( stderr, "texture row %u: lookup disagrees with iteration\n",
                  (unsigned int) i);
         ++g_failures;
      }
      if( gl_es2_format_blit_for_components( row->components_) != row->blit_format_)
      {
         fprintf( stderr, "texture row %u: blit format disagrees with components\n",
                  (unsigned int) i);
         ++g_failures;
      }
      if( gl_es2_format_bytes_for_components( row->components_) != row->bytes_per_pixel_)
      {
         fprintf( stderr, "texture row %u: bytes per pixel disagrees with components\n",
                  (unsigned int) i);
         ++g_failures;
      }
      for( j = 0; j < i; ++j)
      {
         if( gl_es2_format_texture_row_at( j)->internalformat_ == row->internalformat_)
         {
            fprintf( stderr, "texture row %u duplicates row %u\n",
                     (unsigned int) i, (unsigned int) j);
            ++g_failures;
         }
      }
   }
}


static void   check_transfer_table( void)
{
   size_t                            i;
   size_t                            j;
   size_t                            n;
   const struct gl_es2_transfer_row  *row;

   n = gl_es2_format_transfer_row_count();
   if( n == 0)
   {
      fprintf( stderr, "transfer table is empty\n");
      ++g_failures;
      return;
   }
   if( gl_es2_format_transfer_row_at( n) != NULL)
   {
      fprintf( stderr, "transfer row_at( count) is not NULL\n");
      ++g_failures;
   }

   for( i = 0; i < n; ++i)
   {
      row = gl_es2_format_transfer_row_at( i);
      if( ! row)
      {
         fprintf( stderr, "transfer row %u missing\n", (unsigned int) i);
         ++g_failures;
         continue;
      }
      if( gl_es2_format_for_transfer( row->format_, row->type_) != row)
      {
         fprintf( stderr, "transfer row %u: lookup disagrees with iteration\n",
                  (unsigned int) i);
         ++g_failures;
      }
      if( row->bytes_per_pixel_ == 0)
      {
         fprintf( stderr, "transfer row %u: zero bytes per pixel\n",
                  (unsigned int) i);
         ++g_failures;
      }
      if( gl_es2_format_transfer_error( row->format_, row->type_) !=
          (row->upload_ ? GL_ES2_NO_ERROR : GL_ES2_INVALID_OPERATION))
      {
         fprintf( stderr, "transfer row %u: upload error disagrees with flags\n",
                  (unsigned int) i);
         ++g_failures;
      }
      if( gl_es2_format_readback_error( row->format_, row->type_) !=
          (row->readback_ ? GL_ES2_NO_ERROR : GL_ES2_INVALID_OPERATION))
      {
         fprintf( stderr, "transfer row %u: readback error disagrees with flags\n",
                  (unsigned int) i);
         ++g_failures;
      }
      for( j = 0; j < i; ++j)
      {
         if( (gl_es2_format_transfer_row_at( j)->format_ == row->format_) &&
             (gl_es2_format_transfer_row_at( j)->type_ == row->type_))
         {
            fprintf( stderr, "transfer row %u duplicates row %u\n",
                     (unsigned int) i, (unsigned int) j);
            ++g_failures;
         }
      }
   }

   /* A known format with a type that has no row is an operation error; a value
    * the API does not know at all is an enum error. */
   if( gl_es2_format_for_transfer( GL_ES2_LUMINANCE,
                                   GL_ES2_UNSIGNED_SHORT_5_6_5) != NULL)
   {
      fprintf( stderr, "LUMINANCE/565 should not have a row\n");
      ++g_failures;
   }
   if( gl_es2_format_transfer_error( GL_ES2_LUMINANCE,
                                     GL_ES2_UNSIGNED_SHORT_5_6_5) !=
       GL_ES2_INVALID_OPERATION)
   {
      fprintf( stderr, "LUMINANCE/565 should be an operation error\n");
      ++g_failures;
   }
   if( gl_es2_format_transfer_error( 0x1234, GL_ES2_UNSIGNED_BYTE) !=
       GL_ES2_INVALID_ENUM)
   {
      fprintf( stderr, "unknown format should be an enum error\n");
      ++g_failures;
   }
   if( gl_es2_format_transfer_error( GL_ES2_RGBA, 0x1234) !=
       GL_ES2_INVALID_ENUM)
   {
      fprintf( stderr, "unknown type should be an enum error\n");
      ++g_failures;
   }
   if( gl_es2_format_readback_error( GL_ES2_LUMINANCE,
                                     GL_ES2_UNSIGNED_BYTE) !=
       GL_ES2_INVALID_OPERATION)
   {
      fprintf( stderr, "LUMINANCE readback should be an operation error\n");
      ++g_failures;
   }
   if( gl_es2_format_for_internalformat( 0x1234) != NULL)
   {
      fprintf( stderr, "unknown internalformat should not have a row\n");
      ++g_failures;
   }
   if( gl_es2_format_for_renderbuffer( 0x1234) != NULL)
   {
      fprintf( stderr, "unknown renderbuffer format should not have a row\n");
      ++g_failures;
   }
}


static void   check_renderbuffer_table( void)
{
   size_t                                      i;
   size_t                                      j;
   size_t                                      n;
   const struct gl_es2_renderbuffer_format_row *row;

   n = gl_es2_format_renderbuffer_row_count();
   if( n == 0)
   {
      fprintf( stderr, "renderbuffer table is empty\n");
      ++g_failures;
      return;
   }
   if( gl_es2_format_renderbuffer_row_at( n) != NULL)
   {
      fprintf( stderr, "renderbuffer row_at( count) is not NULL\n");
      ++g_failures;
   }

   for( i = 0; i < n; ++i)
   {
      row = gl_es2_format_renderbuffer_row_at( i);
      if( ! row)
      {
         fprintf( stderr, "renderbuffer row %u missing\n", (unsigned int) i);
         ++g_failures;
         continue;
      }
      if( gl_es2_format_for_renderbuffer( row->internalformat_) != row)
      {
         fprintf( stderr, "renderbuffer row %u: lookup disagrees with iteration\n",
                  (unsigned int) i);
         ++g_failures;
      }
      for( j = 0; j < i; ++j)
      {
         if( gl_es2_format_renderbuffer_row_at( j)->internalformat_ ==
             row->internalformat_)
         {
            fprintf( stderr, "renderbuffer row %u duplicates row %u\n",
                     (unsigned int) i, (unsigned int) j);
            ++g_failures;
         }
      }
   }
}


/* Every texture row's internalformat must be accepted by both texture entry
 * points, and every renderbuffer row's internalformat by glRenderbufferStorage. */
static void   check_entry_point_acceptance( void)
{
   size_t                                      i;
   size_t                                      n;
   gl_es2_uint                                 texture;
   gl_es2_uint                                 renderbuffer;
   gl_es2_enum                                 format;
   const struct gl_es2_format_row              *row;
   const struct gl_es2_renderbuffer_format_row *rb_row;
   unsigned char                               src[ W * H * 4];

   memset( src, 0x40, sizeof( src));

   n = gl_es2_format_texture_row_count();
   for( i = 0; i < n; ++i)
   {
      row = gl_es2_format_texture_row_at( i);
      format = upload_format_for( row->internalformat_);
      if( ! format)
      {
         fprintf( stderr, "texture row %u has no upload format\n",
                  (unsigned int) i);
         ++g_failures;
         continue;
      }

      aex_gl_es2_GenTextures( 1, &texture);
      aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
      aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, row->internalformat_,
                             W, H, 0, format, GL_ES2_UNSIGNED_BYTE, src);
      expect_clean( "TexImage2D for texture row");
      aex_gl_es2_CopyTexImage2D( GL_ES2_TEXTURE_2D, 0, row->internalformat_,
                                 0, 0, W, H, 0);
      expect_clean( "CopyTexImage2D for texture row");
      aex_gl_es2_DeleteTextures( 1, &texture);
   }

   n = gl_es2_format_renderbuffer_row_count();
   for( i = 0; i < n; ++i)
   {
      rb_row = gl_es2_format_renderbuffer_row_at( i);
      aex_gl_es2_GenRenderbuffers( 1, &renderbuffer);
      aex_gl_es2_BindRenderbuffer( GL_ES2_RENDERBUFFER, renderbuffer);
      aex_gl_es2_RenderbufferStorage( GL_ES2_RENDERBUFFER,
                                      rb_row->internalformat_, W, H);
      expect_clean( "RenderbufferStorage for renderbuffer row");
      aex_gl_es2_DeleteRenderbuffers( 1, &renderbuffer);
   }
}


/* Every transfer row's (format, type) pair must produce the error its flags
 * predict, in both glTexImage2D and glReadPixels. */
static void   check_transfer_entry_points( void)
{
   size_t                            i;
   size_t                            n;
   gl_es2_uint                       texture;
   const struct gl_es2_transfer_row  *row;
   unsigned char                     src[ W * H * 4];
   unsigned char                     dst[ W * H * 4];

   memset( src, 0x20, sizeof( src));
   memset( dst, 0x00, sizeof( dst));

   n = gl_es2_format_transfer_row_count();
   for( i = 0; i < n; ++i)
   {
      row = gl_es2_format_transfer_row_at( i);

      aex_gl_es2_GenTextures( 1, &texture);
      aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
      aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, row->format_,
                             W, H, 0, row->format_, row->type_, src);
      if( row->upload_)
         expect_clean( "TexImage2D legal transfer row");
      else
         expect_error( "TexImage2D illegal transfer row", GL_ES2_INVALID_OPERATION);
      aex_gl_es2_DeleteTextures( 1, &texture);

      aex_gl_es2_ReadPixels( 0, 0, 2, 2, row->format_, row->type_, dst);
      if( row->readback_)
         expect_clean( "ReadPixels legal transfer row");
      else
         expect_error( "ReadPixels illegal transfer row", GL_ES2_INVALID_OPERATION);
   }
}


/* The RGB storage unification. Both paths must land on the same layout so that
 * a texture uploaded once and copied once reads back identically. */
static void   check_rgb_storage( gl_es2_uint color_buffer)
{
   static const unsigned char   texel[ 2 * 2 * 3] =
      { 255, 0, 0,   0, 255, 0,
        0, 0, 255,   255, 255, 255 };
   static const unsigned char   expected[ 2 * 2 * 4] =
      { 255, 0, 0, 255,   0, 255, 0, 255,
        0, 0, 255, 255,   255, 255, 255, 255 };
   gl_es2_uint        upload_tex;
   gl_es2_uint        copy_tex;
   unsigned char      readback[ 2 * 2 * 4];
   int                i;

   /* Upload path: a 2x2 RGB image into an RGB texture. */
   aex_gl_es2_GenTextures( 1, &upload_tex);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, upload_tex);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MIN_FILTER, GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAG_FILTER, GL_ES2_NEAREST);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGB, 2, 2, 0,
                          GL_ES2_RGB, GL_ES2_UNSIGNED_BYTE, texel);
   expect_clean( "TexImage2D RGB upload");

   aex_gl_es2_FramebufferTexture2D( GL_ES2_FRAMEBUFFER, GL_ES2_COLOR_ATTACHMENT0,
                                    GL_ES2_TEXTURE_2D, upload_tex, 0);
   if( aex_gl_es2_CheckFramebufferStatus( GL_ES2_FRAMEBUFFER) != GL_ES2_FRAMEBUFFER_COMPLETE)
   {
      fprintf( stderr, "RGB upload texture is not framebuffer complete\n");
      ++g_failures;
   }
   aex_gl_es2_ReadPixels( 0, 0, 2, 2, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, readback);
   expect_clean( "ReadPixels RGB upload");
   for( i = 0; i < (int) sizeof( readback); ++i)
   {
      if( readback[ i] != expected[ i])
      {
         fprintf( stderr, "RGB upload readback[%d]: expected %u, got %u\n",
                  i, (unsigned int) expected[ i], (unsigned int) readback[ i]);
         ++g_failures;
         break;
      }
   }

   /* Copy path: clear the framebuffer to a known colour and copy it into an RGB
    * texture. The copy path used to store 3 bytes per pixel while the upload
    * path stored 4; reading both back through the same attachment exposes it. */
   aex_gl_es2_FramebufferRenderbuffer( GL_ES2_FRAMEBUFFER, GL_ES2_COLOR_ATTACHMENT0,
                                       GL_ES2_RENDERBUFFER, color_buffer);
   aex_gl_es2_ClearColor( 0.25f, 0.5f, 0.75f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   expect_clean( "Clear for RGB copy");

   aex_gl_es2_GenTextures( 1, &copy_tex);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, copy_tex);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MIN_FILTER, GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAG_FILTER, GL_ES2_NEAREST);
   aex_gl_es2_CopyTexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGB, 0, 0, 2, 2, 0);
   expect_clean( "CopyTexImage2D RGB");

   aex_gl_es2_FramebufferTexture2D( GL_ES2_FRAMEBUFFER, GL_ES2_COLOR_ATTACHMENT0,
                                    GL_ES2_TEXTURE_2D, copy_tex, 0);
   if( aex_gl_es2_CheckFramebufferStatus( GL_ES2_FRAMEBUFFER) != GL_ES2_FRAMEBUFFER_COMPLETE)
   {
      fprintf( stderr, "RGB copy texture is not framebuffer complete\n");
      ++g_failures;
   }
   aex_gl_es2_ReadPixels( 0, 0, 2, 2, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, readback);
   expect_clean( "ReadPixels RGB copy");
   for( i = 0; i < 4; ++i)
   {
      if( readback[ i * 4 + 0] < 63 || readback[ i * 4 + 0] > 65 ||
          readback[ i * 4 + 1] < 127 || readback[ i * 4 + 1] > 129 ||
          readback[ i * 4 + 2] < 190 || readback[ i * 4 + 2] > 192 ||
          readback[ i * 4 + 3] != 255)
      {
         fprintf( stderr, "RGB copy readback pixel %d: got %u,%u,%u,%u\n",
                  i, (unsigned int) readback[ i * 4 + 0],
                  (unsigned int) readback[ i * 4 + 1],
                  (unsigned int) readback[ i * 4 + 2],
                  (unsigned int) readback[ i * 4 + 3]);
         ++g_failures;
         break;
      }
   }

   aex_gl_es2_FramebufferRenderbuffer( GL_ES2_FRAMEBUFFER, GL_ES2_COLOR_ATTACHMENT0,
                                       GL_ES2_RENDERBUFFER, color_buffer);
   aex_gl_es2_DeleteTextures( 1, &copy_tex);
   aex_gl_es2_DeleteTextures( 1, &upload_tex);
}


int   main( int argc, char *argv[])
{
   gl_es2_uint   framebuffer;
   gl_es2_uint   color_buffer;
   int           r;

   r = aex_gl_es2_context_init( 32, 0, 0, W, H);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init failed: %d\n", r);
      return( 1);
   }

   aex_gl_es2_PixelStorei( GL_ES2_UNPACK_ALIGNMENT, 1);
   aex_gl_es2_PixelStorei( GL_ES2_PACK_ALIGNMENT, 1);

   /* A complete framebuffer to copy from. */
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

   check_texture_table();
   check_transfer_table();
   check_renderbuffer_table();
   check_entry_point_acceptance();
   check_transfer_entry_points();
   check_rgb_storage( color_buffer);

   if( g_failures)
   {
      fprintf( stderr, "%d format table check(s) failed\n", g_failures);
      return( 1);
   }

   aex_gl_es2_DeleteRenderbuffers( 1, &color_buffer);
   aex_gl_es2_DeleteFramebuffers( 1, &framebuffer);

   printf( "headless GLES2 format table OK\n");
   return( 0);
}

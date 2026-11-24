/* Copyright 2024 Kinglet B.V.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/* Modified by Nat: added the single format table that the texture storage,
 * copy, upload and readback paths all consult (2026). */

#include <stddef.h>

#include "gl_es2_format.h"

/* Texture storage formats. These are exactly the internalformats OpenGL ES 2.0
 * makes legal for a texture: the five unsized ones. The sized GL_RGB8 and
 * GL_RGBA8 are renderbuffer formats (GL_OES_rgb8_rgba8, see the renderbuffer
 * table below) and are only legal as texture internalformats with
 * GL_OES_required_internalformat, which is not advertised -- so they are not
 * here and glTexImage2D rejects them.
 *
 * RGB is stored as RGBA. That is what the upload path already did before this
 * table existed; the copy path disagreed and stored RGB as RGB. Keeping the
 * wider storage for both means a texture that is uploaded once and copied once
 * has the same layout, and the blitter never has to convert between two RGB-ish
 * layouts for the same texture. The alpha byte the wider storage adds is not
 * part of an RGB texel though: such an array reads as (r,g,b,1), which is what
 * read_components_ carries. AEX_SHOW_ORIGINAL_BUG restores the narrow 3-byte
 * storage for comparison. */
static const struct gl_es2_format_row gl_es2_texture_format_rows_[] = {
  { GL_ES2_ALPHA,          s2d_alpha,           s2d_alpha,           blit_format_alpha,           1 },
  { GL_ES2_LUMINANCE,      s2d_luminance,       s2d_luminance,       blit_format_luminance,       1 },
  { GL_ES2_LUMINANCE_ALPHA, s2d_luminance_alpha, s2d_luminance_alpha, blit_format_luminance_alpha, 2 },
#if defined( AEX_SHOW_ORIGINAL_BUG)
  { GL_ES2_RGB,            s2d_rgb,             s2d_rgb,             blit_format_rgb,             3 },
#else
  { GL_ES2_RGB,            s2d_rgba,            s2d_rgb,             blit_format_rgba,            4 },
#endif
  { GL_ES2_RGBA,           s2d_rgba,            s2d_rgba,            blit_format_rgba,            4 },
  { 0, 0, 0, 0, 0 }
};

/* Legal (format, type) pairs. The upload and readback columns are separate
 * because the two paths do not accept the same set: glReadPixels rejects
 * LUMINANCE and LUMINANCE_ALPHA (it has no mask step for them), while the
 * upload path accepts them. Folding the switches into one table keeps that
 * difference visible in a single place instead of in two unrelated switches. */
static const struct gl_es2_transfer_row gl_es2_transfer_format_rows_[] = {
  /*  format                  type                           blit format                  bytes  upload  readback */
  { GL_ES2_ALPHA,           GL_ES2_UNSIGNED_BYTE,          blit_format_alpha,           1,     1,      1 },
  { GL_ES2_LUMINANCE,       GL_ES2_UNSIGNED_BYTE,          blit_format_luminance,       1,     1,      0 },
  { GL_ES2_LUMINANCE_ALPHA, GL_ES2_UNSIGNED_BYTE,          blit_format_luminance_alpha, 2,     1,      0 },
  { GL_ES2_RGB,             GL_ES2_UNSIGNED_BYTE,          blit_format_rgb,             3,     1,      1 },
  { GL_ES2_RGBA,            GL_ES2_UNSIGNED_BYTE,          blit_format_rgba,            4,     1,      1 },
  { GL_ES2_RGB,             GL_ES2_UNSIGNED_SHORT_5_6_5,   blit_format_565,             2,     1,      1 },
  { GL_ES2_RGBA,            GL_ES2_UNSIGNED_SHORT_4_4_4_4, blit_format_4444,            2,     1,      1 },
  { GL_ES2_RGBA,            GL_ES2_UNSIGNED_SHORT_5_5_5_1, blit_format_5551,            2,     1,      1 },
  { 0, 0, 0, 0, 0, 0 }
};

/* Renderbuffer formats. Several internalformats share one storage format; the
 * RGBA-ish ones all land on RGBA32 because the software renderbuffer only has
 * an RGBA32 color layout. GL_RGB8 and GL_RGBA8 are listed because
 * GL_OES_rgb8_rgba8 is advertised (see gl_es2_caps.c); both take the RGBA32
 * layout, so an RGB8 renderbuffer stores an alpha channel the format does not
 * define -- it is undefined what a read of it returns.
 *
 * GL_DEPTH24_STENCIL8 maps to the depth-only buffer: the depth half is stored,
 * the stencil half is absent. Combining them would need a new storage format
 * (8 bytes per pixel) plus matching reads and writes in the blitter and the
 * rasterizer, which is a separate feature. The row stays so that
 * glRenderbufferStorage() accepts the name and glGetRenderbufferParameteriv()
 * reports it back, but such a renderbuffer is never renderable: the
 * completeness check in gl_es2_context.c refuses it at every attachment point
 * (GL_OES_packed_depth_stencil is not advertised), so an application gets
 * GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT instead of a silently stencil-less
 * framebuffer. See ACTION-LIST.md C9. */
static const struct gl_es2_renderbuffer_format_row gl_es2_renderbuffer_format_rows_[] = {
  { GL_ES2_RGB8,            gl_es2_renderbuffer_format_rgba32 },
  { GL_ES2_RGBA8,           gl_es2_renderbuffer_format_rgba32 },
  { GL_ES2_RGBA4,           gl_es2_renderbuffer_format_rgba32 },
  { GL_ES2_RGB565,          gl_es2_renderbuffer_format_rgba32 },
  { GL_ES2_RGBA5_A1,        gl_es2_renderbuffer_format_rgba32 },
  { GL_ES2_DEPTH_COMPONENT16, gl_es2_renderbuffer_format_depth16 },
  { GL_ES2_DEPTH24_STENCIL8, gl_es2_renderbuffer_format_depth32 },
  { GL_ES2_DEPTH_COMPONENT24, gl_es2_renderbuffer_format_depth32 },
  { GL_ES2_DEPTH_COMPONENT32, gl_es2_renderbuffer_format_depth32 },
  { GL_ES2_STENCIL_INDEX8,  gl_es2_renderbuffer_format_stencil16 },
  { 0, 0 }
};


const struct gl_es2_format_row *gl_es2_format_for_internalformat(gl_es2_enum internalformat)
{
  const struct gl_es2_format_row *row;

  for( row = gl_es2_texture_format_rows_; row->internalformat_; row++)
    if( row->internalformat_ == internalformat)
      return( row);
  return( NULL);
}


const struct gl_es2_renderbuffer_format_row *gl_es2_format_for_renderbuffer(gl_es2_enum internalformat)
{
  const struct gl_es2_renderbuffer_format_row *row;

  for( row = gl_es2_renderbuffer_format_rows_; row->internalformat_; row++)
    if( row->internalformat_ == internalformat)
      return( row);
  return( NULL);
}


const struct gl_es2_transfer_row *gl_es2_format_for_transfer(gl_es2_enum format, gl_es2_enum type)
{
  const struct gl_es2_transfer_row *row;

  for( row = gl_es2_transfer_format_rows_; row->format_; row++)
    if( row->format_ == format && row->type_ == type)
      return( row);
  return( NULL);
}


/* Row iteration. The tables are terminated by a row whose first (enum) field is
 * zero, so the count is the index of that terminator. Every row struct starts
 * with a gl_es2_enum, so reading the first field is enough. */
static size_t row_count(const void *rows, size_t row_size)
{
  const char *p = (const char *) rows;
  size_t i;

  for( i = 0; ; i++)
  {
    const gl_es2_enum *key = (const gl_es2_enum *)( p + i * row_size);
    if( ! *key)
      return( i);
  }
}


size_t gl_es2_format_texture_row_count(void)
{
  return( row_count( gl_es2_texture_format_rows_,
                     sizeof( struct gl_es2_format_row)));
}


const struct gl_es2_format_row *gl_es2_format_texture_row_at(size_t index)
{
  if( index >= gl_es2_format_texture_row_count())
    return( NULL);
  return( gl_es2_texture_format_rows_ + index);
}


size_t gl_es2_format_transfer_row_count(void)
{
  return( row_count( gl_es2_transfer_format_rows_,
                     sizeof( struct gl_es2_transfer_row)));
}


const struct gl_es2_transfer_row *gl_es2_format_transfer_row_at(size_t index)
{
  if( index >= gl_es2_format_transfer_row_count())
    return( NULL);
  return( gl_es2_transfer_format_rows_ + index);
}


size_t gl_es2_format_renderbuffer_row_count(void)
{
  return( row_count( gl_es2_renderbuffer_format_rows_,
                     sizeof( struct gl_es2_renderbuffer_format_row)));
}


const struct gl_es2_renderbuffer_format_row *gl_es2_format_renderbuffer_row_at(size_t index)
{
  if( index >= gl_es2_format_renderbuffer_row_count())
    return( NULL);
  return( gl_es2_renderbuffer_format_rows_ + index);
}


static int is_known_format(gl_es2_enum format)
{
  return( format == GL_ES2_ALPHA ||
          format == GL_ES2_LUMINANCE ||
          format == GL_ES2_LUMINANCE_ALPHA ||
          format == GL_ES2_RGB ||
          format == GL_ES2_RGBA);
}


static int is_known_type(gl_es2_enum type)
{
  return( type == GL_ES2_UNSIGNED_BYTE ||
          type == GL_ES2_UNSIGNED_SHORT_5_6_5 ||
          type == GL_ES2_UNSIGNED_SHORT_4_4_4_4 ||
          type == GL_ES2_UNSIGNED_SHORT_5_5_5_1);
}


/* The error split follows the GLES2 entry point rules: an enum the API does not
 * know is INVALID_ENUM, while a known enum in a combination the API does not
 * accept is INVALID_OPERATION. A readback asks for a different set than an
 * upload, so the same pair can be legal for one and illegal for the other. */
static gl_es2_enum transfer_error(gl_es2_enum format, gl_es2_enum type, int readback)
{
  const struct gl_es2_transfer_row *row;

  row = gl_es2_format_for_transfer( format, type);
  if( row)
  {
    if( readback ? ! row->readback_ : ! row->upload_)
      return( GL_ES2_INVALID_OPERATION);
    return( GL_ES2_NO_ERROR);
  }

  if( is_known_format( format) && is_known_type( type))
    return( GL_ES2_INVALID_OPERATION);
  return( GL_ES2_INVALID_ENUM);
}


gl_es2_enum gl_es2_format_transfer_error(gl_es2_enum format, gl_es2_enum type)
{
  return( transfer_error( format, type, 0));
}


gl_es2_enum gl_es2_format_readback_error(gl_es2_enum format, gl_es2_enum type)
{
  return( transfer_error( format, type, 1));
}


enum blitter_format gl_es2_format_blit_for_components(enum s2d_tex_components components)
{
  switch( components)
  {
    case s2d_alpha:           return( blit_format_alpha);
    case s2d_luminance:       return( blit_format_luminance);
    case s2d_luminance_alpha: return( blit_format_luminance_alpha);
    case s2d_rgb:             return( blit_format_rgb);
    case s2d_rgba:            return( blit_format_rgba);
  }
  return( blit_format_rgba);
}


size_t gl_es2_format_bytes_for_components(enum s2d_tex_components components)
{
  switch( components)
  {
    case s2d_alpha:           return( 1);
    case s2d_luminance:       return( 1);
    case s2d_luminance_alpha: return( 2);
    case s2d_rgb:             return( 3);
    case s2d_rgba:            return( 4);
  }
  return( 0);
}

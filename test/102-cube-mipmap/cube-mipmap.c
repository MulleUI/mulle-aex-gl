/* Cube map mipmap sampling test.
 *
 * dEQP-GLES2 splits cube map sampling into two groups that disagree about this
 * shim: texture.filtering.cube (min filter NEAREST or LINEAR, one level) passes
 * in full, while every group that puts a mip chain under a cube map fails --
 * texture.size.cube.*_mipmap, texture.mipmap.cube.{basic,bias,projected,generate}.
 * Single level cube sampling works, so the face selection and the face
 * arithmetic are not the problem; the mip chain is.
 *
 * This test pins that down without dEQP. A cube map has one solid colour per
 * (face, level) pair, so red says which face was sampled and green which level.
 * The quad drawn for a face varies exactly one cube coordinate linearly across
 * the viewport, which makes both the face and the level of detail that the
 * shim has to arrive at something we can write down:
 *
 *   LOD = log2( 0.9 * FACE_SIZE / viewport ),  so viewport 8, 4, 2, 1 must
 *   sample level 0, 1, 2, 3.
 *
 * Both the face selection (a,b,c in the spec's cube map table) and the mipmap
 * selection it feeds run in sampler_2d.c.
 *
 * Output policy: like test/99-format-table, failures go to stderr and stdout
 * only ever carries the success line the golden holds.
 */

#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>
#include <string.h>


#define FACE_SIZE   8
#define NUM_LEVELS  4
#define VIEWPORT    64

/* The cube map face order is the GL target order; both the direction table and
 * the upload order use it. */
static const gl_es2_enum   cube_targets[ 6] =
   { GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_X, GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_X,
     GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Y, GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Y,
     GL_ES2_TEXTURE_CUBE_MAP_POSITIVE_Z, GL_ES2_TEXTURE_CUBE_MAP_NEGATIVE_Z };


static int   check_shader( gl_es2_uint shader)
{
   gl_es2_char   log[ 512];
   gl_es2_int    status;
   gl_es2_sizei  length;

   aex_gl_es2_GetShaderiv( shader, GL_ES2_COMPILE_STATUS, &status);
   if( status)
      return( 0);

   aex_gl_es2_GetShaderInfoLog( shader, sizeof( log), &length, log);
   log[ length < sizeof( log) ? length : sizeof( log) - 1] = 0;
   fprintf( stderr, "shader compile failed: %s\n", log);
   return( 1);
}


static int   check_program( gl_es2_uint program)
{
   gl_es2_char   log[ 512];
   gl_es2_int    status;
   gl_es2_sizei  length;

   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   if( status)
      return( 0);

   aex_gl_es2_GetProgramInfoLog( program, sizeof( log), &length, log);
   log[ length < sizeof( log) ? length : sizeof( log) - 1] = 0;
   fprintf( stderr, "program link failed: %s\n", log);
   return( 1);
}


/* The colour a (face, level) pair is filled with. Red identifies the face,
 * green the level; blue and alpha are fixed so that a read back pixel that lost
 * a channel is visible as a mismatch too. */
static unsigned char   level_red( int face)
{
   return( (unsigned char) (16 + 32 * face));
}


static unsigned char   level_green( int level)
{
   return( (unsigned char) (16 + 60 * level));
}


/* The cube coordinate of a quad vertex. Exactly one component varies with <u>
 * (the quad is drawn into a square viewport, so it varies linearly over it) and
 * by 0.9, the other two are held at 1 and 0.5. No component but the dominant
 * one is ever 1, so the face the shim has to pick is unambiguous, and the level
 * of detail is 0.9 * FACE_SIZE / viewport, which is what the level expectations
 * below are derived from.
 *
 * Which component varies does not matter for the colour -- every level is one
 * solid colour -- only that one of the two face coordinates does. */
static void   face_direction( int face, float u, float dir[ 3])
{
   float   varying;

   varying = 0.9f * (1.0f - 2.0f * u);
   switch( face)
   {
   case 0:  /* +X: (s,t,r) = (1, ., .) */
      dir[ 0] = 1.0f;
      dir[ 1] = 0.5f;
      dir[ 2] = varying;
      break;
   case 1:  /* -X */
      dir[ 0] = -1.0f;
      dir[ 1] = 0.5f;
      dir[ 2] = varying;
      break;
   case 2:  /* +Y */
      dir[ 0] = varying;
      dir[ 1] = 1.0f;
      dir[ 2] = 0.5f;
      break;
   case 3:  /* -Y */
      dir[ 0] = varying;
      dir[ 1] = -1.0f;
      dir[ 2] = 0.5f;
      break;
   case 4:  /* +Z */
      dir[ 0] = varying;
      dir[ 1] = 0.5f;
      dir[ 2] = 1.0f;
      break;
   default:  /* -Z */
      dir[ 0] = varying;
      dir[ 1] = 0.5f;
      dir[ 2] = -1.0f;
      break;
   }
}


int   main( int argc, char *argv[])
{
   static const char   *vertex_source =
      "#version 100\n"
      "attribute vec2 aPos;\n"
      "attribute vec3 aDir;\n"
      "varying vec3 vDir;\n"
      "void main()\n"
      "{\n"
      "   vDir = aDir;\n"
      "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
      "}\n";
   static const char   *fragment_source =
      "#version 100\n"
      "precision mediump float;\n"
      "uniform samplerCube uSampler;\n"
      "varying vec3 vDir;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = textureCube( uSampler, vDir);\n"
      "}\n";
   static const float   positions[ 8] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  -1.0f, 1.0f,  1.0f, 1.0f };
   unsigned char        image[ FACE_SIZE * FACE_SIZE * 4];
   unsigned char        pixel[ 4];
   float                dirs[ 12];
   gl_es2_int           sampler_location;
   gl_es2_uint          fragment_shader;
   gl_es2_uint          program;
   gl_es2_uint          texture;
   gl_es2_uint          vertex_shader;
   int                  face;
   int                  level;
   int                  corner;
   int                  r;

   r = aex_gl_es2_context_init( 32, 0, 0, VIEWPORT, VIEWPORT);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init failed: %d\n", r);
      return( 1);
   }

   vertex_shader = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( vertex_shader, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( vertex_shader);
   if( check_shader( vertex_shader))
      return( 1);

   fragment_shader = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( fragment_shader, 1, &fragment_source, NULL);
   aex_gl_es2_CompileShader( fragment_shader);
   if( check_shader( fragment_shader))
      return( 1);

   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, vertex_shader);
   aex_gl_es2_AttachShader( program, fragment_shader);
   aex_gl_es2_BindAttribLocation( program, 0, "aPos");
   aex_gl_es2_BindAttribLocation( program, 1, "aDir");
   aex_gl_es2_LinkProgram( program);
   if( check_program( program))
      return( 1);

   aex_gl_es2_UseProgram( program);

   sampler_location = aex_gl_es2_GetUniformLocation( program, "uSampler");
   if( sampler_location < 0)
   {
      fprintf( stderr, "uSampler uniform not found\n");
      return( 1);
   }
   aex_gl_es2_Uniform1i( sampler_location, 0);

   aex_gl_es2_PixelStorei( GL_ES2_UNPACK_ALIGNMENT, 1);
   aex_gl_es2_GenTextures( 1, &texture);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_CUBE_MAP, texture);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_CUBE_MAP,
                             GL_ES2_TEXTURE_MIN_FILTER,
                             GL_ES2_NEAREST_MIPMAP_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_CUBE_MAP,
                             GL_ES2_TEXTURE_MAG_FILTER,
                             GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_CUBE_MAP,
                             GL_ES2_TEXTURE_WRAP_S,
                             GL_ES2_CLAMP_TO_EDGE);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_CUBE_MAP,
                             GL_ES2_TEXTURE_WRAP_T,
                             GL_ES2_CLAMP_TO_EDGE);

   /* All six faces, the whole chain: anything less is not cube complete and
    * would not be sampled at all. */
   for( face = 0; face < 6; ++face)
   {
      for( level = 0; level < NUM_LEVELS; ++level)
      {
         int   size;

         size = FACE_SIZE >> level;
         memset( image, 0, sizeof( image));
         for( corner = 0; corner < size * size; ++corner)
         {
            image[ corner * 4 + 0] = level_red( face);
            image[ corner * 4 + 1] = level_green( level);
            image[ corner * 4 + 2] = 200;
            image[ corner * 4 + 3] = 255;
         }
         aex_gl_es2_TexImage2D( cube_targets[ face], level, GL_ES2_RGBA,
                                size, size, 0,
                                GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, image);
         if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
         {
            fprintf( stderr, "glTexImage2D on face %d level %d failed\n",
                     face, level);
            return( 1);
         }
      }
   }

   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0,
                                   2,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   positions);

   for( face = 0; face < 6; ++face)
   {
      /* Quad corners in triangle strip order, u alternates 0, 1, 0, 1. */
      for( corner = 0; corner < 4; ++corner)
         face_direction( face, (float) (corner & 1), dirs + corner * 3);

      aex_gl_es2_EnableVertexAttribArray( 1);
      aex_gl_es2_VertexAttribPointer( 1,
                                      3,
                                      GL_ES2_FLOAT,
                                      GL_ES2_FALSE,
                                      0,
                                      dirs);

      for( level = 0; level < NUM_LEVELS; ++level)
      {
         int   viewport;

         /* Drawing the whole face into a viewport of the level's own size is a
          * 2^level minification of the face, which is that level's detail. */
         viewport = FACE_SIZE >> level;
         aex_gl_es2_Viewport( 0, 0, viewport, viewport);
         aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);

         aex_gl_es2_ReadPixels( viewport / 2, viewport / 2, 1, 1,
                                GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);

         if( pixel[ 0] != level_red( face) ||
             pixel[ 1] != level_green( level) ||
             pixel[ 2] != 200 || pixel[ 3] != 255)
         {
            fprintf( stderr,
                     "face %d at level %d gave %u,%u,%u,%u, expected %u,%u,200,255\n",
                     face, level,
                     (unsigned int) pixel[ 0], (unsigned int) pixel[ 1],
                     (unsigned int) pixel[ 2], (unsigned int) pixel[ 3],
                     (unsigned int) level_red( face),
                     (unsigned int) level_green( level));
            return( 1);
         }
      }
   }

   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glGetError reported an error\n");
      return( 1);
   }

   aex_gl_es2_DeleteTextures( 1, &texture);
   aex_gl_es2_DeleteShader( vertex_shader);
   aex_gl_es2_DeleteShader( fragment_shader);
   aex_gl_es2_DeleteProgram( program);

   printf( "headless GLES2 cube mipmap sampling OK\n");
   return( 0);
}

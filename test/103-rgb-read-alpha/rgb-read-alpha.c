/* RGB texture read-alpha test.
 *
 * An RGB texture has no alpha channel, so one of its texels reads as (r,g,b,1)
 * whatever the storage holds (ES 2.0 v2.0.25 3.8.2, table 3.12).
 * gl_es2_format.c stores RGB as RGBA so that the upload, copy and framebuffer
 * paths all write the same layout, and that wider storage carries an alpha byte
 * the format does not define.
 *
 * glCopyTexImage2D() takes its array straight from the framebuffer, so copying
 * an RGBA framebuffer whose alpha is not 1 left that alpha in the texture, and
 * sampling the texture returned it. dEQP-GLES2 splits that off as
 * texture.specification.basic_copyteximage2d.{2d,cube}_rgb and
 * basic_copytexsubimage2d.{2d,cube}_rgb, where the reference is fully opaque
 * and only the alpha channel differs, by up to 228.
 *
 * This test clears the framebuffer to a colour with alpha 0.5, copies it into
 * an RGB texture and samples that texture. The sample must come back opaque;
 * with the leak it comes back at the clear alpha.
 *
 * Output policy: like test/99-format-table, failures go to stderr and stdout
 * only ever carries the success line the golden holds.
 */

#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>
#include <string.h>


#define SIZE   16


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


static int   near( unsigned char got, unsigned char want)
{
   int   d;

   d = (int) got - (int) want;
   return( (d >= -2) && (d <= 2));
}


int   main( int argc, char *argv[])
{
   static const char   *vertex_source =
      "#version 100\n"
      "attribute vec2 aPos;\n"
      "varying vec2 vUV;\n"
      "void main()\n"
      "{\n"
      "   vUV = aPos * 0.5 + 0.5;\n"
      "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
      "}\n";
   static const char   *fragment_source =
      "#version 100\n"
      "precision mediump float;\n"
      "uniform sampler2D uSampler;\n"
      "varying vec2 vUV;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = texture2D( uSampler, vUV);\n"
      "}\n";
   static const float   positions[ 8] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  -1.0f, 1.0f,  1.0f, 1.0f };
   unsigned char        pixel[ 4];
   gl_es2_int           sampler_location;
   gl_es2_uint          fragment_shader;
   gl_es2_uint          program;
   gl_es2_uint          texture;
   gl_es2_uint          vertex_shader;
   int                  r;

   r = aex_gl_es2_context_init( 32, 0, 0, SIZE, SIZE);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init failed: %d\n", r);
      return( 1);
   }

   aex_gl_es2_PixelStorei( GL_ES2_UNPACK_ALIGNMENT, 1);
   aex_gl_es2_PixelStorei( GL_ES2_PACK_ALIGNMENT, 1);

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
   aex_gl_es2_LinkProgram( program);
   if( check_program( program))
      return( 1);

   /* Fill the framebuffer with a colour whose alpha the RGB texture must not
    * pick up. */
   aex_gl_es2_Viewport( 0, 0, SIZE, SIZE);
   aex_gl_es2_ClearColor( 0.25f, 0.5f, 0.75f, 0.5f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "setup clear failed\n");
      return( 1);
   }

   aex_gl_es2_GenTextures( 1, &texture);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MIN_FILTER, GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAG_FILTER, GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_WRAP_S, GL_ES2_CLAMP_TO_EDGE);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_WRAP_T, GL_ES2_CLAMP_TO_EDGE);

   aex_gl_es2_CopyTexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGB, 0, 0, SIZE, SIZE, 0);
   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glCopyTexImage2D( GL_RGB) failed\n");
      return( 1);
   }

   aex_gl_es2_UseProgram( program);

   sampler_location = aex_gl_es2_GetUniformLocation( program, "uSampler");
   if( sampler_location < 0)
   {
      fprintf( stderr, "uSampler uniform not found\n");
      return( 1);
   }
   aex_gl_es2_Uniform1i( sampler_location, 0);
   aex_gl_es2_ActiveTexture( GL_ES2_TEXTURE0);

   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0,
                                   2,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   positions);

   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "drawing the textured quad failed\n");
      return( 1);
   }

   memset( pixel, 0, sizeof( pixel));
   aex_gl_es2_ReadPixels( SIZE / 2, SIZE / 2, 1, 1,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);

   if( ! near( pixel[ 0], 64) ||
       ! near( pixel[ 1], 128) ||
       ! near( pixel[ 2], 191) ||
       pixel[ 3] != 255)
   {
      fprintf( stderr,
               "RGB texture sampled as %u,%u,%u,%u, expected 64,128,191,255\n",
               (unsigned int) pixel[ 0], (unsigned int) pixel[ 1],
               (unsigned int) pixel[ 2], (unsigned int) pixel[ 3]);
      return( 1);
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

   printf( "headless GLES2 RGB read-alpha OK\n");
   return( 0);
}

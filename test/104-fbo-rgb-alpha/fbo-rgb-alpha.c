/* Framebuffer RGB color-attachment alpha test.
 *
 * An RGB color attachment has no alpha channel, so a read of it is opaque
 * (ES 2.0 v2.0.25 3.6.3; table 3.12 for a texture), whatever the four-byte
 * storage holds. Two places in the shim disagree with that:
 *
 *   - glReadPixels() blits the color attachment straight through, so an RGB
 *     texture or an RGB565 renderbuffer hands back the stored alpha byte.
 *   - the sampler's 8-wide SIMD fast path takes any array stored as RGBA,
 *     which includes an RGB texture, and samples it as four channels, so the
 *     stored alpha leaks into the sampled fragment.
 *
 * dEQP-GLES2 splits that off as fbo.render.color_clear.rbo_rgb565*,
 * fbo.render.recreate_colorbuffer.*, fbo.render.stencil_clear.rbo_rgb565* and
 * texture.filtering.2d.linear_linear_repeat_rgb888_pot, all of which report an
 * alpha-only image diff.
 *
 * This test clears an RGB texture and an RGB565 renderbuffer, both attached as
 * COLOR_ATTACHMENT0, to a colour with alpha 0.5, then reads the alpha three
 * ways: by sampling the RGB texture (the fast path), by sampling it with a
 * NEAREST filter (the per-fragment path) and by glReadPixels() from each
 * attachment. All must come back opaque.
 *
 * Output policy: like test/103-rgb-read-alpha, failures go to stderr and
 * stdout only ever carries the success line the golden holds. */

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


/* Draws the bound GL_TEXTURE_2D over the whole viewport and returns the
 * centre fragment. */
static int   sample_center( gl_es2_uint program, unsigned char *pixel)
{
   static const float   positions[ 8] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  -1.0f, 1.0f,  1.0f, 1.0f };
   gl_es2_int           sampler_location;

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

   memset( pixel, 0, 4);
   aex_gl_es2_ReadPixels( SIZE / 2, SIZE / 2, 1, 1,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);
   return( 0);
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
   unsigned char        pixel[ 4];
   gl_es2_uint          fragment_shader;
   gl_es2_uint          program;
   gl_es2_uint          texture;
   gl_es2_uint          renderbuffer;
   gl_es2_uint          framebuffer;
   gl_es2_uint          vertex_shader;
   gl_es2_enum          status;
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

   /* --- An RGB texture as the color attachment. ------------------------- */

   aex_gl_es2_GenTextures( 1, &texture);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   /* 16x16 is a power of two, so the default REPEAT wrap stays; with a LINEAR
    * filter that is the sampler's 8-wide fast path. */
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MIN_FILTER, GL_ES2_LINEAR);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAG_FILTER, GL_ES2_LINEAR);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGB, SIZE, SIZE, 0,
                          GL_ES2_RGB, GL_ES2_UNSIGNED_BYTE, NULL);

   aex_gl_es2_GenFramebuffers( 1, &framebuffer);
   aex_gl_es2_BindFramebuffer( GL_ES2_FRAMEBUFFER, framebuffer);
   aex_gl_es2_FramebufferTexture2D( GL_ES2_FRAMEBUFFER,
                                    GL_ES2_COLOR_ATTACHMENT0,
                                    GL_ES2_TEXTURE_2D,
                                    texture,
                                    0);
   status = aex_gl_es2_CheckFramebufferStatus( GL_ES2_FRAMEBUFFER);
   if( status != GL_ES2_FRAMEBUFFER_COMPLETE)
   {
      fprintf( stderr, "RGB texture framebuffer incomplete: 0x%04x\n", (unsigned int) status);
      return( 1);
   }

   aex_gl_es2_Viewport( 0, 0, SIZE, SIZE);
   aex_gl_es2_ClearColor( 0.25f, 0.5f, 0.75f, 0.5f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "clearing the RGB texture framebuffer failed\n");
      return( 1);
   }

   /* glReadPixels() straight from the RGB attachment. */
   memset( pixel, 0, sizeof( pixel));
   aex_gl_es2_ReadPixels( SIZE / 2, SIZE / 2, 1, 1,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);
   if( ! near( pixel[ 0], 64) || ! near( pixel[ 1], 128) || ! near( pixel[ 2], 191) ||
       pixel[ 3] != 255)
   {
      fprintf( stderr,
               "reading the RGB texture attachment gave %u,%u,%u,%u, expected 64,128,191,255\n",
               (unsigned int) pixel[ 0], (unsigned int) pixel[ 1],
               (unsigned int) pixel[ 2], (unsigned int) pixel[ 3]);
      return( 1);
   }

   /* Sample it, which goes through the sampler (fast path). */
   aex_gl_es2_BindFramebuffer( GL_ES2_FRAMEBUFFER, 0);
   aex_gl_es2_Viewport( 0, 0, SIZE, SIZE);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   if( sample_center( program, pixel))
      return( 1);
   if( ! near( pixel[ 0], 64) || ! near( pixel[ 1], 128) || ! near( pixel[ 2], 191) ||
       pixel[ 3] != 255)
   {
      fprintf( stderr,
               "sampling the RGB texture gave %u,%u,%u,%u, expected 64,128,191,255\n",
               (unsigned int) pixel[ 0], (unsigned int) pixel[ 1],
               (unsigned int) pixel[ 2], (unsigned int) pixel[ 3]);
      return( 1);
   }

   /* Same, with NEAREST instead of LINEAR, so the per-fragment texture2D() loop
    * runs rather than the fast path. */
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MIN_FILTER, GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAG_FILTER, GL_ES2_NEAREST);
   if( sample_center( program, pixel))
      return( 1);
   if( pixel[ 3] != 255)
   {
      fprintf( stderr,
               "sampling the RGB texture with NEAREST gave alpha %u, expected 255\n",
               (unsigned int) pixel[ 3]);
      return( 1);
   }

   /* --- An RGB565 renderbuffer as the color attachment. ------------------ */

   aex_gl_es2_BindFramebuffer( GL_ES2_FRAMEBUFFER, framebuffer);
   aex_gl_es2_GenRenderbuffers( 1, &renderbuffer);
   aex_gl_es2_BindRenderbuffer( GL_ES2_RENDERBUFFER, renderbuffer);
   aex_gl_es2_RenderbufferStorage( GL_ES2_RENDERBUFFER, GL_ES2_RGB565, SIZE, SIZE);
   aex_gl_es2_FramebufferRenderbuffer( GL_ES2_FRAMEBUFFER,
                                       GL_ES2_COLOR_ATTACHMENT0,
                                       GL_ES2_RENDERBUFFER,
                                       renderbuffer);
   status = aex_gl_es2_CheckFramebufferStatus( GL_ES2_FRAMEBUFFER);
   if( status != GL_ES2_FRAMEBUFFER_COMPLETE)
   {
      fprintf( stderr, "RGB565 framebuffer incomplete: 0x%04x\n", (unsigned int) status);
      return( 1);
   }

   aex_gl_es2_ClearColor( 0.25f, 0.5f, 0.75f, 0.5f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   memset( pixel, 0, sizeof( pixel));
   aex_gl_es2_ReadPixels( SIZE / 2, SIZE / 2, 1, 1,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);
   if( ! near( pixel[ 0], 64) || ! near( pixel[ 1], 128) || ! near( pixel[ 2], 191) ||
       pixel[ 3] != 255)
   {
      fprintf( stderr,
               "reading the RGB565 attachment gave %u,%u,%u,%u, expected 64,128,191,255\n",
               (unsigned int) pixel[ 0], (unsigned int) pixel[ 1],
               (unsigned int) pixel[ 2], (unsigned int) pixel[ 3]);
      return( 1);
   }

   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glGetError reported an error\n");
      return( 1);
   }

   aex_gl_es2_DeleteFramebuffers( 1, &framebuffer);
   aex_gl_es2_DeleteRenderbuffers( 1, &renderbuffer);
   aex_gl_es2_DeleteTextures( 1, &texture);
   aex_gl_es2_DeleteShader( vertex_shader);
   aex_gl_es2_DeleteShader( fragment_shader);
   aex_gl_es2_DeleteProgram( program);

   printf( "headless GLES2 framebuffer RGB alpha OK\n");
   return( 0);
}

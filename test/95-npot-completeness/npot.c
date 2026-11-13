#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>
#include <stddef.h>


/* ES 2.0 v2.0.25 3.8.2: a non-power-of-two texture is complete only with
 * CLAMP_TO_EDGE on both axes and a min filter that does not mipmap. sampler_2d
 * computed is_power_of_two_ but never consulted it, so an NPOT texture sampled
 * with REPEAT (whose repeat mask is a Mersenne mask of its width) or with a
 * mipmap filter (ES 2.0 has no NPOT mip chain) produced pixels where the spec
 * requires the incomplete sample (0, 0, 0, 1).
 *
 * Both directions are checked: the CLAMP + NEAREST control must still draw the
 * texture, so the rule cannot be satisfied by refusing NPOT textures outright.
 */

#define W 8
#define H 8

#define TEX_R 200
#define TEX_G 100
#define TEX_B  50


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


static void   fill_rgba( unsigned char *p, size_t num_pixels)
{
   size_t   i;

   for( i = 0; i < num_pixels; i++)
   {
      p[ 4 * i + 0] = TEX_R;
      p[ 4 * i + 1] = TEX_G;
      p[ 4 * i + 2] = TEX_B;
      p[ 4 * i + 3] = 255;
   }
}


static int   check_pixel( const unsigned char *pixel, int r, int g, int b, int a,
                          const char *name)
{
   if( pixel[ 0] != r || pixel[ 1] != g || pixel[ 2] != b || pixel[ 3] != a)
   {
      fprintf( stderr, "%s: got %u,%u,%u,%u, expected %d,%d,%d,%d\n",
               name,
               (unsigned int) pixel[ 0], (unsigned int) pixel[ 1],
               (unsigned int) pixel[ 2], (unsigned int) pixel[ 3],
               r, g, b, a);
      return( 1);
   }
   return( 0);
}


/* Samples a full screen quad whose texture coordinate is constant (0.5, 0.5),
 * so the sample lands in the middle of the texture at level 0 and there is no
 * derivative driven mip selection. */
static int   draw_texture( gl_es2_uint texture, gl_es2_enum min_filter,
                           gl_es2_enum wrap_s, gl_es2_enum wrap_t,
                           unsigned char pixel[ 4])
{
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MIN_FILTER,
                             min_filter);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAG_FILTER,
                             GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_WRAP_S, wrap_s);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_WRAP_T, wrap_t);

   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 0.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
   aex_gl_es2_ReadPixels( W / 2, H / 2, 1, 1, GL_ES2_RGBA,
                          GL_ES2_UNSIGNED_BYTE, pixel);

   {
      gl_es2_enum   error;

      error = aex_gl_es2_GetError();
      if( error != GL_ES2_NO_ERROR)
      {
         fprintf( stderr, "glGetError gave 0x%x while drawing\n",
                  (unsigned int) error);
         return( 1);
      }
   }
   return( 0);
}


int   main( int argc, char *argv[])
{
   static const char   *vertex_source =
      "#version 100\n"
      "attribute vec2 aPos;\n"
      "attribute vec2 aUV;\n"
      "varying vec2 vUV;\n"
      "void main()\n"
      "{\n"
      "   vUV = aUV;\n"
      "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
      "}\n";
   static const char   *fragment_source =
      "#version 100\n"
      "precision mediump float;\n"
      "uniform sampler2D uTex;\n"
      "varying vec2 vUV;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = texture2D( uTex, vUV);\n"
      "}\n";
   static const float   quad[] =
   {
      -1.0f, -1.0f,  1.0f, -1.0f,  -1.0f, 1.0f,  1.0f, 1.0f
   };
   static const float   uv[] =
   {
      0.5f, 0.5f,  0.5f, 0.5f,  0.5f, 0.5f,  0.5f, 0.5f
   };
   unsigned char   texel[ 3 * 5 * 4];
   unsigned char   pixel[ 4];
   unsigned char   level0[ 4 * 4 * 3];
   unsigned char   level1[ 4 * 1 * 3];
   gl_es2_uint     vertex_shader;
   gl_es2_uint     fragment_shader;
   gl_es2_uint     program;
   gl_es2_uint     texture;
   int             r;

   r = aex_gl_es2_context_init( 32, 0, 0, W, H);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init failed: %d\n", r);
      return( 1);
   }
   aex_gl_es2_PixelStorei( GL_ES2_UNPACK_ALIGNMENT, 1);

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
   aex_gl_es2_BindAttribLocation( program, 1, "aUV");
   aex_gl_es2_LinkProgram( program);
   if( check_program( program))
      return( 1);
   aex_gl_es2_UseProgram( program);
   aex_gl_es2_Uniform1i( aex_gl_es2_GetUniformLocation( program, "uTex"), 0);

   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_EnableVertexAttribArray( 1);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, quad);
   aex_gl_es2_VertexAttribPointer( 1, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, uv);
   aex_gl_es2_Viewport( 0, 0, W, H);

   fill_rgba( texel, 3 * 5);

   /* Control: 3x5 is not a power of two, but CLAMP + NEAREST is exactly the
    * combination ES 2.0 allows, so it must still sample. */
   aex_gl_es2_GenTextures( 1, &texture);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 3, 5, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, texel);
   if( draw_texture( texture, GL_ES2_NEAREST,
                     GL_ES2_CLAMP_TO_EDGE, GL_ES2_CLAMP_TO_EDGE, pixel))
      return( 1);
   if( check_pixel( pixel, TEX_R, TEX_G, TEX_B, 255,
                    "NPOT clamp/nearest"))
      return( 1);

   /* REPEAT on an NPOT texture is incomplete, so it samples (0,0,0,1). */
   if( draw_texture( texture, GL_ES2_NEAREST,
                     GL_ES2_REPEAT, GL_ES2_CLAMP_TO_EDGE, pixel))
      return( 1);
   if( check_pixel( pixel, 0, 0, 0, 255, "NPOT clamp/repeat"))
      return( 1);

   if( draw_texture( texture, GL_ES2_NEAREST,
                     GL_ES2_CLAMP_TO_EDGE, GL_ES2_MIRRORED_REPEAT, pixel))
      return( 1);
   if( check_pixel( pixel, 0, 0, 0, 255, "NPOT clamp/mirrored_repeat"))
      return( 1);
   aex_gl_es2_DeleteTextures( 1, &texture);

   /* An NPOT texture with what looks like a full mip chain (3x2, 1x1) is still
    * incomplete under a mipmap min filter; ES 2.0 has no NPOT mip chain. */
   fill_rgba( level0, 3 * 2);
   fill_rgba( level1, 1 * 1);
   aex_gl_es2_GenTextures( 1, &texture);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 3, 2, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, level0);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 1, GL_ES2_RGBA, 1, 1, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, level1);
   if( draw_texture( texture, GL_ES2_NEAREST_MIPMAP_NEAREST,
                     GL_ES2_CLAMP_TO_EDGE, GL_ES2_CLAMP_TO_EDGE, pixel))
      return( 1);
   if( check_pixel( pixel, 0, 0, 0, 255, "NPOT mipmapped"))
      return( 1);
   aex_gl_es2_DeleteTextures( 1, &texture);

   /* Control: the same chain on a power-of-two texture (4x2, 2x1, 1x1) is
    * complete and samples normally. */
   fill_rgba( level0, 4 * 2);
   fill_rgba( level1, 1 * 1);
   aex_gl_es2_GenTextures( 1, &texture);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 4, 2, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, level0);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 1, GL_ES2_RGBA, 2, 1, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, level0);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 2, GL_ES2_RGBA, 1, 1, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, level1);
   if( draw_texture( texture, GL_ES2_NEAREST_MIPMAP_NEAREST,
                     GL_ES2_CLAMP_TO_EDGE, GL_ES2_CLAMP_TO_EDGE, pixel))
      return( 1);
   if( check_pixel( pixel, TEX_R, TEX_G, TEX_B, 255, "POT mipmapped"))
      return( 1);
   aex_gl_es2_DeleteTextures( 1, &texture);

   aex_gl_es2_DeleteShader( vertex_shader);
   aex_gl_es2_DeleteShader( fragment_shader);
   aex_gl_es2_DeleteProgram( program);

   printf( "headless GLES2 NPOT sampler completeness OK\n");
   return( 0);
}

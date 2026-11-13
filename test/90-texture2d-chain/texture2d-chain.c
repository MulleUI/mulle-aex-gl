/* Regression test for the 4-fragment sampler chain fast path stopping early
 * and leaving stale texture results (BUGREPORT-gradient-lut-stale-texel.md).
 *
 * The first pass seeds every fragment row with a red texel. The second pass
 * samples a blue texel, but its stipple removes the first and last 12 fragment
 * rows, so the sampler chain starts at row 12 (12 % 8 == 4). That forces the
 * 4-fragment fast path, which must keep sampling past row 19. Without the fix
 * the skipped rows still contain the red stale value.
 *
 * Reproduce the pre-fix code with:
 *   mulle-sde -DCFLAGS="-DAEX_SHOW_ORIGINAL_BUG" test run \
 *      90-texture2d-chain/texture2d-chain.c
 *
 * The same check is registered in test/88-regressions and the regressions
 * demo scene.
 */

#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>


#define W 64
#define H 64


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


static void   set_texture( gl_es2_uint texture, unsigned char r,
                           unsigned char g, unsigned char b)
{
   unsigned char   texels[ 2 * 2 * 4];
   int             i;

   for( i = 0; i < 4; i++)
   {
      texels[ i * 4 + 0] = r;
      texels[ i * 4 + 1] = g;
      texels[ i * 4 + 2] = b;
      texels[ i * 4 + 3] = 255;
   }

   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_MIN_FILTER,
                             GL_ES2_LINEAR);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_MAG_FILTER,
                             GL_ES2_LINEAR);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 2, 2, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, texels);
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
      "uniform sampler2D uSampler;\n"
      "uniform float uStipple;\n"
      "varying vec2 vUV;\n"
      "void main()\n"
      "{\n"
      "   if( uStipple > 0.5)\n"
      "      if( gl_FragCoord.x < 6.0 &&\n"
      "          (gl_FragCoord.y < 2.0 || gl_FragCoord.y >= 62.0))\n"
      "         discard;\n"
      "   gl_FragColor = texture2D( uSampler, vUV);\n"
      "}\n";
   static const float   quad[ 8] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  -1.0f, 1.0f,  1.0f, 1.0f };
   static const float   uvs[ 8] =
      { 0.0f, 0.0f,  1.0f, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f };
   unsigned char   pixels[ W * H * 4];
   unsigned char   *p;
   gl_es2_int      sampler_location;
   gl_es2_int      stipple_location;
   gl_es2_uint     fragment_shader;
   gl_es2_uint     red_texture;
   gl_es2_uint     blue_texture;
   gl_es2_uint     program;
   gl_es2_uint     vertex_shader;
   int             blue;
   int             red;
   int             r;
   int             x;
   int             y;

   r = aex_gl_es2_context_init( 32, 0, 0, W, H);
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
   aex_gl_es2_BindAttribLocation( program, 1, "aUV");
   aex_gl_es2_LinkProgram( program);
   if( check_program( program))
      return( 1);

   aex_gl_es2_UseProgram( program);

   sampler_location = aex_gl_es2_GetUniformLocation( program, "uSampler");
   stipple_location = aex_gl_es2_GetUniformLocation( program, "uStipple");
   if( sampler_location < 0 || stipple_location < 0)
   {
      fprintf( stderr, "uSampler or uStipple uniform not found\n");
      return( 1);
   }
   aex_gl_es2_Uniform1i( sampler_location, 0);

   aex_gl_es2_PixelStorei( GL_ES2_UNPACK_ALIGNMENT, 1);
   aex_gl_es2_GenTextures( 1, &red_texture);
   aex_gl_es2_GenTextures( 1, &blue_texture);
   set_texture( red_texture, 255, 0, 0);
   set_texture( blue_texture, 0, 0, 255);

   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0,
                                   quad);
   aex_gl_es2_EnableVertexAttribArray( 1);
   aex_gl_es2_VertexAttribPointer( 1, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0,
                                   uvs);

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);

   /* Seed every fragment row with red. */
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, red_texture);
   aex_gl_es2_Uniform1f( stipple_location, 0.0f);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);

   /* The stipple removes the first 12 and the last 12 fragment rows, so the
    * sampler chain starts at row 12 (12 % 8 == 4). The 4-fragment fast path
    * must continue sampling past row 19. */
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, blue_texture);
   aex_gl_es2_Uniform1f( stipple_location, 1.0f);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);

   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                          pixels);

   red  = 0;
   blue = 0;
   for( y = 0; y < H; y++)
      for( x = 0; x < W; x++)
      {
         /* Skip the red fragments that the second pass discarded. */
         if( x < 6 && (y < 2 || y >= H - 2))
            continue;

         p = &pixels[ (y * W + x) * 4];
         if( p[ 0] > 128 && p[ 1] < 64 && p[ 2] < 64)
            red++;
         if( p[ 2] > 128 && p[ 0] < 64)
            blue++;
      }

   if( red)
   {
      fprintf( stderr,
               "%d of %d sampled pixels kept the stale red texel\n",
               red, W * H);
      return( 1);
   }

   if( blue < (W * H) / 2)
   {
      fprintf( stderr, "only %d of %d pixels sampled the blue texel\n",
               blue, W * H);
      return( 1);
   }

   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glGetError reported an error\n");
      return( 1);
   }

   aex_gl_es2_DeleteTextures( 1, &red_texture);
   aex_gl_es2_DeleteTextures( 1, &blue_texture);
   aex_gl_es2_DeleteShader( vertex_shader);
   aex_gl_es2_DeleteShader( fragment_shader);
   aex_gl_es2_DeleteProgram( program);

   printf( "headless GLES2 texture2D chain OK\n");
   return( 0);
}

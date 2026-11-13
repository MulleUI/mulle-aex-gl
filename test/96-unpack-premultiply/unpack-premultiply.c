/* Test for GL_UNPACK_PREMULTIPLY_ALPHA_WEBGL on texture uploads.
 *
 * Uploads one RGBA texel (200,100,50,128) and samples it through a fullscreen
 * quad. With premultiply off the sample must be the texel unchanged; with it on
 * the RGB must be scaled by alpha/255 (~100,50,25) while alpha stays 128.
 */

#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>


#define W 8
#define H 8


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
      "varying vec2 vUV;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = texture2D( uSampler, vUV);\n"
      "}\n";
   static const float   quad[ 8] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  -1.0f, 1.0f,  1.0f, 1.0f };
   static const float   uvs[ 8] =
      { 0.0f, 0.0f,  1.0f, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f };
   unsigned char   texel[ 4];
   unsigned char   pixels[ W * H * 4];
   gl_es2_int      sampler_location;
   gl_es2_uint     fragment_shader;
   gl_es2_uint     vertex_shader;
   gl_es2_uint     texture;
   gl_es2_uint     program;
   unsigned char   *p;
   int             r;

   r = aex_gl_es2_context_init( 32, 0, 0, W, H);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init failed: %d\n", r);
      return( 1);
   }

   vertex_shader = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( vertex_shader, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( vertex_shader);

   fragment_shader = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( fragment_shader, 1, &fragment_source, NULL);
   aex_gl_es2_CompileShader( fragment_shader);

   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, vertex_shader);
   aex_gl_es2_AttachShader( program, fragment_shader);
   aex_gl_es2_BindAttribLocation( program, 0, "aPos");
   aex_gl_es2_BindAttribLocation( program, 1, "aUV");
   aex_gl_es2_LinkProgram( program);
   aex_gl_es2_UseProgram( program);

   sampler_location = aex_gl_es2_GetUniformLocation( program, "uSampler");
   aex_gl_es2_Uniform1i( sampler_location, 0);

   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0,
                                   quad);
   aex_gl_es2_EnableVertexAttribArray( 1);
   aex_gl_es2_VertexAttribPointer( 1, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0,
                                   uvs);

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_PixelStorei( GL_ES2_UNPACK_ALIGNMENT, 1);

   texel[ 0] = 200;
   texel[ 1] = 100;
   texel[ 2] = 50;
   texel[ 3] = 128;

   aex_gl_es2_GenTextures( 1, &texture);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_MIN_FILTER,
                             GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_MAG_FILTER,
                             GL_ES2_NEAREST);

   /* Premultiply off: texel comes back unchanged. */
   aex_gl_es2_PixelStorei( GL_ES2_UNPACK_PREMULTIPLY_ALPHA_WEBGL, 0);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 1, 1, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, texel);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                          pixels);

   p = &pixels[ (H / 2 * W + W / 2) * 4];
   if( p[ 0] < 190 || p[ 0] > 210 ||
       p[ 1] < 90  || p[ 1] > 110 ||
       p[ 2] < 40  || p[ 2] > 60)
   {
      fprintf( stderr, "premultiply off: got %d,%d,%d, expected 200,100,50\n",
               p[ 0], p[ 1], p[ 2]);
      return( 1);
   }

   /* Premultiply on: RGB scaled by 128/255 (~0.502), alpha unchanged. */
   aex_gl_es2_PixelStorei( GL_ES2_UNPACK_PREMULTIPLY_ALPHA_WEBGL, 1);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 1, 1, 0,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, texel);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                          pixels);

   p = &pixels[ (H / 2 * W + W / 2) * 4];
   if( p[ 0] < 95 || p[ 0] > 105 ||
       p[ 1] < 45 || p[ 1] > 55  ||
       p[ 2] < 20 || p[ 2] > 30)
   {
      fprintf( stderr, "premultiply on: got %d,%d,%d, expected ~100,50,25\n",
               p[ 0], p[ 1], p[ 2]);
      return( 1);
   }
   if( p[ 3] < 120 || p[ 3] > 136)
   {
      fprintf( stderr, "premultiply on: alpha got %d, expected 128\n", p[ 3]);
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

   printf( "headless GLES2 unpack premultiply alpha OK\n");
   return( 0);
}

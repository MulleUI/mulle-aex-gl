#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>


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


static int   check_equal( const char *what,
                          const unsigned char *left,
                          const unsigned char *right)
{
   if( !(left[ 0] | left[ 1] | left[ 2]))
   {
      fprintf( stderr, "%s sampled the background color\n", what);
      return( 1);
   }

   if( left[ 0] == right[ 0] &&
       left[ 1] == right[ 1] &&
       left[ 2] == right[ 2])
      return( 0);

   fprintf( stderr, "%s gave %u,%u,%u but %u,%u,%u\n",
            what,
            (unsigned int) left[ 0],
            (unsigned int) left[ 1],
            (unsigned int) left[ 2],
            (unsigned int) right[ 0],
            (unsigned int) right[ 1],
            (unsigned int) right[ 2]);
   return( 1);
}


static int   check_color( const char *what,
                          const unsigned char *value,
                          int r,
                          int g,
                          int b)
{
   if( value[ 0] == r && value[ 1] == g && value[ 2] == b)
      return( 0);

   fprintf( stderr, "%s gave %u,%u,%u but %u,%u,%u\n",
            what,
            (unsigned int) value[ 0],
            (unsigned int) value[ 1],
            (unsigned int) value[ 2],
            (unsigned int) r,
            (unsigned int) g,
            (unsigned int) b);
   return( 1);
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
      "varying vec2 vUV;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = texture2D( uSampler, vUV);\n"
      "}\n";
   static const float   positions[ 16] =
      { -1.0f, -1.0f,   0.0f, -1.0f,  -1.0f, 1.0f,   0.0f, 1.0f,
         0.0f, -1.0f,   1.0f, -1.0f,   0.0f, 1.0f,   1.0f, 1.0f };
   static const float   uvs[ 16] =
      { 0.5f, 0.5f,   0.5f, 0.5f,   0.5f, 0.5f,   0.5f, 0.5f,
        0.5f, 1.5f,   0.5f, 1.5f,   0.5f, 1.5f,   0.5f, 1.5f };
   static const float   uvs_negative[ 16] =
      { -0.5f, -0.5f,  -0.5f, -0.5f,  -0.5f, -0.5f,  -0.5f, -0.5f,
         0.5f,  0.5f,   0.5f,  0.5f,   0.5f,  0.5f,   0.5f,  0.5f };
   /* All four vertices share the coordinate, so every fragment of the covering
    * quad interpolates to exactly 1.0 -- the texture edge. */
   static const float   uvs_unit[ 16] =
      { 1.0f, 1.0f,   1.0f, 1.0f,   1.0f, 1.0f,   1.0f, 1.0f,
        1.0f, 1.0f,   1.0f, 1.0f,   1.0f, 1.0f,   1.0f, 1.0f };
   static const unsigned char   level0[ 2 * 2 * 3] =
      { 255, 0, 0,     0, 255, 0,
          0, 0, 255,   255, 255, 255 };
   unsigned char   left[ 4];
   unsigned char   right[ 4];
   gl_es2_int      sampler_location;
   gl_es2_uint     fragment_shader;
   gl_es2_uint     program;
   gl_es2_uint     texture;
   gl_es2_uint     vertex_shader;
   int             r;

   r = aex_gl_es2_context_init( 32, 0, 0, 16, 16);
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
   if( sampler_location < 0)
   {
      fprintf( stderr, "uSampler uniform not found\n");
      return( 1);
   }
   aex_gl_es2_Uniform1i( sampler_location, 0);

   aex_gl_es2_PixelStorei( GL_ES2_UNPACK_ALIGNMENT, 1);
   aex_gl_es2_GenTextures( 1, &texture);
   aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, texture);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_MIN_FILTER,
                             GL_ES2_LINEAR);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_MAG_FILTER,
                             GL_ES2_LINEAR);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_WRAP_S,
                             GL_ES2_REPEAT);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_WRAP_T,
                             GL_ES2_REPEAT);
   aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGB, 2, 2, 0,
                          GL_ES2_RGB, GL_ES2_UNSIGNED_BYTE, level0);

   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0,
                                   2,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   positions);
   aex_gl_es2_EnableVertexAttribArray( 1);
   aex_gl_es2_VertexAttribPointer( 1,
                                   2,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   uvs);

   aex_gl_es2_Viewport( 0, 0, 16, 16);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 4, 4);

   aex_gl_es2_ReadPixels( 4, 8, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                           left);
   aex_gl_es2_ReadPixels( 12, 8, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                           right);
   if( check_equal( "t=0.5 vs t=1.5", left, right))
      return( 1);

   /* Negative texture coordinates repeat just like coordinates above 1. */
   aex_gl_es2_VertexAttribPointer( 1,
                                   2,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   uvs_negative);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 4, 4);

   aex_gl_es2_ReadPixels( 4, 8, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                           left);
   aex_gl_es2_ReadPixels( 12, 8, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                           right);
   if( check_equal( "negative uv with linear filter", left, right))
      return( 1);

   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_MIN_FILTER,
                             GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_MAG_FILTER,
                             GL_ES2_NEAREST);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 4, 4);

   aex_gl_es2_ReadPixels( 4, 8, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                           left);
   aex_gl_es2_ReadPixels( 12, 8, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                           right);
   if( check_equal( "negative uv with nearest filter", left, right))
      return( 1);

   /* A coordinate of exactly 1.0 mirrors onto 1.0 itself, which the spec then
    * clamps like CLAMP_TO_EDGE (3.7.6). Without that clamp the texel index
    * comes out one past the last texel of the row and the sampler reads past
    * the texture. Clamped, it lands on the last texel: s = 1 is the rightmost
    * column and t = 1 the last row of the data, which is its all-white corner
    * texel. */
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_WRAP_S,
                             GL_ES2_MIRRORED_REPEAT);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_WRAP_T,
                             GL_ES2_MIRRORED_REPEAT);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_MIN_FILTER,
                             GL_ES2_LINEAR);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_MAG_FILTER,
                             GL_ES2_LINEAR);
   aex_gl_es2_VertexAttribPointer( 1,
                                   2,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   uvs_unit);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 4, 4);

   aex_gl_es2_ReadPixels( 4, 8, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                           left);
   if( check_color( "mirrored repeat at uv 1.0 with linear filter",
                    left, 255, 255, 255))
      return( 1);

   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_MIN_FILTER,
                             GL_ES2_NEAREST);
   aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D,
                             GL_ES2_TEXTURE_MAG_FILTER,
                             GL_ES2_NEAREST);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 4, 4);

   aex_gl_es2_ReadPixels( 4, 8, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                           left);
   if( check_color( "mirrored repeat at uv 1.0 with nearest filter",
                    left, 255, 255, 255))
      return( 1);

   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glGetError reported an error\n");
      return( 1);
   }

   aex_gl_es2_DeleteTextures( 1, &texture);
   aex_gl_es2_DeleteShader( vertex_shader);
   aex_gl_es2_DeleteShader( fragment_shader);
   aex_gl_es2_DeleteProgram( program);

   printf( "headless GLES2 linear repeat OK\n");
   return( 0);
}

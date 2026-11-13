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


static int   check_point_square( const char *what)
{
   unsigned char   pixels[ 64 * 64 * 4];
   int             x;
   int             y;
   int             count;

   aex_gl_es2_ReadPixels( 0, 0, 64, 64, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                          pixels);

   count = 0;
   for( y = 0; y < 64; ++y)
   {
      for( x = 0; x < 64; ++x)
      {
         unsigned char   *pixel = pixels + (y * 64 + x) * 4;

         if( pixel[ 0] > 200)
            ++count;
      }
   }

   if( count < 76 || count > 84)
   {
      fprintf( stderr, "%s drew %d red pixels\n", what, count);
      return( 1);
   }

   if( pixels[ (32 * 64 + 16) * 4 + 0] < 200 ||
       pixels[ (32 * 64 + 48) * 4 + 0] < 200)
   {
      fprintf( stderr, "%s has no red center pixel\n", what);
      return( 1);
   }

   if( pixels[ (32 * 64 + 32) * 4 + 0] > 60)
   {
      fprintf( stderr, "%s has a red pixel between the points\n", what);
      return( 1);
   }

   if( pixels[ (32 * 64 + 16) * 4 + 1] < 80 ||
       pixels[ (32 * 64 + 16) * 4 + 2] < 80 ||
       pixels[ (32 * 64 + 48) * 4 + 1] < 80 ||
       pixels[ (32 * 64 + 48) * 4 + 2] < 80)
   {
      fprintf( stderr, "%s has no point coordinate at the centers\n", what);
      return( 1);
   }

   return( 0);
}


static int   check_single_point( const char *what)
{
   unsigned char   pixels[ 64 * 64 * 4];
   int             x;
   int             y;
   int             count;

   aex_gl_es2_ReadPixels( 0, 0, 64, 64, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                          pixels);

   count = 0;
   for( y = 0; y < 64; ++y)
   {
      for( x = 0; x < 64; ++x)
      {
         if( pixels[ (y * 64 + x) * 4 + 0] > 200)
            ++count;
      }
   }

   if( count != 1)
   {
      fprintf( stderr, "%s drew %d red pixels\n", what, count);
      return( 1);
   }

   return( 0);
}


static int   check_large_point( const char *what)
{
   unsigned char   pixels[ 64 * 64 * 4];
   int             x;
   int             y;
   int             count;

   aex_gl_es2_ReadPixels( 0, 0, 64, 64, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                          pixels);

   count = 0;
   for( y = 0; y < 64; ++y)
   {
      for( x = 0; x < 64; ++x)
      {
         unsigned char   *pixel = pixels + (y * 64 + x) * 4;

         if( pixel[ 0] > 200)
            ++count;
      }
   }

   if( count < 1000 || count > 1048)
   {
      fprintf( stderr, "%s drew %d red pixels\n", what, count);
      return( 1);
   }

   if( pixels[ (44 * 64 + 44) * 4 + 1] < 120)
   {
      fprintf( stderr, "%s lost gl_PointCoord after continuation\n", what);
      return( 1);
   }

   if( pixels[ (20 * 64 + 20) * 4 + 1] > 120)
   {
      fprintf( stderr, "%s has the wrong gl_PointCoord orientation\n", what);
      return( 1);
   }

   return( 0);
}


static int   check_many_points( const char *what)
{
   unsigned char   pixels[ 64 * 64 * 4];
   int             x;
   int             y;
   int             count;

   aex_gl_es2_ReadPixels( 0, 0, 64, 64, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                          pixels);

   count = 0;
   for( y = 0; y < 64; ++y)
   {
      for( x = 0; x < 64; ++x)
      {
         if( pixels[ (y * 64 + x) * 4 + 0] > 200)
            ++count;
      }
   }

   if( count < 360 || count > 440)
   {
      fprintf( stderr, "%s drew %d red pixels\n", what, count);
      return( 1);
   }

   return( 0);
}


int   main( int argc, char *argv[])
{
   static const char   *vertex_source =
      "#version 100\n"
      "attribute vec2 aPos;\n"
      "attribute float aSize;\n"
      "void main()\n"
      "{\n"
      "   gl_PointSize = aSize;\n"
      "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
      "}\n";
   static const char   *fragment_source =
      "#version 100\n"
      "precision mediump float;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = vec4( 1.0, gl_PointCoord.x, gl_PointCoord.y, 1.0);\n"
      "}\n";
   static const float          positions[ 4] = { -0.5f, 0.0f,  0.5f, 0.0f };
   static const float          sizes[ 2] = { 4.0f, 8.0f };
   static const float          large_position[ 2] = { 0.0f, 0.0f };
   static const float          large_size[ 1] = { 32.0f };
   static const float          one_size[ 1] = { 1.0f };
   static const unsigned short indices[ 2] = { 0, 1 };
   static float                many_positions[ 200];
   static float                many_sizes[ 100];
   static unsigned short       many_indices[ 100];
   gl_es2_uint     fragment_shader;
   gl_es2_uint     program;
   gl_es2_uint     vertex_shader;
   int             x;
   int             y;
   int             r;

   r = aex_gl_es2_context_init( 32, 0, 0, 64, 64);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init failed: %d\n", r);
      return( 1);
   }

   for( y = 0; y < 10; ++y)
   {
      for( x = 0; x < 10; ++x)
      {
         many_positions[ (y * 10 + x) * 2 + 0] = -0.8f + 0.17777778f * (float) x;
         many_positions[ (y * 10 + x) * 2 + 1] = -0.8f + 0.17777778f * (float) y;
         many_sizes[ y * 10 + x] = 2.0f;
         many_indices[ y * 10 + x] = (unsigned short)( y * 10 + x);
      }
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
   aex_gl_es2_BindAttribLocation( program, 1, "aSize");
   aex_gl_es2_LinkProgram( program);
   if( check_program( program))
      return( 1);

   aex_gl_es2_UseProgram( program);

   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0,
                                   2,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   positions);

   aex_gl_es2_EnableVertexAttribArray( 1);
   aex_gl_es2_VertexAttribPointer( 1,
                                   1,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   sizes);

   aex_gl_es2_Viewport( 0, 0, 64, 64);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);

   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_POINTS, 0, 2);
   if( check_point_square( "arrayed point"))
      return( 1);

   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawElements( GL_ES2_POINTS, 2, GL_ES2_UNSIGNED_SHORT,
                            indices);
   if( check_point_square( "indexed point"))
      return( 1);

   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_VertexAttribPointer( 0,
                                   2,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   large_position);
   aex_gl_es2_VertexAttribPointer( 1,
                                   1,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   large_size);
   aex_gl_es2_DrawArrays( GL_ES2_POINTS, 0, 1);
   if( check_large_point( "large point"))
      return( 1);

   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_VertexAttribPointer( 1,
                                   1,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   one_size);
   aex_gl_es2_DrawArrays( GL_ES2_POINTS, 0, 1);
   if( check_single_point( "single-pixel point"))
      return( 1);

   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_VertexAttribPointer( 0,
                                   2,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   many_positions);
   aex_gl_es2_VertexAttribPointer( 1,
                                   1,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   many_sizes);
   aex_gl_es2_DrawArrays( GL_ES2_POINTS, 0, 100);
   if( check_many_points( "many points"))
      return( 1);

   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawElements( GL_ES2_POINTS, 100, GL_ES2_UNSIGNED_SHORT,
                            many_indices);
   if( check_many_points( "many indexed points"))
      return( 1);

   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glGetError reported an error\n");
      return( 1);
   }

   aex_gl_es2_DeleteShader( vertex_shader);
   aex_gl_es2_DeleteShader( fragment_shader);
   aex_gl_es2_DeleteProgram( program);

   printf( "headless GLES2 points OK\n");
   return( 0);
}

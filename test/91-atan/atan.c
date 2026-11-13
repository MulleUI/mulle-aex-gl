#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>


#define W 32
#define H 32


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


static void   set1( gl_es2_uint program, const char *name, float a)
{
   aex_gl_es2_Uniform1f( aex_gl_es2_GetUniformLocation( program, name), a);
}


static void   set2( gl_es2_uint program, const char *name, float a, float b)
{
   float   v[ 2] = { a, b };

   aex_gl_es2_Uniform2fv( aex_gl_es2_GetUniformLocation( program, name),
                          1, v);
}


static void   set3( gl_es2_uint program, const char *name,
                    float a, float b, float c)
{
   float   v[ 3] = { a, b, c };

   aex_gl_es2_Uniform3fv( aex_gl_es2_GetUniformLocation( program, name),
                          1, v);
}


static void   set4( gl_es2_uint program, const char *name,
                    float a, float b, float c, float d)
{
   float   v[ 4] = { a, b, c, d };

   aex_gl_es2_Uniform4fv( aex_gl_es2_GetUniformLocation( program, name),
                          1, v);
}


int   main( int argc, char *argv[])
{
   static const char   *vertex_source =
      "#version 100\n"
      "attribute vec2 aPos;\n"
      "void main()\n"
      "{\n"
      "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
      "}\n";
   /* Every (y, x) pair below is either (1, -1) or (-1, -1): atan() must
    * return +3*pi/4 and -3*pi/4. A quadrant-less atan(y/x) returns -pi/4 and
    * +pi/4 instead, so both the sign and the magnitude checks fail.
    *
    * enc() maps those two angles onto (1, 1): sign positive/negative and
    * magnitude beyond 1.5 (pi/4 is 0.785, 3*pi/4 is 2.356.) Taking the min
    * over all eight calls yields white only if every overload is correct. */
   static const char   *fragment_source =
      "#version 100\n"
      "precision mediump float;\n"
      "uniform float uY;\n"
      "uniform float uX;\n"
      "uniform vec2 uY2;\n"
      "uniform vec2 uX2;\n"
      "uniform vec3 uY3;\n"
      "uniform vec3 uX3;\n"
      "uniform vec4 uY4;\n"
      "uniform vec4 uX4;\n"
      "vec4 enc( float a, float b)\n"
      "{\n"
      "   return( vec4( step( 0.0, a), step( 1.5, abs( a)),\n"
      "                 step( 0.0, -b), step( 1.5, abs( b))));\n"
      "}\n"
      "void main()\n"
      "{\n"
      "   vec4 ok = vec4( 1.0, 1.0, 1.0, 1.0);\n"
      "   vec2 v2;\n"
      "   vec3 v3;\n"
      "   vec4 v4;\n"
      "   ok = min( ok, enc( atan( 1.0, -1.0), atan( -1.0, -1.0)));\n"
      "   ok = min( ok, enc( atan( uY, uX), atan( -1.0, uX)));\n"
      "   v2 = atan( vec2( 1.0, -1.0), vec2( -1.0, -1.0));\n"
      "   ok = min( ok, enc( v2.x, v2.y));\n"
      "   v2 = atan( uY2, uX2);\n"
      "   ok = min( ok, enc( v2.x, v2.y));\n"
      "   v3 = atan( vec3( 1.0, -1.0, 1.0), vec3( -1.0, -1.0, -1.0));\n"
      "   ok = min( ok, enc( v3.x, v3.y));\n"
      "   v3 = atan( uY3, uX3);\n"
      "   ok = min( ok, enc( v3.x, v3.y));\n"
      "   v4 = atan( vec4( 1.0, -1.0, 1.0, -1.0), vec4( -1.0, -1.0, -1.0, -1.0));\n"
      "   ok = min( ok, enc( v4.x, v4.y));\n"
      "   v4 = atan( uY4, uX4);\n"
      "   ok = min( ok, enc( v4.x, v4.y));\n"
      "   gl_FragColor = ok;\n"
      "}\n";
   static const float   quad[ 8] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  -1.0f, 1.0f,  1.0f, 1.0f };
   unsigned char   pixel[ 4];
   gl_es2_uint     fragment_shader;
   gl_es2_uint     program;
   gl_es2_uint     vertex_shader;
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

   /* aex-gl resolves uniform locations against the bound program, so bind it
    * before setting uniforms (as the other uniform tests do.) */
   aex_gl_es2_UseProgram( program);
   if( aex_gl_es2_GetUniformLocation( program, "uY") < 0)
   {
      fprintf( stderr, "uniform uY was optimized out\n");
      return( 1);
   }

   set1( program, "uY", 1.0f);
   set1( program, "uX", -1.0f);
   set2( program, "uY2", 1.0f, -1.0f);
   set2( program, "uX2", -1.0f, -1.0f);
   set3( program, "uY3", 1.0f, -1.0f, 1.0f);
   set3( program, "uX3", -1.0f, -1.0f, -1.0f);
   set4( program, "uY4", 1.0f, -1.0f, 1.0f, -1.0f);
   set4( program, "uX4", -1.0f, -1.0f, -1.0f, -1.0f);

   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0,
                                   quad);

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);

   aex_gl_es2_ReadPixels( W / 2, H / 2, 1, 1, GL_ES2_RGBA,
                          GL_ES2_UNSIGNED_BYTE, pixel);

   if( pixel[ 0] != 255 || pixel[ 1] != 255 ||
       pixel[ 2] != 255 || pixel[ 3] != 255)
   {
      fprintf( stderr,
               "atan(y,x) quadrant gave %u,%u,%u,%u, expected 255,255,255,255\n",
               (unsigned int) pixel[ 0], (unsigned int) pixel[ 1],
               (unsigned int) pixel[ 2], (unsigned int) pixel[ 3]);
      return( 1);
   }

   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glGetError reported an error\n");
      return( 1);
   }

   aex_gl_es2_DeleteShader( vertex_shader);
   aex_gl_es2_DeleteShader( fragment_shader);
   aex_gl_es2_DeleteProgram( program);

   printf( "headless GLES2 atan(y,x) quadrant OK\n");
   return( 0);
}

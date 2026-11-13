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
   /* mix(x, y, a) is x * (1 - a) + y * a, so with a = 0.5 the spec answer for
    * the vec4 pair below is (0.25, 0.625, 0.25, 0.875). A fold that reuses the
    * second operand's first component produces (0.25, 0.375, 0.5, 0.625) and
    * is off by 0.25 in three of the four components.
    *
    * M2/M3/M4 are initialized with mix() and are therefore required to be
    * constant expressions, which forces the compile time (eval) path rather
    * than the runtime one. R4 goes through the runtime path with uniforms.
    * Both are compared against the spec answer E4, and the fold is also
    * compared against the runtime result, so a disagreement between the two
    * paths fails regardless of which side is wrong. */
   static const char   *fragment_source =
      "#version 100\n"
      "precision mediump float;\n"
      "const vec2 A2 = vec2( 0.0, 0.25);\n"
      "const vec2 B2 = vec2( 0.5, 1.0);\n"
      "const vec2 E2 = vec2( 0.25, 0.625);\n"
      "const vec3 A3 = vec3( 0.0, 0.25, 0.5);\n"
      "const vec3 B3 = vec3( 0.5, 1.0, 0.0);\n"
      "const vec3 E3 = vec3( 0.25, 0.625, 0.25);\n"
      "const vec4 A4 = vec4( 0.0, 0.25, 0.5, 0.75);\n"
      "const vec4 B4 = vec4( 0.5, 1.0, 0.0, 1.0);\n"
      "const vec4 E4 = vec4( 0.25, 0.625, 0.25, 0.875);\n"
      "const vec2 M2 = mix( A2, B2, 0.5);\n"
      "const vec3 M3 = mix( A3, B3, 0.5);\n"
      "const vec4 M4 = mix( A4, B4, 0.5);\n"
      "uniform vec4 uA4;\n"
      "uniform vec4 uB4;\n"
      "void main()\n"
      "{\n"
      "   vec4 R4 = mix( uA4, uB4, 0.5);\n"
      "   vec4 ok = step( abs( M4 - E4), vec4( 0.01));\n"
      "   ok = min( ok, step( abs( R4 - E4), vec4( 0.01)));\n"
      "   ok = min( ok, step( abs( M4 - R4), vec4( 0.01)));\n"
      "   ok.xyz = min( ok.xyz, step( abs( M3 - E3), vec3( 0.01)));\n"
      "   ok.xy = min( ok.xy, step( abs( M2 - E2), vec2( 0.01)));\n"
      "   gl_FragColor = vec4( ok.xyz, 1.0);\n"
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
   if( aex_gl_es2_GetUniformLocation( program, "uA4") < 0)
   {
      fprintf( stderr, "uniform uA4 was optimized out\n");
      return( 1);
   }

   set4( program, "uA4", 0.0f, 0.25f, 0.5f, 0.75f);
   set4( program, "uB4", 0.5f, 1.0f, 0.0f, 1.0f);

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
               "mix(vec,vec,float) gave %u,%u,%u,%u, expected 255,255,255,255\n",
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

   printf( "headless GLES2 mix(vec,vec,float) constant fold OK\n");
   return( 0);
}

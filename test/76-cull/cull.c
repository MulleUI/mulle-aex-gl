//
//  cull.c -- 76-cull
//  mulle-aex-gl
//
//  Face culling, all six front-face x cull-mode combinations, plus culling
//  disabled. Two non-overlapping triangles are drawn in one call: the left one
//  is counter-clockwise in NDC (window y up), the right one is clockwise, and
//  they are counted separately, so "which winding was kept" is a number and not
//  an impression.
//
//  The first draw of the process is deliberately a culled triangle: the
//  clockwise triangle comes first in the vertex array and the first combination
//  (frontFace CCW, cull BACK) forbids it. That is the shape of a rasterizer bug
//  found through MulleGraphicsWebGLJS test/102-gltf, where a culled triangle was
//  rasterized anyway and left its outline on the canvas; counting whole halves
//  catches both a filled triangle and an outline.
//
//  Expectations are the GLES 2.0 contract, not what the implementation happens
//  to print:
//
//    frontFace CCW, cull BACK    -> CCW (left) drawn, CW culled
//    frontFace CCW, cull FRONT   -> CW (right) drawn, CCW culled
//    frontFace CCW, cull BOTH    -> nothing drawn
//    frontFace CW,  cull BACK    -> CW (right) drawn, CCW culled
//    frontFace CW,  cull FRONT   -> CCW (left) drawn, CW culled
//    frontFace CW,  cull BOTH    -> nothing drawn
//    culling disabled            -> both drawn
//
#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>
#include <string.h>


#define WIDTH   64
#define HEIGHT  64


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


//
// Drawn pixels in the left half (x < 32) and the right half (x >= 32). The
// clear colour is black, the triangle is green, so "lit" is "any colour".
//
static void   count_halves( unsigned char *pixels, int *left, int *right)
{
   int   x;
   int   y;
   int   at;

   *left  = 0;
   *right = 0;
   for( y = 0; y < HEIGHT; y++)
   {
      for( x = 0; x < WIDTH; x++)
      {
         at = (y * WIDTH + x) * 4;
         if( ! (pixels[ at] || pixels[ at + 1] || pixels[ at + 2]))
            continue;
         if( x < WIDTH / 2)
            (*left)++;
         else
            (*right)++;
      }
   }
}


struct combination
{
   const char   *front_face;
   const char   *cull_face;
   gl_es2_enum  front_mode;
   gl_es2_enum  cull_mode;
   int          expect_left;
   int          expect_right;
};


int   main( int argc, char *argv[])
{
   static const char   *vertex_source =
      "#version 100\n"
      "attribute vec2 aPos;\n"
      "void main()\n"
      "{\n"
      "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
      "}\n";
   static const char   *fragment_source =
      "#version 100\n"
      "precision mediump float;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = vec4( 0.0, 1.0, 0.0, 1.0);\n"
      "}\n";
   //
   // Clockwise (right) triangle first, counter-clockwise (left) second. Winding
   // here is the NDC, window-y-up winding that GL defines facing by.
   //
   static const float   vertices[ 12] =
   {
      0.5f,  0.8f,   0.9f, -0.9f,   0.1f, -0.9f,     // clockwise, right half
     -0.9f, -0.9f,  -0.1f, -0.9f,  -0.5f,  0.8f      // counter-clockwise, left
   };
   static const struct combination   combinations[] =
   {
      { "ccw", "back",  GL_ES2_CCW, GL_ES2_BACK,           1, 0 },
      { "ccw", "front", GL_ES2_CCW, GL_ES2_FRONT,          0, 1 },
      { "ccw", "both",  GL_ES2_CCW, GL_ES2_FRONT_AND_BACK, 0, 0 },
      { "cw",  "back",  GL_ES2_CW,  GL_ES2_BACK,           0, 1 },
      { "cw",  "front", GL_ES2_CW,  GL_ES2_FRONT,          1, 0 },
      { "cw",  "both",  GL_ES2_CW,  GL_ES2_FRONT_AND_BACK, 0, 0 }
   };
   unsigned char   pixels[ WIDTH * HEIGHT * 4];
   gl_es2_uint     fragment_shader;
   gl_es2_uint     program;
   gl_es2_uint     vertex_shader;
   const struct combination   *combination;
   int             failed;
   int             left;
   int             right;
   int             i;
   int             r;

   r = aex_gl_es2_context_init( 32, 0, 0, WIDTH, HEIGHT);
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

   aex_gl_es2_UseProgram( program);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0,
                                   2,
                                   GL_ES2_FLOAT,
                                   GL_ES2_FALSE,
                                   0,
                                   vertices);
   aex_gl_es2_Viewport( 0, 0, WIDTH, HEIGHT);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);

   failed = 0;
   for( i = 0; i < (int) (sizeof( combinations) / sizeof( combinations[ 0])); i++)
   {
      combination = &combinations[ i];

      aex_gl_es2_Enable( GL_ES2_CULL_FACE);
      aex_gl_es2_FrontFace( combination->front_mode);
      aex_gl_es2_CullFace( combination->cull_mode);

      aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
      aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 6);
      aex_gl_es2_ReadPixels( 0, 0, WIDTH, HEIGHT, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                             pixels);
      count_halves( pixels, &left, &right);

      printf( "frontface=%s cull=%s left=%d right=%d\n",
              combination->front_face,
              combination->cull_face,
              left,
              right);

      if( (!! left != combination->expect_left) ||
          (!! right != combination->expect_right))
      {
         fprintf( stderr, "frontface=%s cull=%s: expected left=%d right=%d\n",
                  combination->front_face, combination->cull_face,
                  combination->expect_left ? 1 : 0,
                  combination->expect_right ? 1 : 0);
         failed = 1;
      }

      //
      // The very first draw of this process goes through this branch: front
      // face CCW, culling BACK, so the clockwise triangle that comes first in
      // the vertex array is the culled one. A rasterizer that draws it anyway
      // leaves an outline, which is counted here.
      //
      if( ! i && right)
      {
         fprintf( stderr, "the first draw rasterized a culled triangle: %d pixels\n",
                  right);
         failed = 1;
      }
   }

   aex_gl_es2_Disable( GL_ES2_CULL_FACE);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 6);
   aex_gl_es2_ReadPixels( 0, 0, WIDTH, HEIGHT, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE,
                          pixels);
   count_halves( pixels, &left, &right);

   printf( "culling=disabled left=%d right=%d\n", left, right);

   if( ! left || ! right)
   {
      fprintf( stderr, "culling=disabled: expected both triangles, got left=%d right=%d\n",
               left, right);
      failed = 1;
   }

   if( aex_gl_es2_GetError() != GL_ES2_NO_ERROR)
   {
      fprintf( stderr, "glGetError reported an error\n");
      failed = 1;
   }

   aex_gl_es2_DeleteShader( vertex_shader);
   aex_gl_es2_DeleteShader( fragment_shader);
   aex_gl_es2_DeleteProgram( program);

   if( failed)
      return( 1);

   printf( "headless GLES2 culling OK\n");
   return( 0);
}

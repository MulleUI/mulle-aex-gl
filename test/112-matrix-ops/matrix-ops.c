/* Matrix component access: reading a matrix column, swizzling it, and storing
 * into it.
 *
 * A matrix is not a vector in this implementation: its columns are not
 * contiguous registers that a component selection could alias, so a matrix
 * subscript is register-*indirect* (the registers it names hold the numbers of
 * the registers holding the column's components, which are only known once the
 * column index is evaluated) and a component selection over such a subscript
 * stays indirect as well. Storing into a column therefore has to follow that
 * indirection per component. A ramp matrix makes all of that observable: the
 * element at index k is (k+1)/16, so a component that comes out as the byte
 * round(16(k+1)*255/16) names the element it was read from.
 *
 * Every case below is here because one of these paths was broken at some point;
 * the expected pixel is the value the shader must produce.
 *
 * Output policy: one line on stdout on success, so the golden catches a
 * silent no-op; diagnostics and the per-case failures go to stderr. A failure
 * also prints to stdout, which mismatches the golden, and exits nonzero.
 */

#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>
#include <string.h>


#define SIZE   16


static const char   *vertex_source =
   "#version 100\n"
   "attribute vec2 aPos;\n"
   "void main( void)\n"
   "{\n"
   "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
   "}\n";


/* Element k of each matrix is (k+1)/16. */
static const char   *ramp_defs =
   "const highp mat4 m4 = mat4( 0.0625, 0.125, 0.1875, 0.25,"
                                "0.3125, 0.375, 0.4375, 0.5,"
                                "0.5625, 0.625, 0.6875, 0.75,"
                                "0.8125, 0.875, 0.9375, 1.0);\n"
   "const highp mat3 m3 = mat3( 0.0625, 0.125, 0.1875,"
                                "0.25, 0.3125, 0.375,"
                                "0.4375, 0.5, 0.5625);\n"
   "const highp mat2 m2 = mat2( 0.0625, 0.125, 0.1875, 0.25);\n";


static int   render_fragment( const char *body, unsigned char *pixel)
{
   static const char   *prefix = "precision highp float;\n";
   char                source[ 2048];
   const char         *source_ptr = source;
   gl_es2_uint         vertex_shader;
   gl_es2_uint         fragment_shader;
   gl_es2_uint         program;
   gl_es2_int          status;
   float               positions[ 8];

   snprintf( source, sizeof( source), "%s%s%s", prefix, ramp_defs, body);

   vertex_shader = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( vertex_shader, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( vertex_shader);

   fragment_shader = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( fragment_shader, 1, &source_ptr, NULL);
   aex_gl_es2_CompileShader( fragment_shader);

   status = 0;
   aex_gl_es2_GetShaderiv( fragment_shader, GL_ES2_COMPILE_STATUS, &status);
   if( ! status)
   {
      char             log[ 512];
      gl_es2_sizei     length = 0;

      aex_gl_es2_GetShaderInfoLog( fragment_shader, sizeof( log), &length, log);
      log[ length < sizeof( log) ? length : sizeof( log) - 1] = 0;
      fprintf( stderr, "compile failed:\n%s", log);
      aex_gl_es2_DeleteShader( vertex_shader);
      aex_gl_es2_DeleteShader( fragment_shader);
      return( 1);
   }

   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, vertex_shader);
   aex_gl_es2_AttachShader( program, fragment_shader);
   aex_gl_es2_BindAttribLocation( program, 0, "aPos");
   aex_gl_es2_LinkProgram( program);
   aex_gl_es2_DeleteShader( vertex_shader);
   aex_gl_es2_DeleteShader( fragment_shader);

   status = 0;
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   if( ! status)
   {
      fprintf( stderr, "link failed\n");
      aex_gl_es2_DeleteProgram( program);
      return( 1);
   }

   positions[ 0] = -1.0f;
   positions[ 1] = -1.0f;
   positions[ 2] =  1.0f;
   positions[ 3] = -1.0f;
   positions[ 4] = -1.0f;
   positions[ 5] =  1.0f;
   positions[ 6] =  1.0f;
   positions[ 7] =  1.0f;

   aex_gl_es2_UseProgram( program);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, positions);

   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);

   aex_gl_es2_ReadPixels( SIZE / 2, SIZE / 2, 1, 1,
                          GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);
   aex_gl_es2_DeleteProgram( program);
   return( 0);
}


struct probe_case
{
   const char      *name_;
   const char      *body_;
   unsigned char   expected_[ 4];
};


/* ramp(k) is the byte an element with index k of the ramp matrix comes out as, with
 * ramp(-1) == 0.0f and ramp(-2) == 1.0f for the cases that fill a component by hand.
 * Element k is (k+1)/16, so the byte is round((k+1) * 255 / 16); the arithmetic is
 * done in integers so that the expression is a compile-time constant, because these
 * are static initializers and not every C compiler folds round() into one. */
#define RAMP(k)     (unsigned char) ((((k) + 1) * 255 + 8) / 16)
#define ONE         255
#define ZERO        0


static struct probe_case   probe_cases[] =
{
   { "read m4[0]",              "void main( void) { gl_FragColor = m4[0]; }\n",
      { RAMP(0), RAMP(1), RAMP(2), RAMP(3) } },
   { "read m4[1]",              "void main( void) { gl_FragColor = m4[1]; }\n",
      { RAMP(4), RAMP(5), RAMP(6), RAMP(7) } },
   { "swizzle m4[1].yzw",       "void main( void) { gl_FragColor = vec4( m4[1].yzw, 1.0); }\n",
      { RAMP(5), RAMP(6), RAMP(7), ONE } },
   { "components m4[1].y .z .w",
     "void main( void) { gl_FragColor = vec4( m4[1].y, m4[1].z, m4[1].w, 1.0); }\n",
      { RAMP(5), RAMP(6), RAMP(7), ONE } },
   { "swizzles of two columns",
     "void main( void) { gl_FragColor = vec4( m4[1].xy, m4[2].xy); }\n",
      { RAMP(4), RAMP(5), RAMP(8), RAMP(9) } },
   { "reordered m4[3].wxy",     "void main( void) { gl_FragColor = vec4( m4[3].wxy, 1.0); }\n",
      { RAMP(15), RAMP(12), RAMP(13), ONE } },
   { "components of three columns",
     "void main( void) { gl_FragColor = vec4( m4[1].x, m4[1].w, m4[2].y, m4[3].z); }\n",
      { RAMP(4), RAMP(7), RAMP(9), RAMP(14) } },
   { "single component m4[2].z",
     "void main( void) { gl_FragColor = vec4( m4[2].z, 0.0, 0.0, 1.0); }\n",
      { RAMP(10), ZERO, ZERO, ONE } },
   { "read m3[1]",              "void main( void) { gl_FragColor = vec4( m3[1], 1.0); }\n",
      { RAMP(3), RAMP(4), RAMP(5), ONE } },
   { "swizzle m3[1].yz",
     "void main( void) { gl_FragColor = vec4( m3[1].yz, 0.0, 1.0); }\n",
      { RAMP(4), RAMP(5), ZERO, ONE } },
   { "read m2[1]",              "void main( void) { gl_FragColor = vec4( m2[1], 0.0, 1.0); }\n",
      { RAMP(2), RAMP(3), ZERO, ONE } },
   { "swizzle m2[1].xy",
     "void main( void) { gl_FragColor = vec4( m2[1].xy, 0.0, 1.0); }\n",
      { RAMP(2), RAMP(3), ZERO, ONE } },
   { "components of two mat2 columns",
     "void main( void) { gl_FragColor = vec4( m2[0].x, m2[1].y, 0.0, 1.0); }\n",
      { RAMP(0), RAMP(3), ZERO, ONE } },
   /* The conditions are deliberately not constants: a constant would let the
      compiler fold the conditional away and the branch would not be exercised. */
   { "conditional over column swizzles",
     "void main( void)\n"
     "{\n"
     "   bool c = gl_FragCoord.x > 0.0;\n"
     "   vec2 v = c ? m4[1].xy : m4[2].xy;\n"
     "   gl_FragColor = vec4( v, 0.0, 1.0);\n"
     "}\n",
      { RAMP(4), RAMP(5), ZERO, ONE } },
   { "conditional over vector swizzles",
     "void main( void)\n"
     "{\n"
     "   bool c = gl_FragCoord.x > 0.0;\n"
     "   vec3 a = vec3( 0.1, 0.2, 0.3);\n"
     "   vec2 v = c ? a.xy : a.yz;\n"
     "   gl_FragColor = vec4( v, 0.0, 1.0);\n"
     "}\n",
      { 26, 51, ZERO, ONE } },
   { "subscribed columns m3[1][2] ..",
     "void main( void) { gl_FragColor = vec4( m3[1][2], m3[2][1], m3[0][0], 1.0); }\n",
      { RAMP(5), RAMP(7), RAMP(0), ONE } },
   /* (5,6,7)/16 * 0.5 == (5,6,7)/32 */
   { "arithmetic on m4[1].xyz",
     "void main( void) { gl_FragColor = vec4( m4[1].xyz * 0.5, 1.0); }\n",
      { 40, 48, 56, ONE } },
   /* (5+9,6+10,7+11)/16 * 0.5 == (7,8,9)/16, i.e. the same as the ramp at 6..8 */
   { "sum of two column swizzles",
     "void main( void) { gl_FragColor = vec4( (m4[1].xyz + m4[2].xyz) * 0.5, 1.0); }\n",
      { RAMP(6), RAMP(7), RAMP(8), ONE } },
   /* (1+5+9+13, 2+6+10+14, 3+7+11+15)/16 * 0.25 == (7,8,9)/16 as well */
   { "sum of four column swizzles",
     "void main( void)\n"
     "{\n"
     "   vec3 s = m4[0].xyz + m4[1].xyz + m4[2].xyz + m4[3].xyz;\n"
     "   gl_FragColor = vec4( s * 0.25, 1.0);\n"
     "}\n",
      { RAMP(6), RAMP(7), RAMP(8), ONE } },

   /* Arithmetic on whole matrices, read back from the third column: with the
      operand counts saying "columns" rather than "elements" only the first
      four registers - the first column - would have been computed. */
   { "matrix addition",
     "void main( void)\n"
     "{\n"
     "   highp mat4 a = mat4( 0.0);\n"
     "   highp mat4 b = mat4( 0.0);\n"
     "   a[2] = vec4( 0.2, 0.4, 0.6, 0.1);\n"
     "   b[2] = vec4( 0.4, 0.2, 0.0, 0.1);\n"
     "   highp mat4 c = a + b;\n"
     "   gl_FragColor = c[2];\n"
     "}\n",
      { 153, 153, 153, 51 } },
   { "matrix subtraction",
     "void main( void)\n"
     "{\n"
     "   highp mat4 a = mat4( 0.0);\n"
     "   highp mat4 b = mat4( 0.0);\n"
     "   a[2] = vec4( 0.6, 0.6, 0.8, 0.2);\n"
     "   b[2] = vec4( 0.4, 0.2, 0.2, 0.1);\n"
     "   highp mat4 c = a - b;\n"
     "   gl_FragColor = c[2];\n"
     "}\n",
      { 51, 102, 153, 26 } },
   { "matrix divided by a scalar",
     "void main( void)\n"
     "{\n"
     "   highp mat4 a = mat4( 0.0);\n"
     "   a[2] = vec4( 0.8, 0.4, 1.0, 0.4);\n"
     "   gl_FragColor = (a / 2.0)[2];\n"
     "}\n",
      { 102, 51, 128, 51 } },

   /* stores into a matrix column */
   { "store t[1], read t[1]",
     "void main( void)\n"
     "{\n"
     "   highp mat4 t;\n"
     "   t[0] = vec4( 1.0);\n"
     "   t[1] = vec4( 0.5, 0.6, 0.7, 0.8);\n"
     "   t[2] = vec4( 1.0);\n"
     "   t[3] = vec4( 1.0);\n"
     "   gl_FragColor = t[1];\n"
     "}\n",
      { 128, 153, 179, 204 } },
   { "store t[1], read t[1].x",
     "void main( void)\n"
     "{\n"
     "   highp mat4 t;\n"
     "   t[0] = vec4( 1.0);\n"
     "   t[1] = vec4( 0.5, 0.6, 0.7, 0.8);\n"
     "   t[2] = vec4( 1.0);\n"
     "   t[3] = vec4( 1.0);\n"
     "   gl_FragColor = vec4( t[1].x, t[0].x, t[2].x, t[3].x);\n"
     "}\n",
      { 128, ONE, ONE, ONE } },
   { "store every column, read diagonal",
     "void main( void)\n"
     "{\n"
     "   highp mat4 t;\n"
     "   t[0] = vec4( 0.1, 0.0, 0.0, 0.0);\n"
     "   t[1] = vec4( 0.0, 0.2, 0.0, 0.0);\n"
     "   t[2] = vec4( 0.0, 0.0, 0.3, 0.0);\n"
     "   t[3] = vec4( 0.0, 0.0, 0.0, 0.4);\n"
     "   gl_FragColor = vec4( t[0].x, t[1].y, t[2].z, t[3].w);\n"
     "}\n",
      { 26, 51, 77, 102 } },
   { "store t[j] in a loop, read t[2]",
     "void main( void)\n"
     "{\n"
     "   highp mat4 t;\n"
     "   for (int j = 0; j < 4; ++j) {\n"
     "      t[j] = vec4( float( j) * 0.25);\n"
     "   }\n"
     "   gl_FragColor = t[2];\n"
     "}\n",
      { 128, 128, 128, 128 } },
   { "store swizzle t[1].zw",
     "void main( void)\n"
     "{\n"
     "   highp mat4 t;\n"
     "   t[0] = vec4( 0.0);\n"
     "   t[1] = vec4( 0.0);\n"
     "   t[2] = vec4( 0.0);\n"
     "   t[3] = vec4( 0.0);\n"
     "   t[1].zw = vec2( 0.5, 0.75);\n"
     "   gl_FragColor = t[1];\n"
     "}\n",
      { ZERO, ZERO, 128, 191 } },
   { "store columns from columns",
     "void main( void)\n"
     "{\n"
     "   highp mat4 a;\n"
     "   highp mat4 b;\n"
     "   a[0] = vec4( 0.1);\n"
     "   a[1] = vec4( 0.2);\n"
     "   a[2] = vec4( 0.3);\n"
     "   a[3] = vec4( 0.4);\n"
     "   b[0] = a[3];\n"
     "   b[1] = a[2];\n"
     "   b[2] = a[1];\n"
     "   b[3] = a[0];\n"
     "   gl_FragColor = vec4( b[0].x, b[1].x, b[2].x, b[3].x);\n"
     "}\n",
      { 102, 77, 51, 26 } },
   { "store m2[1] and m3[2]",
     "void main( void)\n"
     "{\n"
     "   highp mat2 u;\n"
     "   highp mat3 w;\n"
     "   u[0] = vec2( 0.1, 0.2);\n"
     "   u[1] = vec2( 0.3, 0.4);\n"
     "   w[0] = vec3( 0.1);\n"
     "   w[1] = vec3( 0.2);\n"
     "   w[2] = vec3( 0.3, 0.4, 0.5);\n"
     "   gl_FragColor = vec4( u[1], w[2].x, w[2].z);\n"
     "}\n",
      { 77, 102, 77, 128 } }
};


int   main( int argc, char *argv[])
{
   size_t          i;
   size_t          failures;
   unsigned char   pixel[ 4];

   if( aex_gl_es2_context_init( 32, 8, 32, SIZE, SIZE))
   {
      fprintf( stderr, "aex_gl_es2_context_init failed\n");
      return( 1);
   }

   aex_gl_es2_PixelStorei( GL_ES2_PACK_ALIGNMENT, 1);
   aex_gl_es2_Viewport( 0, 0, SIZE, SIZE);

   failures = 0;
   for( i = 0; i < sizeof( probe_cases) / sizeof( *probe_cases); ++i)
   {
      struct probe_case   *c = &probe_cases[ i];

      if( argc > 1 && ! strstr( c->name_, argv[ 1]))
         continue;

      pixel[ 0] = pixel[ 1] = pixel[ 2] = pixel[ 3] = 0;
      if( render_fragment( c->body_, pixel))
      {
         ++failures;
         continue;
      }
      if( memcmp( pixel, c->expected_, 4))
      {
         ++failures;
         fprintf( stderr, "%-32s got %3u,%3u,%3u,%3u   expected %3u,%3u,%3u,%3u\n",
                  c->name_,
                  (unsigned int) pixel[ 0], (unsigned int) pixel[ 1],
                  (unsigned int) pixel[ 2], (unsigned int) pixel[ 3],
                  (unsigned int) c->expected_[ 0], (unsigned int) c->expected_[ 1],
                  (unsigned int) c->expected_[ 2], (unsigned int) c->expected_[ 3]);
      }
   }

   if( failures)
   {
      fprintf( stderr, "%zu cases failed\n", failures);
      printf( "matrix-ops: FAILED\n");
      return( 1);
   }

   printf( "headless GLES2 matrix component access OK\n");
   return( 0);
}

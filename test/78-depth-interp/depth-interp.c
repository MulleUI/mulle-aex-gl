/* Regression test for interpolated depth.
 *
 * A full-screen quad whose z varies from the near plane (bottom) to the far
 * plane (top) is drawn with GL_ALWAYS. The window depth is then read back as
 * a fraction of the 32 bit depth range and compared against the expected
 * linear ramp, and a constant-depth probe draws a second quad to confirm the
 * depth test sees those stored values.
 *
 * The 32 bit z-buffer is the interesting case: its full range does not fit in
 * a signed 32 bit int, so an implementation that interpolates the z value in
 * signed space stores the far plane (0xffffffff) as the near plane and gets a
 * plane that is constant instead of ramping. This test pins both the readback
 * (which must honor its x/y arguments) and the comparison.
 */
#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>


static const char   *vertex_source =
   "#version 100\n"
   "attribute vec4 aPos;\n"
   "void main() { gl_Position = aPos; }\n";

static const char   *solid_frag_source =
   "#version 100\n"
   "precision mediump float;\n"
   "void main() { gl_FragColor = vec4( 1.0, 1.0, 1.0, 1.0); }\n";


static gl_es2_uint   vs, fs, prog;


static void   probe_color( const char *label)
{
   /* Full-screen quad at window depth 0.75 with LEQUAL and no write. */
   static const float   probe[ 16] =
      { -1.0f, -1.0f, 0.5f, 1.0f,
        -1.0f,  1.0f, 0.5f, 1.0f,
         1.0f, -1.0f, 0.5f, 1.0f,
         1.0f,  1.0f, 0.5f, 1.0f };
   unsigned char    px[ 4];
   int              y;

   /* Clear the color buffer but keep the depth we are testing against. */
   aex_gl_es2_DepthMask( GL_ES2_FALSE);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);

   aex_gl_es2_DepthFunc( GL_ES2_LEQUAL);
   aex_gl_es2_VertexAttribPointer( 0, 4, GL_ES2_FLOAT, GL_ES2_FALSE, 0, probe);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);

   printf( "%s (probe window depth 0.75):\n", label);
   for( y = 0; y <= 56; y += 8)
   {
      aex_gl_es2_ReadPixels( 32, y, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, px);
      printf( "  y=%2d -> %s\n", y, px[ 0] ? "PASS" : "fail");
   }
   aex_gl_es2_DepthMask( GL_ES2_TRUE);
}


int   main( int argc, char *argv[])
{
   /* z ramps with y: window depth 0 at the bottom, 1 at the top. */
   static const float   ramp[ 16] =
      { -1.0f, -1.0f, -1.0f, 1.0f,
        -1.0f,  1.0f,  1.0f, 1.0f,
         1.0f, -1.0f, -1.0f, 1.0f,
         1.0f,  1.0f,  1.0f, 1.0f };
   gl_es2_uint      d;
   int              y;

   aex_gl_es2_context_init( 32, 0, 32, 64, 64);

   vs = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( vs, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( vs);
   fs = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( fs, 1, &solid_frag_source, NULL);
   aex_gl_es2_CompileShader( fs);
   prog = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( prog, vs);
   aex_gl_es2_AttachShader( prog, fs);
   aex_gl_es2_BindAttribLocation( prog, 0, "aPos");
   aex_gl_es2_LinkProgram( prog);
   aex_gl_es2_UseProgram( prog);

   aex_gl_es2_Viewport( 0, 0, 64, 64);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_Enable( GL_ES2_DEPTH_TEST);
   aex_gl_es2_DepthMask( GL_ES2_TRUE);

   aex_gl_es2_ClearDepthf( 0.0f);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT);

   /* Baseline: depth is 0 everywhere, the 0.75 probe must fail everywhere. */
   probe_color( "baseline: depth cleared to 0");

   aex_gl_es2_DepthFunc( GL_ES2_ALWAYS);
   aex_gl_es2_VertexAttribPointer( 0, 4, GL_ES2_FLOAT, GL_ES2_FALSE, 0, ramp);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLE_STRIP, 0, 4);

   printf( "stored depth as fraction of max, column x=32 (expect ~y/64):\n");
   for( y = 0; y <= 56; y += 8)
   {
      aex_gl_es2_ReadPixels( 32, y, 1, 1, GL_ES2_DEPTH_COMPONENT, GL_ES2_UNSIGNED_INT, &d);
      printf( "  y=%2d -> %.4f\n", y, (double)d / 4294967295.0);
   }

   probe_color( "after ramp write");
   printf( "glGetError = 0x%x\n", (unsigned) aex_gl_es2_GetError());
   return( 0);
}

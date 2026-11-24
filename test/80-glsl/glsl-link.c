/* The link-time rules that apply to the variables a vertex and a fragment
 * shader share.
 *
 * These are the rules deqp's linkage group checks and that used to be missed,
 * because the only cross-shader comparison was the register-allocation one
 * behind sl_are_variables_compatible(), which sees the shape of a type but not
 * its precision qualifier:
 *
 *   - a uniform declared in both shaders must be declared the same in both,
 *     precision included (GLSL ES 1.00 4.3.5). A declaration that names no
 *     precision qualifier takes the default of its stage, so "uniform mediump
 *     vec4 u;" in the vertex shader and "uniform vec4 u;" under a fragment
 *     shader's "precision mediump float;" are the same declaration (4.5.3);
 *   - a varying the fragment shader declares must also be declared in the
 *     vertex shader if the fragment shader statically uses it (4.5.3), while an
 *     unused one may be declared on one side only.
 *
 * The counterparts that must keep linking are here too, so a stricter check
 * cannot pass by rejecting everything: identical uniforms link, a varying may
 * be declared at different precisions in the two shaders and still link, and an
 * explicitly spelled and an inherited precision of the same value match.
 *
 * Output policy: one line on stdout (no golden otherwise), diagnostics on
 * stderr.
 */

#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>
#include <string.h>


#define LOG_SIZE   4096


static int   check( int condition, const char *message)
{
   if( condition)
      return( 0);

   fprintf( stderr, "FAILED: %s\n", message);
   return( 1);
}


/* Returns the compiled shader, or 0 if it did not compile (the diagnostics go
 * to stderr through the info log). */
static gl_es2_uint   compile( int type, const char *source)
{
   gl_es2_uint    shader;
   gl_es2_int     status;
   char           log[ LOG_SIZE];

   shader = aex_gl_es2_CreateShader( type);
   aex_gl_es2_ShaderSource( shader, 1, &source, NULL);
   aex_gl_es2_CompileShader( shader);

   status = 0;
   aex_gl_es2_GetShaderiv( shader, GL_ES2_COMPILE_STATUS, &status);
   if( ! status)
   {
      aex_gl_es2_GetShaderInfoLog( shader, sizeof( log), NULL, log);
      fprintf( stderr, "shader did not compile:\n%s\n", log);
      return( 0);
   }
   return( shader);
}


/* Links a vertex and a fragment shader. Returns the program and reports the
 * link status through *linked; an unlinked program is still returned so that
 * its info log can be read (and it is a caller's job to delete it). */
static gl_es2_uint   link_pair( const char *vertex_source,
                                const char *fragment_source,
                                int *linked)
{
   gl_es2_uint    vertex;
   gl_es2_uint    fragment;
   gl_es2_uint    program;
   gl_es2_int     status;

   vertex = compile( GL_ES2_VERTEX_SHADER, vertex_source);
   if( ! vertex)
      return( 0);
   fragment = compile( GL_ES2_FRAGMENT_SHADER, fragment_source);
   if( ! fragment)
   {
      aex_gl_es2_DeleteShader( vertex);
      return( 0);
   }

   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, vertex);
   aex_gl_es2_AttachShader( program, fragment);
   aex_gl_es2_LinkProgram( program);

   aex_gl_es2_DeleteShader( vertex);
   aex_gl_es2_DeleteShader( fragment);

   status = 0;
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   *linked = !! status;
   return( program);
}


/* The shader bodies below: a struct with one float field whose precision, and a
 * varying that is either used or not, are the only things that change. */
#define VERTEX( field, body)                                                   \
   "struct S { " field " float a; };\n"                                       \
   "uniform S val;\n"                                                         \
   "varying mediump float res;\n"                                             \
   "void main( void)\n"                                                       \
   "{\n" body "\n" "   gl_Position = vec4( 0.0);\n"                         \
   "}\n"

#define FRAGMENT( field, body)                                                 \
   "precision mediump float;\n"                                               \
   "struct S { " field " float a; };\n"                                       \
   "uniform S val;\n"                                                         \
   "varying mediump float res;\n"                                             \
   "void main( void)\n"                                                       \
   "{\n" body "\n" "   gl_FragColor = vec4( 1.0);\n"                       \
   "}\n"


int   main( void)
{
   gl_es2_uint    program;
   int            linked;
   int            failed;
   char           log[ LOG_SIZE];

   if( aex_gl_es2_context_init( 32, 16, 32, 64, 64))
   {
      fprintf( stderr, "aex_gl_es2_context_init failed\n");
      return( 1);
   }

   failed = 0;

   /* The same uniform struct at a different precision must not link. */
   program = link_pair( VERTEX( "highp", "   res = val.a;"),
                        FRAGMENT( "mediump", "   res = val.a;"),
                        &linked);
   failed |= check( program && ! linked,
                    "precision conflict does not link");
   if( program)
   {
      log[ 0] = 0;
      aex_gl_es2_GetProgramInfoLog( program, sizeof( log), NULL, log);
      failed |= check( log[ 0] != 0, "importent link gets an info log");
      aex_gl_es2_DeleteProgram( program);
   }

   /* An implicit precision counts too: the fragment side's default is mediump,
    * the vertex side says lowp. */
   program = link_pair( VERTEX( "lowp", "   res = val.a;"),
                        FRAGMENT( "", "   res = val.a;"),
                        &linked);
   failed |= check( program && ! linked,
                    "implicit precision conflict does not link");
   if( program)
      aex_gl_es2_DeleteProgram( program);

   /* Identical declarations link. */
   program = link_pair( VERTEX( "mediump", "   res = val.a;"),
                        FRAGMENT( "mediump", "   res = val.a;"),
                        &linked);
   failed |= check( program && linked,
                    "identical uniforms link");
   if( program)
      aex_gl_es2_DeleteProgram( program);

   /* A precision one shader spells out and the other inherits from its stage's
    * default is still the same precision: the fragment shader's
    * "precision mediump float;" makes "uniform vec4 u;" a mediump vec4, which
    * is what the vertex shader spells out, so they link (4.5.3; deqp's
    * indexing.varying_array.*_dynamic_loop_write_dynamic_loop_read relies on
    * the same rule for a uniform int behind "precision mediump int;"). */
   program = link_pair(
      "uniform mediump vec4 u;\n"
      "void main( void)\n"
      "{\n"
      "   gl_Position = u;\n"
      "}\n",
      "precision mediump float;\n"
      "uniform vec4 u;\n"
      "void main( void)\n"
      "{\n"
      "   gl_FragColor = u;\n"
      "}\n",
      &linked);
   failed |= check( program && linked,
                     "uniform with an inherited equal precision links");
   if( program)
      aex_gl_es2_DeleteProgram( program);

   /* And an inherited precision that differs from the spelled out one is a
    * conflict like any other. */
   program = link_pair(
      "uniform highp vec4 u;\n"
      "void main( void)\n"
      "{\n"
      "   gl_Position = u;\n"
      "}\n",
      "precision mediump float;\n"
      "uniform vec4 u;\n"
      "void main( void)\n"
      "{\n"
      "   gl_FragColor = u;\n"
      "}\n",
      &linked);
   failed |= check( program && ! linked,
                     "uniform with an inherited differing precision does not link");
   if( program)
      aex_gl_es2_DeleteProgram( program);

   /* A varying that the fragment shader uses but the vertex shader does not
    * declare is a link error. */
   program = link_pair(
      "void main( void)\n"
      "{\n"
      "   gl_Position = vec4( 0.0);\n"
      "}\n",
      "precision mediump float;\n"
      "varying mediump float var;\n"
      "void main( void)\n"
      "{\n"
      "   gl_FragColor = vec4( var);\n"
      "}\n",
      &linked);
   failed |= check( program && ! linked,
                    "varying used in fragment but not declared in vertex does not link");
   if( program)
      aex_gl_es2_DeleteProgram( program);

   /* The same varying, unused, is allowed (deqp linkage.varying_1). */
   program = link_pair(
      "void main( void)\n"
      "{\n"
      "   gl_Position = vec4( 0.0);\n"
      "}\n",
      "precision mediump float;\n"
      "varying mediump float var;\n"
      "void main( void)\n"
      "{\n"
      "   gl_FragColor = vec4( 1.0);\n"
      "}\n",
      &linked);
   failed |= check( program && linked,
                    "unused fragment-only varying links");
   if( program)
      aex_gl_es2_DeleteProgram( program);

   /* A varying declared in both shaders at different precisions still links
    * (deqp linkage.varying_differing_precision_*); the uniform rule above must
    * not leak into the varying namespace. */
   program = link_pair(
      "varying lowp float var;\n"
      "void main( void)\n"
      "{\n"
      "   var = 1.0;\n"
      "   gl_Position = vec4( 0.0);\n"
      "}\n",
      "precision mediump float;\n"
      "varying mediump float var;\n"
      "void main( void)\n"
      "{\n"
      "   gl_FragColor = vec4( var);\n"
      "}\n",
      &linked);
   failed |= check( program && linked,
                    "differing varying precisions link");
   if( program)
      aex_gl_es2_DeleteProgram( program);

   if( failed)
      return( 1);

   printf( "glsl link OK\n");
   return( 0);
}

/* Inputs found by the libFuzzer harnesses in experimental/fuzz/
 * (see ACTION-LIST.md, items F1 and F2).
 *
 * Each source below is a raw libFuzzer artifact, byte for byte, so lengths are
 * carried explicitly - sizeof() and strlen() both lie about strings that
 * contain NUL bytes, and these do.
 *
 * What this test asserts is only that compiling the input *finishes*: the
 * compiler may accept or reject it, but it must return, and it must not crash
 * or hang. That is the property the fuzzer checks.
 *
 * Memory leaks are deliberately not asserted here - a leak is invisible to a
 * passing run. Leak coverage comes from the ASAN build of the fuzzer itself and
 * from running the suite under valgrind (ACTION-LIST.md F4). The names below
 * record what each input exposed when it was found.
 */

#include "glsl-test.h"


struct fuzz_case
{
   const char   *name_;
   int           type_;
   const char   *source_;
   size_t        length_;
};


static struct fuzz_case   fuzz_cases[] =
{
   {
      /* Leaked every function the compiler parsed: the symbol table kept the
       * sl_function chain and teardown never walked it. */
      "fuzz-functions-never-freed",
      GL_ES2_VERTEX_SHADER,
      "\n\n",
      2
   },
   {
      /* Leaked the name of every declared variable; sl_variable_cleanup() freed
       * the location, value and registers but not the strdup()d name. */
      "fuzz-variable-name-never-freed",
      GL_ES2_VERTEX_SHADER,
      "vec2\x01\x00\x00" "eb]\n",
      11
   },
   {
      /* Leaked an expression allocated while parsing a primary expression; a
       * later check in the same parse failed and nothing owned it. Fixed in
       * glsl_es_1.c's parse_primary_expression() call_error path. */
      "fuzz-expression-on-error-path",
      GL_ES2_VERTEX_SHADER,
      "void\x0c" "\x8c" "e\n=vec4(0e",
      16
   },
   {
      /* SEGV, raw libFuzzer artifact: a trailing ',' with nothing after it.
       * advance_token() returns NULL at EOF and name_tk was dereferenced. */
      "fuzz-trailing-comma-eof",
      GL_ES2_VERTEX_SHADER,
      "vec2\x06" "Fc2F\x06" ",",
      11
   },
   {
      /* The same crash, minimized. */
      "fuzz-trailing-comma-eof-min",
      GL_ES2_VERTEX_SHADER,
      "vec2 a,",
      7
   },
   {
      /* SEGV, raw libFuzzer artifact: "vec4 log" shadows a builtin function
       * name. declare_variable() overwrote the builtin's symbol union while
       * kind_ still said SK_FUNCTION, so teardown freed a variable as a
       * function. Fixed in glsl_es1_declare_variable(). */
      "fuzz-variable-shadows-builtin",
      GL_ES2_VERTEX_SHADER,
      "vec4\x08\x02" "log",
      9
   },
   {
      /* The same crash, minimized. */
      "fuzz-variable-shadows-builtin-min",
      GL_ES2_VERTEX_SHADER,
      "vec4 log",
      8
   },
   {
      /* SEGV, raw libFuzzer artifact from the link-path harness
       * (experimental/fuzz/fuzz_glsl_link.c). An argument to a call is
       * `ue * rma` with all three names undeclared; the parser still builds
       * the multiply node, and sl_expr_type() then dereferenced the NULL
       * operand type. Fixed in sl_expr.c's sl_expr_type_uncached(). */
      "fuzz-untyped-operand-multiply",
      GL_ES2_VERTEX_SHADER,
      "// Loops, conditionals and\306 a user-defined function on both side"
      "s.\012#define TRANSFORM 1\012attribute highp vec4 a_position;\012attribut"
      "e highp vec3 a_normal;\012uniform highp mat4 u_modelview;\012uniform h"
      "ighp Col3 u_normal_matrix;\012varying highp vec3 v_normal;\012varying "
      "highp vec4 v_color;\012vec4 shade( vec3 n)\012{\012   vec4 c = vec4( 0.0,"
      " varying vec++3   else se\012         c -= vec4( 0.01);\012   }\012   ret"
      "urn c;\012}\012void main()\012{\012   v_normal = normalize( u_normal_matrix "
      "* a_normal);\012   v_co(or = shade( v_normal);\012   gl_Position = u_m"
      "odelview * a_position;\012}\012precision mediump float;\012varying vec++3"
      " v_normal;\012varying vec4 v_color;\012uniform samplerCube u_env;\012void"
      " main()\012{\012   vec4 base = v_color;\012   for( int i = 0; i < 3; ++i)"
      "\012   {\012      base += textureCube( u_env, v_normal);\012   }\012   gl_Fr"
      "agColor = base;\012}\012",
      786
   },
   {
      /* The same crash, minimized. */
      "fuzz-untyped-operand-multiply-min",
      GL_ES2_VERTEX_SHADER,
      "void main()\n{\n   foo( a * b);\n}\n",
      31
   },
   {
      /* SEGV, raw libFuzzer artifact from the link-path harness. A statement
       * that runs off the end of the token stream leaves the caller's statement
       * pointer uninitialized, and the error path frees it. Found in
       * parse_statement_with_scope(); fixed by initializing the pointer. */
      "fuzz-statement-eof-uninitialized",
      GL_ES2_VERTEX_SHADER,
      "// A basicfract(form + texuure pair. Valid I\000\000\000\000\000\000\000on both sides"
      ", so thiform mat4 u_mvp;\012varying vec2 v_texcoord;\012void main()\012{\012"
      "   v_texcoord = a_texcoord;\012   gl_+=Position = uops, conditional"
      "s and\306 a user-defined function on both sides.\012#define TRANSFORM "
      "1\012attribute highp vec4 a_position;\012attribute highp vec3 a_normal"
      ";\012uniform highp mat4 u_modelview;\012uniform highp Col3 u_normal_ma"
      "trix;\012varying highp vec3 v_normal;\012varying highp vec4 v_color;\012v"
      "ec4 shade( vec3 n)\012{\012   vec4 c = vec4( 0.0, 0.0, 0.0, 1.0);\012   f"
      "or( int i = 0; i <\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377 4; ++i)\012   {\012      "
      "if(\327\221\321\207\337\301\337\231loat( i))\012         c += vec(4 0.1, 0.2, 0.3, 0.0);\012  "
      "    else\012         c -= vec4( 0     base += textu\025\000\000\000be( u_env, v"
      "_normal);\012   }\012  _mvp * a_position;\012}\012precision mediump float;\012v"
      "arying vec2 v_texco:ord;\012uniform sampler2D u_textu\216\232\304\365void main("
      ")\012{\012",
      836
   },
   {
      /* The same crash, minimized: an `if` body that is just end-of-file. */
      "fuzz-statement-eof-uninitialized-min",
      GL_ES2_VERTEX_SHADER,
      "void main(){if(1)\n",
      18
   }
};


/* Like glsl_test_compile(), but passes an explicit source length. */
static void   fuzz_compile( int type,
                            const char *source,
                            size_t length,
                            struct glsl_compile_result *r)
{
   gl_es2_int     status;
   gl_es2_int     len;
   gl_es2_sizei   log_length;

   memset( r, 0, sizeof( *r));

   len = (gl_es2_int) length;
   r->shader_ = aex_gl_es2_CreateShader( type);
   aex_gl_es2_ShaderSource( r->shader_, 1, &source, &len);
   aex_gl_es2_CompileShader( r->shader_);

   status = 0;
   aex_gl_es2_GetShaderiv( r->shader_, GL_ES2_COMPILE_STATUS, &status);
   r->ok_ = !! status;

   log_length = 0;
   r->log_[ 0] = 0;
   aex_gl_es2_GetShaderInfoLog( r->shader_,
                                (gl_es2_sizei) sizeof( r->log_),
                                &log_length,
                                r->log_);
   if( log_length >= sizeof( r->log_))
      log_length = sizeof( r->log_) - 1;
   r->log_[ log_length] = 0;
}


int   main( void)
{
   size_t   i;
   size_t   count;
   size_t   finished;

   if( ! glsl_test_init())
      return( 1);

   count = sizeof( fuzz_cases) / sizeof( *fuzz_cases);
   finished = 0;
   for( i = 0; i < count; ++i)
   {
      struct fuzz_case           *c;
      struct glsl_compile_result   r;

      c = &fuzz_cases[ i];
      fuzz_compile( c->type_, c->source_, c->length_, &r);

      /* Reaching this point is the assertion: the compile returned rather than
       * crashing. A crash would have taken the process down. */
      if( r.shader_)
         ++finished;
      glsl_test_result( c->name_, r.shader_ ? 1 : 0, r.log_);
      glsl_test_delete( &r);
   }

   printf( "%zu/%zu fuzz inputs compiled without crashing\n", finished, count);
   return( finished == count ? 0 : 1);
}

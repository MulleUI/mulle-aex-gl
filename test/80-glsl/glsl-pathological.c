#include "glsl-test.h"


/* F3 from ACTION-LIST.md: pathological, but syntactically plausible, shader
 * input. Unlike glsl-fuzz.c (raw fuzzer artifacts) these are hand-built shapes
 * that exercise specific costs in the compiler:
 *
 *   - a minified shader, which is a single very long line, so the preprocessor
 *     has to derive a column for every token on that line (pp_token_column();
 *     it used to scan back to the preceding newline, which made it quadratic in
 *     line length);
 *   - an expression nested far more deeply than any recursive-descent parser
 *     or recursive tree walk can survive (both are bounded, and the compiler
 *     must reject rather than crash);
 *   - a very long left-associative operator chain, which the parser builds
 *     with a loop but which the later tree walks still descend recursively.
 *
 * Each case asserts only that compiling finishes, and, where a shape exceeds a
 * limit, that it is rejected with the depth diagnostic. Compile *time* is not
 * asserted here - a slow run is a CI timeout, not a flaky test. */


#define PATHOLOGICAL_STATEMENTS 16000
#define PATHOLOGICAL_TOO_DEEP   40000
#define PATHOLOGICAL_AT_LIMIT   500


struct pathological_buffer
{
   char     *p_;
   size_t    len_;
   size_t    cap_;
};


static void   pathological_buffer_init( struct pathological_buffer *b,
                                        size_t cap)
{
   b->p_ = (char *) malloc( cap);
   b->len_ = 0;
   b->cap_ = cap;
   b->p_[ 0] = 0;
}


static void   pathological_buffer_puts( struct pathological_buffer *b,
                                        const char *s)
{
   size_t   n;

   n = strlen( s);
   memcpy( &b->p_[ b->len_], s, n);
   b->len_ += n;
   b->p_[ b->len_] = 0;
}


/* Builds the source of a fragment shader whose whole body is one line. */
static void   make_one_line( struct pathological_buffer *b)
{
   size_t   i;

   pathological_buffer_init( b, PATHOLOGICAL_STATEMENTS * 32 + 64);
   pathological_buffer_puts( b, "void main(){\n");
   /* The newline above is the only one: every statement is on one line. */
   for( i = 0; i < PATHOLOGICAL_STATEMENTS; ++i)
      pathological_buffer_puts( b, "gl_FragColor=vec4(1.0);");
   pathological_buffer_puts( b, "}\n");
}


/* Builds `void main(){float x=1.0+1.0+...;}` with `terms` operands. */
static void   make_chain( struct pathological_buffer *b, size_t terms)
{
   size_t   i;

   pathological_buffer_init( b, terms * 5 + 64);
   pathological_buffer_puts( b, "precision mediump float;\n");
   pathological_buffer_puts( b, "void main(){float x=1.0");
   for( i = 1; i < terms; ++i)
      pathological_buffer_puts( b, "+1.0");
   pathological_buffer_puts( b, ";}\n");
}


/* Builds `void main(){float x=(((...1.0...)));}`, `depth` parentheses deep. */
static void   make_nested_parens( struct pathological_buffer *b, size_t depth)
{
   size_t   i;

   pathological_buffer_init( b, depth * 2 + 64);
   pathological_buffer_puts( b, "void main(){float x=");
   for( i = 0; i < depth; ++i)
      pathological_buffer_puts( b, "(");
   pathological_buffer_puts( b, "1.0");
   for( i = 0; i < depth; ++i)
      pathological_buffer_puts( b, ")");
   pathological_buffer_puts( b, ";}\n");
}


int   main( int argc, char *argv[])
{
   struct pathological_buffer      b;
   struct glsl_compile_result      r;
   int                             ok;
   int                             passed;
   int                             count;
   int                             logs;

   logs = (argc > 1) && ! strcmp( argv[ 1], "--logs");

   if( ! glsl_test_init())
      return( 1);

   passed = 0;
   count = 0;

   /* A one-line shader must compile, and must not take a pathological amount
    * of time to do it. */
   ++count;
   make_one_line( &b);
   glsl_test_compile( GL_ES2_FRAGMENT_SHADER, b.p_, &r);
   ok = r.ok_;
   if( logs)
      fprintf( stderr, "--- one-line %zu statements (%zu bytes) ok=%d ---\n%s\n",
               (size_t) PATHOLOGICAL_STATEMENTS, b.len_, r.ok_, r.log_);
   glsl_test_result( "pathological-one-line", ok, r.log_);
   if( ok)
      ++passed;
   glsl_test_delete( &r);
   free( b.p_);

   /* Too many nested parentheses: rejected, not crashed. */
   ++count;
   make_nested_parens( &b, PATHOLOGICAL_TOO_DEEP);
   glsl_test_compile( GL_ES2_FRAGMENT_SHADER, b.p_, &r);
   ok = ! r.ok_ && glsl_test_log_contains( r.log_, "nested too deeply");
   if( logs)
      fprintf( stderr, "--- nested parens %d ok=%d ---\n%s\n",
               PATHOLOGICAL_TOO_DEEP, r.ok_, r.log_);
   glsl_test_result( "pathological-nested-parens", ok, r.log_);
   if( ok)
      ++passed;
   glsl_test_delete( &r);
   free( b.p_);

   /* Too long an operator chain: rejected, not crashed. */
   ++count;
   make_chain( &b, PATHOLOGICAL_TOO_DEEP);
   glsl_test_compile( GL_ES2_FRAGMENT_SHADER, b.p_, &r);
   ok = ! r.ok_ && glsl_test_log_contains( r.log_, "nested too deeply");
   if( logs)
      fprintf( stderr, "--- chain %d ok=%d ---\n%s\n",
               PATHOLOGICAL_TOO_DEEP, r.ok_, r.log_);
   glsl_test_result( "pathological-long-chain", ok, r.log_);
   if( ok)
      ++passed;
   glsl_test_delete( &r);
   free( b.p_);

   /* A chain below the limit is still accepted. */
   ++count;
   make_chain( &b, PATHOLOGICAL_AT_LIMIT);
   glsl_test_compile( GL_ES2_FRAGMENT_SHADER, b.p_, &r);
   ok = r.ok_;
   if( logs)
      fprintf( stderr, "--- chain %d ok=%d ---\n%s\n",
               PATHOLOGICAL_AT_LIMIT, r.ok_, r.log_);
   glsl_test_result( "pathological-chain-at-limit", ok, r.log_);
   if( ok)
      ++passed;
   glsl_test_delete( &r);
   free( b.p_);

   printf( "%d/%d pathological shaders handled\n", passed, count);
   return( passed == count ? 0 : 1);
}

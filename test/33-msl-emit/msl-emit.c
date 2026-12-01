#include <mulle-aex-gl/sl_shader.h>
#include <mulle-aex-gl/source_gen.h>
#include <mulle-aex-gl/aex_msl_emitter.h>

#include <stdio.h>
#include <string.h>

static int   compile_shader( struct sl_shader *sh, enum sl_shader_type type, const char *src)
{
   const char   *strings[ 1];
   sl_shader_init( sh);
   sl_shader_set_type( sh, type);
   strings[ 0] = src;
   if( sl_shader_set_source( sh, 1, strings, NULL)) return( 1);
   if( sl_shader_compile( sh)) return( 1);
   return( 0);
}

static int   emit( const char *src, enum sl_shader_type type, aex_msl_stage_t stage)
{
   struct sl_shader    sh;
   struct source_gen   sg;
   int                 r;
   if( compile_shader( &sh, type, src)) return( 1);
   sg_init( &sg);
   sg.fp_ = stdout;
   r = aex_msl_emit_shader( &sg, &sh, stage);
   sg_cleanup( &sg);
   sl_shader_cleanup( &sh);
   return( r ? 1 : 0);
}

int   main( void)
{
   static const char *vs =
      "uniform vec2 uScale;\n"
      "attribute vec2 aPos;\n"
      "attribute vec2 aTex;\n"
      "varying vec2 vTex;\n"
      "void main()\n"
      "{\n"
      "  vTex = aTex;\n"
      "  gl_Position = vec4(aPos * uScale, 0.0, 1.0);\n"
      "}\n";
   static const char *fs =
      "precision mediump float;\n"
      "uniform vec4 uColor;\n"
      "uniform sampler2D uTex;\n"
      "varying vec2 vTex;\n"
      "void main()\n"
      "{\n"
      "  vec4 c = texture2D(uTex, vTex);\n"
      "  gl_FragColor = c * uColor;\n"
      "}\n";

   printf( "=== vertex ===\n");
   if( emit( vs, SLST_VERTEX_SHADER, aex_msl_stage_vertex)) return( 1);
   printf( "=== fragment ===\n");
   if( emit( fs, SLST_FRAGMENT_SHADER, aex_msl_stage_fragment)) return( 1);
   return( 0);
}

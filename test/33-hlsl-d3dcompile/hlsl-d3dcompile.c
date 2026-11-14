#include <mulle-aex-gl/aex_hlsl_emitter.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined( _WIN32) || defined( __CYGWIN__)

#define COBJMACROS
#include <d3dcompiler.h>

/* Translate a GLSL ES 1.00 shader to HLSL, then hand the HLSL to the real D3D
 * shader compiler. This proves the emitter's output is valid HLSL, not merely a
 * plausible-looking string. Runs on the acceptance host (Wine). */
static int   d3dcompile( const char *hlsl, const char *profile)
{
   ID3DBlob   *code = NULL;
   ID3DBlob   *errs = NULL;
   HRESULT    hr;

   hr = D3DCompile( hlsl, strlen( hlsl), "emitted.hlsl", NULL, NULL,
                    "main", profile, 0, 0, &code, &errs);
   if( FAILED( hr))
   {
      if( errs)
      {
         fprintf( stderr, "D3DCompile(%s) failed: %.*s\n", profile,
                  (int) ID3D10Blob_GetBufferSize( errs),
                  (const char *) ID3D10Blob_GetBufferPointer( errs));
         ID3D10Blob_Release( errs);
      }
      else
         fprintf( stderr, "D3DCompile(%s) failed: 0x%08lx\n", profile, (unsigned long) hr);
      if( code)
         ID3D10Blob_Release( code);
      return( 1);
   }
   ID3D10Blob_Release( code);
   return( 0);
}


static int   check( const char *glsl, int is_vertex, const char *profile)
{
   char   *hlsl = NULL;
   int    r;

   if( aex_hlsl_translate( glsl, is_vertex, &hlsl))
   {
      fprintf( stderr, "aex_hlsl_translate failed\n");
      return( 1);
   }
   r = d3dcompile( hlsl, profile);
   free( hlsl);
   return( r);
}


int   main( int argc, char *argv[])
{
   static const char   *vertex_source =
      "#version 100\n"
      "attribute vec2 aPos;\n"
      "attribute vec2 aTex;\n"
      "uniform vec2 uScale;\n"
      "varying vec2 vTex;\n"
      "void main()\n"
      "{\n"
      "   vTex = aTex;\n"
      "   gl_Position = vec4( aPos * uScale, 0.0, 1.0);\n"
      "}\n";
   static const char   *fragment_source =
      "#version 100\n"
      "precision mediump float;\n"
      "uniform sampler2D uTex;\n"
      "uniform vec4 uColor;\n"
      "varying vec2 vTex;\n"
      "void main()\n"
      "{\n"
      "   vec4 c = texture2D( uTex, vTex);\n"
      "   gl_FragColor = c * uColor;\n"
      "}\n";
   int   r = 0;

   r |= check( vertex_source, 1, "vs_4_0");
   r |= check( fragment_source, 0, "ps_4_0");
   return( r);
}

#else

/* Not Windows: nothing to validate against D3DCompile. */
int   main( int argc, char *argv[])
{
   return( 0);
}

#endif

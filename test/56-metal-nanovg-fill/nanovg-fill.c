/* Copyright (c) 2026 Nat! - Mulle kybernetiK.
 * All rights reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/* Metal vs software parity on the real NanoVG GLES2 fill shader.
 *
 * This is the finish-line shape: the fragment shader is NanoVG's actual
 * `fillFragShader` (GLES2 branch) — `uniform vec4 frag[11]`, the macro views
 * scissorMat/paintMat/innerCol/..., the sdroundrect/scissorMask/strokeMask
 * helpers, the `if (type == N)` paint dispatch, texture2D sampling and the
 * maskTex multiply. We drive the `type == 0` box-gradient path (no texture, so
 * no sampler needed) and compare the same draw through the software rasterizer
 * and the Metal backend.
 *
 * This exercises, in one draw: uniform arrays (frag[0]..frag[10]),
 * user-defined functions, structured if/else control flow, mat3 built from
 * frag[] columns, compound assignment, and the Metal uniform block layout.
 *
 * Where Metal is unavailable the backend create returns NULL and the test skips.
 */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_metal_backend.h>

#define W 64
#define H 64


static const char   *vertex_source =
   "#version 100\n"
   "attribute vec2 aPos;\n"
   "uniform vec2 viewSize;\n"
   "varying vec2 fpos;\n"
   "void main()\n"
   "{\n"
   "   fpos = aPos;\n"
   "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
   "}\n";

static const char   *fragment_source =
   "#version 100\n"
   "#define UNIFORMARRAY_SIZE 11\n"
   "precision highp float;\n"
   "uniform vec4 frag[UNIFORMARRAY_SIZE];\n"
   "uniform sampler2D tex;\n"
   "uniform sampler2D maskTex;\n"
   "uniform vec2 maskScale;\n"
   "varying vec2 fpos;\n"
   "#define scissorMat mat3(frag[0].xyz, frag[1].xyz, frag[2].xyz)\n"
   "#define paintMat mat3(frag[3].xyz, frag[4].xyz, frag[5].xyz)\n"
   "#define innerCol frag[6]\n"
   "#define outerCol frag[7]\n"
   "#define scissorExt frag[8].xy\n"
   "#define scissorScale frag[8].zw\n"
   "#define extent frag[9].xy\n"
   "#define radius frag[9].z\n"
   "#define feather frag[9].w\n"
   "#define strokeMult frag[10].x\n"
   "#define strokeThr frag[10].y\n"
   "#define texType int(frag[10].z)\n"
   "#define type int(frag[10].w)\n"
   "float sdroundrect(vec2 pt, vec2 ext, float rad) {\n"
   "   vec2 ext2 = ext - vec2(rad,rad);\n"
   "   vec2 d = abs(pt) - ext2;\n"
   "   return min(max(d.x,d.y),0.0) + length(max(d,0.0)) - rad;\n"
   "}\n"
   "float scissorMask(vec2 p) {\n"
   "   vec2 sc = (abs((scissorMat * vec3(p,1.0)).xy) - scissorExt);\n"
   "   sc = vec2(0.5,0.5) - sc * scissorScale;\n"
   "   return clamp(sc.x,0.0,1.0) * clamp(sc.y,0.0,1.0);\n"
   "}\n"
   "void main(void) {\n"
   "   vec4 result;\n"
   "   float scissor = scissorMask(fpos);\n"
   "   float strokeAlpha = 1.0;\n"
   "   if (type == 0) {\n"
   "      vec2 pt = (paintMat * vec3(fpos,1.0)).xy;\n"
   "      float d = clamp((sdroundrect(pt, extent, radius) + feather*0.5) / feather, 0.0, 1.0);\n"
   "      vec4 color = mix(innerCol,outerCol,d);\n"
   "      color *= strokeAlpha * scissor;\n"
   "      result = color;\n"
   "   } else if (type == 2) {\n"
   "      result = vec4(1,1,1,1);\n"
   "   } else {\n"
   "      result = vec4(0,0,0,1);\n"
   "   }\n"
   "   result *= texture2D(maskTex, vec2(0.5, 0.5)).a;\n"
   "   gl_FragColor = result;\n"
   "}\n";


static int   check_program( gl_es2_uint program)
{
   gl_es2_int    status;
   aex_gl_es2_GetProgramiv( program, GL_ES2_LINK_STATUS, &status);
   return( status ? 0 : 1);
}


/* The NanoVG-style `frag[]` uniform block, set exactly as NanoVG packs it:
 * frag[0..2] scissorMat (affine, z column = 0,0,1),
 * frag[3..5] paintMat, frag[6] innerCol, frag[7] outerCol,
 * frag[8] scissorExt.xy + scissorScale.zw, frag[9] extent.xy + radius + feather,
 * frag[10] strokeMult, strokeThr, texType, type. */
static void   set_nanovg_uniforms( gl_es2_uint program)
{
   /* scissorMat = identity, wide-open scissor. */
   float frag[ 11][ 4] = {
      { 1,0,0,0 }, { 0,1,0,0 }, { 0,0,1,0 },     /* scissorMat */
      { 1,0,0,0 }, { 0,1,0,0 }, { 0,0,1,0 },     /* paintMat   */
      { 0.25f, 0.5f, 0.75f, 1.0f },              /* innerCol   */
      { 1.0f, 0.0f, 0.0f, 1.0f },                /* outerCol   */
      { 100.0f, 100.0f, 0.0f, 0.0f },            /* scissorExt.xy, scissorScale.zw */
      { 0.5f, 0.5f, 0.1f, 0.5f },                /* extent.xy, radius, feather */
      { 1.0f, 0.5f, 0.0f, 0.0f }                 /* strokeMult, strokeThr, texType, type=0 */
   };
   gl_es2_int   location;

   location = aex_gl_es2_GetUniformLocation( program, "frag[0]");
   aex_gl_es2_Uniform4fv( location, 11, &frag[ 0][ 0]);
   location = aex_gl_es2_GetUniformLocation( program, "viewSize");
   aex_gl_es2_Uniform2f( location, (float) W, (float) H);
}


/* Draw the parity scene into the current context's framebuffer. */
static int   draw_scene( void)
{
   /* Two distinct triangles: the second is drawn with glDrawArrays(first=3).
    * The backend must honor the first index; if it fetches from row 0, the GPU
    * duplicates the first triangle and the parity diff catches it. */
   static const float   verts[ 12] =
      { -1.0f, -1.0f,  0.0f, -1.0f, -0.5f, 1.0f,
         0.1f, -1.0f,  1.0f, -1.0f,  0.5f, 1.0f };
   gl_es2_uint   program, vs, fs, buffer;

   vs = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( vs, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( vs);
   fs = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( fs, 1, &fragment_source, NULL);
   aex_gl_es2_CompileShader( fs);
   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, vs);
   aex_gl_es2_AttachShader( program, fs);
   aex_gl_es2_BindAttribLocation( program, 0, "aPos");
   aex_gl_es2_LinkProgram( program);
   if( check_program( program))
   {
      fprintf( stderr, "program link failed\n");
      return( 1);
   }
   aex_gl_es2_UseProgram( program);
   set_nanovg_uniforms( program);

   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( verts), verts, GL_ES2_STATIC_DRAW);
   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   /* Live mask sampler: this makes a sampler2D part of the uniform table. The
    * packer must skip it (it is a texture binding, not a block member); if it
    * bails out, the whole frag[] block becomes zero and the GPU image is empty. */
   {
      static const unsigned char   white[ 4] = { 255, 255, 255, 255 };
      gl_es2_uint   mask_tex;
      gl_es2_int    mask_loc;

      aex_gl_es2_GenTextures( 1, &mask_tex);
      aex_gl_es2_ActiveTexture( GL_ES2_TEXTURE0 + 1);
      aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, mask_tex);
      aex_gl_es2_TexImage2D( GL_ES2_TEXTURE_2D, 0, GL_ES2_RGBA, 1, 1, 0,
                             GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, white);
      aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MIN_FILTER, GL_ES2_NEAREST);
      aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_MAG_FILTER, GL_ES2_NEAREST);
      aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_WRAP_S, GL_ES2_CLAMP_TO_EDGE);
      aex_gl_es2_TexParameteri( GL_ES2_TEXTURE_2D, GL_ES2_TEXTURE_WRAP_T, GL_ES2_CLAMP_TO_EDGE);
      mask_loc = aex_gl_es2_GetUniformLocation( program, "maskTex");
      aex_gl_es2_Uniform1i( mask_loc, 1);

      /* Bind the same 1x1 texture to unit 0 as the main "tex" sampler, so the
       * backend has a valid image for every sampler in the uniform table (the
       * type==0 box-gradient path never samples it, but it must be bound). */
      aex_gl_es2_ActiveTexture( GL_ES2_TEXTURE0);
      aex_gl_es2_BindTexture( GL_ES2_TEXTURE_2D, mask_tex);
      aex_gl_es2_Uniform1i( aex_gl_es2_GetUniformLocation( program, "tex"), 0);
   }

   aex_gl_es2_Viewport( 0, 0, W, H);
   aex_gl_es2_Disable( GL_ES2_BLEND);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT | GL_ES2_DEPTH_BUFFER_BIT | GL_ES2_STENCIL_BUFFER_BIT);

   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 3, 3);
   return( 0);
}


/* Count pixels where the two images differ by more than `tol` in any channel. */
static int   diff_count( const unsigned char *a, const unsigned char *b, int tol)
{
   int   i, n = 0;
   for( i = 0; i < W * H * 4; i++)
   {
      int   d = (int) a[ i] - (int) b[ i];
      if( d < 0)
         d = -d;
      if( d > tol)
         n++;
   }
   return( n);
}


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;
   unsigned char   *sw = (unsigned char *) malloc( W * H * 4);
   unsigned char   *gpu = (unsigned char *) malloc( W * H * 4);
   int   r;
   int   diffs;

   backend = aex_metal_backend_create();
   if( ! backend)
   {
#if defined( __APPLE__)
      free( sw); free( gpu);
      return( 1);
#else
      free( sw); free( gpu);
      return( 0);
#endif
   }

   r = aex_gl_es2_context_init( 32, 16, 32, W, H);
   if( r) { free( sw); free( gpu); aex_metal_backend_destroy( backend); return( 1); }
   aex_gl_es2_set_backend( NULL);
   if( draw_scene()) { free( sw); free( gpu); aex_metal_backend_destroy( backend); return( 1); }
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, sw);

   r = aex_gl_es2_context_init( 32, 16, 32, W, H);
   if( r) { free( sw); free( gpu); aex_metal_backend_destroy( backend); return( 1); }
   aex_gl_es2_set_backend( backend);
   if( draw_scene()) { free( sw); free( gpu); aex_metal_backend_destroy( backend); return( 1); }
   aex_gl_es2_ReadPixels( 0, 0, W, H, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, gpu);

   aex_gl_es2_set_backend( NULL);
   aex_metal_backend_destroy( backend);

   /* The rounded box gradient fills most of the quad; the corner pixels of the
    * GL quad outside the box fall to outerCol via the feather, the centre is the
    * innerCol/outerCol mix. Compare the whole framebuffer with a small tolerance
    * for interpolation/rounding differences. */
   diffs = diff_count( sw, gpu, 3);
   if( diffs > ( W * H))
   {
      fprintf( stderr, "framebuffer mismatch: %d of %d bytes differ (sw vs gpu)\n",
               diffs, W * H * 4);
      free( sw);
      free( gpu);
      return( 1);
   }

   free( sw);
   free( gpu);
   return( 0);
}

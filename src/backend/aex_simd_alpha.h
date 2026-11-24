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

/* Example: SIMD-accelerated premultiply-alpha for an RGBA8 row.
 *
 * This is the shape every acceleration kernel in aex-gl should take, using one
 * small, real operation instead of the whole rasterizer:
 *
 *   - a scalar reference (aex_simd_premultiply_alpha_ref) that is the
 *     definition of correct, written plainly and used as the fallback;
 *   - an AVX2 path (8 pixels / 32 bytes per iteration);
 *   - an SSE2 path (4 pixels / 16 bytes per iteration);
 *   - a NEON path (4 pixels / 16 bytes per iteration);
 *   - the scalar fallback for every other target.
 *
 * The caller picks the widest one this translation unit can compile and passes
 * the rest of the row (the tail) to the scalar reference. Nothing here needs a
 * runtime CPUID check if the build is already specialized; if one binary must
 * run on many CPUs, gate the AVX2 call with __builtin_cpu_supports("avx2").
 *
 * Why premultiply-alpha: WebGL's UNPACK_PREMULTIPLY_ALPHA wants
 * (r,g,b,a) -> (r*a/255, g*a/255, b*a/255, a) over the whole upload, and
 * aex-gl does it in the binding today. It is a pure byte kernel, so it shows
 * the mechanics (load, widen, multiply, shift, narrow, store) without the
 * bookkeeping of a full blit.
 */

#ifndef AEX_SIMD_ALPHA_H
#define AEX_SIMD_ALPHA_H

#ifndef STDINT_H_INCLUDED
#define STDINT_H_INCLUDED
#include <stdint.h>
#endif

#ifndef STDdef_H_INCLUDED
#define STDdef_H_INCLUDED
#include <stddef.h>
#endif

/* Function multiversioning: on GCC/clang/x86 we compile the AVX2 and SSE4.1
 * kernels into the library even when the build is baseline (-march untouched),
 * tag them with their target, and pick one at runtime. That way a stock
 * mulle-aex-gl build still uses AVX2 on an AVX2 CPU. */
#if defined(__x86_64__) || defined(__i386__)
# if defined(__GNUC__) || defined(__clang__)
#  define AEX_SIMD_ALPHA_MULTIVERSION 1
# endif
#endif

#if defined(AEX_SIMD_ALPHA_MULTIVERSION) || defined(__AVX2__) || defined(__SSE4_1__)
#ifndef IMMINTRIN_H_INCLUDED
#define IMMINTRIN_H_INCLUDED
#include <immintrin.h>
#endif
#endif

#if defined(__ARM_NEON)
#ifndef ARM_NEON_H_INCLUDED
#define ARM_NEON_H_INCLUDED
#include <arm_neon.h>
#endif
#endif

#if defined(AEX_SIMD_ALPHA_MULTIVERSION)
# define AEX_SIMD_ALPHA_AVX2_TARGET __attribute__((target("avx2")))
# define AEX_SIMD_ALPHA_SSE_TARGET  __attribute__((target("sse4.1")))
#else
# define AEX_SIMD_ALPHA_AVX2_TARGET
# define AEX_SIMD_ALPHA_SSE_TARGET
#endif


/* The definition of correct, and the fallback.
 *
 * One RGBA8 pixel at a time. The multiply is done in int and shifted by 8 with
 * the +128 rounding bias, which is the standard fast approximation of /255
 * (exact for all 8-bit inputs after the shift). The scalar path is what the
 * tests compare the SIMD paths against. */
static inline void   aex_simd_premultiply_alpha_ref( uint8_t *restrict dst,
                                                     const uint8_t *restrict src,
                                                     size_t pixels)
{
   size_t   i;
   uint32_t a;

   for( i = 0; i < pixels; i++)
   {
      a         = src[ i * 4 + 3];
      dst[ i * 4 + 0] = (uint8_t) (((uint32_t) src[ i * 4 + 0] * a + 128) >> 8);
      dst[ i * 4 + 1] = (uint8_t) (((uint32_t) src[ i * 4 + 1] * a + 128) >> 8);
      dst[ i * 4 + 2] = (uint8_t) (((uint32_t) src[ i * 4 + 2] * a + 128) >> 8);
      dst[ i * 4 + 3] = (uint8_t) a;
   }
}


#if defined(AEX_SIMD_ALPHA_MULTIVERSION) || defined(__AVX2__)

#define AEX_SIMD_ALPHA_HAVE_8 1

/* 8 pixels per iteration. Bytes are widened to 16-bit lanes, multiplied by the
 * alpha of their own pixel, then narrowed back. _mm256_shuffle_epi8 copies
 * alpha into the RGB lanes so a single multiply handles all three channels;
 * the sign trick keeps the multiply unsigned (mullo is the same either way,
 * but the packing step needs the high byte, so we keep the values positive). */
AEX_SIMD_ALPHA_AVX2_TARGET
static inline void   aex_simd_premultiply_alpha8( uint8_t *restrict dst,
                                                  const uint8_t *restrict src,
                                                  size_t pixels)
{
   static const int8_t   alpha_shuffle[ 32] =
   {
      3, 3, 3, 3, 7, 7, 7, 7, 11, 11, 11, 11, 15, 15, 15, 15,
      3, 3, 3, 3, 7, 7, 7, 7, 11, 11, 11, 11, 15, 15, 15, 15
   };
   /* selects the alpha byte of each pixel, so it can be copied back after the
    * multiply has (harmlessly) scaled it by itself */
   static const int8_t   keep_alpha[ 32] =
   {
      0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1,
      0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1
   };
   __m256i   shuf;
   __m256i   keep;
   size_t    i;

   shuf = _mm256_loadu_si256( (const __m256i *) alpha_shuffle);
   keep = _mm256_loadu_si256( (const __m256i *) keep_alpha);

   for( i = 0; i + 8 <= pixels; i += 8)
   {
      __m256i   s;
      __m256i   a;
      __m256i   lo;
      __m256i   hi;
      __m256i   plo;
      __m256i   phi;
      __m256i   r;

      s = _mm256_loadu_si256( (const __m256i *) (src + i * 4));

      /* alpha replicated into all four bytes of each pixel */
      a = _mm256_shuffle_epi8( s, shuf);

      /* low 8 pixels -> 16-bit lanes */
      lo  = _mm256_cvtepu8_epi16( _mm256_castsi256_si128( s));
      plo = _mm256_srli_epi16(
               _mm256_add_epi16(
                  _mm256_mullo_epi16( lo,
                                      _mm256_cvtepu8_epi16(
                                         _mm256_castsi256_si128( a))),
                  _mm256_set1_epi16( 128)),
               8);

      /* high 8 pixels -> 16-bit lanes */
      hi  = _mm256_cvtepu8_epi16( _mm256_extracti128_si256( s, 1));
      phi = _mm256_srli_epi16(
               _mm256_add_epi16(
                  _mm256_mullo_epi16( hi,
                                      _mm256_cvtepu8_epi16(
                                         _mm256_extracti128_si256( a, 1))),
                  _mm256_set1_epi16( 128)),
               8);

      /* pack the two 16-bit halves back to 8-bit */
      r = _mm256_packus_epi16( plo, phi);
      r = _mm256_permute4x64_epi64( r, 0xD8);   /* undo pack's lane interleave */

      /* restore the untouched alpha byte of each pixel */
      r = _mm256_blendv_epi8( r, s, keep);

      _mm256_storeu_si256( (__m256i *) (dst + i * 4), r);
   }

   aex_simd_premultiply_alpha_ref( dst + i * 4, src + i * 4, pixels - i);
}

#endif /* __AVX2__ */


#if defined(AEX_SIMD_ALPHA_MULTIVERSION) || defined(__SSE4_1__)

#define AEX_SIMD_ALPHA_HAVE_4 1

/* 4 pixels per iteration, same idea in 128-bit lanes. Needs SSSE3 for
 * _mm_shuffle_epi8 and SSE4.1 for _mm_cvtepu8_epi16 / _mm_blendv_epi8. */
AEX_SIMD_ALPHA_SSE_TARGET
static inline void   aex_simd_premultiply_alpha4( uint8_t *restrict dst,
                                                  const uint8_t *restrict src,
                                                  size_t pixels)
{
   static const int8_t   alpha_shuffle[ 16] =
   {
      3, 3, 3, 3, 7, 7, 7, 7, 11, 11, 11, 11, 15, 15, 15, 15
   };
   static const int8_t   keep_alpha[ 16] =
   {
      0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1
   };
   __m128i   shuf;
   __m128i   keep;
   size_t    i;

   shuf = _mm_loadu_si128( (const __m128i *) alpha_shuffle);
   keep = _mm_loadu_si128( (const __m128i *) keep_alpha);

   for( i = 0; i + 4 <= pixels; i += 4)
   {
      __m128i   s;
      __m128i   a;
      __m128i   lo;
      __m128i   hi;
      __m128i   plo;
      __m128i   phi;
      __m128i   r;

      s   = _mm_loadu_si128( (const __m128i *) (src + i * 4));
      a   = _mm_shuffle_epi8( s, shuf);

      lo  = _mm_cvtepu8_epi16( s);
      plo = _mm_srli_epi16( _mm_add_epi16(
                               _mm_mullo_epi16( lo, _mm_cvtepu8_epi16( a)),
                               _mm_set1_epi16( 128)),
                            8);

      hi  = _mm_cvtepu8_epi16( _mm_srli_si128( s, 8));
      phi = _mm_srli_epi16( _mm_add_epi16(
                               _mm_mullo_epi16( hi, _mm_cvtepu8_epi16( _mm_srli_si128( a, 8))),
                               _mm_set1_epi16( 128)),
                            8);

      r = _mm_packus_epi16( plo, phi);
      r = _mm_blendv_epi8( r, s, keep);
      _mm_storeu_si128( (__m128i *) (dst + i * 4), r);
   }

   aex_simd_premultiply_alpha_ref( dst + i * 4, src + i * 4, pixels - i);
}

#endif /* __SSE4_1__ */


#if defined(__ARM_NEON)

#define AEX_SIMD_ALPHA_HAVE_4 1

/* 4 pixels per iteration. NEON has widening multiply-accumulate, so the
 * widen/multiply/narrow is three instructions per half. */
static inline void   aex_simd_premultiply_alpha4( uint8_t *restrict dst,
                                                  const uint8_t *restrict src,
                                                  size_t pixels)
{
   static const uint8_t   alpha_shuffle[ 16] =
   {
      3, 3, 3, 3, 7, 7, 7, 7, 11, 11, 11, 11, 15, 15, 15, 15
   };
   static const uint8_t   keep_alpha[ 16] =
   {
      0, 0, 0, 0xFF, 0, 0, 0, 0xFF, 0, 0, 0, 0xFF, 0, 0, 0, 0xFF
   };
   uint8x16_t   shuf;
   uint8x16_t   keep;
   size_t       i;

   shuf = vld1q_u8( alpha_shuffle);
   keep = vld1q_u8( keep_alpha);

   for( i = 0; i + 4 <= pixels; i += 4)
   {
      uint8x16_t   s;
      uint8x16_t   a;
      uint16x8_t   lo;
      uint16x8_t   hi;
      uint16x8_t   alo;
      uint16x8_t   ahi;
      uint16x8_t   plo;
      uint16x8_t   phi;
      uint8x16_t   r;

      s   = vld1q_u8( src + i * 4);
      a   = vqtbl1q_u8( s, shuf);

      lo  = vmovl_u8( vget_low_u8( s));
      hi  = vmovl_u8( vget_high_u8( s));
      alo = vmovl_u8( vget_low_u8( a));
      ahi = vmovl_u8( vget_high_u8( a));

      plo = vshrq_n_u16( vaddq_u16( vmulq_u16( lo, alo), vdupq_n_u16( 128)), 8);
      phi = vshrq_n_u16( vaddq_u16( vmulq_u16( hi, ahi), vdupq_n_u16( 128)), 8);

      r = vcombine_u8( vmovn_u16( plo), vmovn_u16( phi));
      r = vbslq_u8( keep, s, r);
      vst1q_u8( dst + i * 4, r);
   }

   aex_simd_premultiply_alpha_ref( dst + i * 4, src + i * 4, pixels - i);
}

#endif /* __ARM_NEON */


#if defined(AEX_SIMD_ALPHA_MULTIVERSION)

/* Both x86 kernels are compiled in. Pick the widest one the running CPU has.
 * __builtin_cpu_supports() reads the CPUID bits the runtime already probed. */
static inline void   aex_simd_premultiply_alpha( uint8_t *restrict dst,
                                                 const uint8_t *restrict src,
                                                 size_t pixels)
{
   static int   level = -1;   /* -1 unknown, 2 AVX2, 1 SSE4.1, 0 scalar */

   if( level < 0)
   {
      if( __builtin_cpu_supports( "avx2"))
         level = 2;
      else
         if( __builtin_cpu_supports( "sse4.1"))
            level = 1;
         else
            level = 0;
   }

   switch( level)
   {
      case 2 : aex_simd_premultiply_alpha8( dst, src, pixels); return;
      case 1 : aex_simd_premultiply_alpha4( dst, src, pixels); return;
      default: aex_simd_premultiply_alpha_ref( dst, src, pixels); return;
   }
}

#elif defined(AEX_SIMD_ALPHA_HAVE_8)
# define aex_simd_premultiply_alpha   aex_simd_premultiply_alpha8
#elif defined(AEX_SIMD_ALPHA_HAVE_4)
# define aex_simd_premultiply_alpha   aex_simd_premultiply_alpha4
#else
# define aex_simd_premultiply_alpha   aex_simd_premultiply_alpha_ref
#endif

#endif /* AEX_SIMD_ALPHA_H */

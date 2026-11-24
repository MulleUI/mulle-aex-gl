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

/* SIMD-accelerated nearest/bilinear sampling for 8 contiguous fragments.
 *
 * This is the sampler fast path from MATCHPLAN-AEXGL-SIMD.md §4d. The
 * contiguous 8-fragment block in sampler_2d.c otherwise calls the scalar
 * texture2D() eight times; the profile put texture2D at ~23% of frame time.
 *
 * The kernels cover the common mode: REPEAT wrap on both axes, RGBA8 texels,
 * a single mipmap level, nearest or bilinear filtering. That is the hot case
 * for sprites and UI. Everything else keeps the scalar path.
 *
 * Structure matches aex_simd_alpha.h: a scalar reference that is the definition
 * of correct, AVX2 and SSE4.1 kernels (x86, compiled into a baseline build with
 * target attributes and picked at runtime from cpuid) and an AArch64 NEON
 * variant (four fragments per 128-bit vector, no runtime probe needed). Texel
 * loads stay scalar (4-byte RGBA gathers are not worth a gather); only the
 * wrap/index/scale math is vectorized, exactly as §4d prescribes.
 */

#ifndef AEX_SIMD_SAMPLE_H
#define AEX_SIMD_SAMPLE_H

#ifndef STDINT_H_INCLUDED
#define STDINT_H_INCLUDED
#include <stdint.h>
#endif

#ifndef STDdef_H_INCLUDED
#define STDdef_H_INCLUDED
#include <stddef.h>
#endif

#if defined(__x86_64__) || defined(__i386__)
# if defined(__GNUC__) || defined(__clang__)
#  define AEX_SIMD_SAMPLE_MULTIVERSION 1
# endif
#endif

#if defined(AEX_SIMD_SAMPLE_MULTIVERSION)
#ifndef IMMINTRIN_H_INCLUDED
#define IMMINTRIN_H_INCLUDED
#include <immintrin.h>
#endif
# define AEX_SIMD_SAMPLE_AVX2_TARGET __attribute__((target("avx2")))
# define AEX_SIMD_SAMPLE_SSE_TARGET  __attribute__((target("sse4.1")))
#else
# define AEX_SIMD_SAMPLE_AVX2_TARGET
# define AEX_SIMD_SAMPLE_SSE_TARGET
#endif

/* AArch64 NEON: the CPU always has it, so no runtime probe is needed; if the
 * compiler says NEON is available we compile the kernel and call it directly.
 * NEON registers are 128-bit (four floats), so the kernels process four
 * fragments per vector, twice per eight-fragment block. */
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
# ifndef ARM_NEON_H_INCLUDED
# define ARM_NEON_H_INCLUDED
# include <arm_neon.h>
# endif
# define AEX_SIMD_SAMPLE_NEON 1
#endif

/* Any hand-written vectorized path present in this build. */
#if defined(AEX_SIMD_SAMPLE_MULTIVERSION) || defined(AEX_SIMD_SAMPLE_NEON)
# define AEX_SIMD_SAMPLE_HAVE_VECTOR 1
#endif


/* Write 8 RGBA float texels (r,g,b,a interleaved, out[0..31]) for 8 fragments
 * with texture coords s[0..7], t[0..7], using nearest + REPEAT + RGBA8 on one
 * mipmap level. width, height, masks and the bitmap row stride describe that
 * level. This is the reference; the SIMD kernels must match it bit for bit.
 *
 * Index math mirrors sampler_2d.c texture2D():
 *   sm = s - floorf( s);  tex_s = (uint32_t)( sm * width ) & repeat_mask_s
 *   tm = t - floorf( t);  tex_t = height - ((uint32_t)( tm * height) & mask_t) - 1
 * then RGBA bytes / 255.f. */
static inline void   aex_simd_sample_nearest_rgba8_ref(
   float *restrict out,
   const float *restrict s, const float *restrict t,
   int width, int height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t,
   size_t row_stride, const uint8_t *restrict bitmap)
{
   int   i;

   for( i = 0; i < 8; i++)
   {
      float     sm = s[ i] - __builtin_floorf( s[ i]);
      float     tm = t[ i] - __builtin_floorf( t[ i]);
      uint32_t  tex_s = (uint32_t) (sm * (float) width) & repeat_mask_s;
      uint32_t  tex_t = (uint32_t) height
                        - ((uint32_t) (tm * (float) height) & repeat_mask_t) - 1;
      const uint8_t *p = bitmap + row_stride * (size_t) tex_t + (size_t) tex_s * 4;

      out[ i * 4 + 0] = (float) p[ 0] / 255.f;
      out[ i * 4 + 1] = (float) p[ 1] / 255.f;
      out[ i * 4 + 2] = (float) p[ 2] / 255.f;
      out[ i * 4 + 3] = (float) p[ 3] / 255.f;
   }
}


#if defined(AEX_SIMD_SAMPLE_HAVE_VECTOR)

/* The vectorized part is the wrap+scale+mask that turns (s,t) into tex_s,tex_t.
 * The texel loads remain scalar. Each kernel writes the same integer indices
 * into idx[8]; a shared scalar tail does the loads and the /255. */

#if defined(AEX_SIMD_SAMPLE_MULTIVERSION)

AEX_SIMD_SAMPLE_AVX2_TARGET
static inline void   aex_simd_sample_indices_avx2(
   uint32_t *restrict tex_s, uint32_t *restrict tex_t,
   const float *restrict s, const float *restrict t,
   float width, float height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t)
{
   __m256   sv = _mm256_loadu_ps( s);
   __m256   tv = _mm256_loadu_ps( t);
   __m256   sm = _mm256_sub_ps( sv, _mm256_floor_ps( sv));
   __m256   tm = _mm256_sub_ps( tv, _mm256_floor_ps( tv));
   __m256i  ts = _mm256_and_si256(
                    _mm256_cvttps_epi32( _mm256_mul_ps( sm, _mm256_set1_ps( width))),
                    _mm256_set1_epi32( (int) repeat_mask_s));
   __m256i  tt = _mm256_and_si256(
                    _mm256_cvttps_epi32( _mm256_mul_ps( tm, _mm256_set1_ps( height))),
                    _mm256_set1_epi32( (int) repeat_mask_t));

   tt = _mm256_sub_epi32( _mm256_set1_epi32( (int) height), _mm256_add_epi32( tt, _mm256_set1_epi32( 1)));

   _mm256_storeu_si256( (__m256i *) tex_s, ts);
   _mm256_storeu_si256( (__m256i *) tex_t, tt);
}

AEX_SIMD_SAMPLE_SSE_TARGET
static inline void   aex_simd_sample_indices_sse(
   uint32_t *restrict tex_s, uint32_t *restrict tex_t,
   const float *restrict s, const float *restrict t,
   float width, float height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t)
{
   int   half;

   for( half = 0; half < 2; half++)
   {
      const float *sp = s + half * 4;
      const float *tp = t + half * 4;
      __m128   sv = _mm_loadu_ps( sp);
      __m128   tv = _mm_loadu_ps( tp);
      __m128   sm = _mm_sub_ps( sv, _mm_floor_ps( sv));
      __m128   tm = _mm_sub_ps( tv, _mm_floor_ps( tv));
      __m128i  ts = _mm_and_si128(
                       _mm_cvttps_epi32( _mm_mul_ps( sm, _mm_set1_ps( width))),
                       _mm_set1_epi32( (int) repeat_mask_s));
      __m128i  tt = _mm_and_si128(
                       _mm_cvttps_epi32( _mm_mul_ps( tm, _mm_set1_ps( height))),
                       _mm_set1_epi32( (int) repeat_mask_t));

      tt = _mm_sub_epi32( _mm_set1_epi32( (int) height), _mm_add_epi32( tt, _mm_set1_epi32( 1)));

      _mm_storeu_si128( (__m128i *) (tex_s + half * 4), ts);
      _mm_storeu_si128( (__m128i *) (tex_t + half * 4), tt);
   }
}

#endif /* AEX_SIMD_SAMPLE_MULTIVERSION */

#if defined(AEX_SIMD_SAMPLE_NEON)

/* NEON is 128-bit: two 4-wide halves. vrndmq_f32 rounds toward -inf, which is
 * floorf; vcvtq_s32_f32 truncates toward zero, matching the (uint32_t) cast of
 * the scalar reference for non-negative inputs. */
static inline void   aex_simd_sample_indices_neon(
   uint32_t *restrict tex_s, uint32_t *restrict tex_t,
   const float *restrict s, const float *restrict t,
   float width, float height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t)
{
   int   half;

   for( half = 0; half < 2; half++)
   {
      const float *sp = s + half * 4;
      const float *tp = t + half * 4;
      float32x4_t  sv = vld1q_f32( sp);
      float32x4_t  tv = vld1q_f32( tp);
      float32x4_t  sm = vsubq_f32( sv, vrndmq_f32( sv));
      float32x4_t  tm = vsubq_f32( tv, vrndmq_f32( tv));
      int32x4_t    ts = vandq_s32( vcvtq_s32_f32( vmulq_n_f32( sm, width)),
                                   vdupq_n_s32( (int) repeat_mask_s));
      int32x4_t    tt = vandq_s32( vcvtq_s32_f32( vmulq_n_f32( tm, height)),
                                   vdupq_n_s32( (int) repeat_mask_t));

      tt = vsubq_s32( vdupq_n_s32( (int) height), vaddq_s32( tt, vdupq_n_s32( 1)));

      vst1q_s32( (int32_t *) (tex_s + half * 4), ts);
      vst1q_s32( (int32_t *) (tex_t + half * 4), tt);
   }
}

#endif /* AEX_SIMD_SAMPLE_NEON */


static inline void   aex_simd_sample_nearest_rgba8_tail(
   float *restrict out,
   const uint32_t *restrict tex_s, const uint32_t *restrict tex_t,
   size_t row_stride, const uint8_t *restrict bitmap)
{
   int   i;

   for( i = 0; i < 8; i++)
   {
      const uint8_t *p = bitmap + row_stride * (size_t) tex_t[ i]
                                + (size_t) tex_s[ i] * 4;

      out[ i * 4 + 0] = (float) p[ 0] / 255.f;
      out[ i * 4 + 1] = (float) p[ 1] / 255.f;
      out[ i * 4 + 2] = (float) p[ 2] / 255.f;
      out[ i * 4 + 3] = (float) p[ 3] / 255.f;
   }
}

#if defined(AEX_SIMD_SAMPLE_MULTIVERSION)

AEX_SIMD_SAMPLE_AVX2_TARGET
static inline void   aex_simd_sample_nearest_rgba8_avx2(
   float *restrict out,
   const float *restrict s, const float *restrict t,
   int width, int height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t,
   size_t row_stride, const uint8_t *restrict bitmap)
{
   uint32_t   tex_s[ 8];
   uint32_t   tex_t[ 8];

   aex_simd_sample_indices_avx2( tex_s, tex_t, s, t,
                                 (float) width, (float) height,
                                 repeat_mask_s, repeat_mask_t);
   aex_simd_sample_nearest_rgba8_tail( out, tex_s, tex_t, row_stride, bitmap);
}

AEX_SIMD_SAMPLE_SSE_TARGET
static inline void   aex_simd_sample_nearest_rgba8_sse(
   float *restrict out,
   const float *restrict s, const float *restrict t,
   int width, int height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t,
   size_t row_stride, const uint8_t *restrict bitmap)
{
   uint32_t   tex_s[ 8];
   uint32_t   tex_t[ 8];

   aex_simd_sample_indices_sse( tex_s, tex_t, s, t,
                                (float) width, (float) height,
                                repeat_mask_s, repeat_mask_t);
   aex_simd_sample_nearest_rgba8_tail( out, tex_s, tex_t, row_stride, bitmap);
}

#endif /* AEX_SIMD_SAMPLE_MULTIVERSION */

#if defined(AEX_SIMD_SAMPLE_NEON)

static inline void   aex_simd_sample_nearest_rgba8_neon(
   float *restrict out,
   const float *restrict s, const float *restrict t,
   int width, int height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t,
   size_t row_stride, const uint8_t *restrict bitmap)
{
   uint32_t   tex_s[ 8];
   uint32_t   tex_t[ 8];

   aex_simd_sample_indices_neon( tex_s, tex_t, s, t,
                                 (float) width, (float) height,
                                 repeat_mask_s, repeat_mask_t);
   aex_simd_sample_nearest_rgba8_tail( out, tex_s, tex_t, row_stride, bitmap);
}

#endif /* AEX_SIMD_SAMPLE_NEON */

/* Dispatch: x86 probes the CPU once; NEON is unconditional (the CPU has it);
 * otherwise the scalar reference. */
static inline void   aex_simd_sample_nearest_rgba8(
   float *restrict out,
   const float *restrict s, const float *restrict t,
   int width, int height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t,
   size_t row_stride, const uint8_t *restrict bitmap)
{
#if defined(AEX_SIMD_SAMPLE_MULTIVERSION)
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
      case 2 : aex_simd_sample_nearest_rgba8_avx2( out, s, t, width, height,
                                                   repeat_mask_s, repeat_mask_t,
                                                   row_stride, bitmap);
               return;
      case 1 : aex_simd_sample_nearest_rgba8_sse( out, s, t, width, height,
                                                  repeat_mask_s, repeat_mask_t,
                                                  row_stride, bitmap);
               return;
      default: break;
   }
#elif defined(AEX_SIMD_SAMPLE_NEON)
   aex_simd_sample_nearest_rgba8_neon( out, s, t, width, height,
                                       repeat_mask_s, repeat_mask_t,
                                       row_stride, bitmap);
   return;
#endif
   aex_simd_sample_nearest_rgba8_ref( out, s, t, width, height,
                                      repeat_mask_s, repeat_mask_t,
                                      row_stride, bitmap);
}

#else
# define aex_simd_sample_nearest_rgba8   aex_simd_sample_nearest_rgba8_ref
#endif


/* Bilinear + REPEAT + RGBA8 on a single level. Mirrors the s2d_linear branch
 * of texture2D() in sampler_2d.c exactly: 8.8 fixed point sub-texel address,
 * four weighted taps, integer accumulation, then /(65536*255). The per-fragment
 * wrap + fixed-point conversion (the floorf-heavy part) is vectorized; the four
 * texel byte loads and the weighted sum stay scalar, as §4d prescribes.
 *
 * The seam is handled the way sampler_2d_texel_position_fp8() handles it: a
 * fixed point position that comes out negative is less than half a texel past
 * the u/v = 0 seam, so it is one period further in and gets a whole period
 * added, not clamped to zero. (See the comment there.) */

static inline void   aex_simd_sample_bilinear_rgba8_ref(
   float *restrict out,
   const float *restrict s, const float *restrict t,
   int width, int height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t,
   size_t row_stride, const uint8_t *restrict bitmap)
{
   int   i;

   for( i = 0; i < 8; i++)
   {
      float     sm = s[ i] - __builtin_floorf( s[ i]);
      float     tm = t[ i] - __builtin_floorf( t[ i]);
      float     s_fp8 = sm * (float) width * 256.f - 128.f;
      float     t_fp8 = (1.f - tm) * (float) height * 256.f - 128.f;
      /* REPEAT wrap about the seam, not a clamp: adding the period puts the
       * position on the far side, where tex_s0 folds to the last texel and
       * tex_s1 to the first, giving the blend the two texels either side of the
       * seam require. Clamping to 0 instead would drop that blend. */
      if( s_fp8 < 0.f)
         s_fp8 += (float) width * 256.f;
      if( t_fp8 < 0.f)
         t_fp8 += (float) height * 256.f;
      uint32_t  tex_s_fp8 = (uint32_t) s_fp8;
      uint32_t  tex_s0 = (tex_s_fp8 >> 8) & repeat_mask_s;
      uint32_t  tex_s1 = (tex_s0 + 1) & repeat_mask_s;
      uint32_t  tex_s1_fract = tex_s_fp8 & 255;
      uint32_t  tex_s0_fract = 256 - tex_s1_fract;
      uint32_t  tex_t_fp8 = (uint32_t) t_fp8;
      uint32_t  tex_t0 = (tex_t_fp8 >> 8) & repeat_mask_t;
      uint32_t  tex_t1 = (tex_t0 + 1) & repeat_mask_t;
      uint32_t  tex_t1_fract = tex_t_fp8 & 255;
      uint32_t  tex_t0_fract = 256 - tex_t1_fract;
      uint32_t  w00 = tex_s0_fract * tex_t0_fract;
      uint32_t  w01 = tex_s0_fract * tex_t1_fract;
      uint32_t  w10 = tex_s1_fract * tex_t0_fract;
      uint32_t  w11 = tex_s1_fract * tex_t1_fract;
      const uint8_t *p00 = bitmap + row_stride * (size_t) tex_t0 + (size_t) tex_s0 * 4;
      const uint8_t *p01 = bitmap + row_stride * (size_t) tex_t1 + (size_t) tex_s0 * 4;
      const uint8_t *p10 = bitmap + row_stride * (size_t) tex_t0 + (size_t) tex_s1 * 4;
      const uint8_t *p11 = bitmap + row_stride * (size_t) tex_t1 + (size_t) tex_s1 * 4;
      int   c;

      for( c = 0; c < 4; c++)
      {
         uint32_t   tex = (uint32_t) p00[ c] * w00
                        + (uint32_t) p01[ c] * w01
                        + (uint32_t) p10[ c] * w10
                        + (uint32_t) p11[ c] * w11;
         out[ i * 4 + c] = (float) tex / (65536.f * 255.f);
      }
   }
}


#if defined(AEX_SIMD_SAMPLE_HAVE_VECTOR)

/* Compute the two texel indices and the four bilinear weights for 8 fragments.
 * This is the floorf/fixed-point heavy part; the loads and sums stay scalar. */

#if defined(AEX_SIMD_SAMPLE_MULTIVERSION)

AEX_SIMD_SAMPLE_AVX2_TARGET
static inline void   aex_simd_sample_bilinear_setup_avx2(
   uint32_t *restrict tex_s0, uint32_t *restrict tex_s1,
   uint32_t *restrict tex_t0, uint32_t *restrict tex_t1,
   uint32_t *restrict w00, uint32_t *restrict w01,
   uint32_t *restrict w10, uint32_t *restrict w11,
   const float *restrict s, const float *restrict t,
   float width, float height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t)
{
   __m256   sv = _mm256_loadu_ps( s);
   __m256   tv = _mm256_loadu_ps( t);
   __m256   sm = _mm256_sub_ps( sv, _mm256_floor_ps( sv));
   __m256   tm = _mm256_sub_ps( tv, _mm256_floor_ps( tv));
   __m256   zero = _mm256_setzero_ps();
   __m256   s_fp8 = _mm256_sub_ps( _mm256_mul_ps( _mm256_mul_ps( sm, _mm256_set1_ps( width)),
                                                    _mm256_set1_ps( 256.f)),
                                   _mm256_set1_ps( 128.f));
   __m256   t_fp8 = _mm256_sub_ps( _mm256_mul_ps( _mm256_mul_ps( _mm256_sub_ps( _mm256_set1_ps( 1.f), tm),
                                                                 _mm256_set1_ps( height)),
                                                    _mm256_set1_ps( 256.f)),
                                   _mm256_set1_ps( 128.f));
   __m256   s_period = _mm256_set1_ps( width * 256.f);
   __m256   t_period = _mm256_set1_ps( height * 256.f);
   /* REPEAT wrap, not clamp (see the reference kernel above). */
   __m256i  s_fp = _mm256_cvttps_epi32( _mm256_add_ps( s_fp8,
                     _mm256_and_ps( _mm256_cmp_ps( s_fp8, zero, _CMP_LT_OQ), s_period)));
   __m256i  t_fp = _mm256_cvttps_epi32( _mm256_add_ps( t_fp8,
                     _mm256_and_ps( _mm256_cmp_ps( t_fp8, zero, _CMP_LT_OQ), t_period)));
   __m256i  m_s = _mm256_set1_epi32( (int) repeat_mask_s);
   __m256i  m_t = _mm256_set1_epi32( (int) repeat_mask_t);
   __m256i  ts0 = _mm256_and_si256( _mm256_srli_epi32( s_fp, 8), m_s);
   __m256i  ts1 = _mm256_and_si256( _mm256_add_epi32( ts0, _mm256_set1_epi32( 1)), m_s);
   __m256i  tt0 = _mm256_and_si256( _mm256_srli_epi32( t_fp, 8), m_t);
   __m256i  tt1 = _mm256_and_si256( _mm256_add_epi32( tt0, _mm256_set1_epi32( 1)), m_t);
   __m256i  mask255 = _mm256_set1_epi32( 255);
   __m256i  ts1f = _mm256_and_si256( s_fp, mask255);
   __m256i  ts0f = _mm256_sub_epi32( _mm256_set1_epi32( 256), ts1f);
   __m256i  tt1f = _mm256_and_si256( t_fp, mask255);
   __m256i  tt0f = _mm256_sub_epi32( _mm256_set1_epi32( 256), tt1f);

   _mm256_storeu_si256( (__m256i *) tex_s0, ts0);
   _mm256_storeu_si256( (__m256i *) tex_s1, ts1);
   _mm256_storeu_si256( (__m256i *) tex_t0, tt0);
   _mm256_storeu_si256( (__m256i *) tex_t1, tt1);
   _mm256_storeu_si256( (__m256i *) w00, _mm256_mullo_epi32( ts0f, tt0f));
   _mm256_storeu_si256( (__m256i *) w01, _mm256_mullo_epi32( ts0f, tt1f));
   _mm256_storeu_si256( (__m256i *) w10, _mm256_mullo_epi32( ts1f, tt0f));
   _mm256_storeu_si256( (__m256i *) w11, _mm256_mullo_epi32( ts1f, tt1f));
}

#endif /* AEX_SIMD_SAMPLE_MULTIVERSION */

static inline void   aex_simd_sample_bilinear_rgba8_tail(
   float *restrict out,
   const uint32_t *restrict tex_s0, const uint32_t *restrict tex_s1,
   const uint32_t *restrict tex_t0, const uint32_t *restrict tex_t1,
   const uint32_t *restrict w00, const uint32_t *restrict w01,
   const uint32_t *restrict w10, const uint32_t *restrict w11,
   size_t row_stride, const uint8_t *restrict bitmap)
{
   int   i;

   for( i = 0; i < 8; i++)
   {
      const uint8_t *p00 = bitmap + row_stride * (size_t) tex_t0[ i] + (size_t) tex_s0[ i] * 4;
      const uint8_t *p01 = bitmap + row_stride * (size_t) tex_t1[ i] + (size_t) tex_s0[ i] * 4;
      const uint8_t *p10 = bitmap + row_stride * (size_t) tex_t0[ i] + (size_t) tex_s1[ i] * 4;
      const uint8_t *p11 = bitmap + row_stride * (size_t) tex_t1[ i] + (size_t) tex_s1[ i] * 4;
      int   c;

      for( c = 0; c < 4; c++)
      {
         uint32_t   tex = (uint32_t) p00[ c] * w00[ i]
                        + (uint32_t) p01[ c] * w01[ i]
                        + (uint32_t) p10[ c] * w10[ i]
                        + (uint32_t) p11[ c] * w11[ i];
         out[ i * 4 + c] = (float) tex / (65536.f * 255.f);
      }
   }
}

#if defined(AEX_SIMD_SAMPLE_MULTIVERSION)

AEX_SIMD_SAMPLE_AVX2_TARGET
static inline void   aex_simd_sample_bilinear_rgba8_avx2(
   float *restrict out,
   const float *restrict s, const float *restrict t,
   int width, int height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t,
   size_t row_stride, const uint8_t *restrict bitmap)
{
   uint32_t   tex_s0[ 8], tex_s1[ 8], tex_t0[ 8], tex_t1[ 8];
   uint32_t   w00[ 8], w01[ 8], w10[ 8], w11[ 8];

   aex_simd_sample_bilinear_setup_avx2( tex_s0, tex_s1, tex_t0, tex_t1,
                                        w00, w01, w10, w11, s, t,
                                        (float) width, (float) height,
                                        repeat_mask_s, repeat_mask_t);
   aex_simd_sample_bilinear_rgba8_tail( out, tex_s0, tex_s1, tex_t0, tex_t1,
                                        w00, w01, w10, w11, row_stride, bitmap);
}

/* SSE4.1: same setup, done as two 4-wide halves. */
AEX_SIMD_SAMPLE_SSE_TARGET
static inline void   aex_simd_sample_bilinear_setup_sse(
   uint32_t *restrict tex_s0, uint32_t *restrict tex_s1,
   uint32_t *restrict tex_t0, uint32_t *restrict tex_t1,
   uint32_t *restrict w00, uint32_t *restrict w01,
   uint32_t *restrict w10, uint32_t *restrict w11,
   const float *restrict s, const float *restrict t,
   float width, float height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t)
{
   int   half;

   for( half = 0; half < 2; half++)
   {
      const float *sp = s + half * 4;
      const float *tp = t + half * 4;
      __m128   sv = _mm_loadu_ps( sp);
      __m128   tv = _mm_loadu_ps( tp);
      __m128   sm = _mm_sub_ps( sv, _mm_floor_ps( sv));
      __m128   tm = _mm_sub_ps( tv, _mm_floor_ps( tv));
      __m128   zero = _mm_setzero_ps();
      __m128   s_fp8 = _mm_sub_ps( _mm_mul_ps( _mm_mul_ps( sm, _mm_set1_ps( width)),
                                                _mm_set1_ps( 256.f)),
                                   _mm_set1_ps( 128.f));
      __m128   t_fp8 = _mm_sub_ps( _mm_mul_ps( _mm_mul_ps( _mm_sub_ps( _mm_set1_ps( 1.f), tm),
                                                            _mm_set1_ps( height)),
                                                _mm_set1_ps( 256.f)),
                                   _mm_set1_ps( 128.f));
      __m128i  s_fp = _mm_cvttps_epi32( _mm_add_ps( s_fp8,
                        _mm_and_ps( _mm_cmplt_ps( s_fp8, zero),
                                    _mm_set1_ps( width * 256.f))));
      __m128i  t_fp = _mm_cvttps_epi32( _mm_add_ps( t_fp8,
                        _mm_and_ps( _mm_cmplt_ps( t_fp8, zero),
                                    _mm_set1_ps( height * 256.f))));
      __m128i  m_s = _mm_set1_epi32( (int) repeat_mask_s);
      __m128i  m_t = _mm_set1_epi32( (int) repeat_mask_t);
      __m128i  ts0 = _mm_and_si128( _mm_srli_epi32( s_fp, 8), m_s);
      __m128i  ts1 = _mm_and_si128( _mm_add_epi32( ts0, _mm_set1_epi32( 1)), m_s);
      __m128i  tt0 = _mm_and_si128( _mm_srli_epi32( t_fp, 8), m_t);
      __m128i  tt1 = _mm_and_si128( _mm_add_epi32( tt0, _mm_set1_epi32( 1)), m_t);
      __m128i  mask255 = _mm_set1_epi32( 255);
      __m128i  ts1f = _mm_and_si128( s_fp, mask255);
      __m128i  ts0f = _mm_sub_epi32( _mm_set1_epi32( 256), ts1f);
      __m128i  tt1f = _mm_and_si128( t_fp, mask255);
      __m128i  tt0f = _mm_sub_epi32( _mm_set1_epi32( 256), tt1f);

      _mm_storeu_si128( (__m128i *) (tex_s0 + half * 4), ts0);
      _mm_storeu_si128( (__m128i *) (tex_s1 + half * 4), ts1);
      _mm_storeu_si128( (__m128i *) (tex_t0 + half * 4), tt0);
      _mm_storeu_si128( (__m128i *) (tex_t1 + half * 4), tt1);
      _mm_storeu_si128( (__m128i *) (w00 + half * 4), _mm_mullo_epi32( ts0f, tt0f));
      _mm_storeu_si128( (__m128i *) (w01 + half * 4), _mm_mullo_epi32( ts0f, tt1f));
      _mm_storeu_si128( (__m128i *) (w10 + half * 4), _mm_mullo_epi32( ts1f, tt0f));
      _mm_storeu_si128( (__m128i *) (w11 + half * 4), _mm_mullo_epi32( ts1f, tt1f));
   }
}

AEX_SIMD_SAMPLE_SSE_TARGET
static inline void   aex_simd_sample_bilinear_rgba8_sse(
   float *restrict out,
   const float *restrict s, const float *restrict t,
   int width, int height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t,
   size_t row_stride, const uint8_t *restrict bitmap)
{
   uint32_t   tex_s0[ 8], tex_s1[ 8], tex_t0[ 8], tex_t1[ 8];
   uint32_t   w00[ 8], w01[ 8], w10[ 8], w11[ 8];

   aex_simd_sample_bilinear_setup_sse( tex_s0, tex_s1, tex_t0, tex_t1,
                                       w00, w01, w10, w11, s, t,
                                       (float) width, (float) height,
                                       repeat_mask_s, repeat_mask_t);
   aex_simd_sample_bilinear_rgba8_tail( out, tex_s0, tex_s1, tex_t0, tex_t1,
                                        w00, w01, w10, w11, row_stride, bitmap);
}

#endif /* AEX_SIMD_SAMPLE_MULTIVERSION */

#if defined(AEX_SIMD_SAMPLE_NEON)

/* NEON: same fixed-point setup as SSE, two 4-wide halves. vrndmq_f32 is floor;
 * vcvtq_s32_f32 truncates toward zero, matching the (uint32_t) cast for the
 * non-negative clamped inputs. */
static inline void   aex_simd_sample_bilinear_setup_neon(
   uint32_t *restrict tex_s0, uint32_t *restrict tex_s1,
   uint32_t *restrict tex_t0, uint32_t *restrict tex_t1,
   uint32_t *restrict w00, uint32_t *restrict w01,
   uint32_t *restrict w10, uint32_t *restrict w11,
   const float *restrict s, const float *restrict t,
   float width, float height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t)
{
   int   half;

   for( half = 0; half < 2; half++)
   {
      const float *sp = s + half * 4;
      const float *tp = t + half * 4;
      float32x4_t  sv = vld1q_f32( sp);
      float32x4_t  tv = vld1q_f32( tp);
      float32x4_t  sm = vsubq_f32( sv, vrndmq_f32( sv));
      float32x4_t  tm = vsubq_f32( tv, vrndmq_f32( tv));
      float32x4_t  zero = vdupq_n_f32( 0.f);
      float32x4_t  s_fp8 = vsubq_f32( vmulq_n_f32( vmulq_n_f32( sm, width), 256.f),
                                      vdupq_n_f32( 128.f));
      float32x4_t  t_fp8 = vsubq_f32( vmulq_n_f32( vmulq_n_f32( vsubq_f32( vdupq_n_f32( 1.f), tm), height), 256.f),
                                      vdupq_n_f32( 128.f));
      /* REPEAT wrap, not clamp (see the reference kernel above). */
      int32x4_t    s_fp = vcvtq_s32_f32( vbslq_f32( vcltq_f32( s_fp8, zero),
                                                   vaddq_f32( s_fp8, vdupq_n_f32( width * 256.f)),
                                                   s_fp8));
      int32x4_t    t_fp = vcvtq_s32_f32( vbslq_f32( vcltq_f32( t_fp8, zero),
                                                   vaddq_f32( t_fp8, vdupq_n_f32( height * 256.f)),
                                                   t_fp8));
      int32x4_t    m_s = vdupq_n_s32( (int) repeat_mask_s);
      int32x4_t    m_t = vdupq_n_s32( (int) repeat_mask_t);
      int32x4_t    ts0 = vandq_s32( vshrq_n_s32( s_fp, 8), m_s);
      int32x4_t    ts1 = vandq_s32( vaddq_s32( ts0, vdupq_n_s32( 1)), m_s);
      int32x4_t    tt0 = vandq_s32( vshrq_n_s32( t_fp, 8), m_t);
      int32x4_t    tt1 = vandq_s32( vaddq_s32( tt0, vdupq_n_s32( 1)), m_t);
      int32x4_t    mask255 = vdupq_n_s32( 255);
      int32x4_t    ts1f = vandq_s32( s_fp, mask255);
      int32x4_t    ts0f = vsubq_s32( vdupq_n_s32( 256), ts1f);
      int32x4_t    tt1f = vandq_s32( t_fp, mask255);
      int32x4_t    tt0f = vsubq_s32( vdupq_n_s32( 256), tt1f);

      vst1q_s32( (int32_t *) (tex_s0 + half * 4), ts0);
      vst1q_s32( (int32_t *) (tex_s1 + half * 4), ts1);
      vst1q_s32( (int32_t *) (tex_t0 + half * 4), tt0);
      vst1q_s32( (int32_t *) (tex_t1 + half * 4), tt1);
      vst1q_s32( (int32_t *) (w00 + half * 4), vmulq_s32( ts0f, tt0f));
      vst1q_s32( (int32_t *) (w01 + half * 4), vmulq_s32( ts0f, tt1f));
      vst1q_s32( (int32_t *) (w10 + half * 4), vmulq_s32( ts1f, tt0f));
      vst1q_s32( (int32_t *) (w11 + half * 4), vmulq_s32( ts1f, tt1f));
   }
}

static inline void   aex_simd_sample_bilinear_rgba8_neon(
   float *restrict out,
   const float *restrict s, const float *restrict t,
   int width, int height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t,
   size_t row_stride, const uint8_t *restrict bitmap)
{
   uint32_t   tex_s0[ 8], tex_s1[ 8], tex_t0[ 8], tex_t1[ 8];
   uint32_t   w00[ 8], w01[ 8], w10[ 8], w11[ 8];

   aex_simd_sample_bilinear_setup_neon( tex_s0, tex_s1, tex_t0, tex_t1,
                                        w00, w01, w10, w11, s, t,
                                        (float) width, (float) height,
                                        repeat_mask_s, repeat_mask_t);
   aex_simd_sample_bilinear_rgba8_tail( out, tex_s0, tex_s1, tex_t0, tex_t1,
                                        w00, w01, w10, w11, row_stride, bitmap);
}

#endif /* AEX_SIMD_SAMPLE_NEON */

static inline void   aex_simd_sample_bilinear_rgba8(
   float *restrict out,
   const float *restrict s, const float *restrict t,
   int width, int height,
   uint32_t repeat_mask_s, uint32_t repeat_mask_t,
   size_t row_stride, const uint8_t *restrict bitmap)
{
#if defined(AEX_SIMD_SAMPLE_MULTIVERSION)
   static int   level = -1;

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
      case 2 : aex_simd_sample_bilinear_rgba8_avx2( out, s, t, width, height,
                                                    repeat_mask_s, repeat_mask_t,
                                                    row_stride, bitmap);
               return;
      case 1 : aex_simd_sample_bilinear_rgba8_sse( out, s, t, width, height,
                                                   repeat_mask_s, repeat_mask_t,
                                                   row_stride, bitmap);
               return;
      default: break;
   }
#elif defined(AEX_SIMD_SAMPLE_NEON)
   aex_simd_sample_bilinear_rgba8_neon( out, s, t, width, height,
                                       repeat_mask_s, repeat_mask_t,
                                       row_stride, bitmap);
   return;
#endif
   aex_simd_sample_bilinear_rgba8_ref( out, s, t, width, height,
                                       repeat_mask_s, repeat_mask_t,
                                       row_stride, bitmap);
}

#else
# define aex_simd_sample_bilinear_rgba8   aex_simd_sample_bilinear_rgba8_ref
#endif

#endif /* AEX_SIMD_SAMPLE_H */

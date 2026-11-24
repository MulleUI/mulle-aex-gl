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

/* Prototype: inlinable sinf/cosf for the 8-wide chain-column snippet loops.
 *
 * The runtime builtins in builtins.c call libm once per component, so a vec4
 * sin() costs four calls and an 8-fragment run costs 32. libm's sinf cannot be
 * inlined or vectorized, so the snippet's 8-wide block degenerates to 8 scalar
 * calls. These functions follow the structure SLEEF uses for its u10 float
 * routines -- Cody-Waite reduction to |r| <= pi/4, fixed-degree polynomial,
 * quadrant picked by mask instead of branch -- which makes them inlinable and
 * vectorizable by the compiler inside the existing 8-wide loop.
 *
 * Prototype scope: no range guard on purpose. A libm fallback inside the inline
 * function stops GCC from vectorizing the caller's 8-wide loop (measured: 0 ymm
 * in an isolated `for (i < 8) r[i] = aex_sinf(x[i])` loop with the guard
 * present). NaN propagates through the polynomial, which is the wanted result;
 * +/-Inf does not, so callers with unbounded input need the checked variant.
 * Coefficients are Taylor, not minimax; accuracy is measured, not asserted
 * (see MATCHPLAN-AEXGL-SIMD.md).
 */

#ifndef AEX_SIMD_MATH_H
#define AEX_SIMD_MATH_H

#ifndef MATH_H_INCLUDED
#define MATH_H_INCLUDED
#include <math.h>
#endif

#ifndef STDINT_H_INCLUDED
#define STDINT_H_INCLUDED
#include <stdint.h>
#endif

#ifndef STRING_H_INCLUDED
#define STRING_H_INCLUDED
#include <string.h>
#endif

#if defined(__AVX2__)
#ifndef IMMINTRIN_H_INCLUDED
#define IMMINTRIN_H_INCLUDED
#include <immintrin.h>
#endif
#endif


/* 2/pi and pi/2 in double, for the reduction step */
#define AEX_SIMD_MATH_2_PI    0.63661977236758134308
#define AEX_SIMD_MATH_PIO2    1.5707963267948966192313216916398

/* above this, reduction loses too much precision; use libm */
#define AEX_SIMD_MATH_LIMIT   8192.0f


/* sin r on |r| <= pi/4, Taylor through r^9:
 * r - r^3/3! + r^5/5! - r^7/7! + r^9/9! */
static inline float   aex_simd_math_sin_poly( float r)
{
   float   r2;
   float   p;

   r2 = r * r;
   p  = 2.7557319223985893e-06f;            /*  1/9!  */
   p  = p * r2 - 1.9841269841269841e-04f;   /* -1/7!  */
   p  = p * r2 + 8.3333333333333333e-03f;   /*  1/5!  */
   p  = p * r2 - 1.6666666666666666e-01f;   /* -1/3!  */
   return( r + r * r2 * p);
}


/* cos r on |r| <= pi/4, Taylor through r^10:
 * 1 - r^2/2! + r^4/4! - r^6/6! + r^8/8! - r^10/10! */
static inline float   aex_simd_math_cos_poly( float r)
{
   float   r2;
   float   p;

   r2 = r * r;
   p  = -2.7557319223985893e-07f;           /* -1/10! */
   p  = p * r2 + 2.4801587301587302e-05f;   /*  1/8!  */
   p  = p * r2 - 1.3888888888888889e-03f;   /* -1/6!  */
   p  = p * r2 + 4.1666666666666666e-02f;   /*  1/4!  */
   p  = p * r2 - 5.0e-01f;                  /* -1/2!  */
   return( 1.0f + r2 * p);
}


/* reduce x to r in [-pi/4, pi/4] and quadrant q, with x = q * pi/2 + r.
 *
 * The reduction is done in double on purpose: a single-precision Cody-Waite
 * split fails here, because q reaches ~5000 for |x| = 8192 and q * pio2_1 then
 * needs ~37 mantissa bits, so the product rounds and the cancellation that the
 * trick depends on is gone (measured: billions of ulp at |x| ~ 7500). Double
 * keeps the reduction error near 1e-13 absolute over the whole range. The
 * polynomial itself stays single precision. */
static inline float   aex_simd_math_reduce( float x, int *q)
{
   double   qd;
   double   r;
   float    qf;
   float    t;

   /* round-to-nearest without calling rint(): a double rint() is not
    * vectorized without -ffast-math (it may raise inexact), and that single
    * call kept the whole 8-wide loop scalar in measurement. The magic number
    * rounds in float, exact for |t| < 2^22, i.e. |x| < ~6.6e6. */
   t  = x * (float) AEX_SIMD_MATH_2_PI;
   qf = (t + 12582912.0f) - 12582912.0f;

   /* the subtraction stays in double: qf * pi/2 in float would round away the
    * precision the reduction needs at large |x| */
   qd = (double) qf;
   r  = (double) x - qd * AEX_SIMD_MATH_PIO2;

   *q = (int) qf;
   return( (float) r);
}


static inline float   aex_simd_math_flip_sign( float x, uint32_t sign)
{
   uint32_t   bits;

   memcpy( &bits, &x, sizeof( bits));
   bits ^= sign;
   memcpy( &x, &bits, sizeof( x));
   return( x);
}


/* pick b where mask is all ones, a where mask is zero; no branch, so the
 * 8-wide snippet loops stay vectorizable */
static inline float   aex_simd_math_select( float a, float b, uint32_t mask)
{
   uint32_t   ba;
   uint32_t   bb;

   memcpy( &ba, &a, sizeof( ba));
   memcpy( &bb, &b, sizeof( bb));
   ba = (ba & ~mask) | (bb & mask);
   memcpy( &a, &ba, sizeof( a));
   return( a);
}


/* sin(x) = sin(r + q*pi/2):
 *   q even -> sin(r),  sign (-1)^(q/2)
 *   q odd  -> cos(r),  sign (-1)^((q-1)/2)
 * both collapse to  sign bit = (q << 30) & 0x80000000 */
static inline float   aex_sinf( float x)
{
   int      q;
   float    r;

   r = aex_simd_math_reduce( x, &q);
   r = aex_simd_math_select( aex_simd_math_sin_poly( r),
                             aex_simd_math_cos_poly( r),
                             -(uint32_t) (q & 1));
   return( aex_simd_math_flip_sign( r, ((uint32_t) q << 30) & 0x80000000u));
}


/* cos(x) = cos(r + q*pi/2):
 *   q even -> cos(r),  sign (-1)^(q/2)
 *   q odd  -> -sin(r), sign (-1)^((q-1)/2)
 * both collapse to  sign bit = ((q + 1) << 30) & 0x80000000 */
static inline float   aex_cosf( float x)
{
   int      q;
   float    r;

   r = aex_simd_math_reduce( x, &q);
   /* q odd -> -sin(r), q even -> cos(r): mask selects sin_poly where q is odd */
   r = aex_simd_math_select( aex_simd_math_cos_poly( r),
                             aex_simd_math_sin_poly( r),
                             -(uint32_t) (q & 1));
   return( aex_simd_math_flip_sign( r, ((uint32_t) (q + 1) << 30) & 0x80000000u));
}

#if defined(__AVX2__)

#define AEX_SIMD_MATH_HAVE_8 1

/* reduce 8 values with the same double-precision reduction as aex_simd_math_reduce;
 * the products of qf * pi/2 are formed in double, because in single precision
 * qf * pio2 rounds away the precision the reduction needs at large |x| */
static inline __m256   aex_simd_math_reduce8( __m256 x, __m256 qf)
{
   __m256d   pio2 = _mm256_set1_pd( AEX_SIMD_MATH_PIO2);
   __m256d   rlo;
   __m256d   rhi;

   rlo = _mm256_sub_pd( _mm256_cvtps_pd( _mm256_castps256_ps128( x)),
                        _mm256_mul_pd( _mm256_cvtps_pd( _mm256_castps256_ps128( qf)),
                                       pio2));
   rhi = _mm256_sub_pd( _mm256_cvtps_pd( _mm256_extractf128_ps( x, 1)),
                        _mm256_mul_pd( _mm256_cvtps_pd( _mm256_extractf128_ps( qf, 1)),
                                       pio2));
   return( _mm256_set_m128( _mm256_cvtpd_ps( rhi), _mm256_cvtpd_ps( rlo)));
}


static inline __m256   aex_simd_math_sin_poly8( __m256 r)
{
   __m256   r2 = _mm256_mul_ps( r, r);
   __m256   p  = _mm256_set1_ps( 2.7557319223985893e-06f);

   p = _mm256_add_ps( _mm256_mul_ps( p, r2), _mm256_set1_ps( -1.9841269841269841e-04f));
   p = _mm256_add_ps( _mm256_mul_ps( p, r2), _mm256_set1_ps( 8.3333333333333333e-03f));
   p = _mm256_add_ps( _mm256_mul_ps( p, r2), _mm256_set1_ps( -1.6666666666666666e-01f));
   return( _mm256_add_ps( r, _mm256_mul_ps( _mm256_mul_ps( r, r2), p)));
}


static inline __m256   aex_simd_math_cos_poly8( __m256 r)
{
   __m256   r2 = _mm256_mul_ps( r, r);
   __m256   p  = _mm256_set1_ps( -2.7557319223985893e-07f);

   p = _mm256_add_ps( _mm256_mul_ps( p, r2), _mm256_set1_ps( 2.4801587301587302e-05f));
   p = _mm256_add_ps( _mm256_mul_ps( p, r2), _mm256_set1_ps( -1.3888888888888889e-03f));
   p = _mm256_add_ps( _mm256_mul_ps( p, r2), _mm256_set1_ps( 4.1666666666666666e-02f));
   p = _mm256_add_ps( _mm256_mul_ps( p, r2), _mm256_set1_ps( -5.0e-01f));
   return( _mm256_add_ps( _mm256_set1_ps( 1.0f), _mm256_mul_ps( r2, p)));
}


/* quadrant selection and sign, exactly as in the scalar version:
 *   sin: q odd -> cos(r), sign bit (q << 30)
 *   cos: q odd -> sin(r), sign bit ((q + 1) << 30) */
static inline __m256   aex_simd_math_quadrant8( __m256 r, __m256i qi,
                                                int use_sin_for_odd, uint32_t add)
{
   __m256i   odd = _mm256_and_si256( qi, _mm256_set1_epi32( 1));
   __m256    m   = _mm256_castsi256_ps(
                      _mm256_cmpeq_epi32( odd, _mm256_set1_epi32( 1)));
   __m256    s   = aex_simd_math_sin_poly8( r);
   __m256    c   = aex_simd_math_cos_poly8( r);
   __m256    v   = use_sin_for_odd ? _mm256_blendv_ps( c, s, m)
                                   : _mm256_blendv_ps( s, c, m);
   __m256i   sign;

   sign = _mm256_and_si256(
             _mm256_slli_epi32( _mm256_add_epi32( qi, _mm256_set1_epi32( (int) add)),
                                30),
             _mm256_set1_epi32( (int) 0x80000000u));
   return( _mm256_castsi256_ps( _mm256_xor_si256( _mm256_castps_si256( v), sign)));
}


static inline void   aex_sinf8( float *restrict r, const float *restrict x)
{
   __m256    xv = _mm256_loadu_ps( x);
   __m256    qf = _mm256_round_ps( _mm256_mul_ps( xv, _mm256_set1_ps( (float) AEX_SIMD_MATH_2_PI)),
                                   _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
   __m256    rv = aex_simd_math_reduce8( xv, qf);

   _mm256_storeu_ps( r, aex_simd_math_quadrant8( rv, _mm256_cvtps_epi32( qf), 0, 0));
}


static inline void   aex_cosf8( float *restrict r, const float *restrict x)
{
   __m256    xv = _mm256_loadu_ps( x);
   __m256    qf = _mm256_round_ps( _mm256_mul_ps( xv, _mm256_set1_ps( (float) AEX_SIMD_MATH_2_PI)),
                                   _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
   __m256    rv = aex_simd_math_reduce8( xv, qf);

   _mm256_storeu_ps( r, aex_simd_math_quadrant8( rv, _mm256_cvtps_epi32( qf), 1, 1));
}

#else

static inline void   aex_sinf8( float *restrict r, const float *restrict x)
{
   int   i;

   for( i = 0; i < 8; i++)
      r[ i] = aex_sinf( x[ i]);
}


static inline void   aex_cosf8( float *restrict r, const float *restrict x)
{
   int   i;

   for( i = 0; i < 8; i++)
      r[ i] = aex_cosf( x[ i]);
}

#endif /* __AVX2__ */

#endif /* AEX_SIMD_MATH_H */

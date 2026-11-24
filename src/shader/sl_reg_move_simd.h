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

#ifndef SL_REG_MOVE_SIMD_H
#define SL_REG_MOVE_SIMD_H

#ifndef STDINT_H_INCLUDED
#define STDINT_H_INCLUDED
#include <stdint.h>
#endif

#ifndef STDdef_H_INCLUDED
#define STDdef_H_INCLUDED
#include <stddef.h>
#endif

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
#define SL_REG_MOVE_SIMD_X86 1
#endif

#if defined(SL_REG_MOVE_SIMD_X86)
#ifndef IMMINTRIN_H_INCLUDED
#define IMMINTRIN_H_INCLUDED
#include <immintrin.h>
#endif
#define SL_REG_MOVE_SIMD_AVX2_TARGET __attribute__((target("avx2")))
#define SL_REG_MOVE_SIMD_SSE2_TARGET __attribute__((target("sse2")))
#else
#define SL_REG_MOVE_SIMD_AVX2_TARGET
#define SL_REG_MOVE_SIMD_SSE2_TARGET
#endif

static inline void sl_reg_move_f2i_run_ref(int64_t *restrict dst,
                                           const float *restrict src,
                                           size_t n) {
  size_t i;

  for (i = 0; i < n; i++) {
    dst[i] = (int64_t) src[i];
  }
}

static inline size_t sl_reg_move_chain_run_ref(const uint8_t *chain, size_t n) {
  size_t i;

  for (i = 0; i < n; i++) {
    if (chain[i] != 1) break;
  }
  return i;
}

static inline size_t sl_reg_move_i64_uniform_run_ref(const int64_t *values,
                                                     size_t n,
                                                     int64_t value) {
  size_t i;

  for (i = 0; i < n; i++) {
    if (values[i] != value) break;
  }
  return i;
}

#if defined(SL_REG_MOVE_SIMD_X86)

SL_REG_MOVE_SIMD_SSE2_TARGET
static inline size_t sl_reg_move_chain_run_sse2(const uint8_t *chain, size_t n) {
  const __m128i one = _mm_set1_epi8(1);
  size_t i = 0;

  for (; i + 16 <= n; i += 16) {
    __m128i x = _mm_loadu_si128((const __m128i *) (chain + i));
    int mask = _mm_movemask_epi8(_mm_cmpeq_epi8(x, one));
    if (mask != 0xFFFF) {
      unsigned int diff = (unsigned int) (~mask) & 0xFFFF;
      return i + __builtin_ctz(diff);
    }
  }

  return i + sl_reg_move_chain_run_ref(chain + i, n - i);
}

SL_REG_MOVE_SIMD_AVX2_TARGET
static inline size_t sl_reg_move_chain_run_avx2(const uint8_t *chain, size_t n) {
  const __m256i one = _mm256_set1_epi8(1);
  size_t i = 0;

  for (; i + 32 <= n; i += 32) {
    __m256i x = _mm256_loadu_si256((const __m256i *) (chain + i));
    int mask = _mm256_movemask_epi8(_mm256_cmpeq_epi8(x, one));
    if (mask != -1) {
      unsigned int diff = ~(unsigned int) mask;
      return i + __builtin_ctz(diff);
    }
  }

  return i + sl_reg_move_chain_run_ref(chain + i, n - i);
}

SL_REG_MOVE_SIMD_AVX2_TARGET
static inline size_t sl_reg_move_i64_uniform_run_avx2(const int64_t *values,
                                                      size_t n,
                                                      int64_t value) {
  const __m256i expected = _mm256_set1_epi64x(value);
  size_t i = 0;

  for (; i + 4 <= n; i += 4) {
    __m256i x = _mm256_loadu_si256((const __m256i *) (values + i));
    int mask = _mm256_movemask_pd(_mm256_castsi256_pd(_mm256_cmpeq_epi64(x, expected)));
    if (mask != 0xF) {
      size_t j;
      for (j = 0; j < 4; j++) {
        if (values[i + j] != value) return i + j;
      }
    }
  }

  return i + sl_reg_move_i64_uniform_run_ref(values + i, n - i, value);
}

#endif

static inline int sl_reg_move_scan_simd_level(void) {
#if defined(SL_REG_MOVE_SIMD_X86)
  static int level = -1;

  if (level < 0) {
    if (__builtin_cpu_supports("avx2")) {
      level = 2;
    }
    else if (__builtin_cpu_supports("sse2")) {
      level = 1;
    }
    else {
      level = 0;
    }
  }
  return level;
#else
  return 0;
#endif
}

static inline size_t sl_reg_move_chain_run(const uint8_t *chain, size_t n) {
#if defined(SL_REG_MOVE_SIMD_X86)
  switch (sl_reg_move_scan_simd_level()) {
    case 2:
      return sl_reg_move_chain_run_avx2(chain, n);
    case 1:
      return sl_reg_move_chain_run_sse2(chain, n);
    default:
      break;
  }
#endif

  return sl_reg_move_chain_run_ref(chain, n);
}

static inline size_t sl_reg_move_i64_uniform_run(const int64_t *values,
                                                 size_t n,
                                                 int64_t value) {
#if defined(SL_REG_MOVE_SIMD_X86)
  if (sl_reg_move_scan_simd_level() == 2) {
    return sl_reg_move_i64_uniform_run_avx2(values, n, value);
  }
#endif

  return sl_reg_move_i64_uniform_run_ref(values, n, value);
}

#if defined(SL_REG_MOVE_SIMD_X86)

SL_REG_MOVE_SIMD_SSE2_TARGET
static inline void sl_reg_move_f2i_run_sse2(int64_t *restrict dst,
                                            const float *restrict src,
                                            size_t n) {
  const __m128 max_int32 = _mm_set1_ps(2147483648.0f);
  const __m128 min_int32 = _mm_set1_ps(-2147483648.0f);
  size_t i = 0;

  for (; i + 4 <= n; i += 4) {
    __m128 f = _mm_loadu_ps(src + i);
    __m128 over = _mm_or_ps(_mm_cmpge_ps(f, max_int32),
                            _mm_cmplt_ps(f, min_int32));
    if (_mm_movemask_ps(over)) {
      size_t j;
      for (j = 0; j < 4; j++) {
        dst[i + j] = (int64_t) src[i + j];
      }
      continue;
    }

    __m128i i32 = _mm_cvttps_epi32(f);
    __m128i sign = _mm_srai_epi32(i32, 31);
    _mm_storeu_si128((__m128i *) (dst + i), _mm_unpacklo_epi32(i32, sign));
    _mm_storeu_si128((__m128i *) (dst + i + 2), _mm_unpackhi_epi32(i32, sign));
  }

  sl_reg_move_f2i_run_ref(dst + i, src + i, n - i);
}

SL_REG_MOVE_SIMD_AVX2_TARGET
static inline void sl_reg_move_f2i_run_avx2(int64_t *restrict dst,
                                            const float *restrict src,
                                            size_t n) {
  const __m256 max_int32 = _mm256_set1_ps(2147483648.0f);
  const __m256 min_int32 = _mm256_set1_ps(-2147483648.0f);
  size_t i = 0;

  for (; i + 8 <= n; i += 8) {
    __m256 f = _mm256_loadu_ps(src + i);
    __m256 over = _mm256_or_ps(_mm256_cmp_ps(f, max_int32, _CMP_GE_OQ),
                               _mm256_cmp_ps(f, min_int32, _CMP_LT_OQ));
    if (_mm256_movemask_ps(over)) {
      size_t j;
      for (j = 0; j < 8; j++) {
        dst[i + j] = (int64_t) src[i + j];
      }
      continue;
    }

    __m256i i32 = _mm256_cvttps_epi32(f);
    __m256i lo = _mm256_cvtepi32_epi64(_mm256_castsi256_si128(i32));
    __m256i hi = _mm256_cvtepi32_epi64(_mm256_extracti128_si256(i32, 1));
    _mm256_storeu_si256((__m256i *) (dst + i), lo);
    _mm256_storeu_si256((__m256i *) (dst + i + 4), hi);
  }

  sl_reg_move_f2i_run_ref(dst + i, src + i, n - i);
}

#endif

static inline void sl_reg_move_f2i_run(int64_t *restrict dst,
                                       const float *restrict src,
                                       size_t n) {
#if defined(SL_REG_MOVE_SIMD_X86)
  static int level = -1;

  if (n < 8) {
    sl_reg_move_f2i_run_ref(dst, src, n);
    return;
  }

  if (level < 0) {
    if (__builtin_cpu_supports("avx2")) {
      level = 2;
    }
    else if (__builtin_cpu_supports("sse2")) {
      level = 1;
    }
    else {
      level = 0;
    }
  }

  switch (level) {
    case 2:
      sl_reg_move_f2i_run_avx2(dst, src, n);
      return;
    case 1:
      sl_reg_move_f2i_run_sse2(dst, src, n);
      return;
    default:
      break;
  }
#endif

  sl_reg_move_f2i_run_ref(dst, src, n);
}

#endif

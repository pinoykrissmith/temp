/* (inhale: Linux ARM64) The kernels' SSE2, SSE4.1 and FMA forms on NEON, by sse2neon 1.9.1 (MIT, sse2neon-LICENSE; the file is
   as published). Only the ARM64 build has this folder on its include path (build.rs), so <emmintrin.h> and the others come here.
   - The min and max with SSE's own rule (a NaN, or two zeros: the second operand), which the kernels' choices rely on.
   - MXCSR: the kernels save it and put it back, for x86's sticky flags; here nothing reads the FPSR's, and the FPCR stays as
     the game's thread has it (flush to zero, default NaN: host/hos_thread.c), so both do nothing.
   The AVX2 forms stay x86's: their condition is __AVX2__. */
#ifndef CLOTH_X86_INHALE_H
#define CLOTH_X86_INHALE_H
#define SSE2NEON_PRECISE_MINMAX 1
#define SSE2NEON_PRECISE_DIV 1
#define SSE2NEON_PRECISE_SQRT 1
#include "sse2neon.h"
/* (FMA3, which sse2neon leaves out: c - a * b in one rounding, both architectures' fused operation) */
static inline __attribute__((always_inline)) __m128 _mm_fnmadd_ps(__m128 a, __m128 b, __m128 c) {
    return vreinterpretq_m128_f32(vfmsq_f32(vreinterpretq_f32_m128(c), vreinterpretq_f32_m128(a), vreinterpretq_f32_m128(b)));
}
static inline __attribute__((always_inline)) __m128 _mm_fnmadd_ss(__m128 a, __m128 b, __m128 c) {
    return _mm_move_ss(a, _mm_fnmadd_ps(a, b, c));
}
#define _mm_getcsr() 0u
#define _mm_setcsr(x) ((void)(x))
#endif

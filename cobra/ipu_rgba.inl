// CBR2 IPU CSC, RGBA32 only. The caller retains DMA, FIFO, RGB16 and timing.
// SSE2 is part of the Windows x64 baseline. Unaligned and in-bounds loads.
#pragma once
#include <emmintrin.h>
#include <stdint.h>

namespace cbr_ipu {
inline __m128i channel(__m128i centered, __m128i chroma)
{
    // Center at 128 so 149*(Y-128) fits in int16. The remaining bias is
    // 149*(128-16) = 16688. An intermediate saturation below -32768 still
    // gives a negative result after bias. Above +32767 it always gives 255.
    const auto value = _mm_adds_epi16(_mm_adds_epi16(centered, chroma),
                                      _mm_set1_epi16(16688));
    return _mm_max_epi16(_mm_srai_epi16(value, 7), _mm_setzero_si128());
}

template<bool thresholds>
inline void rgbaBlock(uint8_t* dst, const uint8_t* y, const uint8_t* cb,
                      const uint8_t* cr, uint32_t t0, uint32_t t1)
{
    const auto zero = _mm_setzero_si128();
    const auto center = _mm_set1_epi16(128);
    auto expand = [&](const uint8_t* p) {
        const auto bytes = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p));
        return _mm_sub_epi16(_mm_unpacklo_epi8(bytes, zero), center);
    };
    for (int pair = 0; pair < 8; ++pair) {
        const auto u8 = expand(cb + pair * 8);
        const auto v8 = expand(cr + pair * 8);
        for (int half = 0; half < 2; ++half) {
            const auto u = half ? _mm_unpackhi_epi16(u8,u8) : _mm_unpacklo_epi16(u8,u8);
            const auto v = half ? _mm_unpackhi_epi16(v8,v8) : _mm_unpacklo_epi16(v8,v8);
            const auto red = _mm_mullo_epi16(v, _mm_set1_epi16(204));
            const auto green = _mm_add_epi16(_mm_mullo_epi16(v, _mm_set1_epi16(-104)),
                                             _mm_mullo_epi16(u, _mm_set1_epi16(-50)));
            // 258*(-128) would underflow a signed word. Add 2*u to Y before
            // saturating with 256*u. The first addition is always in range.
            const auto blue = _mm_slli_epi16(u, 8);
            const auto extra = _mm_add_epi16(u,u);
            for (int line = 0; line < 2; ++line) {
                const int offset = pair*32 + half*8 + line*16;
                const auto lum = _mm_mullo_epi16(expand(y + offset), _mm_set1_epi16(149));
                const auto r = channel(lum, red);
                const auto g = channel(lum, green);
                const auto b = channel(_mm_add_epi16(lum, extra), blue);
                auto a = center;
                if constexpr (thresholds) {
                    // t0 and t1 are 9-bit fields. Test t0 first even if t1<t0.
                    const auto m = _mm_max_epi16(r, _mm_max_epi16(g,b));
                    const auto small = _mm_cmpgt_epi16(_mm_set1_epi16(short(t0)),m);
                    const auto mid = _mm_cmpgt_epi16(_mm_set1_epi16(short(t1)),m);
                    a = _mm_andnot_si128(small, _mm_sub_epi16(center,
                                              _mm_and_si128(mid, _mm_set1_epi16(64))));
                }
                const auto rg = _mm_or_si128(r, _mm_slli_epi16(g,8));
                const auto ba = _mm_or_si128(b, _mm_slli_epi16(a,8));
                auto* out = reinterpret_cast<__m128i*>(dst + 4*offset);
                _mm_storeu_si128(out,   _mm_unpacklo_epi16(rg,ba));
                _mm_storeu_si128(out+1, _mm_unpackhi_epi16(rg,ba));
            }
        }
    }
}

inline void rgba(uint8_t* dst, const uint8_t* y, const uint8_t* cb,
                 const uint8_t* cr, uint32_t t0, uint32_t t1)
{
    if (t0 || t1) rgbaBlock<true>(dst,y,cb,cr,t0,t1);
    else rgbaBlock<false>(dst,y,cb,cr,0,0);
}
}

// Les calculs d'image faits à chaque image de la vidéo, par quatre ou huit points à la fois (SSE2 : tous les PC 64 bits).
// Rien que des lignes, sans dépendance : on peut les comparer point par point au calcul simple.
#pragma once
#include <emmintrin.h>
#include <algorithm>
#include <cstdint>
#include <cstring>

inline uint32_t mixPx(uint32_t p, uint32_t q, uint32_t w) {  // de P (w = 0) à Q (w = 256)
    return ((((p & 0xFF00FF) * (256 - w) + (q & 0xFF00FF) * w) >> 8) & 0xFF00FF) | ((((p >> 8) & 0xFF00FF) * (256 - w) + ((q >> 8) & 0xFF00FF) * w) & 0xFF00FF00);
}
// Une ligne de la vidéo (NV12, BT.709) en points de couleur. RGBA : rouge d'abord, sinon bleu d'abord. N pair.
inline void nv12Row(const uint8_t* y, const uint8_t* uv, int n, uint32_t* out, bool rgba) {
    const __m128i z = _mm_setzero_si128(), y0 = _mm_set1_epi16(16), c0 = _mm_set1_epi16(128), half = _mm_set1_epi16(8), one = _mm_set1_epi8(-1);
    const __m128i ky = _mm_set1_epi16(9539), kr = _mm_set1_epi16(14686), kb = _mm_set1_epi16(17305), kgu = _mm_set1_epi16(-1747), kgv = _mm_set1_epi16(-4366);
    alignas(16) uint8_t ty[16], tc[16];
    alignas(16) uint32_t to[16];
    for (int x = 0; x < n; x += 16) {
        const bool part = n - x < 16;
        if (part) memset(ty, 16, 16), memset(tc, 128, 16), memcpy(ty, y + x, n - x), memcpy(tc, uv + x, n - x);
        const __m128i Y = _mm_loadu_si128((const __m128i*)(part ? ty : y + x)), C = _mm_loadu_si128((const __m128i*)(part ? tc : uv + x));
        const __m128i u = _mm_and_si128(C, _mm_set1_epi16(255)), v = _mm_srli_epi16(C, 8);
        uint32_t* o = part ? to : out + x;
        for (int h = 0; h < 2; h++) {
            const __m128i yy = _mm_mulhi_epi16(_mm_slli_epi16(_mm_sub_epi16(h ? _mm_unpackhi_epi8(Y, z) : _mm_unpacklo_epi8(Y, z), y0), 7), ky);
            const __m128i uu = _mm_slli_epi16(_mm_sub_epi16(h ? _mm_unpackhi_epi16(u, u) : _mm_unpacklo_epi16(u, u), c0), 7);
            const __m128i vv = _mm_slli_epi16(_mm_sub_epi16(h ? _mm_unpackhi_epi16(v, v) : _mm_unpacklo_epi16(v, v), c0), 7);
            const __m128i b = _mm_add_epi16(yy, half);
            const __m128i R = _mm_srai_epi16(_mm_add_epi16(b, _mm_mulhi_epi16(vv, kr)), 4), B = _mm_srai_epi16(_mm_add_epi16(b, _mm_mulhi_epi16(uu, kb)), 4);
            const __m128i G = _mm_srai_epi16(_mm_add_epi16(b, _mm_add_epi16(_mm_mulhi_epi16(uu, kgu), _mm_mulhi_epi16(vv, kgv))), 4);
            const __m128i r = _mm_packus_epi16(R, R), g = _mm_packus_epi16(G, G), l = _mm_packus_epi16(B, B);
            const __m128i ag = _mm_unpacklo_epi8(rgba ? r : l, g), ra = _mm_unpacklo_epi8(rgba ? l : r, one);
            _mm_storeu_si128((__m128i*)(o + h * 8), _mm_unpacklo_epi16(ag, ra)), _mm_storeu_si128((__m128i*)(o + h * 8 + 4), _mm_unpackhi_epi16(ag, ra));
        }
        if (part) memcpy(out + x, to, size_t(n - x) * 4);
    }
}
inline void mixRow(const uint32_t* a, const uint32_t* b, uint32_t w, int n, uint32_t* o) {  // entre deux lignes
    if (!w || a == b) { if (o != a) memcpy(o, a, size_t(n) * 4); return; }
    const __m128i z = _mm_setzero_si128(), wa = _mm_set1_epi16(short(256 - w)), wb = _mm_set1_epi16(short(w));
    int x = 0;
    for (; x + 4 <= n; x += 4) {
        const __m128i p = _mm_loadu_si128((const __m128i*)(a + x)), q = _mm_loadu_si128((const __m128i*)(b + x));
        const __m128i l = _mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(p, z), wa), _mm_mullo_epi16(_mm_unpacklo_epi8(q, z), wb));
        const __m128i h = _mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(p, z), wa), _mm_mullo_epi16(_mm_unpackhi_epi8(q, z), wb));
        _mm_storeu_si128((__m128i*)(o + x), _mm_packus_epi16(_mm_srli_epi16(l, 8), _mm_srli_epi16(h, 8)));
    }
    for (; x < n; x++) o[x] = mixPx(a[x], b[x], w);
}
inline void stretchRow(const uint32_t* a, int from, uint32_t* o, int to) {  // une ligne étirée ou serrée en largeur
    const uint32_t step = (uint32_t)((uint64_t(from) << 16) / to);
    uint32_t x16 = step > 65536 ? step / 2 - 32768 : 0;
    const __m128i z = _mm_setzero_si128();
    int x = 0;
    for (; x + 2 <= to && ((x16 + step) >> 16) + 1 < (uint32_t)from; x += 2, x16 += step * 2) {
        const uint32_t s = x16 + step, w0 = (x16 >> 8) & 255, w1 = (s >> 8) & 255;
        const __m128i p = _mm_loadl_epi64((const __m128i*)(a + (x16 >> 16))), q = _mm_loadl_epi64((const __m128i*)(a + (s >> 16)));
        const __m128i l = _mm_unpacklo_epi8(_mm_unpacklo_epi32(p, q), z), r = _mm_unpacklo_epi8(_mm_srli_si128(_mm_unpacklo_epi32(p, q), 8), z);
        const __m128i w = _mm_unpacklo_epi64(_mm_set1_epi16(short(w0)), _mm_set1_epi16(short(w1)));
        const __m128i m = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(l, _mm_sub_epi16(_mm_set1_epi16(256), w)), _mm_mullo_epi16(r, w)), 8);
        _mm_storel_epi64((__m128i*)(o + x), _mm_packus_epi16(m, m));
    }
    for (; x < to; x++, x16 += step) {
        const uint32_t i = x16 >> 16, j = std::min<uint32_t>(i + 1, from - 1);
        o[x] = mixPx(a[i], a[j], (x16 >> 8) & 255);
    }
}
inline void swapRow(const uint32_t* a, int n, uint32_t* o) {  // bleu d'abord -> rouge d'abord, et rien de transparent
    const __m128i ag = _mm_set1_epi32((int)0x0000FF00), rb = _mm_set1_epi32(255), al = _mm_set1_epi32((int)0xFF000000);
    int x = 0;
    for (; x + 4 <= n; x += 4) {
        const __m128i p = _mm_loadu_si128((const __m128i*)(a + x));
        _mm_storeu_si128((__m128i*)(o + x), _mm_or_si128(_mm_or_si128(al, _mm_and_si128(p, ag)), _mm_or_si128(_mm_and_si128(_mm_srli_epi32(p, 16), rb), _mm_slli_epi32(_mm_and_si128(p, rb), 16))));
    }
    for (; x < n; x++) o[x] = 0xFF000000u | (a[x] & 0x00FF00) | (a[x] >> 16 & 255) | (a[x] & 255) << 16;
}
inline void overRow(uint32_t* p, const uint32_t* s, int n) {  // l'appli S posée sur la vidéo P
    const __m128i z = _mm_setzero_si128(), full = _mm_set1_epi16(255), r = _mm_set1_epi16(128);
    int x = 0;
    for (; x + 4 <= n; x += 4) {
        const __m128i t = _mm_loadu_si128((const __m128i*)(s + x));
        if (_mm_movemask_epi8(_mm_cmpeq_epi32(t, z)) == 0xFFFF) continue;  // rien à cet endroit
        const __m128i q = _mm_loadu_si128((const __m128i*)(p + x));
        auto side = [&](__m128i a, __m128i b) {
            const __m128i k = _mm_sub_epi16(full, _mm_shufflehi_epi16(_mm_shufflelo_epi16(a, 0xFF), 0xFF));
            return _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(b, k), r), 8);
        };
        const __m128i m = _mm_packus_epi16(side(_mm_unpacklo_epi8(t, z), _mm_unpacklo_epi8(q, z)), side(_mm_unpackhi_epi8(t, z), _mm_unpackhi_epi8(q, z)));
        const __m128i none = _mm_cmpeq_epi32(t, z);
        _mm_storeu_si128((__m128i*)(p + x), _mm_or_si128(_mm_and_si128(none, q), _mm_andnot_si128(none, _mm_add_epi32(t, m))));
    }
    for (; x < n; x++) if (s[x]) { const uint32_t a = 255 - (s[x] >> 24); p[x] = s[x] + ((((p[x] & 0xFF00FF) * a + 0x800080) >> 8 & 0xFF00FF) | (((p[x] >> 8 & 0xFF00FF) * a + 0x800080) & 0xFF00FF00)); }
}

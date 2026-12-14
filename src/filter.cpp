#include "filter.h"
#include "config.h"
#include "ddhook.h"
#include "gta1.h"
#include "log.h"
#include "lowcolor.h"
#include "parallel.h"

#include <windows.h>
#include <emmintrin.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace filter
{
    namespace
    {
        bool Frame(gta1::DrawBuffer& b)
        {
            return gta1::InGame() && gta1::GetDrawBuffer(b) && b.bytesPerPixel == 4 && ddhook::FastToRead(b.bits);
        }

        // Aufwand festhalten: einmal nach dem Einschalten, mit der Debug-Anzeige laufend
        class Timer
        {
        public:
            explicit Timer(const char* name) : m_name(name) {}
            void Begin() { QueryPerformanceCounter(&m_start); }
            void End(const gta1::DrawBuffer& b)
            {
                LARGE_INTEGER now, f;
                QueryPerformanceCounter(&now);
                m_spent += now.QuadPart - m_start.QuadPart;
                if (++m_frames < 300)
                    return;
                QueryPerformanceFrequency(&f);
                if (g_cfg.showInfo || m_logged++ < 1)
                    LOG("Bildfilter %s: %.2f ms je Bild (%dx%d, %d Threads)", m_name, m_spent * 1000.0 / f.QuadPart / m_frames,
                        b.width, b.height, parallel::Threads());
                m_spent = 0;
                m_frames = 0;
            }

        private:
            const char* m_name;
            LARGE_INTEGER m_start = {};
            LONGLONG m_spent = 0;
            int m_frames = 0, m_logged = 0;
        };

        // --- Weiche Texturen ---
        // Das Spiel vergrößert seine Texturen, indem es jeden Texturpunkt zu einem Rechteck aus k Pixeln macht. Über
        // genau diese Breite gemittelt, ergibt das den Verlauf von Punkt zu Punkt, den ein Grafikchip beim linearen
        // Filtern zeichnet - und das ohne Eingriff in die Zeichenroutinen des Spiels.
        struct Kernel
        {
            int reach = 0;               // so viele Pixel weit zu jeder Seite; 0 = nichts zu tun
            __m128i inner, outer;        // Gewichte (16 Bit Nachkommastellen): innen voll, die beiden äußersten anteilig

            explicit Kernel(float k)
            {
                inner = outer = _mm_setzero_si128();
                if (k < 1.05f)
                    return;
                k = std::min(k, 16.0f);
                const float half = (k - 1) / 2;
                reach = (int)std::ceil(half);
                inner = _mm_set1_epi16((short)(unsigned short)(65535.0f / k));
                outer = _mm_set1_epi16((short)(unsigned short)(65535.0f / k * (half - (reach - 1))));
            }

            // Summe der inneren und der beiden äußeren Werte -> Mittelwert, je 16 Bit
            __m128i Mean(__m128i sum, __m128i ends) const
            {
                const __m128i v = _mm_add_epi16(_mm_mulhi_epu16(_mm_slli_epi16(sum, 4), inner),
                                                _mm_mulhi_epu16(_mm_slli_epi16(ends, 4), outer));
                return _mm_srli_epi16(_mm_add_epi16(v, _mm_set1_epi16(8)), 4);
            }
        };

        struct SmoothJob
        {
            gta1::DrawBuffer b;
            Kernel across, down;
        };

        std::vector<uint32_t> s_rows;   // Bild nach dem waagerechten Durchgang

        __m128i Load1(const uint32_t* p)
        {
            return _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)*p), _mm_setzero_si128());
        }

        void SmoothAcross(int first, int last, void* ctx)
        {
            const SmoothJob& job = *static_cast<const SmoothJob*>(ctx);
            const int W = job.b.width, r = job.across.reach;
            std::vector<uint32_t> wide(W + 2 * r + 2);   // Zeile mit wiederholtem Rand
            for (int y = first; y < last; ++y)
            {
                const uint32_t* src = reinterpret_cast<const uint32_t*>(job.b.bits + (size_t)y * job.b.pitch);
                uint32_t* dst = &s_rows[(size_t)y * W];
                if (!r)
                {
                    memcpy(dst, src, (size_t)W * 4);
                    continue;
                }
                std::fill_n(wide.begin(), r, src[0]);
                memcpy(&wide[r], src, (size_t)W * 4);
                std::fill_n(wide.begin() + r + W, r + 2, src[W - 1]);
                const uint32_t* p = wide.data();   // p[x] liegt r Pixel links von Spalte x
                __m128i sum = _mm_setzero_si128();
                for (int i = 1; i < 2 * r; ++i)
                    sum = _mm_add_epi16(sum, Load1(p + i));
                for (int x = 0; x < W; ++x, ++p)
                {
                    const __m128i v = job.across.Mean(sum, _mm_add_epi16(Load1(p), Load1(p + 2 * r)));
                    dst[x] = (uint32_t)_mm_cvtsi128_si32(_mm_packus_epi16(v, v));
                    sum = _mm_sub_epi16(_mm_add_epi16(sum, Load1(p + 2 * r)), Load1(p + 1));
                }
            }
        }

        void SmoothDown(int first, int last, void* ctx)
        {
            const SmoothJob& job = *static_cast<const SmoothJob*>(ctx);
            const int W = job.b.width, H = job.b.height, r = job.down.reach;
            const auto row = [&](int y) { return &s_rows[(size_t)std::clamp(y, 0, H - 1) * W]; };
            const __m128i zero = _mm_setzero_si128();
            std::vector<uint16_t> sums((size_t)(W + 1) * 4, 0);   // je Spalte die Summe der inneren Zeilen
            for (int y = first - r + 1; y <= first + r - 1; ++y)
            {
                const uint8_t* s = reinterpret_cast<const uint8_t*>(row(y));
                for (int i = 0; i < W * 4; ++i)
                    sums[i] = uint16_t(sums[i] + s[i]);
            }
            for (int y = first; y < last; ++y)
            {
                uint32_t* dst = reinterpret_cast<uint32_t*>(job.b.bits + (size_t)y * job.b.pitch);
                if (!r)
                {
                    memcpy(dst, row(y), (size_t)W * 4);
                    continue;
                }
                const uint32_t *above = row(y - r), *below = row(y + r), *leaving = row(y - r + 1);
                for (int x = 0; x < W; x += 2)
                {
                    // Zwei Pixel auf einmal, das letzte einer ungeraden Breite allein
                    const bool pair = x + 1 < W;
                    const auto load = [&](const uint32_t* p) {
                        return _mm_unpacklo_epi8(pair ? _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p + x))
                                                      : _mm_cvtsi32_si128((int)p[x]), zero);
                    };
                    __m128i* at = reinterpret_cast<__m128i*>(&sums[(size_t)x * 4]);
                    const __m128i sum = _mm_loadu_si128(at), in = load(below);
                    const __m128i v = job.down.Mean(sum, _mm_add_epi16(load(above), in));
                    const __m128i out = _mm_packus_epi16(v, v);
                    if (pair)
                        _mm_storel_epi64(reinterpret_cast<__m128i*>(dst + x), out);
                    else
                        dst[x] = (uint32_t)_mm_cvtsi128_si32(out);
                    _mm_storeu_si128(at, _mm_sub_epi16(_mm_add_epi16(sum, in), load(leaving)));
                }
            }
        }

        // --- Grobe Pixel ---
        struct PixelJob
        {
            gta1::DrawBuffer b;
            int size;
        };

        // Wie ein Bild mit weniger Zeilen und Spalten: jeder Block bekommt die Farbe seines mittleren Pixels
        void PixelateRows(int first, int last, void* ctx)
        {
            const PixelJob& job = *static_cast<const PixelJob*>(ctx);
            const int W = job.b.width, H = job.b.height, n = job.size;
            std::vector<uint32_t> line(W);
            for (int block = first; block < last; ++block)
            {
                const int top = block * n, bottom = std::min(top + n, H);
                const uint32_t* src = reinterpret_cast<const uint32_t*>(job.b.bits + (size_t)std::min(top + n / 2, H - 1) * job.b.pitch);
                for (int x = 0; x < W; x += n)
                {
                    const uint32_t c = src[std::min(x + n / 2, W - 1)];
                    std::fill(line.begin() + x, line.begin() + std::min(x + n, W), c);
                }
                for (int y = top; y < bottom; ++y)
                    memcpy(job.b.bits + (size_t)y * job.b.pitch, line.data(), (size_t)W * 4);
            }
        }

        // --- 256 Farben ---
        // Nächste Palettenfarbe je Farbe mit 6 Bit pro Kanal, so genau wie die Palette selbst
        uint8_t s_nearest[64 * 64 * 64];
        bool s_nearestReady = false;

        void FillNearest(int first, int last, void* ctx)
        {
            const uint32_t* pal = static_cast<const uint32_t*>(ctx);
            for (int r = first; r < last; ++r)
                for (int g = 0; g < 64; ++g)
                    for (int b = 0; b < 64; ++b)
                    {
                        const int R = (r * 255 + 31) / 63, G = (g * 255 + 31) / 63, B = (b * 255 + 31) / 63;
                        int best = 0, bestDist = INT_MAX;
                        for (int i = 0; i < 256; ++i)
                        {
                            // Gewichtet wie die Helligkeit: so entstand auch die Farbwahl der Originalgrafik
                            const int dr = R - int((pal[i] >> 16) & 255), dg = G - int((pal[i] >> 8) & 255), db = B - int(pal[i] & 255);
                            const int dist = 30 * dr * dr + 59 * dg * dg + 11 * db * db;
                            if (dist < bestDist)
                            {
                                bestDist = dist;
                                best = i;
                            }
                        }
                        s_nearest[(r << 12) | (g << 6) | b] = (uint8_t)best;
                    }
        }

        struct ReduceJob
        {
            gta1::DrawBuffer b;
            const uint32_t* pal;
        };

        void ReduceRows(int first, int last, void* ctx)
        {
            const ReduceJob& job = *static_cast<const ReduceJob*>(ctx);
            for (int y = first; y < last; ++y)
            {
                uint32_t* p = reinterpret_cast<uint32_t*>(job.b.bits + (size_t)y * job.b.pitch);
                for (int x = 0; x < job.b.width; ++x)
                {
                    const uint32_t c = p[x];
                    p[x] = job.pal[s_nearest[((c >> 6) & 0x3F000) | ((c >> 4) & 0xFC0) | ((c >> 2) & 0x3F)]];
                }
            }
        }
    }

    void Smooth()
    {
        if (!g_cfg.smoothTextures)
            return;
        static Timer s_timer("weiche Texturen");
        float kx, ky;
        gta1::DrawBuffer b;
        if (!Frame(b) || !gta1::PixelsPerTexel(kx, ky))
            return;
        // "stark" mittelt über zwei Texturpunkte: damit wirkt der Filter auch bei 600 Bildzeilen, wo ein Texturpunkt
        // kaum größer als ein Pixel ist
        const float width = g_cfg.smoothTextures == 2 ? 2.0f : 1.0f;
        const SmoothJob job = { b, Kernel(kx * width), Kernel(ky * width) };
        if (!job.across.reach && !job.down.reach)
            return;
        s_timer.Begin();
        s_rows.resize((size_t)b.width * b.height + 1);
        parallel::For(b.height, 32, &SmoothAcross, const_cast<SmoothJob*>(&job));
        parallel::For(b.height, 64, &SmoothDown, const_cast<SmoothJob*>(&job));
        s_timer.End(b);
    }

    void Pixelate()
    {
        if (g_cfg.lowColor < 2)
            return;
        PixelJob job;
        if (!Frame(job.b))
            return;
        // Pixel so groß wie bei rund 300 bzw. 200 Bildzeilen (320x200 war die kleine Auflösung unter DOS)
        const int coarse = std::max(2, (job.b.height + 150) / 300);
        job.size = g_cfg.lowColor == 2 ? coarse : std::max(coarse + 1, (job.b.height + 100) / 200);
        parallel::For((job.b.height + job.size - 1) / job.size, 8, &PixelateRows, &job);
    }

    void Reduce()
    {
        if (!g_cfg.lowColor)
            return;
        static Timer s_timer("256 Farben");
        ReduceJob job;
        if (!Frame(job.b))
        {
            static bool s_warned = false;
            if (!s_warned && gta1::InGame() && gta1::GetDrawBuffer(job.b))
            {
                s_warned = true;
                LOG("Bildfilter: brauchen 32 Bit Farbtiefe und ein zügig lesbares Bild (hier %d Byte je Pixel) - es wirkt nur "
                    "die 8-Bit-Grafik selbst", job.b.bytesPerPixel);
            }
            return;
        }
        job.pal = lowcolor::Palette();
        if (!job.pal)
            return;
        if (!s_nearestReady)
        {
            parallel::For(64, 4, &FillNearest, const_cast<uint32_t*>(job.pal));
            s_nearestReady = true;
        }
        s_timer.Begin();
        parallel::For(job.b.height, 32, &ReduceRows, &job);
        s_timer.End(job.b);
    }

    bool Available()
    {
        // Erst im Level zeigt sich, ob das Bild taugt; vorher gelten die Filter als verfügbar
        gta1::DrawBuffer b;
        return !gta1::GetDrawBuffer(b) || (b.bytesPerPixel == 4 && ddhook::FastToRead(b.bits));
    }
}

// Volume automatique : mesure le niveau ressenti (ITU-R BS.1770, comme les télés et YouTube) et rend le réglage qui met
// tout au même niveau. Un seul réglage pour toute la vidéo, qui bouge doucement : les passages calmes restent calmes.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>

constexpr float kLoudAim = -14.f;                    // le niveau de YouTube
constexpr float kLoudUp = 10.f, kLoudDown = -18.f;   // on ne monte pas un souffle, on baisse autant qu'il faut
constexpr size_t kLimStep = 240;                     // 5 ms

class Loud {  // ce qu'on sait d'une vidéo : gardé après un saut, un changement de qualité ou un retour dessus
public:
    void add(double lufs, bool live) {
        std::lock_guard<std::mutex> l(m_mx);
        if (live) for (double& w : m_w) w *= 0.99944;  // un direct change : la mesure oublie en 3 minutes
        if (!(lufs > kLow)) return;                    // le silence ne compte pas
        m_w[std::min<int>(kBins - 1, int((lufs - kLow) * 4))] += 0.1, m_heard += 0.1;
        settle();
    }
    float gain() { std::lock_guard<std::mutex> l(m_mx); return m_gain; }    // en décibels
    float level() { std::lock_guard<std::mutex> l(m_mx); return m_level; }  // le niveau mesuré
private:
    static constexpr int kBins = 304;
    static constexpr double kLow = -70;
    static double power(int i) {
        static const struct Tab { double p[kBins]; Tab() { for (int i = 0; i < kBins; i++) p[i] = std::pow(10, (kLow + (i + 0.5) / 4) / 10); } } t;
        return t.p[i];
    }
    double mean(int from, double w, double e) const {
        for (int i = from; i < kBins; i++) w += m_w[i], e += m_w[i] * power(i);
        return w > 0 ? 10 * std::log10(e / w) : kLow;
    }
    void settle() {
        const int gate = std::clamp(int((mean(0, 0, 0) - 10 - kLow) * 4), 0, kBins - 1);  // dix de moins que la moyenne : une pause, pas le contenu
        m_level = (float)mean(gate, 0, 0);
        // au début on ne sait presque rien : on part du niveau courant des vidéos, qui compte de moins en moins
        const double w = 1.5 * std::max(0.0, 1 - m_heard / 20);
        const float g = std::clamp(kLoudAim - (float)mean(gate, w, w * std::pow(10, -1.2)), kLoudDown, kLoudUp);
        m_gain = std::min(g, float(m_heard) * 0.4f);  // une intro calme n'est pas une vidéo calme : on monte peu à peu
    }
    std::mutex m_mx;
    double m_w[kBins]{}, m_heard = 0;
    float m_gain = -2, m_level = -70;
};

class Meter {  // écoute le son qui arrive : 48000 Hz, gauche et droite
public:
    template <class F> void feed(const int16_t* s, size_t n, F&& each) {  // EACH reçoit le niveau, tous les dixièmes de seconde
        for (size_t i = 0; i + 1 < n; i += 2) {
            for (int c = 0; c < 2; c++) {
                double* z = m_z[c];
                const double x = s[i + c] / 32768.0, y = 1.53512485958697 * x + z[0];
                z[0] = -2.69169618940638 * x + 1.69065929318241 * y + z[1], z[1] = 1.19839281085285 * x - 0.73248077421585 * y;
                const double v = y + z[2];
                z[2] = -2 * y + 1.99004745483398 * v + z[3], z[3] = y - 0.99007225036621 * v;
                m_sum += v * v;
            }
            if (++m_n < 4800) continue;
            for (auto& z : m_z) for (double& v : z) if (std::fabs(v) < 1e-12) v = 0;  // des nombres minuscules ralentiraient tout
            m_last[m_at++ & 3] = m_sum, m_n = 0, m_sum = 0;
            if (m_at < 4) continue;
            const double e = (m_last[0] + m_last[1] + m_last[2] + m_last[3]) / (4 * 4800);
            each(e > 1e-10 ? -0.691 + 10 * std::log10(e) : -100.0);
        }
    }
private:
    double m_z[2][4]{}, m_sum = 0, m_last[4]{};
    unsigned m_at = 0, m_n = 0;
};

class Level {  // applique le réglage au son qui sort
public:
    void start(float db) { m_db = db; }
    float db() const { return m_db; }
    // B : le bloc, N échantillons (gauche et droite comptent chacun). NEXT : la suite, pour voir venir un bruit fort.
    void run(int16_t* b, size_t n, const int16_t* next, size_t nn, float v0, float v1, float want, bool on) {
        if (on != m_on) m_on = on, m_hurry = true;
        if (!on) want = 0;
        const float d = want - m_db, up = m_hurry ? 1 : 0.06f, down = m_hurry ? 1 : 0.4f;  // par bloc de 40 ms
        if (std::fabs(d) <= (d > 0 ? up : down)) m_hurry = false;
        const float db = m_db + std::clamp(d, -down, up), a = v0 * std::pow(10.f, m_db / 20), e = v1 * std::pow(10.f, db / 20);
        m_db = db;
        const float slope = (e - a) / n;
        if (m_low == 1 && std::max(a, e) <= 1) {  // rien ne peut saturer
            for (size_t j = 0; j < n; j++) b[j] = (int16_t)(b[j] * (a + slope * j));
            return;
        }
        // Un bruit trop fort est baissé juste avant qu'il arrive, puis relâché en un dixième de seconde.
        auto room = [](const int16_t* s, size_t k, float g) {
            int p = 0;
            for (size_t j = 0; j < k; j++) p = std::max(p, std::abs(int(s[j])));
            return p * g > 32000 ? 32000 / (p * g) : 1.f;
        };
        const size_t step = kLimStep * 2;
        float need = room(b, std::min(step, n), std::max(a, a + slope * step));
        for (size_t at = 0; at < n; at += step) {
            const size_t k = std::min(step, n - at), after = at + k;
            const bool in = after < n;
            const float g1 = a + slope * after, g2 = in ? a + slope * std::min(n, after + step) : e;
            const float then = in ? room(b + after, std::min(step, n - after), std::max(g1, g2)) : room(next, std::min(step, nn), e * 1.05f);
            const float to = std::min({need, then, m_low + (1.02f - m_low) * 0.05f, 1.f});
            for (size_t j = 0; j < k; j++) {
                const float x = b[at + j] * (a + slope * (at + j)) * (m_low + (to - m_low) * float(j) / k);
                b[at + j] = (int16_t)std::clamp(x, -32767.f, 32767.f);
            }
            m_low = to, need = then;
        }
    }
private:
    float m_db = 0, m_low = 1;
    bool m_on = true, m_hurry = false;
};

#include "Tempo.h"

#include <algorithm>
#include <cmath>
#include <new>
#include <vector>

namespace loop {

float detectTempo(const float *x, int n, int sampleRate) {
    if (n < sampleRate * 2) return 0;
    const int hop = std::max(1, sampleRate / 200);  // courbe d'attaques échantillonnée toutes les 5 ms
    const double envRate = (double) sampleRate / hop;
    const int frames = n / hop;

    std::vector<float> env;
    try {
        env.resize(frames);
    } catch (const std::bad_alloc &) {
        return 0;
    }

    // Énergie par tranche dans deux bandes (grave : grosse caisse, basse ; reste : caisse claire, charleston),
    // compressée en logarithme ; une attaque est une hausse d'une tranche à la suivante.
    const float a = (float) (1.0 - std::exp(-2.0 * M_PI * 150.0 / sampleRate));
    float lp = 0, prevLo = 0, prevHi = 0;
    double mean = 0;
    for (int f = 0; f < frames; f++) {
        const float *p = x + (size_t) f * hop;
        float eLo = 0, eHi = 0;
        for (int i = 0; i < hop; i++) {
            lp += a * (p[i] - lp);
            float hi = p[i] - lp;
            eLo += lp * lp;
            eHi += hi * hi;
        }
        float cLo = std::log1p(100.f * std::sqrt(eLo / hop));
        float cHi = std::log1p(100.f * std::sqrt(eHi / hop));
        env[f] = std::max(0.f, cLo - prevLo) + std::max(0.f, cHi - prevHi);
        prevLo = cLo;
        prevHi = cHi;
        mean += env[f];
    }
    mean /= frames;
    for (float &v : env) v -= (float) mean;

    auto autocorr = [&](int lag) -> double {
        if (lag < 0 || lag >= frames) return 0;
        double s = 0;
        for (int i = 0; i + lag < frames; i++) s += (double) env[i] * env[i + lag];
        return s / (frames - lag);
    };

    const double ac0 = autocorr(0);
    if (ac0 < 1e-9) return 0;  // aucun relief : silence ou son tenu

    const int lagMin = (int) (envRate * 60 / 200);  // 200 BPM
    const int lagMax = std::min((int) (envRate * 60 / 50), frames / 2);  // 50 BPM
    if (lagMax <= lagMin) return 0;
    const int cacheSize = std::min(frames / 2, lagMax * 4) + 2;
    std::vector<double> ac(cacheSize);
    for (int l = 0; l < cacheSize; l++) ac[l] = autocorr(l);
    auto at = [&](int lag) { return lag < cacheSize ? ac[lag] : 0.0; };

    int bestLag = 0;
    double bestScore = -1e30;
    for (int lag = lagMin; lag <= lagMax; lag++) {
        // une vraie période se retrouve aussi à ses multiples
        double s = at(lag) + 0.5 * at(2 * lag) + 0.25 * at(4 * lag);
        double octaves = std::log2(envRate * 60 / lag / 120.0);
        s *= std::exp(-0.5 * (octaves / 0.9) * (octaves / 0.9));
        if (s > bestScore) {
            bestScore = s;
            bestLag = lag;
        }
    }
    if (bestLag == 0 || at(bestLag) / ac0 < 0.1) return 0;  // pas de pulsation nette

    // Maximum local au voisinage de `center`, affiné entre deux tranches par interpolation parabolique.
    auto peakNear = [&](double center, int radius) -> double {
        int c = (int) std::lround(center);
        int best = c;
        double bestV = -1e30;
        for (int l = std::max(1, c - radius); l <= std::min(cacheSize - 2, c + radius); l++) {
            if (ac[l] > bestV) {
                bestV = ac[l];
                best = l;
            }
        }
        double y0 = ac[best - 1], y1 = ac[best], y2 = ac[best + 1];
        double denom = y0 - 2 * y1 + y2;
        double shift = std::fabs(denom) > 1e-12 ? 0.5 * (y0 - y2) / denom : 0;
        return best + std::clamp(shift, -0.5, 0.5);
    };

    // La période est mesurée sur son plus grand multiple disponible : l'erreur est divisée d'autant.
    double period = peakNear(bestLag, 2);
    for (int k = 2; k * period < cacheSize - 3; k *= 2) {
        double p = peakNear(k * period, 2 + k / 2) / k;
        if (std::fabs(p / period - 1) > 0.03) break;  // ce multiple ne correspond pas à un pic : on s'arrête
        period = p;
    }
    return (float) (envRate * 60 / period);
}

}  // namespace loop

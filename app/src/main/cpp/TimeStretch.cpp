#include "TimeStretch.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <vector>

namespace loop {

namespace {

/** Ressemblance entre deux segments (corrélation normalisée, calculée sur un échantillon sur `step`). */
inline float similarity(const float *a, const float *ref, int n, int step) {
    float corr = 0, energy = 1e-9f;
    for (int i = 0; i < n; i += step) {
        corr += a[i] * ref[i];
        energy += a[i] * a[i];
    }
    return corr / std::sqrt(energy);
}

}  // namespace

bool timeStretch(const float *in, int inLen, float *out, int outLen, int sampleRate) {
    if (inLen <= 0 || outLen <= 0) return true;
    std::memset(out, 0, sizeof(float) * outLen);

    const int hop = std::max(8, (int) (sampleRate * 0.02));  // pas de synthèse : 20 ms
    const int win = hop * 2;                                 // fenêtre de 40 ms, recouvrement de moitié
    const int search = std::max(4, (int) (sampleRate * 0.012));

    if (inLen < win * 2) {
        // trop court pour des fenêtres : simple interpolation (la hauteur change, sans importance ici)
        for (int i = 0; i < outLen; i++) {
            double pos = (double) i * inLen / outLen;
            int k = std::min((int) pos, inLen - 1);
            float next = in[std::min(k + 1, inLen - 1)];
            out[i] = in[k] + (next - in[k]) * (float) (pos - k);
        }
        return true;
    }

    // entrée bordée de zéros, pour lire sans test de bornes autour du début et de la fin
    const int pad = win + search + hop;
    std::vector<float> x;
    std::vector<float> window;
    try {
        x.assign((size_t) inLen + 2 * (size_t) pad, 0.f);
        window.resize(win);
    } catch (const std::bad_alloc &) {
        return false;
    }
    std::memcpy(x.data() + pad, in, sizeof(float) * inLen);
    const float *src = x.data() + pad;  // src[i] valide pour -pad <= i < inLen + pad
    for (int i = 0; i < win; i++) window[i] = 0.5f - 0.5f * std::cos(2.0 * M_PI * i / win);

    const double analysisHop = (double) hop * inLen / outLen;
    const int maxStart = inLen + pad - win;
    // La trame 0 commence une demi-fenêtre avant le début, pour que le son démarre à plein niveau.
    long chosen = -hop;
    for (int m = 0;; m++) {
        long outStart = (long) (m - 1) * hop;
        if (outStart >= outLen) break;
        if (m > 0) {
            long nominal = std::lround((m - 1) * analysisHop);
            // suite naturelle de la trame précédente : le segment qui s'y raccorderait sans défaut
            long natural = std::min<long>(chosen + hop, maxStart);
            const float *ref = src + natural;
            long lo = std::max<long>(nominal - search, -pad);
            long hi = std::min<long>(nominal + search, maxStart);
            long best = std::clamp(nominal, lo, hi);
            if (natural >= lo && natural <= hi) {
                best = natural;  // tombe dans la zone de recherche : raccord parfait
            } else {
                float bestScore = -1e30f;
                for (long p = lo; p <= hi; p += 2) {
                    float s = similarity(src + p, ref, hop, 4);
                    if (s > bestScore) { bestScore = s; best = p; }
                }
                for (long p = std::max(lo, best - 1); p <= std::min(hi, best + 1); p++) {
                    float s = similarity(src + p, ref, hop, 4);
                    if (s > bestScore) { bestScore = s; best = p; }
                }
            }
            chosen = best;
        }
        const float *seg = src + chosen;
        int from = (int) std::max<long>(0, -outStart);
        int to = (int) std::min<long>(win, outLen - outStart);
        for (int i = from; i < to; i++) out[outStart + i] += seg[i] * window[i];
    }
    return true;
}

namespace {

/** Passe-bas du 4e ordre (deux cellules de Butterworth), contre le repliement quand on monte la hauteur. */
void lowpass(float *x, int n, double cutoff, int sampleRate) {
    double w0 = 2 * M_PI * cutoff / sampleRate;
    double cosw = std::cos(w0), alpha = std::sin(w0) / (2 * 0.7071);
    double a0 = 1 + alpha;
    auto b0 = (float) ((1 - cosw) / 2 / a0), b1 = (float) ((1 - cosw) / a0), b2 = b0;
    auto a1 = (float) (-2 * cosw / a0), a2 = (float) ((1 - alpha) / a0);
    for (int pass = 0; pass < 2; pass++) {
        float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        for (int i = 0; i < n; i++) {
            float in = x[i];
            float out = b0 * in + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = in;
            y2 = y1; y1 = out;
            x[i] = out;
        }
    }
}

}  // namespace

bool pitchTempo(const float *in, int inLen, float *out, int outLen, double pitchFactor, int sampleRate) {
    if (inLen <= 0 || outLen <= 0) return true;
    // Durée intermédiaire : lue `pitchFactor` fois plus vite, elle donne la durée voulue.
    long mid = std::max<long>(2, std::lround(outLen * pitchFactor));
    if (mid == outLen) return timeStretch(in, inLen, out, outLen, sampleRate);  // hauteur inchangée

    std::vector<float> tmp;
    try {
        tmp.resize(mid);
    } catch (const std::bad_alloc &) {
        return false;
    }
    if (mid == inLen) {
        std::memcpy(tmp.data(), in, sizeof(float) * inLen);  // simple changement de vitesse de lecture
    } else if (!timeStretch(in, inLen, tmp.data(), (int) mid, sampleRate)) {
        return false;
    }
    if (pitchFactor > 1.001) lowpass(tmp.data(), (int) mid, 0.45 * sampleRate / pitchFactor, sampleRate);

    // Rééchantillonnage par interpolation cubique, en bouclant sur les bords.
    const double step = (double) mid / outLen;
    const float *t = tmp.data();
    auto at = [&](long i) { return t[((i % mid) + mid) % mid]; };
    for (int i = 0; i < outLen; i++) {
        double pos = i * step;
        long k = (long) pos;
        auto f = (float) (pos - k);
        float p0 = at(k - 1), p1 = at(k), p2 = at(k + 1), p3 = at(k + 2);
        out[i] = p1 + 0.5f * f * (p2 - p0 + f * (2 * p0 - 5 * p1 + 4 * p2 - p3 + f * (3 * (p1 - p2) + p3 - p0)));
    }
    return true;
}

}  // namespace loop

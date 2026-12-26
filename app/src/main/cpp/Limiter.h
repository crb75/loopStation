// Limiteur de la sortie du mix.
#pragma once

#include <algorithm>
#include <cmath>

namespace loop {

/**
 * Limiteur stéréo : le signal ne dépasse jamais le plafond. Quand une crête le dépasse, le gain
 * des deux canaux baisse aussitôt (ensemble, pour ne pas déplacer l'image stéréo) puis remonte
 * en douceur, au rythme du relâchement. Sans anticipation, donc sans retard ajouté à la sortie.
 * setParams() et process() tournent sur le fil audio.
 */
class Limiter {
public:
    static constexpr float kMinCeilingDb = -12.f;
    static constexpr float kDefaultCeilingDb = -1.f;
    // Relâchement, en millisecondes : par défaut, et bornes de réglage
    static constexpr float kReleaseMs = 150.f, kMinReleaseMs = 20.f, kMaxReleaseMs = 1000.f;

    /** Plafond en dB et temps de relâchement en ms. */
    void setParams(float ceilingDb, int sampleRate, float releaseMs = kReleaseMs) {
        ceilingDb = std::clamp(ceilingDb, kMinCeilingDb, 0.f);
        releaseMs = std::clamp(releaseMs, kMinReleaseMs, kMaxReleaseMs);
        if (ceilingDb == ceilingDb_ && sampleRate == sr_ && releaseMs == releaseMs_) return;
        ceilingDb_ = ceilingDb;
        sr_ = sampleRate;
        releaseMs_ = releaseMs;
        ceiling_ = std::pow(10.f, ceilingDb / 20.f);
        release_ = 1.f - std::exp(-1000.f / (releaseMs * sampleRate));
    }

    void reset() { gain_ = 1; }

    /** Limite une frame stéréo en place ; renvoie le gain appliqué (1 = rien de retiré). */
    float process(float &l, float &r) {
        float peak = std::max(std::fabs(l), std::fabs(r));
        gain_ += (1.f - gain_) * release_;
        if (peak * gain_ > ceiling_) gain_ = ceiling_ / peak;
        l *= gain_;
        r *= gain_;
        return gain_;
    }

private:
    float releaseMs_ = 0;
    float ceilingDb_ = 1, ceiling_ = 1, release_ = 0, gain_ = 1;
    int sr_ = 0;
};

/**
 * Limitation hors-ligne d'un son destiné à tourner en boucle, pour les exports : mix (n frames
 * stéréo entrelacées) est remplacé par ce qu'on entend une fois la boucle installée.
 */
inline void renderLimiterLoop(float *mix, int n, int sampleRate, float ceilingDb,
                              float releaseMs = Limiter::kReleaseMs) {
    if (n <= 0) return;
    Limiter lim;
    lim.setParams(ceilingDb, sampleRate, releaseMs);
    // la fin de la boucle précède son début : on y passe d'abord, pour partir du bon gain
    for (int i = std::max(0, n - 8 * sampleRate); i < n; i++) {
        float l = mix[2 * i], r = mix[2 * i + 1];
        lim.process(l, r);
    }
    for (int i = 0; i < n; i++) lim.process(mix[2 * i], mix[2 * i + 1]);
}

}  // namespace loop

// Limiteur de la sortie du mix.
#pragma once

#include <algorithm>
#include <cmath>

namespace loop {

/**
 * Limiteur stéréo : le signal ne dépasse jamais le plafond. Quand une crête le dépasse, le gain
 * des deux canaux baisse aussitôt (ensemble, pour ne pas déplacer l'image stéréo) puis remonte
 * en douceur. Sans anticipation, donc sans retard ajouté à la sortie.
 * setCeiling() et process() tournent sur le fil audio.
 */
class Limiter {
public:
    static constexpr float kMinCeilingDb = -12.f;
    static constexpr float kDefaultCeilingDb = -1.f;

    void setCeiling(float ceilingDb, int sampleRate) {
        ceilingDb = std::clamp(ceilingDb, kMinCeilingDb, 0.f);
        if (ceilingDb == ceilingDb_ && sampleRate == sr_) return;
        ceilingDb_ = ceilingDb;
        sr_ = sampleRate;
        ceiling_ = std::pow(10.f, ceilingDb / 20.f);
        release_ = 1.f - std::exp(-1.f / (kReleaseSeconds * sampleRate));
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
    static constexpr float kReleaseSeconds = 0.15f;
    float ceilingDb_ = 1, ceiling_ = 1, release_ = 0, gain_ = 1;
    int sr_ = 0;
};

/**
 * Limitation hors-ligne d'un son destiné à tourner en boucle, pour les exports : mix (n frames
 * stéréo entrelacées) est remplacé par ce qu'on entend une fois la boucle installée.
 */
inline void renderLimiterLoop(float *mix, int n, int sampleRate, float ceilingDb) {
    if (n <= 0) return;
    Limiter lim;
    lim.setCeiling(ceilingDb, sampleRate);
    // la fin de la boucle précède son début : on y passe d'abord, pour partir du bon gain
    for (int i = std::max(0, n - 2 * sampleRate); i < n; i++) {
        float l = mix[2 * i], r = mix[2 * i + 1];
        lim.process(l, r);
    }
    for (int i = 0; i < n; i++) lim.process(mix[2 * i], mix[2 * i + 1]);
}

}  // namespace loop

// Compresseur d'une piste.
#pragma once

namespace loop {

/**
 * Compresseur mono : au-dessus du seuil, le niveau ne monte plus que de 1 dB pour « ratio » dB
 * en entrée. Le volume perdu est en partie rendu par un gain de compensation automatique, de
 * sorte que les passages faibles remontent et que les forts restent à peu près à leur place.
 * L'attaque est le temps mis à réagir à un son qui monte, le relâchement celui mis à rendre
 * le volume quand il retombe. setParams() et process() tournent sur le fil audio.
 */
class Compressor {
public:
    static constexpr float kMinThresholdDb = -40.f;
    static constexpr float kMaxRatio = 10.f;
    // Attaque et relâchement, en millisecondes : par défaut, et bornes de réglage
    static constexpr float kAttackMs = 5.f, kMinAttackMs = 1.f, kMaxAttackMs = 100.f;
    static constexpr float kReleaseMs = 120.f, kMinReleaseMs = 20.f, kMaxReleaseMs = 1000.f;

    /** Seuil en dB (0 = jamais atteint), ratio (1 = pas de compression), attaque et relâchement en ms. */
    void setParams(float thresholdDb, float ratio, int sampleRate,
                   float attackMs = kAttackMs, float releaseMs = kReleaseMs);
    /** Faux quand le réglage ne change rien au son : il n'a pas à passer par process(). */
    bool active() const { return active_; }
    void reset() { peak_ = env_ = 0; reduction_ = 1; }
    /** Gain retiré par la compression à la dernière frame, hors compensation (1 = rien de retiré). */
    float reduction() const { return reduction_; }

    float process(float x);

private:
    float thresholdDb_ = 0, ratio_ = 1, attackMs_ = 0, releaseMs_ = 0;
    int sr_ = 0;
    bool active_ = false;
    float threshold_ = 1;  // seuil en amplitude
    float slope_ = 0;      // 1 / ratio - 1
    float makeup_ = 1;
    float attack_ = 0, release_ = 0;
    float reduction_ = 1;
    float peak_ = 0;  // crête du signal, qui retombe au rythme du relâchement
    float env_ = 0;   // la même, lissée au rythme de l'attaque : c'est elle qui commande le gain
};

/**
 * Compression hors-ligne d'un son destiné à tourner en boucle, pour les exports : buf (n frames)
 * est remplacé par ce qu'on entend une fois la boucle installée.
 */
void renderCompLoop(float *buf, int n, int sampleRate, float thresholdDb, float ratio,
                    float attackMs = Compressor::kAttackMs, float releaseMs = Compressor::kReleaseMs);

}  // namespace loop

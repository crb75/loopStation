// Compresseur d'une piste.
#pragma once

namespace loop {

/**
 * Compresseur mono : au-dessus du seuil, le niveau ne monte plus que de 1 dB pour « ratio » dB
 * en entrée. Le volume perdu est en partie rendu par un gain de compensation automatique, de
 * sorte que les passages faibles remontent et que les forts restent à peu près à leur place.
 * Attaque et relâchement fixes. setParams() et process() tournent sur le fil audio.
 */
class Compressor {
public:
    static constexpr float kMinThresholdDb = -40.f;
    static constexpr float kMaxRatio = 10.f;

    /** Seuil en dB (0 = jamais atteint) et ratio (1 = pas de compression). */
    void setParams(float thresholdDb, float ratio, int sampleRate);
    /** Faux quand le réglage ne change rien au son : il n'a pas à passer par process(). */
    bool active() const { return active_; }
    void reset() { env_ = 0; }

    float process(float x);

private:
    float thresholdDb_ = 0, ratio_ = 1;
    int sr_ = 0;
    bool active_ = false;
    float threshold_ = 1;  // seuil en amplitude
    float slope_ = 0;      // 1 / ratio - 1
    float makeup_ = 1;
    float attack_ = 0, release_ = 0;
    float env_ = 0;
};

/**
 * Compression hors-ligne d'un son destiné à tourner en boucle, pour les exports : buf (n frames)
 * est remplacé par ce qu'on entend une fois la boucle installée.
 */
void renderCompLoop(float *buf, int n, int sampleRate, float thresholdDb, float ratio);

}  // namespace loop

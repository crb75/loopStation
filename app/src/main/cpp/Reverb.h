// Réverbération stéréo temps réel.
#pragma once

#include <vector>

namespace loop {

/**
 * Réverbération de type Schroeder / Freeverb : par canal, huit filtres en peigne en parallèle
 * (les réflexions qui s'éteignent) suivis de quatre passe-tout en série (qui les diffusent).
 * Les longueurs diffèrent légèrement entre gauche et droite, pour l'effet d'espace.
 *
 * Une seule instance sert à toutes les pistes : chacune y envoie une part de son signal.
 * process() tourne sur le fil audio et ne fait aucune allocation.
 */
class Reverb {
public:
    explicit Reverb(int sampleRate);

    /** Ajoute à outL / outR la réverbération de inL / inR (n frames). */
    void process(const float *inL, const float *inR, float *outL, float *outR, int n);

    /** Durée approximative de la queue de réverbération, en frames. */
    int tailFrames() const { return tail_; }

private:
    struct Comb {
        std::vector<float> buf;
        int pos = 0;
        float store = 0;
    };
    struct Allpass {
        std::vector<float> buf;
        int pos = 0;
    };
    static constexpr int kCombs = 8;
    static constexpr int kAllpasses = 4;
    Comb comb_[2][kCombs];
    Allpass allpass_[2][kAllpasses];
    int tail_;
};

}  // namespace loop

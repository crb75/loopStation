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
 * Deux réglages : la taille de la salle (longueur des peignes, donc espacement des réflexions)
 * et la durée (temps que met la queue à perdre 60 dB), indépendants l'un de l'autre.
 * setParams() et process() tournent sur le fil audio et ne font aucune allocation.
 */
class Reverb {
public:
    explicit Reverb(int sampleRate);

    /** Ajoute à outL / outR la réverbération de inL / inR (n frames). */
    void process(const float *inL, const float *inR, float *outL, float *outR, int n);

    static constexpr float kMinSeconds = 0.3f;
    static constexpr float kMaxSeconds = 6.f;
    static constexpr float kDefaultSize = 0.5f;
    static constexpr float kDefaultSeconds = 1.2f;

    /** Taille de la salle de 0 (petite) à 1 (grande) et durée de la queue en secondes. */
    void setParams(float size, float seconds);

    /** Frames à traiter après la dernière alimentation pour que la queue s'éteigne. */
    int tailFrames() const { return tail_; }

private:
    struct Comb {
        std::vector<float> buf;  // alloué pour la plus grande salle
        int base = 0;            // longueur pour la taille moyenne
        int len = 0;             // longueur utilisée
        int pos = 0;
        float store = 0;
        float feedback = 0;
    };
    struct Allpass {
        std::vector<float> buf;
        int pos = 0;
    };
    static constexpr int kCombs = 8;
    static constexpr int kAllpasses = 4;
    Comb comb_[2][kCombs];
    Allpass allpass_[2][kAllpasses];
    int sampleRate_;
    float size_ = -1;
    float seconds_ = -1;
    float inputGain_ = 0;
    int tail_ = 0;
};

/**
 * Réverbération hors-ligne d'un son destiné à tourner en boucle, pour les exports : ajoute à
 * outL / outR la réverbération de sendL / sendR (n frames) telle qu'on l'entend une fois la
 * boucle installée. La queue de la fin du son se retrouve donc au début, et le fichier boucle
 * sans rupture.
 */
void renderReverbLoop(const float *sendL, const float *sendR, float *outL, float *outR, int n,
                      int sampleRate, float size, float seconds);

}  // namespace loop

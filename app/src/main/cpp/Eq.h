// Égaliseur 3 bandes d'une piste.
#pragma once

namespace loop {

/**
 * Égaliseur mono à trois bandes : graves (plateau sous sa fréquence), médiums (cloche autour
 * de la sienne) et aigus (plateau au-dessus), chacune de -12 à +12 dB et de fréquence réglable.
 * Trois filtres du second ordre en série. setGains() et process() tournent sur le fil audio et ne font aucune allocation.
 */
class Eq3 {
public:
    static constexpr float kMaxDb = 12.f;
    // Fréquence de chaque bande : par défaut, et bornes de réglage
    static constexpr float kLowHz = 200.f, kLowMinHz = 40.f, kLowMaxHz = 500.f;
    static constexpr float kMidHz = 1000.f, kMidMinHz = 200.f, kMidMaxHz = 5000.f;
    static constexpr float kHighHz = 4000.f, kHighMinHz = 1500.f, kHighMaxHz = 12000.f;

    /** Gains en dB et fréquences en Hz ; recalcule les filtres seulement si un réglage a changé. */
    void setGains(float lowDb, float midDb, float highDb, int sampleRate,
                  float lowHz = kLowHz, float midHz = kMidHz, float highHz = kHighHz);
    /** Faux quand les trois bandes sont à 0 dB : le son n'a pas à passer par process(). */
    bool active() const { return active_; }
    void reset();

    float process(float x) {
        for (Band &b : bands_) {
            float y = b.b0 * x + b.z1;
            b.z1 = b.b1 * x - b.a1 * y + b.z2;
            b.z2 = b.b2 * x - b.a2 * y;
            x = y;
        }
        return x;
    }

private:
    struct Band {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        float z1 = 0, z2 = 0;
    };
    Band bands_[3];
    float low_ = 0, mid_ = 0, high_ = 0;
    float lowHz_ = 0, midHz_ = 0, highHz_ = 0;
    int sr_ = 0;
    bool active_ = false;
};

/**
 * Égalisation hors-ligne d'un son destiné à tourner en boucle, pour les exports : buf (n frames)
 * est remplacé par ce qu'on entend une fois la boucle installée.
 */
void renderEqLoop(float *buf, int n, int sampleRate, float lowDb, float midDb, float highDb,
                  float lowHz = Eq3::kLowHz, float midHz = Eq3::kMidHz, float highHz = Eq3::kHighHz);

}  // namespace loop

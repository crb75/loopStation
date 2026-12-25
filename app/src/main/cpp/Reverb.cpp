#include "Reverb.h"

#include <algorithm>

namespace loop {

namespace {

// Longueurs des lignes à retard à 44,1 kHz (valeurs classiques de Freeverb), décalage entre canaux.
const int kCombTuning[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
const int kAllpassTuning[4] = {556, 441, 341, 225};
const int kStereoSpread = 23;

const float kFeedback = 0.84f;   // taille de la salle : la queue perd 60 dB en un peu plus d'une seconde
const float kDamp = 0.25f;       // amortissement des aigus à chaque réflexion
const float kInputGain = 0.015f; // les huit peignes s'additionnent : on entre bas
const float kWetGain = 0.6f;     // à dosage maximal, la queue reste environ 9 dB sous le son direct

}  // namespace

Reverb::Reverb(int sampleRate) : tail_(sampleRate * 4) {
    double scale = sampleRate / 44100.0;
    for (int ch = 0; ch < 2; ch++) {
        for (int i = 0; i < kCombs; i++) {
            comb_[ch][i].buf.assign(std::max(8, (int) ((kCombTuning[i] + ch * kStereoSpread) * scale)), 0.f);
        }
        for (int i = 0; i < kAllpasses; i++) {
            allpass_[ch][i].buf.assign(std::max(8, (int) ((kAllpassTuning[i] + ch * kStereoSpread) * scale)), 0.f);
        }
    }
}

void Reverb::process(const float *inL, const float *inR, float *outL, float *outR, int n) {
    float *out[2] = {outL, outR};
    for (int ch = 0; ch < 2; ch++) {
        Comb *combs = comb_[ch];
        Allpass *allpasses = allpass_[ch];
        float *dst = out[ch];
        for (int s = 0; s < n; s++) {
            // entrée mono : la largeur stéréo vient des longueurs différentes des deux canaux ;
            // la constante minuscule évite les nombres dénormalisés, très lents sur certains processeurs
            float input = (inL[s] + inR[s]) * kInputGain + 1e-18f;
            float acc = 0;
            for (int i = 0; i < kCombs; i++) {
                Comb &c = combs[i];
                float y = c.buf[c.pos];
                c.store = y * (1 - kDamp) + c.store * kDamp;
                c.buf[c.pos] = input + c.store * kFeedback;
                if (++c.pos >= (int) c.buf.size()) c.pos = 0;
                acc += y;
            }
            for (int i = 0; i < kAllpasses; i++) {
                Allpass &a = allpasses[i];
                float y = a.buf[a.pos];
                a.buf[a.pos] = acc + y * 0.5f;
                if (++a.pos >= (int) a.buf.size()) a.pos = 0;
                acc = y - acc;
            }
            dst[s] += acc * kWetGain;
        }
    }
}

}  // namespace loop

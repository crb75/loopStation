#include "Reverb.h"

#include <algorithm>
#include <cmath>

namespace loop {

namespace {

// Longueurs des lignes à retard à 44,1 kHz (valeurs classiques de Freeverb), décalage entre canaux.
const int kCombTuning[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
const int kAllpassTuning[4] = {556, 441, 341, 225};
const int kStereoSpread = 23;

const float kMinScale = 0.5f;    // longueur des peignes pour la plus petite salle…
const float kMaxScale = 1.5f;    // … et pour la plus grande, par rapport aux valeurs ci-dessus
const float kMaxFeedback = 0.985f;
const float kRefFeedback = 0.84f; // réinjection à laquelle le niveau d'entrée ci-dessous est réglé
const float kDamp = 0.25f;       // amortissement des aigus à chaque réflexion
const float kInputGain = 0.015f; // les huit peignes s'additionnent : on entre bas
const float kWetGain = 0.6f;     // à dosage maximal, la queue reste environ 9 dB sous le son direct

}  // namespace

Reverb::Reverb(int sampleRate) : sampleRate_(sampleRate) {
    double scale = sampleRate / 44100.0;
    for (int ch = 0; ch < 2; ch++) {
        for (int i = 0; i < kCombs; i++) {
            Comb &c = comb_[ch][i];
            c.base = std::max(8, (int) ((kCombTuning[i] + ch * kStereoSpread) * scale));
            c.buf.assign((size_t) (c.base * kMaxScale) + 1, 0.f);
        }
        for (int i = 0; i < kAllpasses; i++) {
            allpass_[ch][i].buf.assign(std::max(8, (int) ((kAllpassTuning[i] + ch * kStereoSpread) * scale)), 0.f);
        }
    }
}

void Reverb::setParams(float size, float seconds) {
    size = std::clamp(size, 0.f, 1.f);
    seconds = std::clamp(seconds, kMinSeconds, kMaxSeconds);
    if (size == size_ && seconds == seconds_) return;
    size_ = size;
    seconds_ = seconds;
    float scale = kMinScale + (kMaxScale - kMinScale) * size;
    double energy = 0;
    for (int ch = 0; ch < 2; ch++) {
        for (int i = 0; i < kCombs; i++) {
            Comb &c = comb_[ch][i];
            int len = std::clamp((int) (c.base * scale), 8, (int) c.buf.size());
            // la salle grandit : la zone qui rentre dans la boucle ne doit pas contenir d'ancien son
            if (len > c.len) std::fill(c.buf.begin() + c.len, c.buf.begin() + len, 0.f);
            c.len = len;
            if (c.pos >= len) c.pos = 0;
            // chaque tour du peigne dure len frames : la réinjection qui fait perdre 60 dB en « seconds »
            c.feedback = std::min(kMaxFeedback, (float) std::pow(10.0, -3.0 * len / ((double) seconds * sampleRate_)));
            energy += 1.0 / (1.0 - (double) c.feedback * c.feedback);
        }
    }
    // une queue longue accumule plus d'énergie : on entre plus bas pour garder un niveau comparable
    double ref = 1.0 / (1.0 - (double) kRefFeedback * kRefFeedback);
    inputGain_ = kInputGain * (float) std::sqrt(ref / (energy / (2 * kCombs)));
    tail_ = (int) (sampleRate_ * (seconds * 2.5f + 1.f));
}

void Reverb::process(const float *inL, const float *inR, float *outL, float *outR, int n) {
    if (size_ < 0) setParams(kDefaultSize, kDefaultSeconds);
    float *out[2] = {outL, outR};
    for (int ch = 0; ch < 2; ch++) {
        Comb *combs = comb_[ch];
        Allpass *allpasses = allpass_[ch];
        float *dst = out[ch];
        for (int s = 0; s < n; s++) {
            // entrée mono : la largeur stéréo vient des longueurs différentes des deux canaux ;
            // la constante minuscule évite les nombres dénormalisés, très lents sur certains processeurs
            float input = (inL[s] + inR[s]) * inputGain_ + 1e-18f;
            float acc = 0;
            for (int i = 0; i < kCombs; i++) {
                Comb &c = combs[i];
                float y = c.buf[c.pos];
                c.store = y * (1 - kDamp) + c.store * kDamp;
                c.buf[c.pos] = input + c.store * c.feedback;
                if (++c.pos >= c.len) c.pos = 0;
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

void renderReverbLoop(const float *sendL, const float *sendR, float *outL, float *outR, int n,
                      int sampleRate, float size, float seconds) {
    if (n <= 0) return;
    Reverb reverb(sampleRate);
    reverb.setParams(size, seconds);
    // tours à blanc, le temps d'une queue complète : au tour suivant la réverbération est en régime établi
    const int kChunk = 4096;
    std::vector<float> scratch(2 * kChunk);
    int warm = (reverb.tailFrames() + n - 1) / n;
    for (int pass = 0; pass < warm; pass++) {
        for (int at = 0; at < n; at += kChunk) {
            int m = std::min(kChunk, n - at);
            std::fill(scratch.begin(), scratch.end(), 0.f);
            reverb.process(sendL + at, sendR + at, scratch.data(), scratch.data() + kChunk, m);
        }
    }
    reverb.process(sendL, sendR, outL, outR, n);
}

}  // namespace loop

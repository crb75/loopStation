#include "Compressor.h"

#include <algorithm>
#include <cmath>

namespace loop {

namespace {
const float kAttackSeconds = 0.005f;
const float kReleaseSeconds = 0.12f;
const float kMakeupShare = 0.5f;  // part de la réduction maximale rendue par le gain de compensation
}  // namespace

void Compressor::setParams(float thresholdDb, float ratio, int sampleRate) {
    thresholdDb = std::clamp(thresholdDb, kMinThresholdDb, 0.f);
    ratio = std::clamp(ratio, 1.f, kMaxRatio);
    if (thresholdDb == thresholdDb_ && ratio == ratio_ && sampleRate == sr_) return;
    thresholdDb_ = thresholdDb;
    ratio_ = ratio;
    sr_ = sampleRate;
    bool wasActive = active_;
    active_ = thresholdDb < 0 && ratio > 1;
    threshold_ = std::pow(10.f, thresholdDb / 20.f);
    slope_ = 1.f / ratio - 1.f;
    // un son à pleine échelle perd -seuil × (1 - 1/ratio) dB : on en rend une partie
    makeup_ = std::pow(10.f, -thresholdDb * (1.f - 1.f / ratio) * kMakeupShare / 20.f);
    attack_ = 1.f - std::exp(-1.f / (kAttackSeconds * sampleRate));
    release_ = 1.f - std::exp(-1.f / (kReleaseSeconds * sampleRate));
    if (!wasActive) reset();
}

float Compressor::process(float x) {
    // suiveur de crête : monte vite, redescend lentement
    float a = std::fabs(x);
    env_ += (a - env_) * (a > env_ ? attack_ : release_);
    float gain = makeup_;
    if (env_ > threshold_) gain *= std::exp(slope_ * std::log(env_ / threshold_));
    return x * gain;
}

void renderCompLoop(float *buf, int n, int sampleRate, float thresholdDb, float ratio) {
    if (n <= 0) return;
    Compressor comp;
    comp.setParams(thresholdDb, ratio, sampleRate);
    if (!comp.active()) return;
    // la fin de la boucle précède son début : on y passe d'abord, pour que le suiveur soit en régime
    for (int i = std::max(0, n - sampleRate); i < n; i++) comp.process(buf[i]);
    for (int i = 0; i < n; i++) buf[i] = comp.process(buf[i]);
}

}  // namespace loop

#include "Compressor.h"

#include <algorithm>
#include <cmath>

namespace loop {

namespace {
const float kMakeupShare = 0.5f;  // part de la réduction maximale rendue par le gain de compensation
}  // namespace

float Compressor::autoMakeupDb(float thresholdDb, float ratio) {
    thresholdDb = std::clamp(thresholdDb, kMinThresholdDb, 0.f);
    ratio = std::clamp(ratio, 1.f, kMaxRatio);
    // un son à pleine échelle perd -seuil × (1 - 1/ratio) dB : on en rend une partie
    return -thresholdDb * (1.f - 1.f / ratio) * kMakeupShare;
}

void Compressor::setParams(float thresholdDb, float ratio, int sampleRate, float attackMs, float releaseMs,
                           float makeupDb) {
    thresholdDb = std::clamp(thresholdDb, kMinThresholdDb, 0.f);
    ratio = std::clamp(ratio, 1.f, kMaxRatio);
    attackMs = std::clamp(attackMs, kMinAttackMs, kMaxAttackMs);
    releaseMs = std::clamp(releaseMs, kMinReleaseMs, kMaxReleaseMs);
    makeupDb = makeupDb < 0 ? kAutoMakeup : std::min(makeupDb, kMaxMakeupDb);
    if (thresholdDb == thresholdDb_ && ratio == ratio_ && sampleRate == sr_ &&
        attackMs == attackMs_ && releaseMs == releaseMs_ && makeupDb == makeupDb_) return;
    makeupDb_ = makeupDb;
    attackMs_ = attackMs;
    releaseMs_ = releaseMs;
    thresholdDb_ = thresholdDb;
    ratio_ = ratio;
    sr_ = sampleRate;
    bool wasActive = active_;
    active_ = thresholdDb < 0 && ratio > 1;
    threshold_ = std::pow(10.f, thresholdDb / 20.f);
    slope_ = 1.f / ratio - 1.f;
    makeup_ = std::pow(10.f, (makeupDb < 0 ? autoMakeupDb(thresholdDb, ratio) : makeupDb) / 20.f);
    attack_ = 1.f - std::exp(-1000.f / (attackMs * sampleRate));
    release_ = 1.f - std::exp(-1000.f / (releaseMs * sampleRate));
    if (!wasActive) reset();
}

float Compressor::process(float x) {
    // La crête monte aussitôt et retombe au rythme du relâchement ; le niveau mesuré la rejoint au
    // rythme de l'attaque. Ainsi l'attaque retarde la réaction sans changer le niveau mesuré à terme.
    float a = std::fabs(x);
    peak_ = a > peak_ ? a : peak_ + (a - peak_) * release_;
    env_ += (peak_ - env_) * attack_;
    reduction_ = env_ > threshold_ ? std::exp(slope_ * std::log(env_ / threshold_)) : 1.f;
    return x * makeup_ * reduction_;
}

void renderCompLoop(float *buf, int n, int sampleRate, float thresholdDb, float ratio, float attackMs,
                    float releaseMs, float makeupDb) {
    if (n <= 0) return;
    Compressor comp;
    comp.setParams(thresholdDb, ratio, sampleRate, attackMs, releaseMs, makeupDb);
    if (!comp.active()) return;
    // la fin de la boucle précède son début : on y passe d'abord, pour que le suiveur soit en régime
    for (int i = std::max(0, n - 4 * sampleRate); i < n; i++) comp.process(buf[i]);
    for (int i = 0; i < n; i++) buf[i] = comp.process(buf[i]);
}

}  // namespace loop

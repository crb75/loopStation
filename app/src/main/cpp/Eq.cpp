#include "Eq.h"

#include <algorithm>
#include <cmath>

namespace loop {

namespace {

const double kPi = 3.14159265358979323846;
const double kShelfQ = 0.707, kMidQ = 0.9;

enum class Kind { LowShelf, Peak, HighShelf };

// Formules classiques des filtres audio du second ordre (« cookbook » de R. Bristow-Johnson).
void design(Kind kind, double hz, double q, double db, int sr, float &b0, float &b1, float &b2, float &a1, float &a2) {
    double a = std::pow(10.0, db / 40.0);
    double w = 2 * kPi * std::min(hz, sr * 0.45) / sr;
    double c = std::cos(w), alpha = std::sin(w) / (2 * q);
    double n0, n1, n2, d0, d1, d2;
    if (kind == Kind::Peak) {
        n0 = 1 + alpha * a; n1 = -2 * c; n2 = 1 - alpha * a;
        d0 = 1 + alpha / a; d1 = -2 * c; d2 = 1 - alpha / a;
    } else {
        double s = 2 * std::sqrt(a) * alpha;
        double sign = kind == Kind::LowShelf ? 1 : -1;  // le plateau des aigus est le miroir de celui des graves
        n0 = a * ((a + 1) - sign * (a - 1) * c + s);
        n1 = sign * 2 * a * ((a - 1) - sign * (a + 1) * c);
        n2 = a * ((a + 1) - sign * (a - 1) * c - s);
        d0 = (a + 1) + sign * (a - 1) * c + s;
        d1 = -sign * 2 * ((a - 1) + sign * (a + 1) * c);
        d2 = (a + 1) + sign * (a - 1) * c - s;
    }
    b0 = (float) (n0 / d0); b1 = (float) (n1 / d0); b2 = (float) (n2 / d0);
    a1 = (float) (d1 / d0); a2 = (float) (d2 / d0);
}

}  // namespace

void Eq3::setGains(float lowDb, float midDb, float highDb, int sampleRate, float lowHz, float midHz, float highHz) {
    lowDb = std::clamp(lowDb, -kMaxDb, kMaxDb);
    midDb = std::clamp(midDb, -kMaxDb, kMaxDb);
    highDb = std::clamp(highDb, -kMaxDb, kMaxDb);
    lowHz = std::clamp(lowHz, kLowMinHz, kLowMaxHz);
    midHz = std::clamp(midHz, kMidMinHz, kMidMaxHz);
    highHz = std::clamp(highHz, kHighMinHz, kHighMaxHz);
    if (lowDb == low_ && midDb == mid_ && highDb == high_ && sampleRate == sr_ &&
        lowHz == lowHz_ && midHz == midHz_ && highHz == highHz_) return;
    low_ = lowDb; mid_ = midDb; high_ = highDb; sr_ = sampleRate;
    lowHz_ = lowHz; midHz_ = midHz; highHz_ = highHz;
    Band &l = bands_[0], &m = bands_[1], &h = bands_[2];
    design(Kind::LowShelf, lowHz, kShelfQ, lowDb, sampleRate, l.b0, l.b1, l.b2, l.a1, l.a2);
    design(Kind::Peak, midHz, kMidQ, midDb, sampleRate, m.b0, m.b1, m.b2, m.a1, m.a2);
    design(Kind::HighShelf, highHz, kShelfQ, highDb, sampleRate, h.b0, h.b1, h.b2, h.a1, h.a2);
    bool wasActive = active_;
    active_ = lowDb != 0 || midDb != 0 || highDb != 0;
    if (!wasActive) reset();
}

void Eq3::reset() {
    for (Band &b : bands_) b.z1 = b.z2 = 0;
}

void renderEqLoop(float *buf, int n, int sampleRate, float lowDb, float midDb, float highDb,
                  float lowHz, float midHz, float highHz) {
    if (n <= 0) return;
    Eq3 eq;
    eq.setGains(lowDb, midDb, highDb, sampleRate, lowHz, midHz, highHz);
    if (!eq.active()) return;
    // la fin de la boucle précède son début : on y passe d'abord, pour mettre les filtres en régime
    for (int i = std::max(0, n - sampleRate / 2); i < n; i++) eq.process(buf[i]);
    for (int i = 0; i < n; i++) buf[i] = eq.process(buf[i]);
}

}  // namespace loop

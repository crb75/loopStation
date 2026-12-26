// Tests du moteur, exécutés sur la machine de développement : voir run_tests.sh.
#include "LoopEngine.h"
#include "Tempo.h"
#include "TimeStretch.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>

using namespace loop;

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("  ECHEC %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)
#define CHECK_NEAR(a, b, eps) \
    do { double x_ = (a), y_ = (b); if (std::fabs(x_ - y_) > (eps)) { \
        std::printf("  ECHEC %s:%d  %s = %g, attendu %g\n", __FILE__, __LINE__, #a, x_, y_); failures++; } } while (0)

static const int kSr = 48000;
static const int kBlock = 64;

struct Rig {
    LoopEngine e;
    std::vector<float> outL, outR;
    explicit Rig(int latency = 0) : e(kSr, 3) {
        e.latencyFrames = latency;
        e.clickOn = false;
        e.countIn = false;
    }
    /** Avance de `frames` ; gen reçoit l'instant d'arrivée de chaque frame d'entrée. */
    void run(int frames, const std::function<float(int64_t)> &gen = nullptr) {
        float in[kBlock], out[kBlock * 2];
        while (frames > 0) {
            int64_t t0 = e.now.load();
            for (int i = 0; i < kBlock; i++) in[i] = gen ? gen(t0 + i) : 0.f;
            e.process(in, out, kBlock);
            for (int i = 0; i < kBlock; i++) { outL.push_back(out[2 * i]); outR.push_back(out[2 * i + 1]); }
            frames -= kBlock;
        }
    }
    void clearOut() { outL.clear(); outR.clear(); }
};

static float ramp(int64_t a) { return (float) (a % 1000) / 2000.f + 0.1f; }

static void freeRecordingDefinesLoopAndPlaysBack() {
    Rig r;
    r.run(640);
    r.e.pressMain(0);
    int len = 96000;  // 2 s → 120 BPM, 1 mesure
    r.run(len, ramp);
    CHECK(r.e.tracks[0].state == TrackState::Recording);
    r.e.pressMain(0);
    r.run(kBlock);
    Track &tr = r.e.tracks[0];
    CHECK(tr.state == TrackState::Playing);
    CHECK(tr.len == len);
    CHECK(r.e.locked);
    CHECK_NEAR(r.e.bpm, 120, 0.01);
    CHECK(r.e.measureLen() == len);
    const float *buf = tr.buf.load()->data;
    for (int k = 1000; k < len - 1000; k += 777) CHECK_NEAR(buf[k], ramp(640 + k), 1e-6);
    r.clearOut();
    int64_t startTau = r.e.transport();
    r.run(len);
    for (int i = 5000; i < len - 5000; i += 911) {
        int idx = (int) ((startTau + i) % len);
        CHECK_NEAR(r.outL[i], buf[idx] * tr.volume, 1e-3);
        CHECK_NEAR(r.outR[i], buf[idx] * tr.volume, 1e-3);
    }
    // le tampon de 2 minutes est réduit à la longueur utile, l'ancien est libéré au passage suivant
    r.e.maintenance();
    r.run(kBlock);
    CHECK(tr.buf.load()->size == len);
    r.e.maintenance();
}

static void overdubIsLatencyCompensatedAndUndoable() {
    int lat = 4800;
    Rig r(lat);
    r.e.pressMain(0);
    r.run(48000);
    r.e.pressMain(0);
    r.run(kBlock * 4);
    Track &tr = r.e.tracks[0];
    int len = tr.len;
    CHECK(len == 48000);
    r.e.pressMain(0);
    r.run(kBlock);
    CHECK(tr.state == TrackState::Overdubbing);
    // une impulsion arrive au micro à l'instant a : elle a été jouée en entendant transport = a - latence
    int64_t a = r.e.now.load() + 20000;
    r.run(40000, [a](int64_t t) { return t == a ? 1.f : 0.f; });
    r.e.pressMain(0);
    r.run(lat + kBlock * 2);
    CHECK(tr.state == TrackState::Playing);
    Block *layer = tr.layer.load();
    int64_t m = (a - lat - r.e.tStart.load() - tr.originT.load()) % len;
    int expected = (int) (m < 0 ? m + len : m);
    CHECK_NEAR(layer->data[expected], 1, 1e-6);
    int nonZero = 0;
    for (int i = 0; i < len; i++) if (layer->data[i] != 0) nonZero++;
    CHECK(nonZero == 1);
    CHECK(tr.layerOn);
    r.e.undoRedo(0); r.run(kBlock);
    CHECK(!tr.layerOn);
    r.e.undoRedo(0); r.run(kBlock);
    CHECK(tr.layerOn);
    // un nouvel overdub fusionne le précédent dans la base
    r.e.pressMain(0); r.run(kBlock);
    CHECK(tr.state == TrackState::Overdubbing);
    CHECK_NEAR(tr.buf.load()->data[expected], 1, 1e-6);
    CHECK_NEAR(tr.layer.load()->data[expected], 0, 0);
    r.e.maintenance();
    // la copie fournie pour la sauvegarde contient base + overdub actif
    r.e.pressMain(0); r.run(lat + kBlock * 2);
    std::vector<float> snap;
    CHECK(r.e.snapshot(0, snap));
    CHECK((int) snap.size() == len);
    CHECK_NEAR(snap[expected], 1, 1e-6);
}

static void secondTrackIsQuantizedToMeasuresAndStaysInPhase() {
    Rig r;
    r.e.pressMain(0);
    r.run(96000);
    r.e.pressMain(0);
    r.run(6400);
    // piste 2 : démarre en cours de boucle, arrêt demandé après ~1,8 mesure → 2 mesures
    r.e.pressMain(1);
    int64_t origin = r.e.transport();
    r.run(172800, ramp);
    r.e.pressMain(1);
    r.run(kBlock, ramp);
    Track &t2 = r.e.tracks[1];
    CHECK(t2.len == 192000);
    CHECK(t2.state == TrackState::Recording);  // continue jusqu'à la fin de la mesure
    r.run(192000 - 172800, ramp);
    CHECK(t2.state == TrackState::Playing);
    CHECK(t2.originT == origin);
    const float *buf = t2.buf.load()->data;
    for (int k = 2000; k < 190000; k += 4999) CHECK_NEAR(buf[k], ramp(r.e.tStart.load() + origin + k), 1e-6);
}

static void countInAndClickQuantizeFirstLoop() {
    Rig r;
    r.e.countIn = true;
    r.e.bpm = 100;
    int measure = r.e.measureLen();  // 115200
    r.e.pressMain(0);
    r.run(kBlock);
    CHECK(r.e.transport() < 0);
    r.run(measure / 2);
    bool heard = false;
    for (float s : r.outL) if (s != 0) heard = true;
    CHECK(heard);  // clics du décompte
    r.run(measure / 2 + (int) (measure * 0.9));
    r.e.pressMain(0);
    r.run(measure / 5);
    Track &tr = r.e.tracks[0];
    CHECK(tr.len == measure);
    CHECK(tr.state == TrackState::Playing);
    CHECK_NEAR(r.e.bpm, 100, 0.01);
}

static void panMovesTrackBetweenChannels() {
    Rig r;
    auto half = [](int64_t) { return 0.25f; };
    r.e.pressMain(0); r.run(48000, half); r.e.pressMain(0); r.run(kBlock);
    Track &tr = r.e.tracks[0];
    tr.volume = 1;
    auto settle = [&] { r.run(9600); r.clearOut(); r.run(4800); };
    settle();
    CHECK_NEAR(r.outL[2400], 0.25, 1e-3);
    CHECK_NEAR(r.outR[2400], 0.25, 1e-3);
    tr.pan = -1;
    settle();
    CHECK_NEAR(r.outL[2400], 0.25 * 1.41421, 1e-3);
    CHECK_NEAR(r.outR[2400], 0, 1e-4);
    tr.pan = 1;
    settle();
    CHECK_NEAR(r.outL[2400], 0, 1e-4);
    CHECK_NEAR(r.outR[2400], 0.25 * 1.41421, 1e-3);
}

static void stopAllClearAndRestart() {
    Rig r;
    auto half = [](int64_t) { return 0.5f; };
    r.e.pressMain(0); r.run(48000, half); r.e.pressMain(0); r.run(kBlock);
    r.e.allStartStop(); r.run(4800);
    CHECK(r.e.tracks[0].state == TrackState::Stopped);
    CHECK(!r.e.running);
    r.clearOut(); r.run(640);
    bool silent = true;
    for (float s : r.outL) if (s != 0) silent = false;
    CHECK(silent);
    r.e.allStartStop(); r.run(4800);
    CHECK(r.e.tracks[0].state == TrackState::Playing);
    CHECK(r.outL.back() > 0.3f);
    r.e.clear(0); r.run(kBlock);
    CHECK(!r.e.locked);
    CHECK(r.e.tracks[0].state == TrackState::Empty);
    CHECK(r.e.tracks[0].buf.load() == nullptr);
    r.e.maintenance();
}

static void sessionLoadRestoresTracks() {
    Rig r;
    std::vector<float> data(24000, 0.2f);
    CHECK(r.e.loadTrack(1, data.data(), 24000, 480, 0.5f, -0.5f, true));
    r.e.loadCommit(96000, 24000, 120, 4);
    r.run(kBlock);
    Track &tr = r.e.tracks[1];
    CHECK(tr.state == TrackState::Stopped);
    CHECK(tr.len == 24000);
    CHECK(tr.originT == 480);
    CHECK_NEAR(tr.pan, -0.5, 1e-6);
    CHECK(tr.reverse);
    CHECK(r.e.locked);
    CHECK(r.e.measureLen() == 96000);
    r.e.allStartStop(); r.run(9600);
    CHECK(tr.state == TrackState::Playing);
    CHECK(r.outL.back() > r.outR.back());
    CHECK(r.outR.back() > 0);
    r.e.maintenance();
}

static void importSetsTempoThenFollowsQuantize() {
    Rig r;
    std::vector<float> file(150000, 0.2f);
    // premier fichier : boucle libre de 2 s → 120 BPM, piste à l'arrêt tant que rien ne tourne
    CHECK(r.e.importTrack(0, file.data(), 96000));
    r.run(kBlock);
    Track &t0 = r.e.tracks[0];
    CHECK(t0.state == TrackState::Stopped);
    CHECK(t0.len == 96000);
    CHECK(r.e.locked);
    CHECK_NEAR(r.e.bpm, 120, 0.01);
    CHECK(!r.e.importTrack(0, file.data(), 96000));  // piste déjà occupée
    r.e.allStartStop(); r.run(9600);
    CHECK(t0.state == TrackState::Playing);
    CHECK(r.outL.back() > 0.1f);
    // fichiers suivants : calés sur la mesure, coupés ou complétés par du silence ; lus aussitôt
    CHECK(r.e.importTrack(1, file.data(), 100000));
    CHECK(r.e.importTrack(2, file.data(), 150000));
    r.run(kBlock);
    Track &t1 = r.e.tracks[1];
    Track &t2 = r.e.tracks[2];
    CHECK(t1.len == 96000);
    CHECK(t2.len == 192000);
    CHECK(t1.state == TrackState::Playing);
    CHECK_NEAR(t2.buf.load()->data[100000], 0.2, 1e-6);
    CHECK_NEAR(t2.buf.load()->data[170000], 0, 0);
    r.e.maintenance(); r.run(kBlock); r.e.maintenance();
    CHECK(t2.buf.load()->size == 192000);
}

/** Fréquence estimée par comptage des passages par zéro montants, et niveau efficace. */
static void measure(const float *x, int from, int to, double &freq, double &rms) {
    int crossings = 0;
    double sum = 0;
    for (int i = from + 1; i < to; i++) {
        if (x[i - 1] < 0 && x[i] >= 0) crossings++;
        sum += x[i] * x[i];
    }
    freq = (double) crossings * kSr / (to - from - 1);
    rms = std::sqrt(sum / (to - from - 1));
}

static void timeStretchKeepsPitchAndLevel() {
    const int inLen = 96000;
    std::vector<float> in(inLen);
    for (int i = 0; i < inLen; i++) in[i] = 0.5f * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
    for (double ratio : {0.75, 1.0, 1.3}) {
        int outLen = (int) (inLen * ratio);
        std::vector<float> out(outLen, 9.f);
        CHECK(timeStretch(in.data(), inLen, out.data(), outLen, kSr));
        double freq, rms;
        measure(out.data(), 0, outLen, freq, rms);
        CHECK_NEAR(freq, 440, 440 * 0.01);         // la hauteur ne bouge pas
        CHECK_NEAR(rms, 0.5 / std::sqrt(2.0), 0.02);  // ni le niveau moyen
        // pas de trou ni de pic : le niveau reste stable par tranches de 50 ms, début et fin compris
        for (int a = 0; a + 2400 <= outLen; a += 2400) {
            measure(out.data(), a, a + 2400, freq, rms);
            CHECK(rms > 0.28 && rms < 0.42);
        }
    }
    // rapport 1 : le signal ressort identique
    std::vector<float> same(inLen);
    CHECK(timeStretch(in.data(), inLen, same.data(), inLen, kSr));
    for (int i = 0; i < inLen - 2000; i += 997) CHECK_NEAR(same[i], in[i], 1e-4);
}

static void importStretchesFileToWholeMeasures() {
    Rig r;
    std::vector<float> tone(200000);
    for (size_t i = 0; i < tone.size(); i++) tone[i] = 0.5f * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
    // la première boucle fixe le tempo (2 s = 1 mesure à 120 BPM) : jamais étirée
    CHECK_NEAR(r.e.importTrack(0, tone.data(), 96000, true), 1, 1e-6);
    r.run(kBlock);
    CHECK(r.e.tracks[0].len == 96000);
    // 1,7 s → étiré à 1 mesure ; 3,5 s → étiré à 2 mesures ; plus bas, 0,9 s → demi-mesure
    CHECK_NEAR(r.e.importTrack(1, tone.data(), 81600, true), 96000.0 / 81600, 1e-4);
    CHECK_NEAR(r.e.importTrack(2, tone.data(), 168000, true), 192000.0 / 168000, 1e-4);
    r.run(kBlock);
    Track &t1 = r.e.tracks[1];
    Track &t2 = r.e.tracks[2];
    CHECK(t1.len == 96000);
    CHECK(t2.len == 192000);
    double freq, rms;
    measure(t1.buf.load()->data, 80000, 95000, freq, rms);  // la fin est du son, pas du silence
    CHECK_NEAR(freq, 440, 5);
    CHECK(rms > 0.3);
    measure(t2.buf.load()->data, 170000, 191000, freq, rms);
    CHECK_NEAR(freq, 440, 5);
    CHECK(rms > 0.3);
    r.e.clear(2); r.run(kBlock);
    CHECK_NEAR(r.e.importTrack(2, tone.data(), 43200, true), 48000.0 / 43200, 1e-4);
    r.run(kBlock);
    CHECK(t2.len == 48000);
    // en mode libre, le fichier garde sa longueur
    r.e.clear(2); r.run(kBlock);
    r.e.quantize = Quantize::Off;
    CHECK_NEAR(r.e.importTrack(2, tone.data(), 81600, true), 1, 1e-6);
    r.run(kBlock);
    CHECK(t2.len == 81600);
    r.e.maintenance();
}

static void previewLoopsSegmentUntilStopped() {
    Rig r;
    std::vector<float> seg(9600, 0.3f);
    CHECK(r.e.previewPos == -1);
    CHECK(r.e.previewStart(seg.data(), 9600));
    r.run(9600 * 2 + 4800);  // deux tours et demi : la pré-écoute boucle
    CHECK_NEAR(r.outL.back(), 0.3, 1e-4);
    CHECK_NEAR(r.outR.back(), 0.3, 1e-4);
    CHECK(r.e.previewPos == 4800);
    CHECK(!r.e.running);  // la pré-écoute ne lance pas le transport
    // un nouveau segment remplace le précédent et repart du début
    std::vector<float> other(4800, -0.2f);
    CHECK(r.e.previewStart(other.data(), 4800));
    r.run(2560);
    CHECK_NEAR(r.outL.back(), -0.2, 1e-4);
    CHECK(r.e.previewPos == 2560);
    r.e.previewStop();
    r.run(kBlock);
    CHECK_NEAR(r.outL.back(), 0, 0);
    CHECK(r.e.previewPos == -1);
    r.e.maintenance();
}

/** Boucle de batterie synthétique : un coup grave sur chaque temps, un coup aigu plus faible entre deux. */
static std::vector<float> drumLoop(double bpm, double seconds) {
    int n = (int) (seconds * kSr);
    std::vector<float> x(n, 0.f);
    double beat = 60.0 / bpm * kSr;
    for (int k = 0; k * beat / 2 < n; k++) {
        int start = (int) (k * beat / 2);
        bool onBeat = k % 2 == 0;
        double f = onBeat ? 90 : 3000, amp = onBeat ? 0.8 : 0.35, decay = onBeat ? 0.05 : 0.015;
        for (int i = 0; i < kSr / 5 && start + i < n; i++) {
            x[start + i] += (float) (amp * std::exp(-i / (decay * kSr)) * std::sin(2 * M_PI * f * i / kSr));
        }
    }
    return x;
}

static void tempoDetectionFindsBeat() {
    for (double bpm : {85.0, 100.0, 128.0}) {
        auto x = drumLoop(bpm, 12);
        float found = detectTempo(x.data(), (int) x.size(), kSr);
        CHECK_NEAR(found, bpm, bpm * 0.005);  // à 0,5 % près
    }
    // pas de pulsation : son tenu, silence, ou extrait trop court
    std::vector<float> tone(kSr * 6);
    for (size_t i = 0; i < tone.size(); i++) tone[i] = 0.5f * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
    CHECK(detectTempo(tone.data(), (int) tone.size(), kSr) == 0);
    std::vector<float> silence(kSr * 6, 0.f);
    CHECK(detectTempo(silence.data(), (int) silence.size(), kSr) == 0);
    auto shortLoop = drumLoop(120, 1.5);
    CHECK(detectTempo(shortLoop.data(), (int) shortLoop.size(), kSr) == 0);
}

static void importUsesDetectedTempo() {
    Rig r;
    // projet à 120 BPM : une mesure de 4 temps = 96000 frames
    auto base = drumLoop(120, 2);
    CHECK_NEAR(r.e.importTrack(0, base.data(), 96000, true), 1, 1e-6);
    r.run(kBlock);
    CHECK(r.e.tracks[0].len == 96000);
    // Extrait à 100 BPM de 2,5 mesures (6 s), coupé n'importe où. Sans tempo connu, il serait étiré
    // vers 3 mesures (faux tempo) ; avec, il est ramené à 120 BPM (5 s = 2,5 mesures) puis calé.
    auto clip = drumLoop(100, 6);
    float ratio = r.e.importTrack(1, clip.data(), (int) clip.size(), true, 100);
    CHECK_NEAR(ratio, 100.0 / 120, 1e-3);
    r.run(kBlock);
    Track &t1 = r.e.tracks[1];
    CHECK(t1.len == 96000 * 3 || t1.len == 96000 * 2);  // 2,5 mesures : arrondi à la mesure, complété ou coupé
    float found = detectTempo(t1.buf.load()->data, 96000 * 2, kSr);
    CHECK_NEAR(found, 120, 1.5);  // le contenu est bien au tempo du projet
    // Un extrait d'exactement 2 mesures à 100 BPM tombe pile : longueur exacte, sans silence ajouté.
    auto twoBars = drumLoop(100, 4.8);
    ratio = r.e.importTrack(2, twoBars.data(), (int) twoBars.size(), true, 100);
    CHECK_NEAR(ratio, 192000.0 / twoBars.size(), 1e-4);
    r.run(kBlock);
    CHECK(r.e.tracks[2].len == 192000);
    // Tempo détecté à l'octave (200 au lieu de 100) : même résultat.
    r.e.clear(2); r.run(kBlock);
    ratio = r.e.importTrack(2, twoBars.data(), (int) twoBars.size(), true, 200);
    CHECK_NEAR(ratio, 192000.0 / twoBars.size(), 1e-4);
    r.run(kBlock);
    r.e.maintenance();
}

static void firstImportUsesDetectedTempoToCountMeasures() {
    // Boucle de 4 s. Sans indication, le moteur y voit 2 mesures à 120 BPM ;
    // si le fichier est détecté à 60 BPM, c'est une seule mesure.
    std::vector<float> x(192000, 0.1f);
    {
        Rig r;
        r.e.importTrack(0, x.data(), 192000, true, 0);
        r.run(kBlock);
        CHECK_NEAR(r.e.bpm, 120, 0.01);
        CHECK(r.e.measureLen() == 96000);
    }
    {
        Rig r;
        r.e.importTrack(0, x.data(), 192000, true, 62);
        r.run(kBlock);
        CHECK_NEAR(r.e.bpm, 60, 0.01);
        CHECK(r.e.measureLen() == 192000);
        CHECK(r.e.tracks[0].len == 192000);
    }
}

static void pitchAndTempoAreIndependentPerTrack() {
    Rig r;
    std::vector<float> tone(96000);
    for (size_t i = 0; i < tone.size(); i++) tone[i] = 0.5f * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
    r.e.importTrack(0, tone.data(), 96000);
    r.e.importTrack(1, tone.data(), 96000);
    r.run(kBlock);
    Track &tr = r.e.tracks[0];
    double freq, rms;
    auto apply = [&](float st, float pct) {
        int code = r.e.transformTrack(0, st, pct);
        r.run(kBlock);
        r.e.maintenance();
        return code;
    };

    // hauteur seule : une octave au-dessus, même durée
    CHECK(apply(12, 100) == 0);
    CHECK(tr.len == 96000);
    CHECK_NEAR(tr.pitch, 12, 0);
    measure(tr.buf.load()->data, 2000, 94000, freq, rms);
    CHECK_NEAR(freq, 880, 9);
    CHECK(rms > 0.3 && rms < 0.4);

    // tempo seul : deux fois plus vite, même hauteur. Les réglages sont absolus : on repart du son d'origine.
    CHECK(apply(0, 200) == 0);
    CHECK(tr.len == 48000);
    measure(tr.buf.load()->data, 2000, 46000, freq, rms);
    CHECK_NEAR(freq, 440, 5);
    CHECK(rms > 0.3 && rms < 0.4);

    // les deux à la fois : une quinte en dessous (-7 demi-tons), un quart plus lent
    CHECK(apply(-7, 80) == 0);
    CHECK(tr.len == 120000);
    measure(tr.buf.load()->data, 2000, 118000, freq, rms);
    CHECK_NEAR(freq, 440 * std::pow(2.0, -7 / 12.0), 4);
    CHECK(rms > 0.3 && rms < 0.4);

    // retour à (0, 100) : le son d'origine, à l'échantillon près (hors fondu de bouclage)
    CHECK(apply(0, 0 + 100) == 0);
    CHECK(tr.len == 96000);
    CHECK(tr.orig.load() == nullptr);
    const float *restored = tr.buf.load()->data;
    for (int i = 1000; i < 95000; i += 997) CHECK_NEAR(restored[i], tone[i], 1e-6);

    // l'autre piste n'a pas bougé
    CHECK(r.e.tracks[1].len == 96000);
    CHECK_NEAR(r.e.tracks[1].pitch, 0, 0);

    // refus : piste vide, boucle trop longue
    CHECK(r.e.transformTrack(2, 3, 100) == 1);
    std::vector<float> longLoop(kSr * 100, 0.1f);
    r.e.importTrack(2, longLoop.data(), (int) longLoop.size());
    r.run(kBlock);
    r.e.quantize = Quantize::Off;
    CHECK(r.e.transformTrack(2, 0, 50) == 2);  // 200 s dépasserait la durée maximale

    // un overdub fait après coup devient le nouveau son d'origine
    CHECK(apply(5, 100) == 0);
    r.e.allStartStop(); r.run(kBlock);
    r.e.pressMain(0); r.run(kBlock);
    CHECK(tr.state == TrackState::Overdubbing);
    CHECK_NEAR(tr.pitch, 0, 0);
    CHECK(tr.orig.load() == nullptr);
    r.e.pressMain(0); r.run(kBlock * 4);
    r.e.maintenance();
}

static void loopPointHasNoGapAndStartsAtFullLevel() {
    // Un son tenu dont la période ne divise pas la longueur de la boucle : sans raccord, le point de
    // bouclage ferait un saut ; avec un fondu aux deux extrémités, un trou. On vérifie qu'il n'y a ni l'un ni l'autre.
    auto tone = [](int64_t a) { return 0.5f * (float) std::sin(2 * M_PI * 333.0 * a / kSr); };
    // Deux cas : sans latence (ce qui précède le début vient de l'historique d'entrée) et avec
    // (cela arrive après l'appui et est capté au fil de l'eau).
    for (int lat : {0, 4800}) {
    Rig r(lat);
    r.run(6400, tone);
    r.e.pressMain(0);
    int64_t t0 = r.e.now.load() + lat / 2;  // arrivée au micro de ce qui est joué à l'instant de l'appui
    r.run(48000, tone);
    r.e.pressMain(0);
    r.clearOut();
    r.run(kBlock * 8, tone);
    std::vector<float> firstOut = r.outL;
    r.run(lat, tone);  // fin de la capture, décalée de la latence
    r.outL = firstOut;
    Track &tr = r.e.tracks[0];
    int len = tr.len;
    CHECK(len == 48000);
    const float *buf = tr.buf.load()->data;
    // le début est intact : c'est exactement ce qui a été joué, sans fondu d'entrée
    for (int k = 0; k < 400; k += 7) CHECK_NEAR(buf[k], tone(t0 + k), 1e-6);
    // la fin rejoint le son qui précédait le début : pas de saut en bouclant
    CHECK_NEAR(buf[len - 1], tone(t0 - 1), 0.02);
    float maxStep = 0;
    for (int k = len - 300; k < len; k++) {
        float next = k + 1 < len ? buf[k + 1] : buf[0];
        maxStep = std::max(maxStep, std::fabs(next - buf[k]));
    }
    CHECK(maxStep < 0.05f);  // pas de discontinuité (le pas normal de ce son vaut 0,02)
    // pas de trou de niveau autour du point de bouclage
    double sum = 0;
    for (int k = len - 240; k < len; k++) sum += buf[k] * buf[k];
    CHECK(std::sqrt(sum / 240) > 0.2);
    // à la fin de l'enregistrement, la lecture part à plein volume en un millième de seconde
    // (r.outL commence à l'instant de l'appui ; l'index 0 de la boucle sort aussitôt)
    float vol = tr.volume;
    for (int i = 96; i < 400; i += 13) CHECK_NEAR(r.outL[i], buf[i] * vol, 0.02);
    // de même en relançant une piste arrêtée
    r.e.allStartStop(); r.run(9600, tone);
    CHECK(!r.e.running);
    r.e.allStartStop();
    r.clearOut();
    r.run(kBlock * 8);
    for (int i = 96; i < 400; i += 13) CHECK_NEAR(r.outL[i], buf[i] * vol, 0.02);
    }
}

static double rmsOf(const std::vector<float> &x, size_t from, size_t to) {
    double sum = 0;
    for (size_t i = from; i < to; i++) sum += x[i] * x[i];
    return std::sqrt(sum / (to - from));
}

static void reverbIsPerTrackAndRingsOut() {
    // Deux pistes identiques : un court son au début d'une boucle de 2 s, puis du silence.
    std::vector<float> clip(96000, 0.f);
    for (int i = 0; i < 4800; i++) clip[i] = 0.5f * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
    auto playOnce = [&](Rig &r, float reverb) {
        r.e.importTrack(0, clip.data(), 96000);
        r.run(kBlock);
        r.e.tracks[0].volume = 1;
        r.e.tracks[0].reverb = reverb;
        r.e.allStartStop();
        r.clearOut();
        r.run(48000);
    };
    // sans réverbération : rien après le son
    Rig dry;
    playOnce(dry, 0);
    CHECK(rmsOf(dry.outL, 9600, 48000) < 1e-5);
    double dryLevel = rmsOf(dry.outL, 0, 4800);
    // avec : une queue audible après le son, qui décroît, différente à gauche et à droite
    Rig wet;
    playOnce(wet, 1);
    double early = rmsOf(wet.outL, 7200, 16800), late = rmsOf(wet.outL, 36000, 45600);
    CHECK(early > 0.03 * dryLevel);
    CHECK(early < 0.6 * dryLevel);  // la réverbération ne couvre pas le son direct
    CHECK(late < 0.5 * early);
    CHECK(late > 0);
    double diff = 0;
    for (size_t i = 9600; i < 20000; i++) diff += std::fabs(wet.outL[i] - wet.outR[i]);
    CHECK(diff > 0.01);
    // la queue continue après l'arrêt des boucles, puis s'éteint complètement
    wet.e.allStartStop();
    wet.clearOut();
    wet.run(9600);
    CHECK(!wet.e.running);
    CHECK(rmsOf(wet.outL, 4800, 9600) > 0);
    wet.run(kSr * 6);
    wet.clearOut();
    wet.run(4800);
    CHECK(rmsOf(wet.outL, 0, 4800) == 0);
    // le dosage est par piste : la piste 2, sans réverbération, reste sèche
    Rig two;
    two.e.importTrack(1, clip.data(), 96000);
    two.run(kBlock);
    two.e.tracks[0].reverb = 1;  // piste vide : sans effet
    two.e.tracks[1].volume = 1;
    two.e.allStartStop();
    two.clearOut();
    two.run(48000);
    CHECK(rmsOf(two.outL, 9600, 48000) < 1e-5);
    // sauvegardé et rechargé avec la piste
    Rig saved;
    std::vector<float> data(24000, 0.1f);
    CHECK(saved.e.loadTrack(0, data.data(), 24000, 0, 0.8f, 0, false, 0.35f));
    saved.e.loadCommit(96000, 24000, 120, 4);
    saved.run(kBlock);
    CHECK_NEAR(saved.e.tracks[0].reverb, 0.35, 1e-6);
    saved.e.maintenance();
}

static void reverbSizeAndDurationAreAdjustable() {
    // Un son bref dans une boucle de 8 s, réverbération à fond ; on mesure la queue sur 7 s.
    std::vector<float> clip(kSr * 8, 0.f);
    for (int i = 0; i < 2400; i++) clip[i] = 0.5f * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
    struct Tail { double early, late, veryLate; std::vector<float> out; };
    auto measure = [&](float size, float seconds) {
        Rig r;
        r.e.reverbSize = size;
        r.e.reverbSeconds = seconds;
        r.e.importTrack(0, clip.data(), (int) clip.size());
        r.run(kBlock);
        r.e.tracks[0].volume = 1;
        r.e.tracks[0].reverb = 1;
        r.e.allStartStop();
        r.clearOut();
        r.run(kSr * 7);
        Tail t{rmsOf(r.outL, 4800, 14400), rmsOf(r.outL, kSr, kSr + 9600), rmsOf(r.outL, kSr * 4, kSr * 4 + 9600), r.outL};
        for (float v : r.outL) CHECK(std::fabs(v) < 1.f);
        return t;
    };
    // la durée : 60 dB perdus en « seconds », à 6 dB près (les aigus s'amortissent plus vite)
    for (float seconds : {0.5f, 1.2f, 4.f}) {
        Tail t = measure(0.5f, seconds);
        double span = (kSr + 4800 - 9600) / (double) kSr;  // écart entre les centres des deux fenêtres
        double dropDb = 20 * std::log10(t.early / std::max(t.late, 1e-12));
        double expected = 60.0 * span / seconds;
        CHECK(dropDb > expected * 0.7 && dropDb < expected * 1.4 + 6);
    }
    Tail shortTail = measure(0.5f, 0.5f), longTail = measure(0.5f, 4.f);
    CHECK(shortTail.veryLate < 1e-6);
    CHECK(longTail.veryLate > 1e-4);
    // le niveau du début de queue reste du même ordre d'une durée à l'autre
    CHECK(longTail.early < 2.5 * shortTail.early && shortTail.early < 2.5 * longTail.early);
    // la taille change le son sans changer la durée
    Tail small = measure(0.f, 1.2f), large = measure(1.f, 1.2f);
    double diff = 0;
    for (size_t i = 4800; i < 24000; i++) diff += std::fabs(small.out[i] - large.out[i]);
    CHECK(diff > 0.01);
    CHECK(large.late < 3 * small.late && small.late < 3 * large.late);
    // réglages modifiés pendant que la queue sonne : ni saut de niveau ni instabilité
    Rig live;
    live.e.importTrack(0, clip.data(), (int) clip.size());
    live.run(kBlock);
    live.e.tracks[0].volume = 1;
    live.e.tracks[0].reverb = 1;
    live.e.allStartStop();
    live.clearOut();
    for (int k = 0; k < 40; k++) {
        live.e.reverbSize = (k % 5) / 4.f;
        live.e.reverbSeconds = 0.3f + (k % 7);
        live.run(4800);
    }
    double peak = 0;
    for (float v : live.outL) peak = std::max(peak, (double) std::fabs(v));
    CHECK(peak < 0.6);
    // hors bornes : ramené dans les limites, la queue finit par s'éteindre
    live.e.reverbSeconds = 1000;
    live.e.reverbSize = 5;
    live.e.allStartStop();
    live.run(kSr * 20);
    live.clearOut();
    live.run(4800);
    CHECK(rmsOf(live.outL, 0, 4800) == 0);
}

static void exportReverbMatchesLoopedPlayback() {
    // Un son bref à la fin d'une boucle d'une seconde : à l'écoute, sa queue retombe sur le début du tour suivant.
    const int len = kSr;
    std::vector<float> clip(len, 0.f);
    for (int i = 0; i < 2400; i++) clip[len - 4800 + i] = 0.5f * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
    Rig r;
    r.e.reverbSize = 0.7f;
    r.e.reverbSeconds = 2.f;
    r.e.importTrack(0, clip.data(), len);
    r.run(kBlock);
    r.e.tracks[0].volume = 1;
    r.e.tracks[0].reverb = 0.8f;
    r.e.allStartStop();
    r.run(len * 12);  // la réverbération s'installe
    r.clearOut();
    r.run(len);
    // Le rendu d'export : son direct + réverbération en boucle, envoi = son × dosage sur les deux canaux
    std::vector<float> send(len), outL(clip), outR(clip);
    for (int i = 0; i < len; i++) send[i] = clip[i] * 0.8f;
    loop::renderReverbLoop(send.data(), send.data(), outL.data(), outR.data(), len, kSr, 0.7f, 2.f);
    // la queue de la fin se retrouve au début du fichier
    CHECK(rmsOf(outL, 0, 9600) > 1e-3);
    // même niveau qu'à l'écoute, sur tout le tour et au début
    double live = rmsOf(r.outL, 0, len), file = rmsOf(outL, 0, len);
    CHECK(live > 0);
    CHECK_NEAR(file / live, 1.0, 0.05);
    CHECK_NEAR(rmsOf(outL, 0, 9600) / rmsOf(r.outL, 0, 9600), 1.0, 0.1);
    // gauche et droite diffèrent ; sans envoi, rien n'est ajouté
    double diff = 0;
    for (int i = 0; i < 9600; i++) diff += std::fabs(outL[i] - outR[i]);
    CHECK(diff > 0.01);
    std::vector<float> zero(len, 0.f), dl(len, 0.f), dr(len, 0.f);
    loop::renderReverbLoop(zero.data(), zero.data(), dl.data(), dr.data(), len, kSr, 0.7f, 2.f);
    CHECK(rmsOf(dl, 0, len) < 1e-12);
}

static void exportFxMatchesLoopedPlayback() {
    // Un son bref à la fin d'une boucle d'une seconde, écho et filtre actifs.
    const int len = kSr;
    std::vector<float> clip(len, 0.f);
    for (int i = 0; i < 2400; i++) clip[len - 4800 + i] = 0.1f * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
    Rig r;
    r.e.fx.delayOn = true;
    r.e.fx.delayAmt = 0.7f;
    r.e.fx.filterOn = true;
    r.e.fx.filterAmt = 0.5f;
    r.e.importTrack(0, clip.data(), len);
    r.run(kBlock);
    r.e.tracks[0].volume = 1;
    r.e.allStartStop();
    r.run(len * 20);  // les échos s'installent
    r.clearOut();
    r.run(len);
    double beatLen = r.e.locked.load() ? (double) r.e.measureLen() / r.e.beats.load() : 0.0;
    std::vector<float> outL(clip), outR(clip);
    loop::renderFxLoop(r.e.fx, kSr, beatLen, outL.data(), outR.data(), len);
    // les échos de la fin se retrouvent au début du fichier, au même niveau qu'à l'écoute
    CHECK(rmsOf(outL, 0, len - 9600) > 1e-3);
    CHECK_NEAR(rmsOf(outL, 0, len) / rmsOf(r.outL, 0, len), 1.0, 0.05);
    CHECK_NEAR(rmsOf(outL, 0, len - 9600) / rmsOf(r.outL, 0, len - 9600), 1.0, 0.05);
    // sans effet actif, le son n'est pas touché
    Rig off;
    std::vector<float> same(clip), sameR(clip);
    loop::renderFxLoop(off.e.fx, kSr, 0, same.data(), sameR.data(), len);
    CHECK(same == clip);
    // le lo-fi seul transforme le son sans en changer la durée ni l'ordre de grandeur
    off.e.fx.lofiOn = true;
    off.e.fx.lofiAmt = 0.8f;
    loop::renderFxLoop(off.e.fx, kSr, 0, same.data(), sameR.data(), len);
    CHECK(same != clip);
    double ratio = rmsOf(same, 0, len) / rmsOf(clip, 0, len);
    CHECK(ratio > 0.5 && ratio < 2.0);
}

static void eqIsPerTrackAndMatchesExport() {
    const int len = kSr * 2;
    auto tone = [&](double hz) {
        std::vector<float> clip(len);
        for (int i = 0; i < len; i++) clip[i] = 0.05f * (float) std::sin(2 * M_PI * hz * i / kSr);
        return clip;
    };
    // niveau joué par une piste contenant une note de fréquence hz, avec les gains donnés
    auto level = [&](double hz, float low, float mid, float high, std::vector<float> *out = nullptr) {
        Rig r;
        std::vector<float> clip = tone(hz);
        r.e.importTrack(0, clip.data(), len);
        r.run(kBlock);
        r.e.tracks[0].volume = 1;
        r.e.tracks[0].eqLow = low;
        r.e.tracks[0].eqMid = mid;
        r.e.tracks[0].eqHigh = high;
        r.e.allStartStop();
        r.run(len);
        r.clearOut();
        r.run(len);
        if (out) *out = r.outL;
        return rmsOf(r.outL, 0, len);
    };
    double db12 = std::pow(10.0, 12 / 20.0);
    for (double hz : {60.0, 1000.0, 10000.0}) {
        double flat = level(hz, 0, 0, 0);
        CHECK(flat > 0.02);
        // chaque bande agit sur sa zone, de la valeur demandée…
        float low = hz < 100 ? 12.f : 0.f, mid = hz == 1000 ? 12.f : 0.f, high = hz > 5000 ? 12.f : 0.f;
        CHECK_NEAR(level(hz, low, mid, high) / flat, db12, 0.12 * db12);
        CHECK_NEAR(level(hz, -low, -mid, -high) / flat, 1 / db12, 0.12 / db12);
        // … et laisse les autres presque intactes
        CHECK_NEAR(level(hz, 12 - low, 0, 12 - high) / flat, 1.0, hz == 1000 ? 0.25 : 0.1);
    }
    // à plat : le son est strictement celui d'une piste sans égaliseur
    std::vector<float> a, b;
    level(440, 0, 0, 0, &a);
    Rig plain;
    std::vector<float> clip = tone(440);
    plain.e.importTrack(0, clip.data(), len);
    plain.run(kBlock);
    plain.e.tracks[0].volume = 1;
    plain.e.allStartStop();
    plain.run(len);
    plain.clearOut();
    plain.run(len);
    CHECK(a == plain.outL);
    // par piste : l'égaliseur de la piste 1 ne touche pas la piste 2
    Rig two;
    two.e.importTrack(1, clip.data(), len);
    two.run(kBlock);
    two.e.tracks[0].eqMid = 12;
    two.e.tracks[1].volume = 1;
    two.e.allStartStop();
    two.run(len);
    two.clearOut();
    two.run(len);
    CHECK(two.outL == plain.outL);
    // le rendu d'export donne le même niveau qu'à l'écoute
    std::vector<float> live;
    double liveLevel = level(300, 9, -6, 3, &live);
    std::vector<float> file = tone(300);
    loop::renderEqLoop(file.data(), len, kSr, 9, -6, 3);
    CHECK_NEAR(rmsOf(file, 0, len) / liveLevel, 1.0, 0.03);
    std::vector<float> same = tone(300);
    loop::renderEqLoop(same.data(), len, kSr, 0, 0, 0);
    CHECK(same == tone(300));
    // réglages extrêmes modifiés pendant la lecture : la sortie reste bornée
    Rig live2;
    live2.e.importTrack(0, clip.data(), len);
    live2.run(kBlock);
    live2.e.tracks[0].volume = 1;
    live2.e.allStartStop();
    live2.clearOut();
    for (int k = 0; k < 40; k++) {
        live2.e.tracks[0].eqLow = (k % 3 - 1) * 12.f;
        live2.e.tracks[0].eqMid = (k % 5 - 2) * 6.f;
        live2.e.tracks[0].eqHigh = (k % 2) * 24.f - 12.f;
        live2.run(2400);
    }
    for (float v : live2.outL) CHECK(std::fabs(v) < 0.5f);
}

static void eqFrequenciesAreAdjustable() {
    const int len = kSr * 2;
    auto tone = [&](double hz) {
        std::vector<float> clip(len);
        for (int i = 0; i < len; i++) clip[i] = 0.05f * (float) std::sin(2 * M_PI * hz * i / kSr);
        return clip;
    };
    // niveau d'une note de fréquence hz ; band 0..2 reçoit +12 dB à la fréquence bandHz (0 = à plat)
    auto level = [&](double hz, int band, float bandHz) {
        Rig r;
        std::vector<float> clip = tone(hz);
        r.e.importTrack(0, clip.data(), len);
        r.run(kBlock);
        loop::Track &t = r.e.tracks[0];
        t.volume = 1;
        if (bandHz > 0) {
            (band == 0 ? t.eqLow : band == 1 ? t.eqMid : t.eqHigh) = 12;
            (band == 0 ? t.eqLowHz : band == 1 ? t.eqMidHz : t.eqHighHz) = bandHz;
        }
        r.e.allStartStop();
        r.run(len);
        r.clearOut();
        r.run(len);
        return rmsOf(r.outL, 0, len);
    };
    double db12 = std::pow(10.0, 12 / 20.0);
    // graves : une note à 300 Hz est hors du plateau réglé à 80 Hz, dedans à 500 Hz
    double flat = level(300, 0, 0);
    CHECK(level(300, 0, 80) / flat < 1.25);
    CHECK(level(300, 0, 500) / flat > 2.2);
    // médiums : la cloche donne ses 12 dB là où on la place
    flat = level(3000, 1, 0);
    CHECK_NEAR(level(3000, 1, 3000) / flat, db12, 0.1 * db12);
    CHECK(level(3000, 1, 1000) / flat < 1.6);
    // aigus : une note à 2 kHz est dans le plateau réglé à 1,5 kHz, hors de celui à 12 kHz
    flat = level(2000, 2, 0);
    CHECK(level(2000, 2, 1500) / flat > 2.2);
    CHECK(level(2000, 2, 12000) / flat < 1.15);
    // le rendu d'export suit les mêmes fréquences
    std::vector<float> file = tone(3000);
    loop::renderEqLoop(file.data(), len, kSr, 0, 12, 0, 200, 3000, 4000);
    CHECK_NEAR(rmsOf(file, 0, len) / level(3000, 1, 3000), 1.0, 0.03);
    // fréquences balayées pendant la lecture, y compris hors bornes : la sortie reste bornée
    Rig live;
    std::vector<float> clip = tone(440);
    live.e.importTrack(0, clip.data(), len);
    live.run(kBlock);
    loop::Track &t = live.e.tracks[0];
    t.volume = 1;
    t.eqLow = 12; t.eqMid = -12; t.eqHigh = 12;
    live.e.allStartStop();
    live.clearOut();
    for (int k = 0; k < 60; k++) {
        t.eqLowHz = 1.f + k * 20;
        t.eqMidHz = 100.f * (1 + k % 60);
        t.eqHighHz = 1e6f / (1 + k);
        live.run(1200);
    }
    for (float v : live.outL) CHECK(std::isfinite(v) && std::fabs(v) < 0.6f);
}

static void compressorIsPerTrackAndMatchesExport() {
    const int len = kSr * 2;
    auto tone = [&](float amp) {
        std::vector<float> clip(len);
        for (int i = 0; i < len; i++) clip[i] = amp * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
        return clip;
    };
    auto play = [&](float amp, float threshold, float ratio, int track = 0) {
        Rig r;
        std::vector<float> clip = tone(amp);
        r.e.importTrack(track, clip.data(), len);
        r.run(kBlock);
        r.e.tracks[track].volume = 1;
        r.e.tracks[0].compThreshold = threshold;
        r.e.tracks[0].compRatio = ratio;
        r.e.allStartStop();
        r.run(len);
        r.clearOut();
        r.run(len);
        return r.outL;
    };
    auto level = [&](const std::vector<float> &x) { return rmsOf(x, 0, len); };
    const float loud = 0.2f, quiet = 0.004f;  // 34 dB d'écart
    // sans compression (seuil à 0 ou ratio de 1) : le son est strictement inchangé
    std::vector<float> plain = play(loud, 0, 4);
    CHECK(play(loud, -30, 1) == plain);
    CHECK_NEAR(level(plain) / level(play(quiet, 0, 4)), loud / quiet, 0.02 * loud / quiet);
    // seuil -30 dB, ratio 4 : le son fort dépasse de 16 dB et n'en garde que 4, l'écart tombe à 22 dB
    double l = level(play(loud, -30, 4)), q = level(play(quiet, -30, 4));
    double gapDb = 20 * std::log10(l / q);
    CHECK(gapDb > 20 && gapDb < 24);
    // le son faible, sous le seuil, remonte du gain de compensation ; le fort reste proche de sa place
    CHECK(q > 2 * level(play(quiet, 0, 4)));
    CHECK(l > 0.6 * level(plain) && l < 1.3 * level(plain));
    // un ratio plus fort resserre davantage
    double l10 = level(play(loud, -30, 10)), q10 = level(play(quiet, -30, 10));
    CHECK(20 * std::log10(l10 / q10) < gapDb - 2);
    // par piste : le compresseur de la piste 1 ne touche pas la piste 2
    CHECK(play(loud, -30, 4, 1) == plain);
    // le rendu d'export donne le même niveau qu'à l'écoute
    std::vector<float> file = tone(loud);
    loop::renderCompLoop(file.data(), len, kSr, -30, 4);
    CHECK_NEAR(rmsOf(file, 0, len) / l, 1.0, 0.03);
    std::vector<float> same = tone(loud);
    loop::renderCompLoop(same.data(), len, kSr, 0, 4);
    CHECK(same == tone(loud));
    // réglages extrêmes ou hors bornes modifiés pendant la lecture : la sortie reste bornée
    Rig live;
    std::vector<float> clip = tone(0.5f);
    live.e.importTrack(0, clip.data(), len);
    live.run(kBlock);
    live.e.tracks[0].volume = 1;
    live.e.allStartStop();
    live.clearOut();
    for (int k = 0; k < 40; k++) {
        live.e.tracks[0].compThreshold = -(float) (k * 7 % 90);
        live.e.tracks[0].compRatio = 0.5f + k % 25;
        live.run(2400);
    }
    for (float v : live.outL) CHECK(std::isfinite(v) && std::fabs(v) <= 1.f);
}

static void compressorAttackAndReleaseAreAdjustable() {
    // Une seconde de son faible, puis une seconde de son fort : on regarde les transitions.
    const int len = kSr * 2;
    std::vector<float> clip(len);
    for (int i = 0; i < len; i++) {
        clip[i] = (i < kSr ? 0.01f : 0.3f) * (float) std::sin(2 * M_PI * 1000.0 * i / kSr);
    }
    auto play = [&](float attackMs, float releaseMs) {
        Rig r;
        r.e.importTrack(0, clip.data(), len);
        r.run(kBlock);
        loop::Track &t = r.e.tracks[0];
        t.volume = 1;
        t.compThreshold = -30;
        t.compRatio = 8;
        t.compAttack = attackMs;
        t.compRelease = releaseMs;
        r.e.allStartStop();
        r.run(len);
        r.clearOut();
        r.run(len);
        return r.outL;
    };
    // attaque : juste après l'arrivée du son fort, une attaque lente le laisse passer plus fort
    std::vector<float> fastA = play(1, 120), slowA = play(100, 120);
    double fastOn = rmsOf(fastA, kSr + 480, kSr + 1920), slowOn = rmsOf(slowA, kSr + 480, kSr + 1920);
    CHECK(slowOn > 1.5 * fastOn);
    // une fois installée, la compression est la même
    CHECK_NEAR(rmsOf(slowA, len - 9600, len) / rmsOf(fastA, len - 9600, len), 1.0, 0.05);
    // relâchement : juste après le retour au son faible, un relâchement lent le garde tassé plus longtemps
    std::vector<float> fastR = play(5, 20), slowR = play(5, 1000);
    double fastOff = rmsOf(fastR, 4800, 9600), slowOff = rmsOf(slowR, 4800, 9600);
    CHECK(fastOff > 1.5 * slowOff);
    // le rendu d'export suit les mêmes temps, y compris le relâchement qui déborde de la fin sur le début
    std::vector<float> file(clip);
    loop::renderCompLoop(file.data(), len, kSr, -30, 8, 5, 1000);
    CHECK_NEAR(rmsOf(file, 4800, 9600) / slowOff, 1.0, 0.03);
    CHECK_NEAR(rmsOf(file, 0, len) / rmsOf(slowR, 0, len), 1.0, 0.03);
    // temps balayés pendant la lecture, y compris hors bornes : la sortie reste bornée
    Rig live;
    live.e.importTrack(0, clip.data(), len);
    live.run(kBlock);
    loop::Track &t = live.e.tracks[0];
    t.volume = 1;
    t.compThreshold = -40;
    t.compRatio = 10;
    live.e.allStartStop();
    live.clearOut();
    for (int k = 0; k < 60; k++) {
        t.compAttack = -5.f + k * 9;
        t.compRelease = 1e5f / (1 + k * k);
        live.run(1600);
    }
    for (float v : live.outL) CHECK(std::isfinite(v) && std::fabs(v) <= 1.f);
}

static void limiterHoldsOutputUnderCeiling() {
    const int len = kSr * 2;
    auto tone = [&](float amp) {
        std::vector<float> clip(len);
        for (int i = 0; i < len; i++) clip[i] = amp * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
        return clip;
    };
    struct Out { std::vector<float> l; float gain; };
    auto play = [&](float amp, bool on, float ceilingDb) {
        Rig r;
        std::vector<float> clip = tone(amp);
        r.e.importTrack(0, clip.data(), len);
        r.run(kBlock);
        r.e.tracks[0].volume = 1;
        r.e.limiterOn = on;
        r.e.limiterCeiling = ceilingDb;
        r.e.allStartStop();
        r.run(len);
        r.clearOut();
        r.run(len);
        return Out{r.outL, r.e.limiterGain.load()};
    };
    auto peakOf = [](const std::vector<float> &x) {
        float pk = 0;
        for (float v : x) pk = std::max(pk, std::fabs(v));
        return pk;
    };
    float ceiling = std::pow(10.f, -6 / 20.f);  // -6 dB
    // un son fort est ramené au plafond, jamais au-dessus, et reste proche de lui
    Out loud = play(0.95f, true, -6);
    CHECK(peakOf(loud.l) <= ceiling * 1.0001f);
    CHECK_NEAR(rmsOf(loud.l, 0, len), ceiling / std::sqrt(2.0), 0.03 * ceiling);
    CHECK_NEAR(20 * std::log10(loud.gain), 20 * std::log10(ceiling / 0.95), 0.5);
    // un son sous le plafond passe strictement intact, et rien n'est signalé
    Out quiet = play(0.3f, true, -6);
    CHECK(quiet.l == play(0.3f, false, -6).l);
    CHECK(quiet.gain == 1.f);
    // entre l'ancien seuil d'écrêtage doux et le plafond, le limiteur ne déforme plus le son
    Out mid = play(0.85f, true, -1);
    CHECK_NEAR(peakOf(mid.l), 0.85, 0.005);
    CHECK(peakOf(play(0.85f, false, -1).l) < 0.84f);
    // le rendu d'export donne le même niveau qu'à l'écoute
    std::vector<float> mono = tone(0.95f), file(2 * len);
    for (int i = 0; i < len; i++) file[2 * i] = file[2 * i + 1] = mono[i];
    loop::renderLimiterLoop(file.data(), len, kSr, -6);
    std::vector<float> fileL(len);
    for (int i = 0; i < len; i++) fileL[i] = file[2 * i];
    CHECK(peakOf(fileL) <= ceiling * 1.0001f);
    CHECK_NEAR(rmsOf(fileL, 0, len) / rmsOf(loud.l, 0, len), 1.0, 0.02);
    // stéréo liée : un canal fort fait baisser l'autre du même gain
    float l = 1.f, r = 0.25f;
    loop::Limiter lim;
    lim.setParams(-6, kSr);
    lim.process(l, r);
    CHECK_NEAR(l, ceiling, 1e-5);
    CHECK_NEAR(r / l, 0.25, 1e-5);
    // plafond hors bornes et silence : sortie finie
    Out odd = play(0.95f, true, 50);
    CHECK(peakOf(odd.l) <= 1.0001f);
    Out silent = play(0.f, true, -200);
    CHECK(peakOf(silent.l) == 0.f);
}

static void limiterReleaseIsAdjustable() {
    // Un coup très fort et bref au début d'une boucle de 2 s, puis un son tenu sous le plafond.
    const int len = kSr * 2;
    std::vector<float> clip(len);
    for (int i = 0; i < len; i++) {
        clip[i] = (i < 480 ? 0.95f : 0.2f) * (float) std::sin(2 * M_PI * 1000.0 * i / kSr);
    }
    auto play = [&](float releaseMs) {
        Rig r;
        r.e.importTrack(0, clip.data(), len);
        r.run(kBlock);
        r.e.tracks[0].volume = 1;
        r.e.limiterOn = true;
        r.e.limiterCeiling = -12;
        r.e.limiterRelease = releaseMs;
        r.e.allStartStop();
        r.run(len);
        r.clearOut();
        r.run(len);
        return r.outL;
    };
    float ceiling = std::pow(10.f, -12 / 20.f);
    std::vector<float> fast = play(20), slow = play(1000);
    for (float v : fast) CHECK(std::fabs(v) <= ceiling * 1.0001f);
    for (float v : slow) CHECK(std::fabs(v) <= ceiling * 1.0001f);
    // 100 ms après le coup : relâchement court, le son tenu a retrouvé son niveau ; long, il est encore baissé
    double held = 0.2 / std::sqrt(2.0);
    CHECK_NEAR(rmsOf(fast, 4800, 9600), held, 0.03 * held);
    CHECK(rmsOf(slow, 4800, 9600) < 0.5 * held);
    // bien plus tard, le relâchement long a lui aussi rendu presque tout le volume
    CHECK(rmsOf(slow, len - 9600, len) > 0.85 * held);
    // le rendu d'export suit le même relâchement
    std::vector<float> file(2 * len), fileL(len);
    for (int i = 0; i < len; i++) file[2 * i] = file[2 * i + 1] = clip[i];
    loop::renderLimiterLoop(file.data(), len, kSr, -12, 1000);
    for (int i = 0; i < len; i++) fileL[i] = file[2 * i];
    CHECK_NEAR(rmsOf(fileL, 4800, 9600) / rmsOf(slow, 4800, 9600), 1.0, 0.03);
    CHECK_NEAR(rmsOf(fileL, 0, len) / rmsOf(slow, 0, len), 1.0, 0.03);
    // hors bornes : ramené dans les limites, la sortie reste sous le plafond
    std::vector<float> odd = play(-50);
    for (float v : odd) CHECK(std::isfinite(v) && std::fabs(v) <= ceiling * 1.0001f);
    odd = play(1e9f);
    for (float v : odd) CHECK(std::isfinite(v) && std::fabs(v) <= ceiling * 1.0001f);
}

static void outputMetersFollowEachChannel() {
    const int len = kSr;
    std::vector<float> clip(len);
    for (int i = 0; i < len; i++) clip[i] = 0.4f * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
    auto meters = [&](float pan, float &l, float &r, float &both) {
        Rig rig;
        rig.e.importTrack(0, clip.data(), len);
        rig.run(kBlock);
        rig.e.tracks[0].volume = 1;
        rig.e.tracks[0].pan = pan;
        rig.e.allStartStop();
        rig.run(len);
        l = rig.e.outputPeakL.load();
        r = rig.e.outputPeakR.load();
        both = rig.e.outputPeak.load();
        // après l'arrêt, les vumètres retombent
        rig.e.allStartStop();
        rig.run(kSr);
        CHECK(rig.e.outputPeakL.load() < 0.01f && rig.e.outputPeakR.load() < 0.01f);
    };
    float l, r, both;
    meters(0, l, r, both);  // au centre : les deux canaux au même niveau
    CHECK_NEAR(l, 0.4, 0.02);
    CHECK_NEAR(r, l, 1e-4);
    CHECK_NEAR(both, l, 1e-6);
    meters(-1, l, r, both);  // à gauche toute : rien à droite
    CHECK(l > 0.4f);
    CHECK(r < 0.005f);
    CHECK_NEAR(both, l, 1e-6);
    meters(1, l, r, both);  // à droite toute
    CHECK(r > 0.4f);
    CHECK(l < 0.005f);
    CHECK_NEAR(both, r, 1e-6);
}

static void compressorReportsItsReduction() {
    const int len = kSr * 2;
    auto reductionDb = [&](float amp, float threshold, float ratio, bool stopAfter = false) {
        Rig r;
        std::vector<float> clip(len);
        for (int i = 0; i < len; i++) clip[i] = amp * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
        r.e.importTrack(0, clip.data(), len);
        r.run(kBlock);
        r.e.tracks[0].volume = 1;
        r.e.tracks[0].compThreshold = threshold;
        r.e.tracks[0].compRatio = ratio;
        r.e.allStartStop();
        r.run(len);
        if (stopAfter) {
            r.e.allStartStop();
            r.run(kSr);
        }
        CHECK(r.e.tracks[1].compGain.load() == 1.f);  // les autres pistes ne signalent rien
        return 20.0 * std::log10(r.e.tracks[0].compGain.load());
    };
    // 0,2 d'amplitude = -14 dB : 16 dB au-dessus d'un seuil à -30 dB ; à 4:1 il en reste 4, soit 12 dB retirés
    CHECK_NEAR(reductionDb(0.2f, -30, 4), -12.0, 1.0);
    CHECK_NEAR(reductionDb(0.2f, -30, 2), -8.0, 1.0);
    // sous le seuil, ou compresseur inactif : rien de retiré, même si le gain de compensation agit
    CHECK(reductionDb(0.004f, -30, 4) == 0.0);
    CHECK(reductionDb(0.2f, 0, 4) == 0.0);
    CHECK(reductionDb(0.2f, -30, 1) == 0.0);
    // après l'arrêt de la piste, l'indication s'efface
    CHECK(reductionDb(0.2f, -30, 4, true) > -0.1);
}

static void compressorMakeupIsAdjustable() {
    const int len = kSr * 2;
    auto tone = [&](float amp) {
        std::vector<float> clip(len);
        for (int i = 0; i < len; i++) clip[i] = amp * (float) std::sin(2 * M_PI * 440.0 * i / kSr);
        return clip;
    };
    // niveau joué par un son faible (sous le seuil) : il ne reçoit que le gain de compensation
    auto level = [&](float threshold, float makeupDb) {
        Rig r;
        std::vector<float> clip = tone(0.004f);
        r.e.importTrack(0, clip.data(), len);
        r.run(kBlock);
        r.e.tracks[0].volume = 1;
        r.e.tracks[0].compThreshold = threshold;
        r.e.tracks[0].compRatio = 4;
        r.e.tracks[0].compMakeup = makeupDb;
        r.e.allStartStop();
        r.run(len);
        r.clearOut();
        r.run(len);
        return rmsOf(r.outL, 0, len);
    };
    double plain = level(0, 0);
    // à 0 dB, un son sous le seuil ressort tel quel ; à +6 dB, deux fois plus fort ; à +20 dB, dix fois
    CHECK_NEAR(level(-30, 0) / plain, 1.0, 0.01);
    CHECK_NEAR(level(-30, 6) / plain, std::pow(10.0, 6 / 20.0), 0.03);
    CHECK_NEAR(level(-30, 20) / plain, 10.0, 0.2);
    // automatique (valeur négative) : la moitié de la réduction maximale, soit 11,25 dB à -30 dB et 4:1
    CHECK_NEAR(loop::Compressor::autoMakeupDb(-30, 4), 11.25, 1e-4);
    CHECK_NEAR(level(-30, -1) / plain, std::pow(10.0, 11.25 / 20.0), 0.05);
    CHECK_NEAR(level(-30, -50) / plain, level(-30, -1) / plain, 1e-6);
    // au-delà de la borne : ramené à 24 dB
    CHECK_NEAR(level(-30, 500) / plain, std::pow(10.0, 24 / 20.0), 0.4);
    // le rendu d'export suit le même gain
    std::vector<float> file = tone(0.004f);
    loop::renderCompLoop(file.data(), len, kSr, -30, 4, 5, 120, 6);
    CHECK_NEAR(rmsOf(file, 0, len) / level(-30, 6), 1.0, 0.02);
    // le gain manuel ne change pas la réduction mesurée
    Rig r;
    std::vector<float> loud = tone(0.2f);
    r.e.importTrack(0, loud.data(), len);
    r.run(kBlock);
    r.e.tracks[0].volume = 1;
    r.e.tracks[0].compThreshold = -30;
    r.e.tracks[0].compRatio = 4;
    r.e.tracks[0].compMakeup = 18;
    r.e.allStartStop();
    r.run(len);
    CHECK_NEAR(20.0 * std::log10(r.e.tracks[0].compGain.load()), -12.0, 1.0);
}

static void compressorKneeIsAdjustable() {
    const int len = kSr * 2;
    auto tone = [&](double db) {
        std::vector<float> clip(len);
        float amp = (float) std::pow(10.0, db / 20.0);
        for (int i = 0; i < len; i++) clip[i] = amp * (float) std::sin(2 * M_PI * 1000.0 * i / kSr);
        return clip;
    };
    // réduction affichée pour un son de niveau levelDb, seuil -30 dB, ratio 4:1, relâchement long (mesure stable)
    auto reductionDb = [&](double levelDb, float knee) {
        Rig r;
        std::vector<float> clip = tone(levelDb);
        r.e.importTrack(0, clip.data(), len);
        r.run(kBlock);
        loop::Track &t = r.e.tracks[0];
        t.volume = 1;
        t.compThreshold = -30;
        t.compRatio = 4;
        t.compRelease = 1000;
        t.compKnee = knee;
        r.e.allStartStop();
        r.run(len);
        return 20.0 * std::log10(t.compGain.load());
    };
    // genou nul : rien sous le seuil, pleine pente au-dessus
    CHECK(reductionDb(-33, 0) == 0.0);
    CHECK_NEAR(reductionDb(-24, 0), -4.5, 0.3);
    // genou de 12 dB : la compression commence 6 dB sous le seuil…
    CHECK(reductionDb(-37, 12) == 0.0);
    CHECK_NEAR(reductionDb(-33, 12), -0.75 * 3 * 3 / 24, 0.15);
    // … vaut un huitième du genou, pondéré par la pente, au seuil…
    CHECK_NEAR(reductionDb(-30, 12), -0.75 * 12 / 8, 0.2);
    // … est plus douce qu'avec une cassure nette juste au-dessus…
    CHECK(reductionDb(-27, 12) < reductionDb(-27, 0) - 0.2);
    CHECK_NEAR(reductionDb(-27, 12), -0.75 * 9 * 9 / 24, 0.3);
    // … et rejoint la pente pleine au bout du genou, puis ne change plus rien
    CHECK_NEAR(reductionDb(-24, 12), -4.5, 0.3);
    CHECK_NEAR(reductionDb(-14, 12), reductionDb(-14, 0), 0.05);
    // hors bornes : ramené dans les limites
    CHECK_NEAR(reductionDb(-30, 500), -0.75 * 24 / 8, 0.3);
    CHECK(reductionDb(-33, -5) == 0.0);
    // le rendu d'export suit le même genou
    Rig r;
    std::vector<float> clip = tone(-30);
    r.e.importTrack(0, clip.data(), len);
    r.run(kBlock);
    loop::Track &t = r.e.tracks[0];
    t.volume = 1;
    t.compThreshold = -30;
    t.compRatio = 4;
    t.compMakeup = 0;
    t.compKnee = 12;
    r.e.allStartStop();
    r.run(len);
    r.clearOut();
    r.run(len);
    std::vector<float> file = tone(-30);
    loop::renderCompLoop(file.data(), len, kSr, -30, 4, 5, 120, 0, 12);
    CHECK_NEAR(rmsOf(file, 0, len) / rmsOf(r.outL, 0, len), 1.0, 0.02);
    CHECK(rmsOf(file, 0, len) < 0.95 * rmsOf(clip, 0, len));
}

static void calibrationMeasuresRoundTripLatency() {
    Rig r;
    const int delay = 3000;  // la « pièce » renvoie la sortie au micro 3000 frames plus tard
    std::vector<float> line(delay, 0.f);
    int pos = 0;
    CHECK(r.e.calibrate());
    float in[kBlock], out[kBlock * 2];
    for (int n = 0; n < kSr * 4 && r.e.calState != CalState::Ok && r.e.calState != CalState::Failed; n += kBlock) {
        for (int i = 0; i < kBlock; i++) in[i] = line[(pos + i) % delay];
        r.e.process(in, out, kBlock);
        for (int i = 0; i < kBlock; i++) line[(pos + i) % delay] = out[2 * i] * 0.5f;
        pos = (pos + kBlock) % delay;
    }
    CHECK(r.e.calState == CalState::Ok);
    CHECK(std::abs(r.e.latencyFrames - delay) <= kSr / 500);  // à 2 ms près (front du clic)
    r.e.maintenance();
}

int main() {
    struct { const char *name; void (*fn)(); } tests[] = {
        {"freeRecordingDefinesLoopAndPlaysBack", freeRecordingDefinesLoopAndPlaysBack},
        {"overdubIsLatencyCompensatedAndUndoable", overdubIsLatencyCompensatedAndUndoable},
        {"secondTrackIsQuantizedToMeasuresAndStaysInPhase", secondTrackIsQuantizedToMeasuresAndStaysInPhase},
        {"countInAndClickQuantizeFirstLoop", countInAndClickQuantizeFirstLoop},
        {"panMovesTrackBetweenChannels", panMovesTrackBetweenChannels},
        {"stopAllClearAndRestart", stopAllClearAndRestart},
        {"sessionLoadRestoresTracks", sessionLoadRestoresTracks},
        {"importSetsTempoThenFollowsQuantize", importSetsTempoThenFollowsQuantize},
        {"timeStretchKeepsPitchAndLevel", timeStretchKeepsPitchAndLevel},
        {"importStretchesFileToWholeMeasures", importStretchesFileToWholeMeasures},
        {"previewLoopsSegmentUntilStopped", previewLoopsSegmentUntilStopped},
        {"tempoDetectionFindsBeat", tempoDetectionFindsBeat},
        {"importUsesDetectedTempo", importUsesDetectedTempo},
        {"firstImportUsesDetectedTempoToCountMeasures", firstImportUsesDetectedTempoToCountMeasures},
        {"pitchAndTempoAreIndependentPerTrack", pitchAndTempoAreIndependentPerTrack},
        {"loopPointHasNoGapAndStartsAtFullLevel", loopPointHasNoGapAndStartsAtFullLevel},
        {"reverbIsPerTrackAndRingsOut", reverbIsPerTrackAndRingsOut},
        {"reverbSizeAndDurationAreAdjustable", reverbSizeAndDurationAreAdjustable},
        {"exportReverbMatchesLoopedPlayback", exportReverbMatchesLoopedPlayback},
        {"exportFxMatchesLoopedPlayback", exportFxMatchesLoopedPlayback},
        {"eqIsPerTrackAndMatchesExport", eqIsPerTrackAndMatchesExport},
        {"eqFrequenciesAreAdjustable", eqFrequenciesAreAdjustable},
        {"compressorIsPerTrackAndMatchesExport", compressorIsPerTrackAndMatchesExport},
        {"compressorAttackAndReleaseAreAdjustable", compressorAttackAndReleaseAreAdjustable},
        {"compressorReportsItsReduction", compressorReportsItsReduction},
        {"compressorMakeupIsAdjustable", compressorMakeupIsAdjustable},
        {"compressorKneeIsAdjustable", compressorKneeIsAdjustable},
        {"limiterHoldsOutputUnderCeiling", limiterHoldsOutputUnderCeiling},
        {"limiterReleaseIsAdjustable", limiterReleaseIsAdjustable},
        {"outputMetersFollowEachChannel", outputMetersFollowEachChannel},
        {"calibrationMeasuresRoundTripLatency", calibrationMeasuresRoundTripLatency},
    };
    for (auto &t : tests) {
        int before = failures;
        t.fn();
        std::printf("%s %s\n", failures == before ? "ok   " : "ECHEC", t.name);
    }
    std::printf("%d echec(s)\n", failures);
    return failures ? 1 : 0;
}

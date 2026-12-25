// Tests du moteur, exécutés sur la machine de développement : voir run_tests.sh.
#include "LoopEngine.h"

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

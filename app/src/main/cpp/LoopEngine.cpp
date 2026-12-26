#include "LoopEngine.h"

#include "TimeStretch.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace loop {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kSqrt2 = 1.4142135623730951;

inline int64_t floorMod(int64_t a, int64_t b) {
    int64_t m = a % b;
    return m < 0 ? m + b : m;
}

inline float softClip(float x) {
    float a = std::fabs(x);
    if (a <= 0.7f) return x;
    float y = 0.7f + 0.3f * std::tanh((a - 0.7f) / 0.3f);
    return x < 0 ? -y : y;
}

inline bool isActive(TrackState s) {
    return s == TrackState::Recording || s == TrackState::Playing || s == TrackState::Overdubbing;
}

}  // namespace

Block *Block::make(int size) {
    auto *b = new (std::nothrow) Block();
    if (!b) return nullptr;
    b->data = new (std::nothrow) float[size]();
    if (!b->data) {
        delete b;
        return nullptr;
    }
    b->size = size;
    return b;
}

void Block::free(Block *b) {
    if (!b) return;
    delete[] b->data;
    delete b;
}

void panGains(float pan, float &l, float &r) {
    double a = (std::clamp(pan, -1.f, 1.f) + 1.0) * (kPi / 4);
    l = (float) (kSqrt2 * std::cos(a));
    r = (float) (kSqrt2 * std::sin(a));
}

// ---------------------------------------------------------------------------- effets

MasterFx::MasterFx(int sampleRate) : sr_(sampleRate) {
    left_.dline.assign(sampleRate * 2, 0.f);
    right_.dline.assign(sampleRate * 2, 0.f);
}

int MasterFx::delayTime(double beatLen) const {
    int size = (int) left_.dline.size();
    return std::clamp((int) (beatLen > 0 ? 0.75 * beatLen : 0.375 * sr_), sr_ / 50, size - 1);
}

int MasterFx::settleFrames(double beatLen) const {
    if (!delayOn.load()) return sr_ / 2;
    // chaque écho est multiplié par la réinjection : le temps d'en perdre 60 dB
    double fb = 0.25 + 0.55 * std::clamp(delayAmt.load(), 0.f, 1.f);
    return (int) (delayTime(beatLen) * std::ceil(std::log(0.001) / std::log(fb)));
}

void renderFxLoop(const MasterFx &settings, int sampleRate, double beatLen, float *l, float *r, int n) {
    if (n <= 0 || !settings.anyOn()) return;
    MasterFx fx(sampleRate);
    fx.filterOn = settings.filterOn.load();
    fx.filterAmt = settings.filterAmt.load();
    fx.delayOn = settings.delayOn.load();
    fx.delayAmt = settings.delayAmt.load();
    fx.lofiOn = settings.lofiOn.load();
    fx.lofiAmt = settings.lofiAmt.load();
    // tours à blanc sur une copie, puis le tour gardé
    int warm = (fx.settleFrames(beatLen) + n - 1) / n;
    std::vector<float> sl(n), sr(n);
    for (int pass = 0; pass < warm; pass++) {
        std::copy(l, l + n, sl.begin());
        std::copy(r, r + n, sr.begin());
        fx.process(sl.data(), sr.data(), n, beatLen);
    }
    fx.process(l, r, n, beatLen);
}

void MasterFx::process(float *l, float *r, int n, double beatLen) {
    processChan(left_, l, n, beatLen);
    processChan(right_, r, n, beatLen);
}

void MasterFx::processChan(Chan &c, float *buf, int n, double beatLen) {
    if (lofiOn.load(std::memory_order_relaxed)) {
        float amt = lofiAmt.load(std::memory_order_relaxed);
        int step = 1 + (int) (amt * 20);
        float levels = (float) std::pow(2.0, 12.0 - 8.0 * amt);
        for (int i = 0; i < n; i++) {
            if (c.holdCount <= 0) {
                c.hold = std::round(buf[i] * levels) / levels;
                c.holdCount = step;
            }
            c.holdCount--;
            buf[i] = c.hold;
        }
    }
    if (filterOn.load(std::memory_order_relaxed)) {
        double fc = std::min(150.0 * std::pow(100.0, (double) filterAmt.load(std::memory_order_relaxed)), sr_ * 0.45);
        float g = (float) std::tan(kPi * fc / sr_);
        float k = 0.6f;
        float a1 = 1.f / (1.f + g * (g + k));
        float a2 = g * a1;
        float a3 = g * a2;
        float ic1 = c.ic1, ic2 = c.ic2;
        for (int i = 0; i < n; i++) {
            float v3 = buf[i] - ic2;
            float v1 = a1 * ic1 + a2 * v3;
            float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2 * v1 - ic1;
            ic2 = 2 * v2 - ic2;
            buf[i] = v2;
        }
        c.ic1 = ic1;
        c.ic2 = ic2;
    } else {
        c.ic1 = c.ic2 = 0;
    }
    bool on = delayOn.load(std::memory_order_relaxed);
    int size = (int) c.dline.size();
    if (on) c.dtail = size * 4;
    if (on || c.dtail > 0) {
        float amt = delayAmt.load(std::memory_order_relaxed);
        int time = delayTime(beatLen);
        float fb = 0.25f + 0.55f * amt;
        float wet = 0.25f + 0.5f * amt;
        float *d = c.dline.data();
        int pos = c.dpos;
        for (int i = 0; i < n; i++) {
            int r = pos - time;
            if (r < 0) r += size;
            float delayed = d[r];
            d[pos] = (on ? buf[i] : 0.f) + delayed * fb;
            buf[i] += delayed * wet;
            if (++pos >= size) pos = 0;
        }
        c.dpos = pos;
        if (!on) c.dtail -= n;
    }
}

// ---------------------------------------------------------------------------- moteur

LoopEngine::LoopEngine(int sampleRate, int trackCount)
        : fx(sampleRate), sr_(sampleRate), trackCount_(std::clamp(trackCount, 1, kMaxTracks)),
          reverb_(sampleRate) {
    latencyFrames = sampleRate / 10;
    rampCoef_ = (float) (1.0 - std::exp(-1.0 / (0.004 * sampleRate)));
    attackCoef_ = (float) (1.0 - std::exp(-1.0 / (0.0003 * sampleRate)));
    fadeLen_ = (int) (sampleRate * 0.004);
    seamLen_ = std::min(kMaxSeam, (int) (sampleRate * 0.005));
    calPeriod_ = (int) (sampleRate * 0.4);
}

LoopEngine::~LoopEngine() {
    Cmd c;
    while (commands_.pop(c)) {
        if (c.type != CmdType::SwapBase) Block::free(c.a);
        Block::free(c.b);
        freeLoad(c.load);
    }
    Garbage g;
    while (garbage_.pop(g)) {
        Block::free(g.block);
        freeLoad(g.load);
    }
    for (auto &tr : tracks) {
        Block::free(tr.buf.load());
        Block::free(tr.layer.load());
        Block::free(tr.orig.load());
    }
    Block::free(cal_);
    Block::free(preview_);
    freeLoad(staging_);
}

void LoopEngine::freeLoad(LoadData *d) {
    if (!d) return;
    for (auto *b : d->buf) Block::free(b);
    delete d;
}

int LoopEngine::measureLen() const {
    if (locked.load()) return lockedMeasureLen_.load();
    return (int) std::lround(60.0 * sr_ / bpm.load() * beats.load());
}

bool LoopEngine::anyActive() const {
    for (int i = 0; i < trackCount_; i++) if (isActive(tracks[i].state.load())) return true;
    return false;
}

// ---------------------------------------------------------------------------- API application

bool LoopEngine::post(const Cmd &c) {
    if (commands_.push(c)) return true;
    // file pleine (le fil audio ne tourne pas) : la commande est abandonnée
    if (c.type == CmdType::SwapBase) {
        Block::free(c.b);  // c.a est le tampon courant de la piste : on n'y touche pas
    } else {
        Block::free(c.a);
        Block::free(c.b);
    }
    freeLoad(c.load);
    return false;
}

bool LoopEngine::pressMain(int i) {
    if (i < 0 || i >= trackCount_) return true;
    std::lock_guard<std::mutex> lock(apiMutex_);
    Track &tr = tracks[i];
    Cmd c{};
    c.track = i;
    c.t = now.load();
    switch (tr.state.load()) {
        case TrackState::Empty: {
            Block *b = Block::make(maxFrames());
            if (!b) return false;
            c.type = CmdType::StartRec;
            c.a = b;
            break;
        }
        case TrackState::Recording:
            c.type = CmdType::CloseRec;
            break;
        case TrackState::Playing: {
            int len = tr.len.load();
            Block *base = tr.buf.load();
            Block *lay = tr.layer.load();
            if (!base || len <= 0 || base->size < len) return true;
            // l'overdub précédent est fusionné dans une nouvelle base ; nullptr = garder la base actuelle
            Block *merged = nullptr;
            if (lay && tr.layerOn.load() && lay->size >= len) {
                merged = Block::make(len);
                if (!merged) return false;
                for (int k = 0; k < len; k++) merged->data[k] = base->data[k] + lay->data[k];
            }
            Block *fresh = Block::make(len);
            if (!fresh) {
                Block::free(merged);
                return false;
            }
            c.type = CmdType::StartDub;
            c.a = merged;
            c.b = fresh;
            c.len = len;
            break;
        }
        case TrackState::Overdubbing:
            c.type = CmdType::EndDub;
            break;
        case TrackState::Stopped:
            c.type = CmdType::Play;
            break;
    }
    post(c);
    return true;
}

void LoopEngine::pressStop(int i) {
    if (i < 0 || i >= trackCount_) return;
    std::lock_guard<std::mutex> lock(apiMutex_);
    Cmd c{};
    c.type = CmdType::Stop;
    c.track = i;
    c.t = now.load();
    post(c);
}

void LoopEngine::clear(int i) {
    if (i < 0 || i >= trackCount_) return;
    std::lock_guard<std::mutex> lock(apiMutex_);
    Cmd c{};
    c.type = CmdType::Clear;
    c.track = i;
    post(c);
}

void LoopEngine::undoRedo(int i) {
    if (i < 0 || i >= trackCount_) return;
    std::lock_guard<std::mutex> lock(apiMutex_);
    Cmd c{};
    c.type = CmdType::UndoRedo;
    c.track = i;
    c.t = now.load();
    post(c);
}

void LoopEngine::toggleReverse(int i) {
    if (i < 0 || i >= trackCount_) return;
    Track &tr = tracks[i];
    if (tr.len.load() > 0 && tr.state.load() != TrackState::Recording) tr.reverse = !tr.reverse.load();
}

void LoopEngine::allStartStop() {
    std::lock_guard<std::mutex> lock(apiMutex_);
    Cmd c{};
    c.type = anyActive() ? CmdType::StopAll : CmdType::StartAll;
    c.t = now.load();
    post(c);
}

void LoopEngine::clearAll() {
    std::lock_guard<std::mutex> lock(apiMutex_);
    for (int i = 0; i < trackCount_; i++) {
        Cmd c{};
        c.type = CmdType::Clear;
        c.track = i;
        post(c);
    }
}

bool LoopEngine::calibrate() {
    std::lock_guard<std::mutex> lock(apiMutex_);
    if (running.load() || calState.load() == CalState::Running) return false;
    Block *b = Block::make(calPeriod_ * kCalClicks);
    if (!b) return false;
    calState = CalState::Running;
    Cmd c{};
    c.type = CmdType::Calibrate;
    c.a = b;
    if (!post(c)) {
        calState = CalState::Failed;
        return false;
    }
    return true;
}

void LoopEngine::resetCalState() {
    if (calState.load() != CalState::Running) calState = CalState::Idle;
}

void LoopEngine::maintenance() {
    std::lock_guard<std::mutex> lock(apiMutex_);
    Garbage g;
    while (garbage_.pop(g)) {
        Block::free(g.block);
        freeLoad(g.load);
    }
    for (int i = 0; i < trackCount_; i++) {
        Track &tr = tracks[i];
        if (!tr.needsTrim.exchange(false)) continue;
        Block *buf = tr.buf.load();
        int len = tr.len.load();
        if (!buf || len <= 0 || len >= buf->size) continue;
        Block *small = Block::make(len);
        if (!small) continue;
        std::memcpy(small->data, buf->data, sizeof(float) * len);
        Cmd c{};
        c.type = CmdType::SwapBase;
        c.track = i;
        c.a = buf;
        c.b = small;
        post(c);
    }
}

bool LoopEngine::snapshot(int i, std::vector<float> &out) {
    if (i < 0 || i >= trackCount_) return false;
    std::lock_guard<std::mutex> lock(apiMutex_);
    return snapshotLocked(i, out);
}

bool LoopEngine::snapshotLocked(int i, std::vector<float> &out) {
    Track &tr = tracks[i];
    int len = tr.len.load();
    Block *buf = tr.buf.load();
    if (!buf || len <= 0 || buf->size < len || tr.state.load() == TrackState::Recording) return false;
    Block *lay = tr.layerOn.load() ? tr.layer.load() : nullptr;
    out.resize(len);
    for (int k = 0; k < len; k++) {
        out[k] = buf->data[k] + (lay && k < lay->size ? lay->data[k] : 0.f);
    }
    return true;
}

bool LoopEngine::loadTrack(int i, const float *data, int len, int64_t originT, float volume, float pan, bool reverse,
                           float reverb) {
    if (i < 0 || i >= trackCount_ || len <= 0) return false;
    std::lock_guard<std::mutex> lock(apiMutex_);
    if (!staging_) staging_ = new (std::nothrow) LoadData();
    if (!staging_) return false;
    Block *b = Block::make(len);
    if (!b) return false;
    std::memcpy(b->data, data, sizeof(float) * len);
    Block::free(staging_->buf[i]);
    staging_->buf[i] = b;
    staging_->len[i] = len;
    staging_->originT[i] = originT;
    staging_->volume[i] = volume;
    staging_->pan[i] = pan;
    staging_->reverb[i] = reverb;
    staging_->reverse[i] = reverse;
    return true;
}

float LoopEngine::importTrack(int i, const float *data, int len, bool stretch, float sourceBpm) {
    if (i < 0 || i >= trackCount_ || len <= 0) return 0;
    if (tracks[i].state.load() != TrackState::Empty) return 0;
    len = std::min(len, maxFrames());

    // `target` : longueur après étirement (0 = pas d'étirement). `exact` : elle tombe sur des mesures entières.
    int64_t target = 0;
    bool exact = false;
    Quantize q = quantize.load();
    if (stretch && locked.load() && q != Quantize::Off) {
        int64_t unit = (q == Quantize::Loop && loopLen.load() > 0) ? loopLen.load() : measureLen();
        // multiple (ou fraction exacte) de l'unité le plus proche de `from`, en proportion
        auto nearest = [&](double from) {
            int64_t found = 0;
            double best = 1e30;
            auto consider = [&](int64_t cand) {
                if (cand < sr_ / 10 || cand > maxFrames()) return;
                double d = std::fabs(std::log((double) cand / from));
                if (d < best) { best = d; found = cand; }
            };
            for (int div = 8; div >= 2; div /= 2) {
                if (unit % div == 0) consider(unit / div);  // fraction exacte seulement, pour rester en phase
            }
            int64_t k = std::max<int64_t>(1, (int64_t) (from / unit));
            consider(k * unit);
            consider((k + 1) * unit);
            return found;
        };
        if (sourceBpm > 0) {
            // passage au tempo du projet ; un facteur 2 est musicalement neutre, on prend le plus doux
            double ratio = sourceBpm / bpm.load();
            while (ratio >= 1.4142) ratio /= 2;
            while (ratio < 0.7071) ratio *= 2;
            double atTempo = std::min<double>(len * ratio, maxFrames());
            int64_t snapped = nearest(atTempo);
            if (snapped > 0 && std::fabs((double) snapped / atTempo - 1) <= 0.04) {
                target = snapped;
                exact = true;
            } else {
                target = std::max<int64_t>((int64_t) std::llround(atTempo), sr_ / 10);
            }
        } else {
            target = nearest(len);
            exact = target > 0;
        }
    }

    // Le calcul peut prendre une seconde ou deux : il se fait hors du verrou, pour ne pas bloquer les boutons.
    // marge pour compléter jusqu'à la prochaine mesure ou boucle quand la longueur n'est pas exacte
    int64_t content = target > 0 ? target : len;
    int64_t margin = exact ? 0 : std::max(std::max(measureLen(), loopLen.load()), sr_ / 10);
    Block *b = Block::make((int) std::min<int64_t>(content + margin, std::max<int64_t>(content, maxFrames())));
    if (!b) return 0;
    if (target > 0 && target != len) {
        if (!timeStretch(data, len, b->data, (int) target, sr_)) {
            Block::free(b);
            return 0;
        }
    } else {
        std::memcpy(b->data, data, sizeof(float) * len);
    }

    std::lock_guard<std::mutex> lock(apiMutex_);
    Cmd c{};
    c.type = CmdType::Import;
    c.track = i;
    c.a = b;
    c.len = (int) content;
    c.exact = exact;
    c.bpmHint = sourceBpm;
    if (!post(c)) return 0;
    return (float) content / len;
}

int LoopEngine::transformTrack(int i, float semitones, float tempoPercent) {
    if (i < 0 || i >= trackCount_) return 1;
    semitones = std::clamp(semitones, -12.f, 12.f);
    tempoPercent = std::clamp(tempoPercent, 50.f, 200.f);
    bool neutral = semitones == 0 && tempoPercent == 100;

    // Copie du son d'origine sous verrou ; le calcul, long, se fait ensuite hors verrou.
    std::vector<float> src;
    bool hadOrig;
    int generation;
    try {
        std::lock_guard<std::mutex> lock(apiMutex_);
        Track &tr = tracks[i];
        TrackState st = tr.state.load();
        if (st != TrackState::Playing && st != TrackState::Stopped) return 1;
        generation = tr.generation.load();
        Block *o = tr.orig.load();
        hadOrig = o != nullptr;
        if (o) src.assign(o->data, o->data + o->size);
        else if (!snapshotLocked(i, src)) return 1;
    } catch (const std::bad_alloc &) {
        return 3;
    }
    if (!hadOrig && neutral) return 0;  // rien à faire : la piste n'est pas transformée

    int srcLen = (int) src.size();
    int64_t newLen = std::llround(srcLen * 100.0 / tempoPercent);
    if (newLen > maxFrames() || newLen < sr_ / 20) return 2;

    Block *out = Block::make((int) newLen);
    if (!out) return 3;
    if (neutral) {
        std::memcpy(out->data, src.data(), sizeof(float) * srcLen);
    } else {
        double pitchFactor = std::pow(2.0, semitones / 12.0);
        if (!pitchTempo(src.data(), srcLen, out->data, (int) newLen, pitchFactor, sr_)) {
            Block::free(out);
            return 3;
        }
        fadeEdges(out->data, (int) newLen);  // le recollage n'est pas garanti continu au point de bouclage
    }
    Block *keep = nullptr;  // le son d'origine, à conserver à partir de la première transformation
    if (!hadOrig) {
        keep = Block::make(srcLen);
        if (!keep) {
            Block::free(out);
            return 3;
        }
        std::memcpy(keep->data, src.data(), sizeof(float) * srcLen);
    }

    std::lock_guard<std::mutex> lock(apiMutex_);
    Cmd c{};
    c.type = CmdType::Transform;
    c.track = i;
    c.a = out;
    c.b = keep;
    c.len = (int) newLen;
    c.pitch = semitones;
    c.tempo = tempoPercent;
    c.generation = generation;
    return post(c) ? 0 : 3;
}

bool LoopEngine::previewStart(const float *data, int len) {
    if (len <= 0) return false;
    Block *b = Block::make(len);
    if (!b) return false;
    std::memcpy(b->data, data, sizeof(float) * len);
    fadeEdges(b->data, len);  // même fondu de bouclage que la piste une fois importée
    std::lock_guard<std::mutex> lock(apiMutex_);
    Cmd c{};
    c.type = CmdType::Preview;
    c.a = b;
    return post(c);
}

void LoopEngine::previewStop() {
    std::lock_guard<std::mutex> lock(apiMutex_);
    Cmd c{};
    c.type = CmdType::PreviewStop;
    post(c);
}

void LoopEngine::loadCommit(int measureLen, int loopLen, float bpmValue, int beatsValue) {
    std::lock_guard<std::mutex> lock(apiMutex_);
    if (!staging_) return;
    staging_->measureLen = measureLen;
    staging_->loopLen = loopLen;
    staging_->bpm = bpmValue;
    staging_->beats = beatsValue;
    Cmd c{};
    c.type = CmdType::Load;
    c.load = staging_;
    staging_ = nullptr;
    post(c);
}

// ---------------------------------------------------------------------------- fil audio

void LoopEngine::discard(Block *b) {
    if (!b) return;
    Garbage g;
    g.block = b;
    garbage_.push(g);  // si la file est pleine, le tampon est perdu plutôt que libéré ici
}

void LoopEngine::process(const float *in, float *out, int n) {
    while (n > 0) {
        int m = std::min(n, kChunk);
        processChunk(in ? in : zeros_, out, m);
        if (in) in += m;
        out += 2 * m;
        n -= m;
    }
}

void LoopEngine::processChunk(const float *in, float *out, int n) {
    drainCommands();

    float inPk = 0;
    for (int i = 0; i < n; i++) inPk = std::max(inPk, std::fabs(in[i]));
    // les vumètres retombent en 150 ms environ, quelle que soit la taille des blocs audio
    float meterDecay = meterDecay_ = std::exp(-n / (0.15f * sr_));
    inputPeak = std::max(inPk, inputPeak.load(std::memory_order_relaxed) * meterDecay);

    int64_t nowV = now.load(std::memory_order_relaxed);
    for (int i = 0; i < n; i++) ring_[(nowV + i) & (kRing - 1)] = in[i];
    if (cal_) {
        processCalibration(in, out, n);
        now.store(nowV + n);
        return;
    }

    std::memset(mixL_, 0, sizeof(float) * n);
    std::memset(mixR_, 0, sizeof(float) * n);
    std::memset(sendL_, 0, sizeof(float) * n);
    std::memset(sendR_, 0, sizeof(float) * n);
    sendUsed_ = false;
    bool wasRunning = running.load();
    int64_t tau0 = nowV - tStart.load();
    if (wasRunning) {
        for (int i = 0; i < trackCount_; i++) mixTrack(tracks[i], tau0, n);
        for (int i = 0; i < trackCount_; i++) capture(tracks[i], in, tau0, n);
    } else {
        for (int i = 0; i < trackCount_; i++) {
            tracks[i].peak = tracks[i].peak.load(std::memory_order_relaxed) * meterDecay_;
            tracks[i].compGain = 1.f;
        }
    }

    // Réverbération : traitée tant qu'une piste l'alimente, puis le temps que sa queue s'éteigne,
    // y compris après l'arrêt des boucles.
    reverb_.setParams(reverbSize.load(std::memory_order_relaxed), reverbSeconds.load(std::memory_order_relaxed));
    if (sendUsed_) reverbTail_ = reverb_.tailFrames();
    if (reverbTail_ > 0) {
        reverb_.process(sendL_, sendR_, mixL_, mixR_, n);
        reverbTail_ -= n;
    }

    fx.process(mixL_, mixR_, n, locked.load() ? (double) lockedMeasureLen_.load() / beats.load() : 0.0);

    if (wasRunning) addClick(tau0, n);
    if (preview_) {
        const float *d = preview_->data;
        int size = preview_->size;
        int p = previewCursor_;
        for (int i = 0; i < n; i++) {
            mixL_[i] += d[p];
            mixR_[i] += d[p];
            if (++p >= size) p = 0;
        }
        previewCursor_ = p;
        previewPos.store(p, std::memory_order_relaxed);
    }
    if (monitor.load(std::memory_order_relaxed)) {
        for (int i = 0; i < n; i++) {
            mixL_[i] += in[i];
            mixR_[i] += in[i];
        }
    }

    float outPkL = 0, outPkR = 0;
    bool limit = limiterOn.load(std::memory_order_relaxed);
    float minGain = 1;
    if (limit) {
        limiter_.setParams(limiterCeiling.load(std::memory_order_relaxed), sr_, limiterRelease.load(std::memory_order_relaxed));
    }
    if (!limit) limiter_.reset();
    for (int i = 0; i < n; i++) {
        float l = mixL_[i], r = mixR_[i];
        if (limit) {
            minGain = std::min(minGain, limiter_.process(l, r));
        } else {
            l = softClip(l);
            r = softClip(r);
        }
        out[2 * i] = l;
        out[2 * i + 1] = r;
        outPkL = std::max(outPkL, std::fabs(l));
        outPkR = std::max(outPkR, std::fabs(r));
    }
    float pkL = std::max(outPkL, outputPeakL.load(std::memory_order_relaxed) * meterDecay);
    float pkR = std::max(outPkR, outputPeakR.load(std::memory_order_relaxed) * meterDecay);
    outputPeakL = pkL;
    outputPeakR = pkR;
    outputPeak = std::max(pkL, pkR);
    // pour l'affichage : la plus forte réduction récente, qui s'efface peu à peu
    float shown = limiterGain.load(std::memory_order_relaxed);
    // (en un tiers de seconde environ, quelle que soit la taille des blocs, pour rester lisible à l'écran)
    limiterGain = std::min(minGain, shown + (1.f - shown) * (1.f - std::exp(-n / (0.3f * sr_))));

    if (wasRunning) updateStates(tau0 + n);
    now.store(nowV + n);
}

void LoopEngine::mixTrack(Track &tr, int64_t tau0, int n) {
    Block *base = tr.buf.load(std::memory_order_relaxed);
    int len = tr.len.load(std::memory_order_relaxed);
    if (!base || len <= 0 || base->size < len) {
        tr.peak = tr.peak.load(std::memory_order_relaxed) * meterDecay_;
        tr.compGain = 1.f;
        return;
    }
    TrackState st = tr.state.load(std::memory_order_relaxed);
    Block *layBlock = tr.layerOn.load(std::memory_order_relaxed) ? tr.layer.load(std::memory_order_relaxed) : nullptr;
    const float *buf = base->data;
    const float *layer = (layBlock && layBlock->size >= len) ? layBlock->data : nullptr;
    bool rev = tr.reverse.load(std::memory_order_relaxed);
    float panL, panR;
    panGains(tr.pan.load(std::memory_order_relaxed), panL, panR);
    float vol = tr.volume.load(std::memory_order_relaxed);
    float volL = vol * panL, volR = vol * panR;
    int64_t recTo = tr.recTo.load(std::memory_order_relaxed);
    bool playing = st == TrackState::Playing || st == TrackState::Overdubbing;
    bool pending = st == TrackState::Recording && !tr.stopAfterRec;
    int idx = (int) floorMod(tau0 - tr.originT.load(std::memory_order_relaxed), len);
    float gl = tr.gainL, gr = tr.gainR;
    float up = tr.fastStart ? attackCoef_ : rampCoef_;
    float send = std::clamp(tr.reverb.load(std::memory_order_relaxed), 0.f, 1.f);
    tr.eq.setGains(tr.eqLow.load(std::memory_order_relaxed), tr.eqMid.load(std::memory_order_relaxed),
                   tr.eqHigh.load(std::memory_order_relaxed), sr_, tr.eqLowHz.load(std::memory_order_relaxed),
                   tr.eqMidHz.load(std::memory_order_relaxed), tr.eqHighHz.load(std::memory_order_relaxed));
    bool eqOn = tr.eq.active();
    tr.comp.setParams(tr.compThreshold.load(std::memory_order_relaxed), tr.compRatio.load(std::memory_order_relaxed), sr_,
                      tr.compAttack.load(std::memory_order_relaxed), tr.compRelease.load(std::memory_order_relaxed),
                      tr.compMakeup.load(std::memory_order_relaxed), tr.compKnee.load(std::memory_order_relaxed));
    bool compOn = tr.comp.active();
    float minComp = 1;
    float pk = 0;
    for (int i = 0; i < n; i++) {
        bool audible = playing || (pending && tau0 + i >= recTo);
        // Au (re)démarrage, le volume monte en une milliseconde environ : une rampe plus lente
        // adoucirait l'attaque du premier temps et la ferait paraître en retard.
        float tl = audible ? volL : 0.f, tr2 = audible ? volR : 0.f;
        gl += (tl - gl) * (tl > gl ? up : rampCoef_);
        gr += (tr2 - gr) * (tr2 > gr ? up : rampCoef_);
        if (gl > 1e-5f || gr > 1e-5f) {
            int j = rev ? len - 1 - idx : idx;
            float s = buf[j];
            if (layer) s += layer[j];
            if (eqOn) s = tr.eq.process(s);
            if (compOn) {
                s = tr.comp.process(s);
                minComp = std::min(minComp, tr.comp.reduction());
            }
            mixL_[i] += s * gl;
            mixR_[i] += s * gr;
            if (send > 0) {  // après volume et panoramique : la réverbération suit le fader
                sendL_[i] += s * gl * send;
                sendR_[i] += s * gr * send;
                sendUsed_ = true;
            }
            float a = std::fabs(s) * std::max(gl, gr);
            if (a > pk) pk = a;
        } else {  // piste muette : filtres et suiveur repartiront de zéro
            if (eqOn) tr.eq.reset();
            if (compOn) tr.comp.reset();
        }
        if (++idx >= len) idx = 0;
    }
    tr.gainL = gl;
    tr.gainR = gr;
    if (playing && gl >= 0.98f * volL && gr >= 0.98f * volR) tr.fastStart = false;  // ensuite, lissage normal
    tr.peak = std::max(pk, tr.peak.load(std::memory_order_relaxed) * meterDecay_);
    // pour l'affichage : la plus forte réduction récente du compresseur, qui s'efface en un tiers de seconde
    float shown = tr.compGain.load(std::memory_order_relaxed);
    tr.compGain = std::min(minComp, shown + (1.f - shown) * (1.f - std::exp(-n / (0.3f * sr_))));
}

void LoopEngine::capture(Track &tr, const float *in, int64_t tau0, int n) {
    if (tr.recActive) {
        Block *base = tr.buf.load(std::memory_order_relaxed);
        if (!base) {
            tr.recActive = false;
        } else {
            int64_t start = tau0 - tr.recComp;
            int64_t recTo = tr.recTo.load(std::memory_order_relaxed);
            int from = (int) std::clamp<int64_t>(tr.recFrom - start, 0, n);
            int to = (int) std::clamp<int64_t>(recTo == INT64_MAX ? n : recTo - start, 0, n);
            int64_t origin = tr.originT.load(std::memory_order_relaxed);
            // les quelques millisecondes qui précèdent le début de la boucle servent au raccord de bouclage
            int preFrom = (int) std::clamp<int64_t>(tr.recFrom - seamLen_ - start, 0, n);
            for (int i = preFrom; i < from; i++) {
                int64_t k = start + i - origin;
                if (k >= -seamLen_ && k < 0) tr.pre[k + seamLen_] = in[i];
            }
            for (int i = from; i < to; i++) {
                int64_t k = start + i - origin;
                if (k >= 0 && k < base->size) base->data[k] = in[i];
            }
            if (recTo != INT64_MAX && start + n >= recTo) {
                tr.recActive = false;
                int len = tr.len.load(std::memory_order_relaxed);
                seamCrossfade(tr, base->data, len);
                tr.needsTrim = base->size > len;
            } else if (recTo == INT64_MAX && tau0 + n - origin >= base->size - n) {
                closeRec(tr, now.load(std::memory_order_relaxed) + n);  // durée maximale atteinte
            }
        }
    }
    if (tr.dubActive) {
        Block *layBlock = tr.layer.load(std::memory_order_relaxed);
        int len = tr.len.load(std::memory_order_relaxed);
        if (!layBlock || len <= 0 || layBlock->size < len) {
            tr.dubActive = false;
        } else {
            float *layer = layBlock->data;
            int64_t start = tau0 - tr.dubComp;
            int64_t dubFrom = tr.dubFrom, dubTo = tr.dubTo;
            int from = (int) std::clamp<int64_t>(dubFrom - start, 0, n);
            int to = (int) std::clamp<int64_t>(dubTo == INT64_MAX ? n : dubTo - start, 0, n);
            bool rev = tr.reverse.load(std::memory_order_relaxed);
            if (from < to) {
                int idx = (int) floorMod(start + from - tr.originT.load(std::memory_order_relaxed), len);
                for (int i = from; i < to; i++) {
                    int64_t tp = start + i;
                    int64_t a = tp - dubFrom + 1;
                    int64_t b = dubTo == INT64_MAX ? INT64_MAX : dubTo - tp;
                    float w = (a < fadeLen_ || b < fadeLen_) ? (float) std::min(a, b) / fadeLen_ : 1.f;
                    layer[rev ? len - 1 - idx : idx] += in[i] * w;
                    if (++idx >= len) idx = 0;
                }
            }
            if (dubTo != INT64_MAX && start + n >= dubTo) tr.dubActive = false;
        }
    }
}

/**
 * Raccord de bouclage d'un enregistrement : la fin de la boucle glisse vers le son capté juste avant
 * son début, si bien qu'elle s'enchaîne sur le début sans saut. Contrairement à un fondu aux deux
 * extrémités, le niveau ne baisse pas au point de bouclage et le début (l'attaque du premier temps)
 * reste intact.
 */
void LoopEngine::seamCrossfade(Track &tr, float *buf, int len) {
    int x = std::min(seamLen_, len / 2);
    const float *pre = tr.pre + (seamLen_ - x);
    for (int i = 0; i < x; i++) {
        float w = (float) (i + 1) / (x + 1);
        float &s = buf[len - x + i];
        s = s * (1 - w) + pre[i] * w;
    }
}

/**
 * Court fondu aux deux extrémités, pour les sons dont on n'a pas ce qui précède le début
 * (fichier importé, piste transformée) : évite le clic au point de bouclage.
 */
void LoopEngine::fadeEdges(float *buf, int len) {
    int f = std::min(fadeLen_, len / 2);
    for (int i = 0; i < f; i++) {
        float w = (float) i / f;
        buf[i] *= w;
        buf[len - 1 - i] *= w;
    }
}

void LoopEngine::updateStates(int64_t tauEnd) {
    bool keep = false;
    for (int i = 0; i < trackCount_; i++) {
        Track &tr = tracks[i];
        if (tr.state.load(std::memory_order_relaxed) == TrackState::Recording && tr.len.load() > 0 &&
            tauEnd >= tr.recTo.load()) {
            tr.state = tr.stopAfterRec ? TrackState::Stopped : TrackState::Playing;
            tr.stopAfterRec = false;
        }
        if (isActive(tr.state.load(std::memory_order_relaxed)) || tr.recActive || tr.dubActive ||
            tr.gainL > 1e-4f || tr.gainR > 1e-4f) {
            keep = true;
        }
    }
    if (!keep) running = false;
}

void LoopEngine::addClick(int64_t tau0, int n) {
    bool on = clickOn.load(std::memory_order_relaxed);
    if (!on && tau0 >= 0) return;
    int b = beats.load(std::memory_order_relaxed);
    double beatLen = (double) measureLen() / b;
    if (beatLen < 1.0) return;
    double clickDur = sr_ * 0.03;
    float vol = clickVolume.load(std::memory_order_relaxed);
    for (int i = 0; i < n; i++) {
        int64_t tau = tau0 + i;
        if (!on && tau >= 0) break;
        double beat = std::floor(tau / beatLen);
        double off = tau - beat * beatLen;
        if (off < clickDur) {
            bool accent = floorMod((int64_t) beat, b) == 0;
            double f = accent ? 1760.0 : 1175.0;
            double env = std::exp(-off / (sr_ * 0.006));
            auto c = (float) (std::sin(2 * kPi * f * off / sr_) * env * vol * (accent ? 1.0 : 0.7));
            mixL_[i] += c;
            mixR_[i] += c;
        }
    }
}

// ---------------------------------------------------------------------------- commandes (fil audio)

void LoopEngine::drainCommands() {
    Cmd c;
    while (commands_.pop(c)) {
        Track &tr = tracks[c.track];
        switch (c.type) {
            case CmdType::StartRec:
                startRec(tr, c.t, c.a);
                break;
            case CmdType::CloseRec:
                if (tr.state.load() == TrackState::Recording && tr.len.load() == 0) closeRec(tr, c.t);
                break;
            case CmdType::StartDub: {
                if (tr.state.load() == TrackState::Playing && tr.len.load() == c.len && running.load()) {
                    if (c.a) discard(tr.buf.exchange(c.a));
                    discard(tr.layer.load());
                    tr.layer = c.b;
                    // ce qu'on enregistre par-dessus devient le nouveau son d'origine de la piste
                    discard(tr.orig.exchange(nullptr));
                    tr.pitch = 0;
                    tr.tempo = 100;
                    tr.generation++;
                    tr.layerOn = true;
                    tr.needsTrim = false;
                    tr.dubActive = true;
                    tr.dubFrom = c.t - tStart.load();
                    tr.dubTo = INT64_MAX;
                    tr.dubComp = latencyFrames.load();
                    tr.state = TrackState::Overdubbing;
                } else {
                    discard(c.a);
                    discard(c.b);
                }
                break;
            }
            case CmdType::EndDub:
                if (tr.state.load() == TrackState::Overdubbing) {
                    tr.dubTo = c.t - tStart.load();
                    tr.state = TrackState::Playing;
                }
                break;
            case CmdType::Play:
                play(tr, c.t);
                break;
            case CmdType::Stop:
                stop(tr, c.t);
                break;
            case CmdType::Clear:
                clearTrack(tr);
                break;
            case CmdType::UndoRedo:
                if (tr.layer.load()) {
                    if (tr.state.load() == TrackState::Overdubbing) {
                        tr.dubTo = c.t - tStart.load();
                        tr.state = TrackState::Playing;
                        tr.layerOn = false;
                    } else {
                        tr.layerOn = !tr.layerOn.load();
                    }
                }
                break;
            case CmdType::StopAll:
                for (int i = 0; i < trackCount_; i++) stop(tracks[i], c.t);
                break;
            case CmdType::StartAll:
                for (int i = 0; i < trackCount_; i++) play(tracks[i], c.t);
                break;
            case CmdType::SwapBase:
                if (tr.buf.load() == c.a && !tr.recActive) {
                    tr.buf = c.b;
                    discard(c.a);
                } else {
                    discard(c.b);
                }
                break;
            case CmdType::Load: {
                running = false;
                for (int i = 0; i < trackCount_; i++) clearTrack(tracks[i]);
                LoadData *d = c.load;
                bool any = false;
                for (int i = 0; i < trackCount_; i++) {
                    if (!d->buf[i]) continue;
                    Track &t = tracks[i];
                    t.buf = d->buf[i];
                    d->buf[i] = nullptr;
                    t.len = d->len[i];
                    t.originT = d->originT[i];
                    t.volume = d->volume[i];
                    t.pan = d->pan[i];
                    t.reverb = d->reverb[i];
                    t.reverse = d->reverse[i];
                    t.generation++;
                    t.state = TrackState::Stopped;
                    any = true;
                }
                if (any) {
                    beats = d->beats;
                    bpm = d->bpm;
                    lockedMeasureLen_ = d->measureLen;
                    loopLen = d->loopLen;
                    locked = true;
                }
                Garbage g;
                g.load = d;
                garbage_.push(g);
                break;
            }
            case CmdType::Import: {
                if (tr.state.load() != TrackState::Empty) {
                    discard(c.a);
                    break;
                }
                int len = (c.exact && locked.load()) ? c.len : (int) decideLength(c.len, c.a->size, false, c.bpmHint);
                // au-delà du fichier, le tampon est déjà à zéro : le silence complète la mesure
                fadeEdges(c.a->data, len);
                tr.buf = c.a;
                tr.len = len;
                tr.originT = 0;
                tr.gainL = tr.gainR = 0;
                tr.needsTrim = c.a->size > len;
                tr.generation++;
                tr.fastStart = true;
                tr.state = running.load() ? TrackState::Playing : TrackState::Stopped;
                break;
            }
            case CmdType::Transform: {
                TrackState st = tr.state.load();
                if ((st == TrackState::Playing || st == TrackState::Stopped) &&
                    tr.generation.load() == c.generation) {
                    discard(tr.buf.exchange(c.a));
                    discard(tr.layer.exchange(nullptr));  // l'overdub actif est déjà fondu dans le son d'origine
                    tr.layerOn = false;
                    tr.dubActive = false;
                    tr.needsTrim = false;
                    tr.len = c.len;
                    if (c.b) discard(tr.orig.exchange(c.b));
                    if (c.pitch == 0 && c.tempo == 100) discard(tr.orig.exchange(nullptr));
                    tr.pitch = c.pitch;
                    tr.tempo = c.tempo;
                    tr.generation++;
                } else {  // la piste a changé pendant le calcul : résultat périmé
                    discard(c.a);
                    discard(c.b);
                }
                break;
            }
            case CmdType::Preview:
                discard(preview_);
                preview_ = c.a;
                previewCursor_ = 0;
                previewPos = 0;
                break;
            case CmdType::PreviewStop:
                discard(preview_);
                preview_ = nullptr;
                previewPos = -1;
                break;
            case CmdType::Calibrate:
                if (!running.load() && !cal_) {
                    cal_ = c.a;
                    calPos_ = 0;
                } else {
                    discard(c.a);
                    calState = CalState::Failed;
                }
                break;
        }
    }
}

void LoopEngine::startRec(Track &tr, int64_t t, Block *buf) {
    if (tr.state.load() != TrackState::Empty) {
        discard(buf);
        return;
    }
    int lat = latencyFrames.load();
    if (!running.load()) {
        running = true;
        if (countIn.load()) {
            // une mesure de décompte, l'enregistrement démarre au transport 0
            tStart = t + measureLen();
            tr.guided = true;
            tr.recComp = lat;
        } else {
            tStart = t;
            tr.guided = clickOn.load();
            // sans repère sonore, la référence est l'appui lui-même : seule la latence d'entrée compte
            tr.recComp = clickOn.load() ? lat : lat / 2;
        }
        tr.originT = 0;
    } else {
        tr.originT = t - tStart.load();
        tr.guided = true;
        tr.recComp = lat;
    }
    tr.buf = buf;
    tr.layer = nullptr;
    tr.layerOn = false;
    tr.len = 0;
    tr.reverse = false;
    tr.gainL = tr.gainR = 0;
    tr.needsTrim = false;
    tr.stopAfterRec = false;
    tr.dubActive = false;
    tr.recFrom = tr.originT.load();
    tr.recTo = INT64_MAX;
    tr.recActive = true;
    tr.fastStart = true;
    // Ce qui précède le début de la boucle : la partie déjà arrivée est dans l'historique d'entrée,
    // le reste sera capté au fil de l'eau.
    int64_t nowV = now.load();
    int64_t firstArrival = tStart.load() + tr.recFrom + tr.recComp;  // arrivée de l'index 0
    for (int j = 0; j < seamLen_; j++) {
        int64_t a = firstArrival - seamLen_ + j;
        tr.pre[j] = (a < nowV && nowV - a <= kRing && a >= 0) ? ring_[a & (kRing - 1)] : 0.f;
    }
    tr.generation++;
    tr.state = TrackState::Recording;
}

/** Fixe la longueur de la boucle à la fin du premier enregistrement d'une piste. */
void LoopEngine::closeRec(Track &tr, int64_t t) {
    Block *base = tr.buf.load();
    if (!base) return;
    int64_t tau = t - tStart.load();
    int64_t origin = tr.originT.load();
    if (tau <= origin) {  // encore dans le décompte : on annule
        clearTrack(tr);
        return;
    }
    int64_t len = decideLength(tau - origin, base->size, tr.guided);
    tr.len = (int) len;
    tr.recTo = origin + len;
}

/**
 * Longueur d'une nouvelle boucle de durée brute `dur`. La première boucle fixe le tempo (calée sur des
 * mesures si elle est guidée par le clic, sinon libre avec tempo déduit) ; les suivantes sont calées
 * selon `quantize`.
 */
int64_t LoopEngine::decideLength(int64_t dur, int64_t maxLen, bool guided, float bpmHint) {
    int64_t minLen = sr_ / 10;
    int64_t len;
    if (!locked.load()) {
        int b = beats.load();
        if (guided) {
            int64_t q = measureLen();
            int64_t k = std::max<int64_t>(1, std::llround((double) dur / q));
            while (k > 1 && k * q > maxLen) k--;
            len = std::min(k * q, maxLen);
            lockedMeasureLen_ = (int) q;
        } else {
            len = std::clamp(dur, minLen, maxLen);
            // tempo déduit de la boucle : on cherche un tempo plausible (70–140 BPM)
            double meas = (double) len;
            int shift = 0;  // boucle = 2^shift mesures
            while (60.0 * sr_ * b / meas < 70) { meas /= 2; shift++; }
            while (60.0 * sr_ * b / meas >= 140) { meas *= 2; shift--; }
            if (bpmHint > 0) {
                // tempo du fichier connu : entre ce découpage, deux fois plus de mesures ou deux fois moins,
                // on garde celui dont le tempo s'en approche le plus
                double derived = 60.0 * sr_ * b / meas;
                double same = std::fabs(std::log(derived / bpmHint));
                if (std::fabs(std::log(derived * 2 / bpmHint)) < same) { meas /= 2; shift++; }
                else if (std::fabs(std::log(derived / 2 / bpmHint)) < same) { meas *= 2; shift--; }
            }
            if (shift > 0) {
                int64_t m = len >> shift;
                len = m << shift;  // mesure entière, pour éviter toute dérive
                lockedMeasureLen_ = (int) m;
            } else {
                lockedMeasureLen_ = (int) std::min<int64_t>(len << -shift, INT32_MAX);
            }
        }
        bpm = (float) (60.0 * sr_ * b / lockedMeasureLen_.load());
        loopLen = (int) len;
        locked = true;
    } else {
        int64_t q = 0;
        switch (quantize.load()) {
            case Quantize::Off: q = 0; break;
            case Quantize::Measure: q = lockedMeasureLen_.load(); break;
            case Quantize::Loop: q = loopLen.load() > 0 ? loopLen.load() : lockedMeasureLen_.load(); break;
        }
        if (q <= 0 || q > maxLen) {
            len = std::clamp(dur, minLen, maxLen);
        } else {
            int64_t k = std::max<int64_t>(1, std::llround((double) dur / q));
            while (k > 1 && k * q > maxLen) k--;
            len = k * q;
        }
        if (loopLen.load() == 0) loopLen = (int) len;
    }
    return len;
}

void LoopEngine::play(Track &tr, int64_t t) {
    if (tr.state.load() != TrackState::Stopped || tr.len.load() <= 0) return;
    if (!running.load()) {
        running = true;
        tStart = t;
    }
    tr.fastStart = true;
    tr.state = TrackState::Playing;
}

void LoopEngine::stop(Track &tr, int64_t t) {
    switch (tr.state.load()) {
        case TrackState::Recording:
            if (tr.len.load() == 0) closeRec(tr, t);
            if (tr.state.load() == TrackState::Recording) tr.stopAfterRec = true;
            break;
        case TrackState::Overdubbing:
            tr.dubTo = t - tStart.load();
            tr.state = TrackState::Stopped;
            break;
        case TrackState::Playing:
            tr.state = TrackState::Stopped;
            break;
        default:
            break;
    }
}

void LoopEngine::clearTrack(Track &tr) {
    tr.state = TrackState::Empty;
    discard(tr.buf.exchange(nullptr));
    discard(tr.layer.exchange(nullptr));
    discard(tr.orig.exchange(nullptr));
    tr.pitch = 0;
    tr.tempo = 100;
    tr.generation++;
    tr.layerOn = false;
    tr.len = 0;
    tr.originT = 0;
    tr.reverse = false;
    tr.gainL = tr.gainR = 0;
    tr.recActive = false;
    tr.dubActive = false;
    tr.stopAfterRec = false;
    tr.needsTrim = false;
    tr.recTo = INT64_MAX;
    bool allEmpty = true;
    for (int i = 0; i < trackCount_; i++) {
        if (tracks[i].state.load() != TrackState::Empty) allEmpty = false;
    }
    if (allEmpty) {
        locked = false;
        loopLen = 0;
        running = false;
    }
}

// ---------------------------------------------------------------------------- calibration

void LoopEngine::processCalibration(const float *in, float *out, int n) {
    int burst = sr_ / 400;  // 2,5 ms
    int size = cal_->size;
    for (int i = 0; i < n; i++) {
        int p = calPos_ + i;
        if (p < size) cal_->data[p] = in[i];
        int off = p % calPeriod_;
        float s = 0;
        if (p < size && off < burst) {
            s = (float) (std::sin(2 * kPi * 2000.0 * off / sr_) * 0.9 * std::sin(kPi * off / burst));
        }
        out[2 * i] = s;
        out[2 * i + 1] = s;
    }
    calPos_ += n;
    if (calPos_ >= size + calPeriod_ / 2) {
        int r = analyzeCalibration(cal_->data);
        if (r >= 0) {
            latencyFrames = r;
            calState = CalState::Ok;
        } else {
            calState = CalState::Failed;
        }
        discard(cal_);
        cal_ = nullptr;
    }
}

int LoopEngine::analyzeCalibration(const float *buf) {
    int lats[kCalClicks];
    int count = 0;
    for (int k = 1; k < kCalClicks; k++) {  // le premier clic sert d'amorce
        int start = k * calPeriod_;
        float m = 0;
        for (int i = start; i < start + calPeriod_; i++) m = std::max(m, std::fabs(buf[i]));
        if (m < 0.01f) continue;
        for (int i = start; i < start + calPeriod_; i++) {
            if (std::fabs(buf[i]) >= 0.5f * m) {
                lats[count++] = i - start;
                break;
            }
        }
    }
    if (count < 3) return -1;
    std::sort(lats, lats + count);
    int med = lats[count / 2];
    int tol = sr_ / 200;  // ±5 ms
    int agree = 0;
    for (int i = 0; i < count; i++) if (std::abs(lats[i] - med) <= tol) agree++;
    return agree >= 3 ? med : -1;
}

}  // namespace loop

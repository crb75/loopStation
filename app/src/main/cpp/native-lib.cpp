// Flux audio Oboe (entrée micro + sortie stéréo) et pont JNI vers le Kotlin.
#include <jni.h>
#include <oboe/Oboe.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "LoopEngine.h"
#include "Compressor.h"
#include "Eq.h"
#include "Reverb.h"
#include "Tempo.h"

using loop::LoopEngine;

namespace {

/** Relie un flux d'entrée et un flux de sortie Oboe au moteur, dans le callback temps réel de la sortie. */
class DuplexIo : public oboe::FullDuplexStream, public oboe::AudioStreamErrorCallback {
public:
    explicit DuplexIo(LoopEngine &engine) : engine_(engine), scratch_(kScratch, 0.f) {}

    /** Renvoie une chaîne vide si tout va bien, sinon « étape:erreur » (étape = output, input ou start). */
    std::string open(int inputPreset) {
        std::lock_guard<std::mutex> lock(mutex_);
        closeLocked();
        needsRestart = false;
        int sr = engine_.sampleRate();

        oboe::AudioStreamBuilder ob;
        ob.setDirection(oboe::Direction::Output)
                ->setPerformanceMode(oboe::PerformanceMode::LowLatency)
                ->setSharingMode(oboe::SharingMode::Exclusive)
                ->setFormat(oboe::AudioFormat::Float)
                ->setChannelCount(2)
                ->setSampleRate(sr)
                ->setSampleRateConversionQuality(oboe::SampleRateConversionQuality::Medium)
                ->setUsage(oboe::Usage::Media)
                ->setContentType(oboe::ContentType::Music)
                ->setDataCallback(this)
                ->setErrorCallback(this);
        oboe::Result r = ob.openStream(out_);
        if (r != oboe::Result::OK) return std::string("output:") + oboe::convertToText(r);
        // deux rafales de marge : latence minimale sans craquements sur la plupart des appareils
        out_->setBufferSizeInFrames(out_->getFramesPerBurst() * 2);

        oboe::AudioStreamBuilder ib;
        ib.setDirection(oboe::Direction::Input)
                ->setPerformanceMode(oboe::PerformanceMode::LowLatency)
                ->setSharingMode(oboe::SharingMode::Exclusive)
                ->setFormat(oboe::AudioFormat::Float)
                ->setChannelCount(1)
                ->setSampleRate(sr)
                ->setSampleRateConversionQuality(oboe::SampleRateConversionQuality::Medium)
                ->setInputPreset(static_cast<oboe::InputPreset>(inputPreset))
                ->setBufferCapacityInFrames(out_->getBufferCapacityInFrames() * 2);
        r = ib.openStream(in_);
        if (r != oboe::Result::OK) {
            closeLocked();
            return std::string("input:") + oboe::convertToText(r);
        }

        setSharedInputStream(in_);
        setSharedOutputStream(out_);
        r = oboe::FullDuplexStream::start();
        if (r != oboe::Result::OK) {
            closeLocked();
            return std::string("start:") + oboe::convertToText(r);
        }
        // champs séparés par « | » : API, fréquence, taille de rafale, mode exclusif ; mis en forme côté Kotlin
        info_ = std::string(oboe::convertToText(out_->getAudioApi())) + "|" +
                std::to_string(out_->getSampleRate()) + "|" +
                std::to_string(out_->getFramesPerBurst()) + "|" +
                (out_->getSharingMode() == oboe::SharingMode::Exclusive ? "1" : "0");
        return "";
    }

    void close() {
        std::lock_guard<std::mutex> lock(mutex_);
        closeLocked();
    }

    std::string info() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!out_) return "";
        auto x = out_->getXRunCount();
        return info_ + "|" + std::to_string(x ? x.value() : 0);
    }

    oboe::DataCallbackResult onBothStreamsReady(const void *inputData, int numInputFrames,
                                                void *outputData, int numOutputFrames) override {
        const auto *in = static_cast<const float *>(inputData);
        auto *out = static_cast<float *>(outputData);
        int done = 0;
        while (done < numOutputFrames) {
            int n = std::min(numOutputFrames - done, kScratch);
            int avail = std::max(0, std::min(numInputFrames - done, n));
            const float *src = in + done;
            if (avail < n) {  // entrée en retard : on complète par du silence
                std::copy(in + done, in + done + avail, scratch_.begin());
                std::fill(scratch_.begin() + avail, scratch_.begin() + n, 0.f);
                src = scratch_.data();
            }
            engine_.process(src, out + 2 * done, n);
            done += n;
        }
        return oboe::DataCallbackResult::Continue;
    }

    /** Appelé quand le flux est perdu (casque branché ou débranché, par exemple). */
    void onErrorAfterClose(oboe::AudioStream *, oboe::Result) override { needsRestart = true; }

    std::atomic<bool> needsRestart{false};

private:
    void closeLocked() {
        if (out_) {
            out_->requestStop();
            out_->close();
            out_.reset();
        }
        if (in_) {
            in_->requestStop();
            in_->close();
            in_.reset();
        }
    }

    static constexpr int kScratch = 4096;
    LoopEngine &engine_;
    std::mutex mutex_;
    std::shared_ptr<oboe::AudioStream> in_, out_;
    std::vector<float> scratch_;
    std::string info_;
};

struct App {
    LoopEngine engine;
    DuplexIo io;
    App(int sampleRate, int tracks) : engine(sampleRate, tracks), io(engine) {}
};

inline App *app(jlong h) { return reinterpret_cast<App *>(h); }

// Identifiants partagés avec NativeBridge.kt
enum Param {
    RUNNING = 1, TRANSPORT, BPM, BEATS, LOCKED, MEASURE_LEN, LOOP_LEN, CLICK_ON, CLICK_VOLUME, COUNT_IN,
    QUANTIZE, MONITOR, LATENCY, INPUT_PEAK, OUTPUT_PEAK, CAL_STATE, ANY_ACTIVE,
    FILTER_ON, FILTER_AMT, DELAY_ON, DELAY_AMT, LOFI_ON, LOFI_AMT, NEEDS_RESTART, PREVIEW_POS,
    REVERB_SIZE, REVERB_SECONDS, LIMITER_ON, LIMITER_CEILING, LIMITER_GAIN, LIMITER_RELEASE, OUTPUT_PEAK_L, OUTPUT_PEAK_R,
    T_STATE = 100, T_LEN, T_ORIGIN, T_VOLUME, T_PAN, T_REVERSE, T_PEAK, T_HAS_LAYER, T_LAYER_ON, T_PITCH, T_TEMPO, T_REVERB,
    T_EQ_LOW, T_EQ_MID, T_EQ_HIGH, T_EQ_LOW_HZ, T_EQ_MID_HZ, T_EQ_HIGH_HZ,
    T_COMP_THRESHOLD, T_COMP_RATIO, T_COMP_ATTACK, T_COMP_RELEASE, T_COMP_GAIN, T_COMP_MAKEUP, T_COMP_KNEE,
};
enum Command {
    MAIN = 0, STOP, CLEAR, UNDO_REDO, TOGGLE_REVERSE, ALL_START_STOP, CLEAR_ALL, CALIBRATE, RESET_CAL, MAINTENANCE,
};

}  // namespace

extern "C" {

JNIEXPORT jlong JNICALL
Java_com_loopstation_audio_NativeBridge_create(JNIEnv *, jobject, jint sampleRate, jint tracks) {
    return reinterpret_cast<jlong>(new App(sampleRate, tracks));
}

JNIEXPORT jdouble JNICALL
Java_com_loopstation_audio_NativeBridge_get(JNIEnv *, jobject, jlong h, jint id, jint track) {
    LoopEngine &e = app(h)->engine;
    if (id >= T_STATE) {
        if (track < 0 || track >= e.trackCount()) return 0;
        loop::Track &t = e.tracks[track];
        switch (id) {
            case T_STATE: return (int) t.state.load();
            case T_LEN: return t.len.load();
            case T_ORIGIN: return (double) t.originT.load();
            case T_VOLUME: return t.volume.load();
            case T_PAN: return t.pan.load();
            case T_REVERSE: return t.reverse.load();
            case T_PEAK: return t.peak.load();
            case T_HAS_LAYER: return t.layer.load() != nullptr;
            case T_LAYER_ON: return t.layerOn.load();
            case T_PITCH: return t.pitch.load();
            case T_TEMPO: return t.tempo.load();
            case T_REVERB: return t.reverb.load();
            case T_EQ_LOW: return t.eqLow.load();
            case T_EQ_MID: return t.eqMid.load();
            case T_EQ_HIGH: return t.eqHigh.load();
            case T_EQ_LOW_HZ: return t.eqLowHz.load();
            case T_EQ_MID_HZ: return t.eqMidHz.load();
            case T_EQ_HIGH_HZ: return t.eqHighHz.load();
            case T_COMP_THRESHOLD: return t.compThreshold.load();
            case T_COMP_RATIO: return t.compRatio.load();
            case T_COMP_ATTACK: return t.compAttack.load();
            case T_COMP_RELEASE: return t.compRelease.load();
            case T_COMP_GAIN: return t.compGain.load();
            case T_COMP_MAKEUP: return t.compMakeup.load();
            case T_COMP_KNEE: return t.compKnee.load();
            default: return 0;
        }
    }
    switch (id) {
        case RUNNING: return e.running.load();
        case TRANSPORT: return (double) e.transport();
        case BPM: return e.bpm.load();
        case BEATS: return e.beats.load();
        case LOCKED: return e.locked.load();
        case MEASURE_LEN: return e.measureLen();
        case LOOP_LEN: return e.loopLen.load();
        case CLICK_ON: return e.clickOn.load();
        case CLICK_VOLUME: return e.clickVolume.load();
        case COUNT_IN: return e.countIn.load();
        case QUANTIZE: return (int) e.quantize.load();
        case MONITOR: return e.monitor.load();
        case LATENCY: return e.latencyFrames.load();
        case INPUT_PEAK: return e.inputPeak.load();
        case OUTPUT_PEAK: return e.outputPeak.load();
        case OUTPUT_PEAK_L: return e.outputPeakL.load();
        case OUTPUT_PEAK_R: return e.outputPeakR.load();
        case CAL_STATE: return (int) e.calState.load();
        case ANY_ACTIVE: return e.anyActive();
        case FILTER_ON: return e.fx.filterOn.load();
        case FILTER_AMT: return e.fx.filterAmt.load();
        case DELAY_ON: return e.fx.delayOn.load();
        case DELAY_AMT: return e.fx.delayAmt.load();
        case LOFI_ON: return e.fx.lofiOn.load();
        case LOFI_AMT: return e.fx.lofiAmt.load();
        case NEEDS_RESTART: return app(h)->io.needsRestart.load();
        case PREVIEW_POS: return e.previewPos.load();
        case REVERB_SIZE: return e.reverbSize.load();
        case REVERB_SECONDS: return e.reverbSeconds.load();
        case LIMITER_ON: return e.limiterOn.load();
        case LIMITER_CEILING: return e.limiterCeiling.load();
        case LIMITER_GAIN: return e.limiterGain.load();
        case LIMITER_RELEASE: return e.limiterRelease.load();
        default: return 0;
    }
}

JNIEXPORT void JNICALL
Java_com_loopstation_audio_NativeBridge_set(JNIEnv *, jobject, jlong h, jint id, jint track, jdouble v) {
    LoopEngine &e = app(h)->engine;
    if (id >= T_STATE) {
        if (track < 0 || track >= e.trackCount()) return;
        loop::Track &t = e.tracks[track];
        if (id == T_VOLUME) t.volume = (float) v;
        else if (id == T_PAN) t.pan = (float) v;
        else if (id == T_REVERB) t.reverb = std::clamp((float) v, 0.f, 1.f);
        else if (id >= T_EQ_LOW && id <= T_EQ_HIGH) {
            float db = std::clamp((float) v, -loop::Eq3::kMaxDb, loop::Eq3::kMaxDb);
            (id == T_EQ_LOW ? t.eqLow : id == T_EQ_MID ? t.eqMid : t.eqHigh) = db;
        } else if (id == T_EQ_LOW_HZ) t.eqLowHz = std::clamp((float) v, loop::Eq3::kLowMinHz, loop::Eq3::kLowMaxHz);
        else if (id == T_EQ_MID_HZ) t.eqMidHz = std::clamp((float) v, loop::Eq3::kMidMinHz, loop::Eq3::kMidMaxHz);
        else if (id == T_EQ_HIGH_HZ) t.eqHighHz = std::clamp((float) v, loop::Eq3::kHighMinHz, loop::Eq3::kHighMaxHz);
        else if (id == T_COMP_THRESHOLD) t.compThreshold = std::clamp((float) v, loop::Compressor::kMinThresholdDb, 0.f);
        else if (id == T_COMP_RATIO) t.compRatio = std::clamp((float) v, 1.f, loop::Compressor::kMaxRatio);
        else if (id == T_COMP_KNEE) t.compKnee = std::clamp((float) v, 0.f, loop::Compressor::kMaxKneeDb);
        else if (id == T_COMP_MAKEUP) {
            t.compMakeup = v < 0 ? loop::Compressor::kAutoMakeup : std::min((float) v, loop::Compressor::kMaxMakeupDb);
        } else if (id == T_COMP_ATTACK) {
            t.compAttack = std::clamp((float) v, loop::Compressor::kMinAttackMs, loop::Compressor::kMaxAttackMs);
        } else if (id == T_COMP_RELEASE) {
            t.compRelease = std::clamp((float) v, loop::Compressor::kMinReleaseMs, loop::Compressor::kMaxReleaseMs);
        }
        return;
    }
    bool on = v != 0;
    switch (id) {
        case BPM: if (!e.locked.load()) e.bpm = (float) v; break;
        case BEATS: if (!e.locked.load()) e.beats = std::max(1, (int) v); break;
        case CLICK_ON: e.clickOn = on; break;
        case CLICK_VOLUME: e.clickVolume = (float) v; break;
        case COUNT_IN: e.countIn = on; break;
        case QUANTIZE: e.quantize = static_cast<loop::Quantize>(std::clamp((int) v, 0, 2)); break;
        case MONITOR: e.monitor = on; break;
        case LATENCY: e.latencyFrames = std::max(0, (int) v); break;
        case FILTER_ON: e.fx.filterOn = on; break;
        case FILTER_AMT: e.fx.filterAmt = (float) v; break;
        case DELAY_ON: e.fx.delayOn = on; break;
        case DELAY_AMT: e.fx.delayAmt = (float) v; break;
        case LOFI_ON: e.fx.lofiOn = on; break;
        case LOFI_AMT: e.fx.lofiAmt = (float) v; break;
        case REVERB_SIZE: e.reverbSize = std::clamp((float) v, 0.f, 1.f); break;
        case LIMITER_ON: e.limiterOn = on; break;
        case LIMITER_CEILING: e.limiterCeiling = std::clamp((float) v, loop::Limiter::kMinCeilingDb, 0.f); break;
        case LIMITER_RELEASE:
            e.limiterRelease = std::clamp((float) v, loop::Limiter::kMinReleaseMs, loop::Limiter::kMaxReleaseMs);
            break;
        case REVERB_SECONDS:
            e.reverbSeconds = std::clamp((float) v, loop::Reverb::kMinSeconds, loop::Reverb::kMaxSeconds);
            break;
        default: break;
    }
}

JNIEXPORT jboolean JNICALL
Java_com_loopstation_audio_NativeBridge_command(JNIEnv *, jobject, jlong h, jint cmd, jint track) {
    LoopEngine &e = app(h)->engine;
    switch (cmd) {
        case MAIN: return e.pressMain(track);
        case STOP: e.pressStop(track); break;
        case CLEAR: e.clear(track); break;
        case UNDO_REDO: e.undoRedo(track); break;
        case TOGGLE_REVERSE: e.toggleReverse(track); break;
        case ALL_START_STOP: e.allStartStop(); break;
        case CLEAR_ALL: e.clearAll(); break;
        case CALIBRATE: return e.calibrate();
        case RESET_CAL: e.resetCalState(); break;
        case MAINTENANCE: e.maintenance(); break;
        default: break;
    }
    return JNI_TRUE;
}

JNIEXPORT jfloatArray JNICALL
Java_com_loopstation_audio_NativeBridge_trackData(JNIEnv *env, jobject, jlong h, jint track) {
    std::vector<float> data;
    if (!app(h)->engine.snapshot(track, data)) return nullptr;
    jfloatArray arr = env->NewFloatArray((jsize) data.size());
    if (!arr) return nullptr;
    env->SetFloatArrayRegion(arr, 0, (jsize) data.size(), data.data());
    return arr;
}

JNIEXPORT jboolean JNICALL
Java_com_loopstation_audio_NativeBridge_loadTrack(JNIEnv *env, jobject, jlong h, jint track, jfloatArray data,
                                                  jint len, jlong origin, jfloat volume, jfloat pan,
                                                  jboolean reverse, jfloat reverb) {
    if (!data || len <= 0 || env->GetArrayLength(data) < len) return JNI_FALSE;
    jfloat *p = env->GetFloatArrayElements(data, nullptr);
    if (!p) return JNI_FALSE;
    bool ok = app(h)->engine.loadTrack(track, p, len, origin, volume, pan, reverse, reverb);
    env->ReleaseFloatArrayElements(data, p, JNI_ABORT);
    return ok;
}

JNIEXPORT jfloat JNICALL
Java_com_loopstation_audio_NativeBridge_importTrack(JNIEnv *env, jobject, jlong h, jint track, jfloatArray data,
                                                    jint len, jboolean stretch, jfloat sourceBpm) {
    if (!data || len <= 0 || env->GetArrayLength(data) < len) return 0;
    jfloat *p = env->GetFloatArrayElements(data, nullptr);
    if (!p) return 0;
    float ratio = app(h)->engine.importTrack(track, p, len, stretch, sourceBpm);
    env->ReleaseFloatArrayElements(data, p, JNI_ABORT);
    return ratio;
}

/** Change la hauteur et le tempo d'une piste ; voir LoopEngine::transformTrack pour le code renvoyé. */
JNIEXPORT jint JNICALL
Java_com_loopstation_audio_NativeBridge_transformTrack(JNIEnv *, jobject, jlong h, jint track, jfloat semitones,
                                                       jfloat tempoPercent) {
    return app(h)->engine.transformTrack(track, semitones, tempoPercent);
}

/** Tempo estimé du fichier en BPM, ou 0 s'il n'a pas de pulsation détectable. */
JNIEXPORT jfloat JNICALL
Java_com_loopstation_audio_NativeBridge_detectTempo(JNIEnv *env, jobject, jfloatArray data, jint sampleRate) {
    if (!data) return 0;
    jsize len = env->GetArrayLength(data);
    // accès direct au tableau, sans copie : le calcul est court et n'appelle pas la machine virtuelle
    auto *p = static_cast<jfloat *>(env->GetPrimitiveArrayCritical(data, nullptr));
    if (!p) return 0;
    float bpm = loop::detectTempo(p, len, sampleRate);
    env->ReleasePrimitiveArrayCritical(data, p, JNI_ABORT);
    return bpm;
}

/**
 * Pour les exports : ajoute à mix (stéréo entrelacée) la réverbération de send (même format),
 * rendue comme si le son tournait en boucle. Appelé hors du fil audio.
 */
JNIEXPORT void JNICALL
Java_com_loopstation_audio_NativeBridge_reverbLoop(JNIEnv *env, jobject, jfloatArray send, jfloatArray mix,
                                                   jint sampleRate, jfloat size, jfloat seconds) {
    if (!send || !mix) return;
    jsize len = env->GetArrayLength(send);
    if (len < 2 || len != env->GetArrayLength(mix)) return;
    int n = len / 2;
    std::vector<float> in(len), sl(n), sr(n), ol(n, 0.f), orr(n, 0.f);
    env->GetFloatArrayRegion(send, 0, len, in.data());
    for (int i = 0; i < n; i++) {
        sl[i] = in[2 * i];
        sr[i] = in[2 * i + 1];
    }
    loop::renderReverbLoop(sl.data(), sr.data(), ol.data(), orr.data(), n, sampleRate, size, seconds);
    env->GetFloatArrayRegion(mix, 0, len, in.data());
    for (int i = 0; i < n; i++) {
        in[2 * i] += ol[i];
        in[2 * i + 1] += orr[i];
    }
    env->SetFloatArrayRegion(mix, 0, len, in.data());
}

/** Pour les exports : limite en place mix (stéréo entrelacée), rendu comme si le son tournait en boucle. */
JNIEXPORT void JNICALL
Java_com_loopstation_audio_NativeBridge_limiterLoop(JNIEnv *env, jobject, jfloatArray mix, jint sampleRate,
                                                    jfloat ceilingDb, jfloat releaseMs) {
    if (!mix) return;
    jsize len = env->GetArrayLength(mix);
    jfloat *p = env->GetFloatArrayElements(mix, nullptr);
    if (!p) return;
    loop::renderLimiterLoop(p, len / 2, sampleRate, ceilingDb, releaseMs);
    env->ReleaseFloatArrayElements(mix, p, 0);
}

/** Pour les exports : compresse en place data (mono), rendu comme si le son tournait en boucle. */
JNIEXPORT void JNICALL
Java_com_loopstation_audio_NativeBridge_compLoop(JNIEnv *env, jobject, jfloatArray data, jint sampleRate,
                                                 jfloat thresholdDb, jfloat ratio, jfloat attackMs,
                                                 jfloat releaseMs, jfloat makeupDb, jfloat kneeDb) {
    if (!data) return;
    jsize len = env->GetArrayLength(data);
    jfloat *p = env->GetFloatArrayElements(data, nullptr);
    if (!p) return;
    loop::renderCompLoop(p, len, sampleRate, thresholdDb, ratio, attackMs, releaseMs, makeupDb, kneeDb);
    env->ReleaseFloatArrayElements(data, p, 0);
}

/** Pour les exports : égalise en place data (mono), rendu comme si le son tournait en boucle. */
JNIEXPORT void JNICALL
Java_com_loopstation_audio_NativeBridge_eqLoop(JNIEnv *env, jobject, jfloatArray data, jint sampleRate,
                                               jfloat low, jfloat mid, jfloat high, jfloat lowHz, jfloat midHz,
                                               jfloat highHz) {
    if (!data) return;
    jsize len = env->GetArrayLength(data);
    jfloat *p = env->GetFloatArrayElements(data, nullptr);
    if (!p) return;
    loop::renderEqLoop(p, len, sampleRate, low, mid, high, lowHz, midHz, highHz);
    env->ReleaseFloatArrayElements(data, p, 0);
}

/**
 * Pour les exports : applique à mix (stéréo entrelacée) les effets du mix tels qu'ils sont réglés,
 * rendus comme si le son tournait en boucle. Appelé hors du fil audio.
 */
JNIEXPORT void JNICALL
Java_com_loopstation_audio_NativeBridge_fxLoop(JNIEnv *env, jobject, jlong h, jfloatArray mix) {
    if (!mix) return;
    LoopEngine &e = app(h)->engine;
    if (!e.fx.anyOn()) return;
    jsize len = env->GetArrayLength(mix);
    if (len < 2) return;
    int n = len / 2;
    std::vector<float> in(len), l(n), r(n);
    env->GetFloatArrayRegion(mix, 0, len, in.data());
    for (int i = 0; i < n; i++) {
        l[i] = in[2 * i];
        r[i] = in[2 * i + 1];
    }
    // même repère de temps qu'à l'écoute : l'écho suit le tempo une fois celui-ci fixé
    double beatLen = e.locked.load() ? (double) e.measureLen() / std::max(1, e.beats.load()) : 0.0;
    loop::renderFxLoop(e.fx, e.sampleRate(), beatLen, l.data(), r.data(), n);
    for (int i = 0; i < n; i++) {
        in[2 * i] = l[i];
        in[2 * i + 1] = r[i];
    }
    env->SetFloatArrayRegion(mix, 0, len, in.data());
}

/** Pré-écoute en boucle de data[offset, offset + len) ; data nul = arrêt. */
JNIEXPORT void JNICALL
Java_com_loopstation_audio_NativeBridge_preview(JNIEnv *env, jobject, jlong h, jfloatArray data, jint offset,
                                                jint len) {
    LoopEngine &e = app(h)->engine;
    if (!data) {
        e.previewStop();
        return;
    }
    if (offset < 0 || len <= 0 || offset + len > env->GetArrayLength(data)) return;
    std::vector<float> seg((size_t) len);
    env->GetFloatArrayRegion(data, offset, len, seg.data());
    e.previewStart(seg.data(), len);
}

JNIEXPORT void JNICALL
Java_com_loopstation_audio_NativeBridge_loadCommit(JNIEnv *, jobject, jlong h, jint measureLen, jint loopLen,
                                                   jfloat bpm, jint beats) {
    app(h)->engine.loadCommit(measureLen, loopLen, bpm, beats);
}

JNIEXPORT jstring JNICALL
Java_com_loopstation_audio_NativeBridge_startAudio(JNIEnv *env, jobject, jlong h, jint inputPreset) {
    std::string err = app(h)->io.open(inputPreset);
    return err.empty() ? nullptr : env->NewStringUTF(err.c_str());
}

JNIEXPORT void JNICALL
Java_com_loopstation_audio_NativeBridge_stopAudio(JNIEnv *, jobject, jlong h) {
    app(h)->io.close();
}

JNIEXPORT jstring JNICALL
Java_com_loopstation_audio_NativeBridge_audioInfo(JNIEnv *env, jobject, jlong h) {
    return env->NewStringUTF(app(h)->io.info().c_str());
}

}  // extern "C"

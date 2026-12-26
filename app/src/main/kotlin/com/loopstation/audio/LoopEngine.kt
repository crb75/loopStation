package com.loopstation.audio

import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.sin

// L'ordre de ces énumérations est partagé avec le C++ (LoopEngine.h).
enum class TrackState { EMPTY, RECORDING, PLAYING, OVERDUBBING, STOPPED }

/** Calage de la longueur des pistes enregistrées une fois le tempo fixé. */
enum class Quantize { OFF, MEASURE, LOOP }

enum class CalState { IDLE, RUNNING, OK, FAILED }

/** Pont JNI vers libloopstation.so. Les identifiants sont ceux de native-lib.cpp. */
internal object NativeBridge {
    init { System.loadLibrary("loopstation") }

    external fun create(sampleRate: Int, tracks: Int): Long
    external fun get(h: Long, id: Int, track: Int): Double
    external fun set(h: Long, id: Int, track: Int, value: Double)
    external fun command(h: Long, cmd: Int, track: Int): Boolean
    external fun trackData(h: Long, track: Int): FloatArray?
    external fun loadTrack(
        h: Long, track: Int, data: FloatArray, len: Int, origin: Long, volume: Float, pan: Float, reverse: Boolean,
        reverb: Float,
    ): Boolean
    external fun importTrack(h: Long, track: Int, data: FloatArray, len: Int, stretch: Boolean, sourceBpm: Float): Float
    external fun transformTrack(h: Long, track: Int, semitones: Float, tempoPercent: Float): Int
    external fun detectTempo(data: FloatArray, sampleRate: Int): Float
    external fun fxLoop(h: Long, mix: FloatArray)
    external fun limiterLoop(mix: FloatArray, sampleRate: Int, ceilingDb: Float, releaseMs: Float)
    external fun compLoop(
        data: FloatArray, sampleRate: Int, thresholdDb: Float, ratio: Float, attackMs: Float, releaseMs: Float,
        makeupDb: Float, kneeDb: Float,
    )
    external fun eqLoop(
        data: FloatArray, sampleRate: Int, low: Float, mid: Float, high: Float, lowHz: Float, midHz: Float, highHz: Float,
    )
    external fun reverbLoop(send: FloatArray, mix: FloatArray, sampleRate: Int, size: Float, seconds: Float)
    external fun preview(h: Long, data: FloatArray?, offset: Int, len: Int)
    external fun loadCommit(h: Long, measureLen: Int, loopLen: Int, bpm: Float, beats: Int)
    external fun startAudio(h: Long, inputPreset: Int): String?
    external fun stopAudio(h: Long)
    external fun audioInfo(h: Long): String

    const val RUNNING = 1
    const val TRANSPORT = 2
    const val BPM = 3
    const val BEATS = 4
    const val LOCKED = 5
    const val MEASURE_LEN = 6
    const val LOOP_LEN = 7
    const val CLICK_ON = 8
    const val CLICK_VOLUME = 9
    const val COUNT_IN = 10
    const val QUANTIZE = 11
    const val MONITOR = 12
    const val LATENCY = 13
    const val INPUT_PEAK = 14
    const val OUTPUT_PEAK = 15
    const val CAL_STATE = 16
    const val ANY_ACTIVE = 17
    const val FILTER_ON = 18
    const val FILTER_AMT = 19
    const val DELAY_ON = 20
    const val DELAY_AMT = 21
    const val LOFI_ON = 22
    const val LOFI_AMT = 23
    const val NEEDS_RESTART = 24
    const val PREVIEW_POS = 25
    const val REVERB_SIZE = 26
    const val REVERB_SECONDS = 27
    const val LIMITER_ON = 28
    const val LIMITER_CEILING = 29
    const val LIMITER_GAIN = 30
    const val LIMITER_RELEASE = 31
    const val OUTPUT_PEAK_L = 32
    const val OUTPUT_PEAK_R = 33

    const val T_STATE = 100
    const val T_LEN = 101
    const val T_ORIGIN = 102
    const val T_VOLUME = 103
    const val T_PAN = 104
    const val T_REVERSE = 105
    const val T_PEAK = 106
    const val T_HAS_LAYER = 107
    const val T_LAYER_ON = 108
    const val T_PITCH = 109
    const val T_TEMPO = 110
    const val T_REVERB = 111
    const val T_EQ_LOW = 112
    const val T_EQ_MID = 113
    const val T_EQ_HIGH = 114
    const val T_EQ_LOW_HZ = 115
    const val T_EQ_MID_HZ = 116
    const val T_EQ_HIGH_HZ = 117
    const val T_COMP_THRESHOLD = 118
    const val T_COMP_RATIO = 119
    const val T_COMP_ATTACK = 120
    const val T_COMP_RELEASE = 121
    const val T_COMP_GAIN = 122
    const val T_COMP_MAKEUP = 123
    const val T_COMP_KNEE = 124

    const val CMD_MAIN = 0
    const val CMD_STOP = 1
    const val CMD_CLEAR = 2
    const val CMD_UNDO_REDO = 3
    const val CMD_TOGGLE_REVERSE = 4
    const val CMD_ALL_START_STOP = 5
    const val CMD_CLEAR_ALL = 6
    const val CMD_CALIBRATE = 7
    const val CMD_RESET_CAL = 8
    const val CMD_MAINTENANCE = 9
}

/** Vue d'une piste du moteur natif. */
class Track internal constructor(private val h: Long, val index: Int) {
    private fun g(id: Int) = NativeBridge.get(h, id, index)

    val state: TrackState get() = TrackState.entries[g(NativeBridge.T_STATE).toInt().coerceIn(0, 4)]
    /** Longueur de la boucle en frames ; 0 tant que le premier enregistrement est ouvert. */
    val len: Int get() = g(NativeBridge.T_LEN).toInt()
    /** Position du transport correspondant à l'index 0 de la piste. */
    val originT: Long get() = g(NativeBridge.T_ORIGIN).toLong()
    var volume: Float
        get() = g(NativeBridge.T_VOLUME).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_VOLUME, index, v.toDouble())
    /** Panoramique : -1 = gauche, 0 = centre, 1 = droite. */
    var pan: Float
        get() = g(NativeBridge.T_PAN).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_PAN, index, v.toDouble())
    /** Part du signal de la piste envoyée à la réverbération, de 0 à 1. */
    var reverb: Float
        get() = g(NativeBridge.T_REVERB).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_REVERB, index, v.toDouble())
    /** Égaliseur de la piste : gain de chaque bande en dB, de -[EQ_MAX_DB] à +[EQ_MAX_DB]. */
    var eqLow: Float
        get() = g(NativeBridge.T_EQ_LOW).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_EQ_LOW, index, v.toDouble())
    var eqMid: Float
        get() = g(NativeBridge.T_EQ_MID).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_EQ_MID, index, v.toDouble())
    var eqHigh: Float
        get() = g(NativeBridge.T_EQ_HIGH).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_EQ_HIGH, index, v.toDouble())
    val eqActive: Boolean get() = eqLow != 0f || eqMid != 0f || eqHigh != 0f
    /** Fréquence de chaque bande de l'égaliseur, en Hz (voir [EqBand]). */
    var eqLowHz: Float
        get() = g(NativeBridge.T_EQ_LOW_HZ).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_EQ_LOW_HZ, index, v.toDouble())
    var eqMidHz: Float
        get() = g(NativeBridge.T_EQ_MID_HZ).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_EQ_MID_HZ, index, v.toDouble())
    var eqHighHz: Float
        get() = g(NativeBridge.T_EQ_HIGH_HZ).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_EQ_HIGH_HZ, index, v.toDouble())
    /** Compresseur de la piste : seuil en dB, de [COMP_MIN_THRESHOLD_DB] à 0 (inactif), et ratio de 1 (inactif) à [COMP_MAX_RATIO]. */
    var compThreshold: Float
        get() = g(NativeBridge.T_COMP_THRESHOLD).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_COMP_THRESHOLD, index, v.toDouble())
    var compRatio: Float
        get() = g(NativeBridge.T_COMP_RATIO).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_COMP_RATIO, index, v.toDouble())
    val compActive: Boolean get() = compThreshold < 0f && compRatio > 1f
    /** Gain de compensation du compresseur, en dB : [COMP_AUTO_MAKEUP] (automatique) ou de 0 à [COMP_MAX_MAKEUP_DB]. */
    var compMakeup: Float
        get() = g(NativeBridge.T_COMP_MAKEUP).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_COMP_MAKEUP, index, v.toDouble())
    /** Largeur du genou du compresseur, en dB : 0 (cassure nette au seuil) à [COMP_MAX_KNEE_DB]. */
    var compKnee: Float
        get() = g(NativeBridge.T_COMP_KNEE).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_COMP_KNEE, index, v.toDouble())
    /** Gain de compensation appliqué en mode automatique : la moitié de la réduction maximale (même calcul que Compressor.cpp). */
    val compAutoMakeupDb: Float get() = kotlin.math.abs(compThreshold) * (1f - 1f / compRatio.coerceAtLeast(1f)) * 0.5f
    /** Réduction que le compresseur vient d'appliquer, en dB, hors compensation (0 = rien, négatif = il agit). */
    val compReductionDb: Float get() = 20f * kotlin.math.log10(g(NativeBridge.T_COMP_GAIN).toFloat().coerceIn(1e-4f, 1f))
    /** Temps de réaction du compresseur, en millisecondes (voir [CompTime]). */
    var compAttack: Float
        get() = g(NativeBridge.T_COMP_ATTACK).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_COMP_ATTACK, index, v.toDouble())
    var compRelease: Float
        get() = g(NativeBridge.T_COMP_RELEASE).toFloat()
        set(v) = NativeBridge.set(h, NativeBridge.T_COMP_RELEASE, index, v.toDouble())
    /** Vrai si les fréquences sont celles d'origine. */
    val eqDefaultFreqs: Boolean
        get() = eqLowHz == EqBand.LOW.defaultHz && eqMidHz == EqBand.MID.defaultHz && eqHighHz == EqBand.HIGH.defaultHz
    val reverse: Boolean get() = g(NativeBridge.T_REVERSE) != 0.0
    val peak: Float get() = g(NativeBridge.T_PEAK).toFloat()
    /** Un overdub peut être annulé (layerOn) ou rétabli (!layerOn). */
    val hasLayer: Boolean get() = g(NativeBridge.T_HAS_LAYER) != 0.0
    val layerOn: Boolean get() = g(NativeBridge.T_LAYER_ON) != 0.0
    /** Transposition appliquée à la piste, en demi-tons (0 = hauteur d'origine). */
    val pitch: Int get() = g(NativeBridge.T_PITCH).toInt()
    /** Tempo appliqué à la piste, en pour cent de sa vitesse d'origine. */
    val tempo: Int get() = Math.round(g(NativeBridge.T_TEMPO)).toInt()
}

class TrackData(
    val buf: FloatArray, val len: Int, val originT: Long, val volume: Float, val reverse: Boolean, val pan: Float = 0f,
    val reverb: Float = 0f, val eqLow: Float = 0f, val eqMid: Float = 0f, val eqHigh: Float = 0f,
    val eqLowHz: Float = EqBand.LOW.defaultHz, val eqMidHz: Float = EqBand.MID.defaultHz,
    val eqHighHz: Float = EqBand.HIGH.defaultHz, val compThreshold: Float = 0f, val compRatio: Float = COMP_DEFAULT_RATIO,
    val compAttack: Float = CompTime.ATTACK.defaultMs, val compRelease: Float = CompTime.RELEASE.defaultMs,
    val compMakeup: Float = COMP_AUTO_MAKEUP, val compKnee: Float = 0f,
)

const val COMP_MAX_KNEE_DB = 24f

const val COMP_AUTO_MAKEUP = -1f
const val COMP_MAX_MAKEUP_DB = 24f

/** Temps du compresseur : valeur par défaut et bornes de réglage, en millisecondes (mêmes valeurs que Compressor.h). */
enum class CompTime(val defaultMs: Float, val minMs: Float, val maxMs: Float) {
    ATTACK(5f, 1f, 100f), RELEASE(120f, 20f, 1000f),
}

const val COMP_MIN_THRESHOLD_DB = -40f
const val COMP_MAX_RATIO = 10f
const val COMP_DEFAULT_RATIO = 4f

/** Bandes de l'égaliseur : fréquence par défaut et bornes de réglage, en Hz (mêmes valeurs que Eq.h). */
enum class EqBand(val defaultHz: Float, val minHz: Float, val maxHz: Float) {
    LOW(200f, 40f, 500f), MID(1000f, 200f, 5000f), HIGH(4000f, 1500f, 12000f),
}

const val EQ_MAX_DB = 12f

/** Gains gauche / droite à puissance constante, unitaires au centre (même loi que le moteur natif). */
fun panGains(pan: Float): Pair<Float, Float> {
    val a = (pan.coerceIn(-1f, 1f) + 1f) * (PI / 4)
    return Pair((SQRT2 * cos(a)).toFloat(), (SQRT2 * sin(a)).toFloat())
}

private const val SQRT2 = 1.4142135623730951

/** Effets appliqués au mix stéréo des boucles. */
class MasterFx internal constructor(private val h: Long) {
    private fun flag(id: Int) = NativeBridge.get(h, id, -1) != 0.0
    private fun value(id: Int) = NativeBridge.get(h, id, -1).toFloat()
    private fun put(id: Int, v: Boolean) = NativeBridge.set(h, id, -1, if (v) 1.0 else 0.0)
    private fun put(id: Int, v: Float) = NativeBridge.set(h, id, -1, v.toDouble())

    var filterOn: Boolean get() = flag(NativeBridge.FILTER_ON); set(v) = put(NativeBridge.FILTER_ON, v)
    var filterAmt: Float get() = value(NativeBridge.FILTER_AMT); set(v) = put(NativeBridge.FILTER_AMT, v)
    var delayOn: Boolean get() = flag(NativeBridge.DELAY_ON); set(v) = put(NativeBridge.DELAY_ON, v)
    var delayAmt: Float get() = value(NativeBridge.DELAY_AMT); set(v) = put(NativeBridge.DELAY_AMT, v)
    var lofiOn: Boolean get() = flag(NativeBridge.LOFI_ON); set(v) = put(NativeBridge.LOFI_ON, v)
    var lofiAmt: Float get() = value(NativeBridge.LOFI_AMT); set(v) = put(NativeBridge.LOFI_AMT, v)
}

/**
 * Façade Kotlin du moteur natif (C++, voir app/src/main/cpp). Le traitement audio temps réel est
 * entièrement en C++ ; cette classe ne fait que lire son état et lui transmettre les commandes.
 *
 * Le moteur vit aussi longtemps que le processus : les boucles survivent à la recréation de l'activité.
 */
class LoopEngine private constructor(val sampleRate: Int, trackCount: Int) {

    internal val handle: Long = NativeBridge.create(sampleRate, trackCount)
    val tracks = Array(trackCount) { Track(handle, it) }
    val fx = MasterFx(handle)

    private fun g(id: Int) = NativeBridge.get(handle, id, -1)
    private fun flag(id: Int) = g(id) != 0.0
    private fun put(id: Int, v: Boolean) = NativeBridge.set(handle, id, -1, if (v) 1.0 else 0.0)
    private fun put(id: Int, v: Number) = NativeBridge.set(handle, id, -1, v.toDouble())
    private fun cmd(c: Int, track: Int = -1) = NativeBridge.command(handle, c, track)

    val running: Boolean get() = flag(NativeBridge.RUNNING)
    /** Position du transport en frames, négative pendant le décompte. */
    val transport: Long get() = g(NativeBridge.TRANSPORT).toLong()

    // Tempo (modifiable tant qu'aucune boucle ne l'a fixé)
    var bpm: Float get() = g(NativeBridge.BPM).toFloat(); set(v) = put(NativeBridge.BPM, v)
    var beats: Int get() = g(NativeBridge.BEATS).toInt(); set(v) = put(NativeBridge.BEATS, v)
    val locked: Boolean get() = flag(NativeBridge.LOCKED)
    val measureLen: Int get() = g(NativeBridge.MEASURE_LEN).toInt()
    val loopLen: Int get() = g(NativeBridge.LOOP_LEN).toInt()

    // Réglages
    var clickOn: Boolean get() = flag(NativeBridge.CLICK_ON); set(v) = put(NativeBridge.CLICK_ON, v)
    var clickVolume: Float get() = g(NativeBridge.CLICK_VOLUME).toFloat(); set(v) = put(NativeBridge.CLICK_VOLUME, v)
    var countIn: Boolean get() = flag(NativeBridge.COUNT_IN); set(v) = put(NativeBridge.COUNT_IN, v)

    /** Réverbération commune aux pistes : taille de la salle de 0 à 1, durée de la queue en secondes. */
    var reverbSize: Float get() = g(NativeBridge.REVERB_SIZE).toFloat(); set(v) = put(NativeBridge.REVERB_SIZE, v)
    var reverbSeconds: Float get() = g(NativeBridge.REVERB_SECONDS).toFloat(); set(v) = put(NativeBridge.REVERB_SECONDS, v)

    /** Limiteur de la sortie du mix : plafond en dB, de [LIMITER_MIN_CEILING_DB] à 0. */
    var limiterOn: Boolean get() = flag(NativeBridge.LIMITER_ON); set(v) = put(NativeBridge.LIMITER_ON, v)
    var limiterCeiling: Float get() = g(NativeBridge.LIMITER_CEILING).toFloat(); set(v) = put(NativeBridge.LIMITER_CEILING, v)
    /** Temps que met le limiteur à rendre le volume après une crête, en millisecondes. */
    var limiterRelease: Float get() = g(NativeBridge.LIMITER_RELEASE).toFloat(); set(v) = put(NativeBridge.LIMITER_RELEASE, v)
    /** Réduction que le limiteur vient d'appliquer, en dB (0 = rien, négatif = il agit). */
    val limiterReductionDb: Float get() = 20f * kotlin.math.log10(g(NativeBridge.LIMITER_GAIN).toFloat().coerceIn(1e-4f, 1f))
    var quantize: Quantize
        get() = Quantize.entries[g(NativeBridge.QUANTIZE).toInt().coerceIn(0, 2)]
        set(v) = put(NativeBridge.QUANTIZE, v.ordinal)
    var monitor: Boolean get() = flag(NativeBridge.MONITOR); set(v) = put(NativeBridge.MONITOR, v)
    var latencyFrames: Int get() = g(NativeBridge.LATENCY).toInt(); set(v) = put(NativeBridge.LATENCY, v)

    val inputPeak: Float get() = g(NativeBridge.INPUT_PEAK).toFloat()
    val outputPeak: Float get() = g(NativeBridge.OUTPUT_PEAK).toFloat()
    val outputPeakL: Float get() = g(NativeBridge.OUTPUT_PEAK_L).toFloat()
    val outputPeakR: Float get() = g(NativeBridge.OUTPUT_PEAK_R).toFloat()
    val calState: CalState get() = CalState.entries[g(NativeBridge.CAL_STATE).toInt().coerceIn(0, 3)]
    val anyActive: Boolean get() = flag(NativeBridge.ANY_ACTIVE)

    /** Bouton principal d'une piste : REC → PLAY → OVERDUB → PLAY… Renvoie false si mémoire insuffisante. */
    fun pressMain(i: Int): Boolean = cmd(NativeBridge.CMD_MAIN, i)
    fun pressStop(i: Int) { cmd(NativeBridge.CMD_STOP, i) }
    fun clear(i: Int) { cmd(NativeBridge.CMD_CLEAR, i) }
    fun undoRedo(i: Int) { cmd(NativeBridge.CMD_UNDO_REDO, i) }
    fun toggleReverse(i: Int) { cmd(NativeBridge.CMD_TOGGLE_REVERSE, i) }
    fun allStartStop() { cmd(NativeBridge.CMD_ALL_START_STOP) }
    fun clearAll() { cmd(NativeBridge.CMD_CLEAR_ALL) }

    /** Mesure la latence aller-retour haut-parleur → micro. Uniquement à l'arrêt. */
    fun calibrate(): Boolean = cmd(NativeBridge.CMD_CALIBRATE)
    fun resetCalState() { cmd(NativeBridge.CMD_RESET_CAL) }

    /** À appeler périodiquement hors fil audio : libère la mémoire inutilisée des tampons. */
    fun maintenance() { cmd(NativeBridge.CMD_MAINTENANCE) }

    /** Photo des pistes non vides (overdub actif fusionné) pour sauvegarde. */
    fun snapshotTracks(): List<TrackData?> = tracks.map { tr ->
        NativeBridge.trackData(handle, tr.index)?.let { TrackData(it, it.size, tr.originT, tr.volume, tr.reverse, tr.pan, tr.reverb, tr.eqLow, tr.eqMid, tr.eqHigh, tr.eqLowHz, tr.eqMidHz, tr.eqHighHz,
                tr.compThreshold, tr.compRatio, tr.compAttack, tr.compRelease, tr.compMakeup,
                tr.compKnee)
        }
    }

    fun load(data: List<TrackData?>, measureLen: Int, loopLen: Int, bpm: Float, beats: Int) {
        data.forEachIndexed { i, d ->
            if (d != null && i < tracks.size) {
                NativeBridge.loadTrack(handle, i, d.buf, d.len, d.originT, d.volume, d.pan, d.reverse, d.reverb)
                tracks[i].eqLow = d.eqLow
                tracks[i].eqMid = d.eqMid
                tracks[i].eqHigh = d.eqHigh
                tracks[i].eqLowHz = d.eqLowHz
                tracks[i].eqMidHz = d.eqMidHz
                tracks[i].eqHighHz = d.eqHighHz
                tracks[i].compThreshold = d.compThreshold
                tracks[i].compRatio = d.compRatio
                tracks[i].compAttack = d.compAttack
                tracks[i].compRelease = d.compRelease
                tracks[i].compMakeup = d.compMakeup
                tracks[i].compKnee = d.compKnee
            }
        }
        NativeBridge.loadCommit(handle, measureLen, loopLen, bpm, beats)
    }

    /**
     * Place un fichier décodé (mono, à [sampleRate]) dans une piste vide. [sourceBpm] est son tempo s'il
     * est connu (voir [detectTempo]), sinon 0. Premier son du projet, il fixe le tempo ; sinon, avec
     * [stretch], il est étiré sans changer de hauteur pour passer au tempo du projet (ou, sans tempo
     * connu, vers le nombre entier de mesures le plus proche), et sans [stretch] complété ou coupé.
     * Renvoie le rapport d'étirement appliqué (1 = inchangé), ou 0 si la piste est occupée.
     */
    fun importTrack(i: Int, samples: FloatArray, stretch: Boolean, sourceBpm: Float = 0f): Float =
        NativeBridge.importTrack(handle, i, samples, samples.size, stretch, sourceBpm)

    /**
     * Change la hauteur ([semitones], -12 à +12) et le tempo ([tempoPercent], 50 à 200) d'une piste,
     * indépendamment l'un de l'autre. Les valeurs sont absolues : (0, 100) restitue le son d'origine.
     * Renvoie 0 si c'est lancé, 1 si la piste est vide ou en enregistrement, 2 si la boucle obtenue
     * serait trop longue ou trop courte, 3 faute de mémoire.
     */
    fun transformTrack(i: Int, semitones: Int, tempoPercent: Int): Int =
        NativeBridge.transformTrack(handle, i, semitones.toFloat(), tempoPercent.toFloat())

    /** Tempo estimé d'un enregistrement en BPM (juste à un facteur 2 près), ou 0 sans pulsation détectable. */
    fun detectTempo(samples: FloatArray): Float = NativeBridge.detectTempo(samples, sampleRate)

    /** Pré-écoute : joue en boucle `samples[offset, offset + len)` par-dessus le mix. */
    fun previewStart(samples: FloatArray, offset: Int, len: Int) = NativeBridge.preview(handle, samples, offset, len)
    fun previewStop() = NativeBridge.preview(handle, null, 0, 0)
    /** Position de lecture dans le segment pré-écouté, ou -1 s'il n'y en a pas. */
    val previewPos: Int get() = g(NativeBridge.PREVIEW_POS).toInt()

    /**
     * Un cycle de la piste dans l'ordre où on l'entend à partir du début du transport (lecture
     * inversée comprise), passé par son égaliseur puis son compresseur.
     */
    private fun cycle(d: TrackData): FloatArray {
        var idx = Math.floorMod(-d.originT, d.len.toLong()).toInt()
        val out = FloatArray(d.len) {
            val s = d.buf[if (d.reverse) d.len - 1 - idx else idx]
            if (++idx >= d.len) idx = 0
            s
        }
        if (d.eqLow != 0f || d.eqMid != 0f || d.eqHigh != 0f) {
            NativeBridge.eqLoop(out, sampleRate, d.eqLow, d.eqMid, d.eqHigh, d.eqLowHz, d.eqMidHz, d.eqHighHz)
        }
        if (d.compThreshold < 0f && d.compRatio > 1f) {
            NativeBridge.compLoop(out, sampleRate, d.compThreshold, d.compRatio, d.compAttack, d.compRelease, d.compMakeup, d.compKnee)
        }
        return out
    }

    /**
     * Mixage hors-ligne d'un cycle de la piste la plus longue, en stéréo entrelacée, réverbération
     * et effets du mix compris : ils sont rendus comme à l'écoute en boucle, la queue et les échos
     * de la fin revenant au début.
     */
    fun renderMix(): FloatArray? {
        val data = snapshotTracks().filterNotNull()
        if (data.isEmpty()) return null
        val total = data.maxOf { it.len }
        val out = FloatArray(total * 2)
        val send = if (data.any { it.reverb > 0f }) FloatArray(total * 2) else null
        for (d in data) {
            val (pl, pr) = panGains(d.pan)
            val gl = d.volume * pl
            val gr = d.volume * pr
            val amount = d.reverb.coerceIn(0f, 1f)
            val src = cycle(d)
            var idx = 0
            for (i in 0 until total) {
                val s = src[idx]
                out[2 * i] += s * gl
                out[2 * i + 1] += s * gr
                if (send != null && amount > 0f) { // après volume et panoramique, comme à l'écoute
                    send[2 * i] += s * gl * amount
                    send[2 * i + 1] += s * gr * amount
                }
                if (++idx >= d.len) idx = 0
            }
        }
        if (send != null) NativeBridge.reverbLoop(send, out, sampleRate, reverbSize, reverbSeconds)
        NativeBridge.fxLoop(handle, out) // FILTRE, DELAY, LO-FI tels qu'ils sont réglés
        if (limiterOn) NativeBridge.limiterLoop(out, sampleRate, limiterCeiling, limiterRelease)
        var pk = 0f
        for (s in out) pk = max(pk, abs(s))
        if (pk > 0.98f) {
            val k = 0.98f / pk
            for (i in out.indices) out[i] *= k
        }
        return out
    }

    /**
     * Un cycle de chaque piste non vide, en mono, pour un export en fichiers séparés : (index de piste, son).
     * Chaque piste est telle qu'on l'entend seule (overdubs, lecture inversée, égaliseur et compresseur compris) mais sans son
     * volume ni son panoramique, pour être remixée ailleurs. Toutes commencent au même instant du
     * transport : mises en boucle côte à côte, elles restent en phase.
     * Une piste qui a de la réverbération la garde, ramenée en mono et dosée comme à l'écoute
     * à volume nominal, panoramique au centre.
     */
    fun renderStems(): List<Pair<Int, FloatArray>> =
        snapshotTracks().mapIndexedNotNull { index, d ->
            if (d == null) return@mapIndexedNotNull null
            val out = cycle(d)
            var pk = 0f
            for (s in out) pk = max(pk, abs(s))
            val amount = d.reverb.coerceIn(0f, 1f)
            if (amount > 0f) {
                val send = FloatArray(d.len * 2) { out[it / 2] * amount }
                val wet = FloatArray(d.len * 2)
                NativeBridge.reverbLoop(send, wet, sampleRate, reverbSize, reverbSeconds)
                for (i in out.indices) {
                    out[i] += (wet[2 * i] + wet[2 * i + 1]) / 2
                    pk = max(pk, abs(out[i]))
                }
            }
            if (pk > 0.98f) { // des overdubs empilés peuvent dépasser la pleine échelle
                val k = 0.98f / pk
                for (i in out.indices) out[i] *= k
            }
            index to out
        }

    companion object {
        /** Durée maximale d'une boucle, en secondes (kMaxSeconds côté C++). */
        const val MAX_SECONDS = 120

        @Volatile private var instance: LoopEngine? = null

        /** Pistes visibles à la fois : une « banque ». */
        const val LIMITER_MIN_CEILING_DB = -12f
        const val LIMITER_MIN_RELEASE_MS = 20f
        const val LIMITER_MAX_RELEASE_MS = 1000f
        const val REVERB_MIN_SECONDS = 0.3f
        const val REVERB_MAX_SECONDS = 6f
        const val BANK_SIZE = 5

        /** Le moteur gère toujours toutes les pistes ; le mode multi-pistes ne fait que montrer la seconde banque. */
        const val TRACK_COUNT = 2 * BANK_SIZE

        fun get(sampleRate: Int, trackCount: Int = TRACK_COUNT): LoopEngine =
            instance ?: synchronized(this) {
                instance ?: LoopEngine(sampleRate, trackCount).also { instance = it }
            }
    }
}

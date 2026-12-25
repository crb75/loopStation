package com.loopstation.audio

import java.util.concurrent.ConcurrentLinkedQueue
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.roundToLong
import kotlin.math.sin
import kotlin.math.tanh

enum class TrackState { EMPTY, RECORDING, PLAYING, OVERDUBBING, STOPPED }

/** Calage de la longueur des pistes enregistrées une fois le tempo fixé. */
enum class Quantize { OFF, MEASURE, LOOP }

enum class CalState { IDLE, RUNNING, OK, FAILED }

class Track(val index: Int) {
    @Volatile var state = TrackState.EMPTY
    /** Premier enregistrement ; immuable une fois la capture terminée. */
    @Volatile var buf: FloatArray? = null
    /** Dernier overdub, gardé séparé pour permettre undo / redo. */
    @Volatile var layer: FloatArray? = null
    @Volatile var layerOn = false
    /** Longueur de la boucle en frames ; 0 tant que le premier enregistrement est ouvert. */
    @Volatile var len = 0
    /** Position du transport correspondant à l'index 0 de la piste. */
    @Volatile var originT = 0L
    @Volatile var volume = 0.8f
    /** Panoramique : -1 = gauche, 0 = centre, 1 = droite. */
    @Volatile var pan = 0f
    @Volatile var reverse = false
    @Volatile var peak = 0f
    @Volatile var needsTrim = false
    @Volatile var recTo = Long.MAX_VALUE

    // --- thread audio uniquement ---
    internal var gainL = 0f
    internal var gainR = 0f
    internal var recActive = false
    internal var recFrom = 0L
    internal var recComp = 0
    internal var guided = false
    internal var stopAfterRec = false
    internal var dubActive = false
    internal var dubFrom = 0L
    internal var dubTo = Long.MAX_VALUE
    internal var dubComp = 0
}

class TrackData(
    val buf: FloatArray, val len: Int, val originT: Long, val volume: Float, val reverse: Boolean, val pan: Float = 0f,
)

/** Gains gauche / droite à puissance constante, unitaires au centre. */
fun panGains(pan: Float): Pair<Float, Float> {
    val a = (pan.coerceIn(-1f, 1f) + 1f) * (PI / 4)
    return Pair((SQRT2 * cos(a)).toFloat(), (SQRT2 * sin(a)).toFloat())
}

private const val SQRT2 = 1.4142135623730951

/**
 * Cœur du looper, indépendant d'Android : [process] est appelé par le thread audio,
 * les autres méthodes publiques par l'interface.
 *
 * Toutes les pistes partagent un transport (compteur de frames). Une piste joue
 * `buf[(transport - originT) mod len]`, ce qui garde les pistes en phase quelles que soient
 * leurs longueurs. L'entrée est écrite avec un décalage de compensation de latence : ce qui
 * arrive du micro à l'instant t a été joué en entendant la boucle à l'instant t - latence.
 *
 * L'entrée est mono ; la sortie est stéréo entrelacée (gauche, droite).
 */
class LoopEngine(val sampleRate: Int, trackCount: Int = 5) {

    val tracks = Array(trackCount) { Track(it) }
    val fx = MasterFx(sampleRate)

    val maxFrames = sampleRate * MAX_SECONDS

    @Volatile var now = 0L; private set
    @Volatile var running = false; private set
    @Volatile var tStart = 0L; private set

    // Tempo
    @Volatile var bpm = 120f
    @Volatile var beats = 4
    @Volatile var locked = false; private set
    @Volatile private var lockedMeasureLen = 0
    @Volatile var loopLen = 0; private set

    // Réglages
    @Volatile var clickOn = false
    @Volatile var clickVolume = 0.6f
    @Volatile var countIn = false
    @Volatile var quantize = Quantize.MEASURE
    @Volatile var monitor = false
    @Volatile var latencyFrames = sampleRate / 10

    // Niveaux
    @Volatile var inputPeak = 0f; private set
    @Volatile var outputPeak = 0f; private set

    // Calibration
    @Volatile var calState = CalState.IDLE; private set
    private var cal: Cal? = null

    private val commands = ConcurrentLinkedQueue<Cmd>()
    private var mixL = FloatArray(1024)
    private var mixR = FloatArray(1024)
    private val rampCoef = (1.0 - exp(-1.0 / (0.004 * sampleRate))).toFloat()
    private val fadeLen = (sampleRate * 0.004).toInt()

    val measureLen: Int
        get() = if (locked) lockedMeasureLen else (60.0 * sampleRate / bpm * beats).roundToInt()

    /** Position du transport, négative pendant le décompte. */
    val transport: Long get() = now - tStart

    // ------------------------------------------------------------------ API (thread UI)

    private sealed class Cmd {
        class StartRec(val i: Int, val t: Long, val buf: FloatArray) : Cmd()
        class CloseRec(val i: Int, val t: Long) : Cmd()
        class StartDub(val i: Int, val t: Long, val base: FloatArray, val layer: FloatArray, val len: Int) : Cmd()
        class EndDub(val i: Int, val t: Long) : Cmd()
        class Play(val i: Int, val t: Long) : Cmd()
        class Stop(val i: Int, val t: Long) : Cmd()
        class Clear(val i: Int) : Cmd()
        class UndoRedo(val i: Int, val t: Long) : Cmd()
        class StopAll(val t: Long) : Cmd()
        class StartAll(val t: Long) : Cmd()
        class SwapBase(val i: Int, val old: FloatArray, val new: FloatArray) : Cmd()
        class Load(val data: List<TrackData?>, val measureLen: Int, val loopLen: Int, val bpm: Float, val beats: Int) : Cmd()
        class Calibrate(val buf: FloatArray) : Cmd()
    }

    /** Bouton principal d'une piste : REC → PLAY → OVERDUB → PLAY… Renvoie false si mémoire insuffisante. */
    fun pressMain(i: Int): Boolean {
        val tr = tracks[i]
        val t = now
        try {
            when (tr.state) {
                TrackState.EMPTY -> commands.add(Cmd.StartRec(i, t, FloatArray(maxFrames)))
                TrackState.RECORDING -> commands.add(Cmd.CloseRec(i, t))
                TrackState.PLAYING -> {
                    val len = tr.len
                    val base = tr.buf ?: return true
                    val lay = tr.layer
                    if (len <= 0) return true
                    val merged = if (lay != null && tr.layerOn && lay.size >= len) {
                        FloatArray(len) { base[it] + lay[it] }
                    } else base
                    commands.add(Cmd.StartDub(i, t, merged, FloatArray(len), len))
                }
                TrackState.OVERDUBBING -> commands.add(Cmd.EndDub(i, t))
                TrackState.STOPPED -> commands.add(Cmd.Play(i, t))
            }
        } catch (e: OutOfMemoryError) {
            return false
        }
        return true
    }

    fun pressStop(i: Int) { commands.add(Cmd.Stop(i, now)) }
    fun clear(i: Int) { commands.add(Cmd.Clear(i)) }
    fun undoRedo(i: Int) { commands.add(Cmd.UndoRedo(i, now)) }

    fun toggleReverse(i: Int) {
        val tr = tracks[i]
        if (tr.len > 0 && tr.state != TrackState.RECORDING) tr.reverse = !tr.reverse
    }

    val anyActive: Boolean
        get() = tracks.any {
            it.state == TrackState.RECORDING || it.state == TrackState.PLAYING || it.state == TrackState.OVERDUBBING
        }

    fun allStartStop() {
        if (anyActive) commands.add(Cmd.StopAll(now)) else commands.add(Cmd.StartAll(now))
    }

    fun clearAll() { for (t in tracks) commands.add(Cmd.Clear(t.index)) }

    fun load(data: List<TrackData?>, measureLen: Int, loopLen: Int, bpm: Float, beats: Int) {
        commands.add(Cmd.Load(data, measureLen, loopLen, bpm, beats))
    }

    /** Mesure la latence aller-retour haut-parleur → micro. Uniquement à l'arrêt. */
    fun calibrate(): Boolean {
        if (running || calState == CalState.RUNNING) return false
        calState = CalState.RUNNING
        commands.add(Cmd.Calibrate(FloatArray(calPeriod * CAL_CLICKS)))
        return true
    }

    fun resetCalState() { if (calState != CalState.RUNNING) calState = CalState.IDLE }

    /** À appeler périodiquement hors thread audio : libère la mémoire inutilisée des tampons. */
    fun maintenance() {
        for (tr in tracks) {
            if (!tr.needsTrim) continue
            tr.needsTrim = false
            val buf = tr.buf ?: continue
            val len = tr.len
            if (len in 1 until buf.size) commands.add(Cmd.SwapBase(tr.index, buf, buf.copyOf(len)))
        }
    }

    /** Photo des pistes non vides (overdub actif fusionné) pour sauvegarde. */
    fun snapshotTracks(): List<TrackData?> = tracks.map { tr ->
        val buf = tr.buf
        val len = tr.len
        if (buf == null || len <= 0 || tr.state == TrackState.RECORDING) null
        else {
            val lay = if (tr.layerOn) tr.layer else null
            val out = FloatArray(len) { buf[it] + (if (lay != null && it < lay.size) lay[it] else 0f) }
            TrackData(out, len, tr.originT, tr.volume, tr.reverse, tr.pan)
        }
    }

    /** Mixage hors-ligne d'un cycle de la piste la plus longue, en stéréo entrelacée. */
    fun renderMix(): FloatArray? {
        val data = snapshotTracks().filterNotNull()
        if (data.isEmpty()) return null
        val total = data.maxOf { it.len }
        val out = FloatArray(total * 2)
        for (d in data) {
            val (pl, pr) = panGains(d.pan)
            val gl = d.volume * pl
            val gr = d.volume * pr
            var idx = Math.floorMod(-d.originT, d.len.toLong()).toInt()
            for (i in 0 until total) {
                val s = d.buf[if (d.reverse) d.len - 1 - idx else idx]
                out[2 * i] += s * gl
                out[2 * i + 1] += s * gr
                if (++idx >= d.len) idx = 0
            }
        }
        var pk = 0f
        for (s in out) pk = max(pk, abs(s))
        if (pk > 0.98f) {
            val k = 0.98f / pk
            for (i in out.indices) out[i] *= k
        }
        return out
    }

    // ------------------------------------------------------------------ thread audio

    /** [input] : n frames mono ; [output] : n frames stéréo entrelacées (2n valeurs). */
    fun process(input: FloatArray, output: FloatArray, n: Int) {
        if (mixL.size < n) {
            mixL = FloatArray(n)
            mixR = FloatArray(n)
        }
        drainCommands()

        var inPk = 0f
        for (i in 0 until n) inPk = max(inPk, abs(input[i]))
        inputPeak = max(inPk, inputPeak * 0.9f)

        val c = cal
        if (c != null) {
            processCalibration(c, input, output, n)
            now += n
            return
        }

        val mixL = mixL
        val mixR = mixR
        java.util.Arrays.fill(mixL, 0, n, 0f)
        java.util.Arrays.fill(mixR, 0, n, 0f)
        val wasRunning = running
        val tau0 = now - tStart
        if (wasRunning) {
            for (tr in tracks) mixTrack(tr, tau0, n)
            for (tr in tracks) capture(tr, input, tau0, n)
        } else {
            for (tr in tracks) tr.peak *= 0.9f
        }

        fx.process(mixL, mixR, n, if (locked) lockedMeasureLen.toDouble() / beats else 0.0)

        if (wasRunning) addClick(tau0, n)
        if (monitor) for (i in 0 until n) {
            mixL[i] += input[i]
            mixR[i] += input[i]
        }

        var outPk = 0f
        for (i in 0 until n) {
            val l = softClip(mixL[i])
            val r = softClip(mixR[i])
            output[2 * i] = l
            output[2 * i + 1] = r
            outPk = max(outPk, max(abs(l), abs(r)))
        }
        outputPeak = max(outPk, outputPeak * 0.9f)

        if (wasRunning) updateStates(tau0 + n)
        now += n
    }

    private fun softClip(x: Float): Float {
        val a = abs(x)
        if (a <= 0.7f) return x
        val y = 0.7f + 0.3f * tanh((a - 0.7f) / 0.3f)
        return if (x < 0) -y else y
    }

    private fun mixTrack(tr: Track, tau0: Long, n: Int) {
        val buf = tr.buf
        val len = tr.len
        if (buf == null || len <= 0) { tr.peak *= 0.9f; return }
        val st = tr.state
        val layer = if (tr.layerOn) tr.layer else null
        val rev = tr.reverse
        // même loi que panGains, sans allocation sur le thread audio
        val panAngle = (tr.pan.coerceIn(-1f, 1f) + 1f) * (PI / 4)
        val volL = tr.volume * (SQRT2 * cos(panAngle)).toFloat()
        val volR = tr.volume * (SQRT2 * sin(panAngle)).toFloat()
        val recTo = tr.recTo
        val playing = st == TrackState.PLAYING || st == TrackState.OVERDUBBING
        val pending = st == TrackState.RECORDING && !tr.stopAfterRec
        var idx = Math.floorMod(tau0 - tr.originT, len.toLong()).toInt()
        val mixL = mixL
        val mixR = mixR
        var gl = tr.gainL
        var gr = tr.gainR
        var pk = 0f
        for (i in 0 until n) {
            val audible = playing || (pending && tau0 + i >= recTo)
            gl += ((if (audible) volL else 0f) - gl) * rampCoef
            gr += ((if (audible) volR else 0f) - gr) * rampCoef
            if (gl > 1e-5f || gr > 1e-5f) {
                val j = if (rev) len - 1 - idx else idx
                var s = buf[j]
                if (layer != null) s += layer[j]
                mixL[i] += s * gl
                mixR[i] += s * gr
                val a = abs(s) * max(gl, gr)
                if (a > pk) pk = a
            }
            if (++idx >= len) idx = 0
        }
        tr.gainL = gl
        tr.gainR = gr
        tr.peak = max(pk, tr.peak * 0.9f)
    }

    private fun capture(tr: Track, input: FloatArray, tau0: Long, n: Int) {
        if (tr.recActive) {
            val buf = tr.buf
            if (buf == null) {
                tr.recActive = false
            } else {
                val base = tau0 - tr.recComp
                val recTo = tr.recTo
                val from = max(0L, tr.recFrom - base).coerceAtMost(n.toLong()).toInt()
                val to = min(n.toLong(), recTo - base).coerceAtLeast(0L).toInt()
                val origin = tr.originT
                for (i in from until to) {
                    val k = base + i - origin
                    if (k < buf.size) buf[k.toInt()] = input[i]
                }
                if (base + n >= recTo) {
                    tr.recActive = false
                    fadeEdges(buf, tr.len)
                    tr.needsTrim = buf.size > tr.len
                } else if (recTo == Long.MAX_VALUE && tau0 + n - origin >= buf.size - n) {
                    closeRec(tr, now + n) // durée maximale atteinte
                }
            }
        }
        if (tr.dubActive) {
            val layer = tr.layer
            val len = tr.len
            if (layer == null || len <= 0 || layer.size < len) {
                tr.dubActive = false
            } else {
                val base = tau0 - tr.dubComp
                val dubFrom = tr.dubFrom
                val dubTo = tr.dubTo
                val from = max(0L, dubFrom - base).coerceAtMost(n.toLong()).toInt()
                val to = min(n.toLong(), dubTo - base).coerceAtLeast(0L).toInt()
                val rev = tr.reverse
                if (from < to) {
                    var idx = Math.floorMod(base + from - tr.originT, len.toLong()).toInt()
                    for (i in from until to) {
                        val tp = base + i
                        val a = tp - dubFrom + 1
                        val b = dubTo - tp
                        val w = if (a < fadeLen || b < fadeLen) min(a, b).toFloat() / fadeLen else 1f
                        layer[if (rev) len - 1 - idx else idx] += input[i] * w
                        if (++idx >= len) idx = 0
                    }
                }
                if (base + n >= dubTo) tr.dubActive = false
            }
        }
    }

    /** Court fondu aux extrémités pour éviter le clic au point de bouclage. */
    private fun fadeEdges(buf: FloatArray, len: Int) {
        val f = min(fadeLen, len / 2)
        for (i in 0 until f) {
            val w = i.toFloat() / f
            buf[i] *= w
            buf[len - 1 - i] *= w
        }
    }

    private fun updateStates(tauEnd: Long) {
        var keep = false
        for (tr in tracks) {
            if (tr.state == TrackState.RECORDING && tr.len > 0 && tauEnd >= tr.recTo) {
                tr.state = if (tr.stopAfterRec) TrackState.STOPPED else TrackState.PLAYING
                tr.stopAfterRec = false
            }
            val st = tr.state
            if (st == TrackState.RECORDING || st == TrackState.PLAYING || st == TrackState.OVERDUBBING ||
                tr.recActive || tr.dubActive || tr.gainL > 1e-4f || tr.gainR > 1e-4f
            ) keep = true
        }
        if (!keep) running = false
    }

    private fun addClick(tau0: Long, n: Int) {
        if (!clickOn && tau0 >= 0) return
        val beatLen = measureLen.toDouble() / beats
        if (beatLen < 1.0) return
        val clickDur = sampleRate * 0.03
        val vol = clickVolume
        val on = clickOn
        for (i in 0 until n) {
            val tau = tau0 + i
            if (!on && tau >= 0) break
            val b = floor(tau / beatLen)
            val off = tau - b * beatLen
            if (off < clickDur) {
                val accent = Math.floorMod(b.toLong(), beats.toLong()) == 0L
                val f = if (accent) 1760.0 else 1175.0
                val env = exp(-off / (sampleRate * 0.006))
                val c = (sin(2 * PI * f * off / sampleRate) * env * vol * (if (accent) 1.0 else 0.7)).toFloat()
                mixL[i] += c
                mixR[i] += c
            }
        }
    }

    // ------------------------------------------------------------------ commandes

    private fun drainCommands() {
        while (true) {
            val c = commands.poll() ?: break
            when (c) {
                is Cmd.StartRec -> startRec(tracks[c.i], c.t, c.buf)
                is Cmd.CloseRec -> {
                    val tr = tracks[c.i]
                    if (tr.state == TrackState.RECORDING && tr.len == 0) closeRec(tr, c.t)
                }
                is Cmd.StartDub -> {
                    val tr = tracks[c.i]
                    if (tr.state == TrackState.PLAYING && tr.len == c.len && running) {
                        tr.buf = c.base
                        tr.layer = c.layer
                        tr.layerOn = true
                        tr.needsTrim = false
                        tr.dubActive = true
                        tr.dubFrom = c.t - tStart
                        tr.dubTo = Long.MAX_VALUE
                        tr.dubComp = latencyFrames
                        tr.state = TrackState.OVERDUBBING
                    }
                }
                is Cmd.EndDub -> {
                    val tr = tracks[c.i]
                    if (tr.state == TrackState.OVERDUBBING) {
                        tr.dubTo = c.t - tStart
                        tr.state = TrackState.PLAYING
                    }
                }
                is Cmd.Play -> play(tracks[c.i], c.t)
                is Cmd.Stop -> stop(tracks[c.i], c.t)
                is Cmd.Clear -> clearTrack(tracks[c.i])
                is Cmd.UndoRedo -> {
                    val tr = tracks[c.i]
                    if (tr.layer != null) {
                        if (tr.state == TrackState.OVERDUBBING) {
                            tr.dubTo = c.t - tStart
                            tr.state = TrackState.PLAYING
                            tr.layerOn = false
                        } else {
                            tr.layerOn = !tr.layerOn
                        }
                    }
                }
                is Cmd.StopAll -> for (tr in tracks) stop(tr, c.t)
                is Cmd.StartAll -> for (tr in tracks) play(tr, c.t)
                is Cmd.SwapBase -> {
                    val tr = tracks[c.i]
                    if (tr.buf === c.old && !tr.recActive) tr.buf = c.new
                }
                is Cmd.Load -> {
                    running = false
                    for (tr in tracks) clearTrack(tr)
                    var any = false
                    c.data.forEachIndexed { i, d ->
                        if (d != null && i < tracks.size) {
                            val tr = tracks[i]
                            tr.buf = d.buf
                            tr.len = d.len
                            tr.originT = d.originT
                            tr.volume = d.volume
                            tr.pan = d.pan
                            tr.reverse = d.reverse
                            tr.state = TrackState.STOPPED
                            any = true
                        }
                    }
                    if (any) {
                        beats = c.beats
                        bpm = c.bpm
                        lockedMeasureLen = c.measureLen
                        loopLen = c.loopLen
                        locked = true
                    }
                }
                is Cmd.Calibrate -> if (!running) cal = Cal(c.buf) else calState = CalState.FAILED
            }
        }
    }

    private fun startRec(tr: Track, t: Long, buf: FloatArray) {
        if (tr.state != TrackState.EMPTY) return
        val lat = latencyFrames
        if (!running) {
            running = true
            if (countIn) {
                // une mesure de décompte, l'enregistrement démarre au transport 0
                tStart = t + measureLen
                tr.guided = true
                tr.recComp = lat
            } else {
                tStart = t
                tr.guided = clickOn
                // sans repère sonore, la référence est l'appui lui-même : seule la latence d'entrée compte
                tr.recComp = if (clickOn) lat else lat / 2
            }
            tr.originT = 0
        } else {
            tr.originT = t - tStart
            tr.guided = true
            tr.recComp = lat
        }
        tr.buf = buf
        tr.layer = null
        tr.layerOn = false
        tr.len = 0
        tr.reverse = false
        tr.gainL = 0f
        tr.gainR = 0f
        tr.needsTrim = false
        tr.stopAfterRec = false
        tr.dubActive = false
        tr.recFrom = tr.originT
        tr.recTo = Long.MAX_VALUE
        tr.recActive = true
        tr.state = TrackState.RECORDING
    }

    /** Fixe la longueur de la boucle à la fin du premier enregistrement d'une piste. */
    private fun closeRec(tr: Track, t: Long) {
        val buf = tr.buf ?: return
        val tau = t - tStart
        if (tau <= tr.originT) { // encore dans le décompte : on annule
            clearTrack(tr)
            return
        }
        val dur = tau - tr.originT
        val maxLen = buf.size
        var len: Int
        if (!locked) {
            val b = beats
            if (tr.guided) {
                val q = measureLen
                var k = max(1, (dur.toDouble() / q).roundToInt())
                while (k > 1 && k.toLong() * q > maxLen) k--
                len = min(k.toLong() * q, maxLen.toLong()).toInt()
                lockedMeasureLen = q
            } else {
                len = dur.coerceIn((sampleRate / 10).toLong(), maxLen.toLong()).toInt()
                // tempo déduit de la boucle : on cherche un tempo plausible (70–140 BPM)
                var meas = len.toDouble()
                var shift = 0 // boucle = 2^shift mesures
                while (60.0 * sampleRate * b / meas < 70) { meas /= 2; shift++ }
                while (60.0 * sampleRate * b / meas >= 140) { meas *= 2; shift-- }
                if (shift > 0) {
                    val m = len shr shift
                    len = m shl shift // mesure entière, pour éviter toute dérive
                    lockedMeasureLen = m
                } else {
                    lockedMeasureLen = min(len.toLong() shl -shift, Int.MAX_VALUE.toLong()).toInt()
                }
            }
            bpm = (60.0 * sampleRate * b / lockedMeasureLen).toFloat()
            loopLen = len
            locked = true
        } else {
            val q = when (quantize) {
                Quantize.OFF -> 0
                Quantize.MEASURE -> lockedMeasureLen
                Quantize.LOOP -> if (loopLen > 0) loopLen else lockedMeasureLen
            }
            if (q <= 0 || q > maxLen) {
                len = dur.coerceIn((sampleRate / 10).toLong(), maxLen.toLong()).toInt()
            } else {
                var k = max(1, (dur.toDouble() / q).roundToInt())
                while (k > 1 && k.toLong() * q > maxLen) k--
                len = k * q
            }
            if (loopLen == 0) loopLen = len
        }
        tr.len = len
        tr.recTo = tr.originT + len
    }

    private fun play(tr: Track, t: Long) {
        if (tr.state != TrackState.STOPPED || tr.len <= 0) return
        if (!running) {
            running = true
            tStart = t
        }
        tr.state = TrackState.PLAYING
    }

    private fun stop(tr: Track, t: Long) {
        when (tr.state) {
            TrackState.RECORDING -> {
                if (tr.len == 0) closeRec(tr, t)
                if (tr.state == TrackState.RECORDING) tr.stopAfterRec = true
            }
            TrackState.OVERDUBBING -> {
                tr.dubTo = t - tStart
                tr.state = TrackState.STOPPED
            }
            TrackState.PLAYING -> tr.state = TrackState.STOPPED
            else -> {}
        }
    }

    private fun clearTrack(tr: Track) {
        tr.state = TrackState.EMPTY
        tr.buf = null
        tr.layer = null
        tr.layerOn = false
        tr.len = 0
        tr.originT = 0
        tr.reverse = false
        tr.gainL = 0f
        tr.gainR = 0f
        tr.recActive = false
        tr.dubActive = false
        tr.stopAfterRec = false
        tr.needsTrim = false
        tr.recTo = Long.MAX_VALUE
        if (tracks.all { it.state == TrackState.EMPTY }) {
            locked = false
            loopLen = 0
            running = false
        }
    }

    // ------------------------------------------------------------------ calibration

    private class Cal(val buf: FloatArray) { var pos = 0 }

    private val calPeriod = (sampleRate * 0.4).toInt()

    private fun processCalibration(c: Cal, input: FloatArray, output: FloatArray, n: Int) {
        val burst = sampleRate / 400 // 2,5 ms
        for (i in 0 until n) {
            val p = c.pos + i
            if (p < c.buf.size) c.buf[p] = input[i]
            val off = p % calPeriod
            val s = if (p < c.buf.size && off < burst) {
                (sin(2 * PI * 2000.0 * off / sampleRate) * 0.9 * sin(PI * off / burst)).toFloat()
            } else 0f
            output[2 * i] = s
            output[2 * i + 1] = s
        }
        c.pos += n
        if (c.pos >= c.buf.size + calPeriod / 2) {
            val r = analyzeCalibration(c.buf)
            if (r >= 0) {
                latencyFrames = r
                calState = CalState.OK
            } else calState = CalState.FAILED
            cal = null
        }
    }

    private fun analyzeCalibration(buf: FloatArray): Int {
        val lats = ArrayList<Int>()
        for (k in 1 until CAL_CLICKS) { // le premier clic sert d'amorce
            val start = k * calPeriod
            var m = 0f
            for (i in start until start + calPeriod) m = max(m, abs(buf[i]))
            if (m < 0.01f) continue
            for (i in start until start + calPeriod) {
                if (abs(buf[i]) >= 0.5f * m) { lats.add(i - start); break }
            }
        }
        if (lats.size < 3) return -1
        lats.sort()
        val med = lats[lats.size / 2]
        val tol = sampleRate / 200 // ±5 ms
        if (lats.count { abs(it - med) <= tol } < 3) return -1
        return med
    }

    companion object {
        const val MAX_SECONDS = 120
        const val CAL_CLICKS = 7
    }
}

/** Effets appliqués au mix stéréo des boucles (pas au métronome). */
class MasterFx(private val sr: Int) {
    @Volatile var filterOn = false
    @Volatile var filterAmt = 0.4f
    @Volatile var delayOn = false
    @Volatile var delayAmt = 0.4f
    @Volatile var lofiOn = false
    @Volatile var lofiAmt = 0.5f

    private val left = Chan()
    private val right = Chan()

    fun process(l: FloatArray, r: FloatArray, n: Int, beatLen: Double) {
        left.process(l, n, beatLen)
        right.process(r, n, beatLen)
    }

    /** État des effets pour un canal ; les réglages sont communs aux deux. */
    private inner class Chan {
        private var ic1 = 0f
        private var ic2 = 0f
        private val dline = FloatArray(sr * 2)
        private var dpos = 0
        private var dtail = 0
        private var hold = 0f
        private var holdCount = 0

        fun process(buf: FloatArray, n: Int, beatLen: Double) {
            if (lofiOn) {
                val amt = lofiAmt
                val step = 1 + (amt * 20).toInt()
                val levels = Math.pow(2.0, 12.0 - 8.0 * amt).toFloat()
                for (i in 0 until n) {
                    if (holdCount <= 0) {
                        hold = (buf[i] * levels).roundToLong() / levels
                        holdCount = step
                    }
                    holdCount--
                    buf[i] = hold
                }
            }
            if (filterOn) {
                val fc = min(150.0 * Math.pow(100.0, filterAmt.toDouble()), sr * 0.45)
                val g = Math.tan(PI * fc / sr).toFloat()
                val k = 0.6f
                val a1 = 1f / (1f + g * (g + k))
                val a2 = g * a1
                val a3 = g * a2
                for (i in 0 until n) {
                    val v3 = buf[i] - ic2
                    val v1 = a1 * ic1 + a2 * v3
                    val v2 = ic2 + a2 * ic1 + a3 * v3
                    ic1 = 2 * v1 - ic1
                    ic2 = 2 * v2 - ic2
                    buf[i] = v2
                }
            } else {
                ic1 = 0f; ic2 = 0f
            }
            val on = delayOn
            if (on) dtail = dline.size * 4
            if (on || dtail > 0) {
                val amt = delayAmt
                val time = (if (beatLen > 0) 0.75 * beatLen else 0.375 * sr).toInt().coerceIn(sr / 50, dline.size - 1)
                val fb = 0.25f + 0.55f * amt
                val wet = 0.25f + 0.5f * amt
                val size = dline.size
                for (i in 0 until n) {
                    var r = dpos - time
                    if (r < 0) r += size
                    val d = dline[r]
                    dline[dpos] = (if (on) buf[i] else 0f) + d * fb
                    buf[i] += d * wet
                    if (++dpos >= size) dpos = 0
                }
                if (!on) dtail -= n
            }
        }
    }
}

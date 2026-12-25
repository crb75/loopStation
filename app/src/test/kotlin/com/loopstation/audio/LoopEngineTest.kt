package com.loopstation.audio

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test

class LoopEngineTest {
    private val sr = 48000
    private val block = 64

    private class Rig(val e: LoopEngine, val block: Int) {
        val input = FloatArray(block)
        val output = FloatArray(block * 2)
        /** Canal gauche et canal droit de la sortie. */
        val out = ArrayList<Float>()
        val outR = ArrayList<Float>()
        /** Avance de [frames] en appelant [gen] pour chaque frame d'entrée (index = instant d'arrivée). */
        fun run(frames: Int, gen: (Long) -> Float = { 0f }) {
            var left = frames
            while (left > 0) {
                val t0 = e.now
                for (i in 0 until block) input[i] = gen(t0 + i)
                e.process(input, output, block)
                for (i in 0 until block) { out.add(output[2 * i]); outR.add(output[2 * i + 1]) }
                left -= block
            }
        }
    }

    private fun engine(latency: Int = 0) = LoopEngine(sr, 3).apply {
        latencyFrames = latency
        clickOn = false
        countIn = false
    }

    private fun ramp(a: Long) = ((a % 1000) / 2000f) + 0.1f

    @Test
    fun freeRecordingDefinesLoopAndPlaysBack() {
        val e = engine()
        val r = Rig(e, block)
        r.run(640)
        e.pressMain(0)
        val len = 96000 // 2 s → 120 BPM, 1 mesure
        r.run(len) { ramp(it) }
        assertEquals(TrackState.RECORDING, e.tracks[0].state)
        e.pressMain(0)
        r.run(block)
        val tr = e.tracks[0]
        assertEquals(TrackState.PLAYING, tr.state)
        assertEquals(len, tr.len)
        assertTrue(e.locked)
        assertEquals(120f, e.bpm, 0.01f)
        assertEquals(len, e.measureLen)
        // contenu : entrée arrivée à partir de l'appui (latence 0), hors fondus de bord
        val buf = tr.buf!!
        for (k in 1000 until len - 1000 step 777) assertEquals(ramp(640L + k), buf[k], 1e-6f)
        // lecture : après un cycle complet le gain est établi, la sortie suit le tampon
        r.out.clear()
        val startTau = e.transport
        r.run(len)
        for (i in 5000 until len - 5000 step 911) {
            val idx = Math.floorMod(startTau + i, len.toLong()).toInt()
            assertEquals(buf[idx] * tr.volume, r.out[i], 1e-3f)
        }
    }

    @Test
    fun overdubIsLatencyCompensatedAndUndoable() {
        val lat = 4800
        val e = engine(lat)
        val r = Rig(e, block)
        e.pressMain(0)
        r.run(48000)
        e.pressMain(0)
        r.run(block * 4)
        val tr = e.tracks[0]
        val len = tr.len
        assertEquals(48000, len)
        e.pressMain(0) // overdub
        r.run(block)
        assertEquals(TrackState.OVERDUBBING, tr.state)
        // une impulsion arrive au micro à l'instant a : elle a été jouée en entendant transport = a - latence
        val a = e.now + 20000
        r.run(40000) { if (it == a) 1f else 0f }
        e.pressMain(0)
        r.run(lat + block * 2)
        assertEquals(TrackState.PLAYING, tr.state)
        val layer = tr.layer!!
        val expected = Math.floorMod(a - lat - e.tStart - tr.originT, len.toLong()).toInt()
        assertEquals(1f, layer[expected], 1e-6f)
        assertEquals(1, layer.count { it != 0f })
        assertTrue(tr.layerOn)
        e.undoRedo(0); r.run(block)
        assertFalse(tr.layerOn)
        e.undoRedo(0); r.run(block)
        assertTrue(tr.layerOn)
        // un nouvel overdub fusionne le précédent dans la base
        e.pressMain(0); r.run(block)
        assertEquals(1f, tr.buf!![expected], 1e-6f)
        assertEquals(0f, tr.layer!![expected], 0f)
    }

    @Test
    fun secondTrackIsQuantizedToMeasuresAndStaysInPhase() {
        val e = engine()
        val r = Rig(e, block)
        e.pressMain(0)
        r.run(96000)
        e.pressMain(0)
        r.run(6400)
        // piste 2 : démarre en cours de boucle, arrêt demandé après ~1,8 mesure → 2 mesures
        e.pressMain(1)
        val origin = e.transport
        r.run(172800) { ramp(it) }
        e.pressMain(1)
        r.run(block)
        val t2 = e.tracks[1]
        assertEquals(192000, t2.len)
        assertEquals(TrackState.RECORDING, t2.state) // continue jusqu'à la fin de la mesure
        r.run(192000 - 172800) { ramp(it) }
        assertEquals(TrackState.PLAYING, t2.state)
        assertEquals(origin, t2.originT)
        val buf = t2.buf!!
        // index k ↔ transport origin + k ↔ arrivée tStart + origin + k
        for (k in 2000 until 190000 step 4999) assertEquals(ramp(e.tStart + origin + k), buf[k], 1e-6f)
        // tampon réduit à la longueur utile
        e.maintenance(); r.run(block)
        assertEquals(192000, t2.buf!!.size)
    }

    @Test
    fun countInAndClickQuantizeFirstLoop() {
        val e = engine()
        e.countIn = true
        e.bpm = 100f
        val measure = e.measureLen // 115200
        val r = Rig(e, block)
        e.pressMain(0)
        r.run(block)
        assertTrue(e.transport < 0)
        r.run(measure / 2)
        assertTrue(r.out.any { it != 0f }) // clics du décompte
        r.run(measure / 2 + (measure * 0.9).toInt())
        e.pressMain(0)
        r.run(measure / 5)
        val tr = e.tracks[0]
        assertEquals(measure, tr.len)
        assertEquals(TrackState.PLAYING, tr.state)
        assertEquals(100f, e.bpm, 0.01f)
    }

    @Test
    fun panMovesTrackBetweenChannels() {
        val e = engine()
        val r = Rig(e, block)
        e.pressMain(0); r.run(48000) { 0.25f }; e.pressMain(0); r.run(block)
        val tr = e.tracks[0]
        tr.volume = 1f
        fun settle() { r.run(9600); r.out.clear(); r.outR.clear(); r.run(4800) }
        // centre : même niveau des deux côtés, gain unitaire
        settle()
        assertEquals(0.25f, r.out[2400], 1e-3f)
        assertEquals(0.25f, r.outR[2400], 1e-3f)
        tr.pan = -1f
        settle()
        assertEquals(0.25f * 1.41421f, r.out[2400], 1e-3f)
        assertEquals(0f, r.outR[2400], 1e-4f)
        tr.pan = 1f
        settle()
        assertEquals(0f, r.out[2400], 1e-4f)
        assertEquals(0.25f * 1.41421f, r.outR[2400], 1e-3f)
        // le mixage hors-ligne est stéréo et suit le panoramique
        val mix = e.renderMix()!!
        assertEquals(tr.len * 2, mix.size)
        assertEquals(0f, mix[2 * 24000], 1e-4f)
        assertTrue(mix[2 * 24000 + 1] > 0.3f)
    }

    @Test
    fun stopAllClearAndRestart() {
        val e = engine()
        val r = Rig(e, block)
        e.pressMain(0); r.run(48000) { 0.5f }; e.pressMain(0); r.run(block)
        e.allStartStop(); r.run(4800)
        assertEquals(TrackState.STOPPED, e.tracks[0].state)
        assertFalse(e.running)
        r.out.clear(); r.run(640)
        assertTrue(r.out.all { it == 0f })
        e.allStartStop(); r.run(4800)
        assertEquals(TrackState.PLAYING, e.tracks[0].state)
        assertTrue(r.out.takeLast(100).all { it > 0.3f })
        assertNotNull(e.renderMix())
        e.clear(0); r.run(block)
        assertFalse(e.locked)
        assertEquals(TrackState.EMPTY, e.tracks[0].state)
    }
}

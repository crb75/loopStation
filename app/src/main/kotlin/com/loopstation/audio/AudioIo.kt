package com.loopstation.audio

import android.annotation.SuppressLint
import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import android.os.Build
import android.os.Process
import kotlin.math.max

/** Relie le micro et la sortie du téléphone au [LoopEngine] sur un thread temps réel. */
class AudioIo(private val context: Context, private val engine: LoopEngine) {

    @Volatile private var thread: Thread? = null
    @Volatile private var stopRequested = false
    @Volatile var error: String? = null
        private set

    val isRunning: Boolean get() = thread != null

    fun start() {
        if (thread != null) return
        stopRequested = false
        error = null
        thread = Thread({ run() }, "LoopAudio").also { it.start() }
    }

    fun stop() {
        val t = thread ?: return
        stopRequested = true
        t.join(1500)
        thread = null
    }

    @SuppressLint("MissingPermission")
    private fun run() {
        Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_AUDIO)
        val sr = engine.sampleRate
        val block = burstSize(context)
        var record: AudioRecord? = null
        var track: AudioTrack? = null
        try {
            val minIn = AudioRecord.getMinBufferSize(sr, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_FLOAT)
            val minOut = AudioTrack.getMinBufferSize(sr, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_FLOAT)
            if (minIn <= 0 || minOut <= 0) throw IllegalStateException("format audio non pris en charge")

            val source = if (Build.VERSION.SDK_INT >= 29) MediaRecorder.AudioSource.VOICE_PERFORMANCE
            else MediaRecorder.AudioSource.VOICE_RECOGNITION
            val format = AudioFormat.Builder()
                .setSampleRate(sr)
                .setEncoding(AudioFormat.ENCODING_PCM_FLOAT)
            record = AudioRecord.Builder()
                .setAudioSource(source)
                .setAudioFormat(format.setChannelMask(AudioFormat.CHANNEL_IN_MONO).build())
                .setBufferSizeInBytes(max(minIn, block * 4 * 2))
                .build()
            track = AudioTrack.Builder()
                .setAudioAttributes(
                    AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_MEDIA)
                        .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                        .build()
                )
                .setAudioFormat(
                    AudioFormat.Builder().setSampleRate(sr).setEncoding(AudioFormat.ENCODING_PCM_FLOAT)
                        .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build()
                )
                .setBufferSizeInBytes(max(minOut, block * 2 * 4 * 2))
                .setTransferMode(AudioTrack.MODE_STREAM)
                .setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
                .build()
            if (record.state != AudioRecord.STATE_INITIALIZED || track.state != AudioTrack.STATE_INITIALIZED) {
                throw IllegalStateException("initialisation audio impossible")
            }

            val input = FloatArray(block)
            val output = FloatArray(block * 2) // stéréo entrelacée
            record.startRecording()
            track.play()
            while (!stopRequested) {
                val r = record.read(input, 0, block, AudioRecord.READ_BLOCKING)
                if (r < 0) throw IllegalStateException("lecture micro : erreur $r")
                if (r == 0) continue
                engine.process(input, output, r)
                val w = track.write(output, 0, r * 2, AudioTrack.WRITE_BLOCKING)
                if (w < 0) throw IllegalStateException("sortie audio : erreur $w")
            }
        } catch (e: Exception) {
            error = e.message ?: e.javaClass.simpleName
        } finally {
            try { record?.stop() } catch (_: Exception) {}
            record?.release()
            try { track?.stop() } catch (_: Exception) {}
            track?.release()
            if (!stopRequested) thread = null
        }
    }

    companion object {
        fun nativeSampleRate(context: Context): Int {
            val am = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
            return am.getProperty(AudioManager.PROPERTY_OUTPUT_SAMPLE_RATE)?.toIntOrNull()?.takeIf { it in 8000..96000 }
                ?: 48000
        }

        fun burstSize(context: Context): Int {
            val am = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
            val b = am.getProperty(AudioManager.PROPERTY_OUTPUT_FRAMES_PER_BUFFER)?.toIntOrNull() ?: 256
            return b.coerceIn(64, 1024)
        }
    }
}

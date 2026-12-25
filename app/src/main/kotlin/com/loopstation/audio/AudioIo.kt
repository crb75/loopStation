package com.loopstation.audio

import android.content.Context
import android.media.AudioManager
import android.os.Build

/** Ouvre et ferme les flux audio natifs (Oboe) qui alimentent le [LoopEngine]. */
class AudioIo(private val engine: LoopEngine) {

    private var wanted = false
    private var started = false

    @Volatile var error: String? = null
        private set

    /** Flux ouvert, sous la forme « API|fréquence|rafale|exclusif(0/1)|décrochages » ; vide si aucun. */
    val info: String get() = NativeBridge.audioInfo(engine.handle)

    @Synchronized
    fun start() {
        wanted = true
        if (started) return
        error = NativeBridge.startAudio(engine.handle, inputPreset)
        started = error == null
    }

    @Synchronized
    fun stop() {
        wanted = false
        if (started) NativeBridge.stopAudio(engine.handle)
        started = false
    }

    /** Rouvre les flux s'ils ont été perdus (changement de périphérique audio). À appeler périodiquement. */
    @Synchronized
    fun restartIfNeeded() {
        if (!wanted || NativeBridge.get(engine.handle, NativeBridge.NEEDS_RESTART, -1) == 0.0) return
        NativeBridge.stopAudio(engine.handle)
        started = false
        start()
    }

    // Préréglages d'entrée Oboe : VoicePerformance (10, Android 10+) est prévu pour le jeu en direct,
    // VoiceRecognition (6) évite au moins le contrôle automatique de gain.
    private val inputPreset: Int get() = if (Build.VERSION.SDK_INT >= 29) 10 else 6

    companion object {
        fun nativeSampleRate(context: Context): Int {
            val am = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
            return am.getProperty(AudioManager.PROPERTY_OUTPUT_SAMPLE_RATE)?.toIntOrNull()?.takeIf { it in 8000..96000 }
                ?: 48000
        }
    }
}

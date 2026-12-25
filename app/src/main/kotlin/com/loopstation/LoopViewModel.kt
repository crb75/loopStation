package com.loopstation

import android.app.Application
import android.content.Context
import android.net.Uri
import android.os.SystemClock
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.loopstation.audio.AudioIo
import com.loopstation.audio.LoopEngine
import com.loopstation.audio.Quantize
import com.loopstation.data.AudioImport
import com.loopstation.data.Storage
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class LoopViewModel(app: Application) : AndroidViewModel(app) {

    val engine = LoopEngine.get(AudioIo.nativeSampleRate(app))
    val io = AudioIo(engine)
    private val storage = Storage(app)
    private val prefs = app.getSharedPreferences("loopstation", Context.MODE_PRIVATE)

    var message by mutableStateOf<String?>(null)
    var sessions by mutableStateOf<List<String>>(emptyList())
        private set
    var busy by mutableStateOf(false)
        private set

    /** Étirer les fichiers importés pour les caler sur le tempo. */
    var stretchImport by mutableStateOf(prefs.getBoolean("stretchImport", true))
        private set

    fun updateStretchImport(on: Boolean) {
        stretchImport = on
        prefs.edit().putBoolean("stretchImport", on).apply()
    }

    private val taps = ArrayList<Long>()

    init {
        engine.latencyFrames = prefs.getInt("latencyMs", 100) * engine.sampleRate / 1000
        engine.clickOn = prefs.getBoolean("click", false)
        engine.countIn = prefs.getBoolean("countIn", false)
        engine.clickVolume = prefs.getFloat("clickVolume", 0.6f)
        engine.quantize = Quantize.entries[prefs.getInt("quantize", Quantize.MEASURE.ordinal).coerceIn(0, 2)]
        engine.bpm = prefs.getFloat("bpm", 120f)
        engine.beats = prefs.getInt("beats", 4)
        viewModelScope.launch(Dispatchers.Default) {
            while (true) {
                delay(500)
                engine.maintenance()
                io.restartIfNeeded()
            }
        }
    }

    val latencyMs: Int get() = engine.latencyFrames * 1000 / engine.sampleRate

    fun setLatencyMs(ms: Int) {
        engine.latencyFrames = ms * engine.sampleRate / 1000
        prefs.edit().putInt("latencyMs", ms).apply()
    }

    fun saveLatency() = prefs.edit().putInt("latencyMs", latencyMs).apply()

    fun savePrefs() {
        prefs.edit()
            .putBoolean("click", engine.clickOn)
            .putBoolean("countIn", engine.countIn)
            .putFloat("clickVolume", engine.clickVolume)
            .putInt("quantize", engine.quantize.ordinal)
            .putFloat("bpm", engine.bpm)
            .putInt("beats", engine.beats)
            .apply()
    }

    fun pressMain(i: Int) {
        if (!engine.pressMain(i)) message = "Mémoire insuffisante"
    }

    fun setBpm(bpm: Float) {
        if (engine.locked) return
        engine.bpm = bpm.coerceIn(40f, 240f)
        savePrefs()
    }

    fun tapTempo() {
        if (engine.locked) return
        val t = SystemClock.elapsedRealtime()
        if (taps.isNotEmpty() && t - taps.last() > 2000) taps.clear()
        taps.add(t)
        if (taps.size > 5) taps.removeAt(0)
        if (taps.size >= 2) {
            val avg = (taps.last() - taps.first()).toFloat() / (taps.size - 1)
            setBpm(Math.round(60000f / avg).toFloat())
        }
    }

    fun refreshSessions() {
        viewModelScope.launch { sessions = withContext(Dispatchers.IO) { storage.listSessions() } }
    }

    private fun background(work: () -> String?) {
        if (busy) return
        busy = true
        viewModelScope.launch {
            val msg = withContext(Dispatchers.IO) {
                try { work() } catch (e: Exception) { "Erreur : ${e.message ?: e.javaClass.simpleName}" } catch (e: OutOfMemoryError) { "Mémoire insuffisante" }
            }
            busy = false
            if (msg != null) message = msg
            sessions = withContext(Dispatchers.IO) { storage.listSessions() }
        }
    }

    fun saveSession(name: String) = background {
        if (storage.save(name, engine)) "Mémoire « ${name.trim()} » enregistrée" else "Rien à enregistrer"
    }

    fun loadSession(name: String) = background { storage.load(name, engine) ?: "Mémoire « $name » chargée" }

    fun deleteSession(name: String) = background { storage.delete(name); null }

    fun exportWav() = background {
        storage.exportWav(engine)?.let { "Mix exporté : $it" } ?: "Rien à exporter"
    }

    /** Décode un fichier audio choisi par l'utilisateur et le place dans la piste [track]. */
    fun importAudio(track: Int, uri: Uri) = background {
        val audio = AudioImport.decode(getApplication(), uri, engine.sampleRate, LoopEngine.MAX_SECONDS)
        val ratio = engine.importTrack(track, audio.samples, stretchImport)
        if (ratio == 0f) return@background "Import impossible : la piste ${track + 1} n'est pas vide"
        // rapport de durée → variation de vitesse, plus parlante pour un musicien
        val speed = (1f / ratio - 1f) * 100f
        buildString {
            append("Fichier importé dans la piste ${track + 1}")
            if (speed >= 0.5f) append(", accéléré de ${Math.round(speed)} %")
            if (speed <= -0.5f) append(", ralenti de ${Math.round(-speed)} %")
            if (audio.truncated) append(", coupé à 2 minutes")
        }
    }

    override fun onCleared() {
        io.stop()
    }
}

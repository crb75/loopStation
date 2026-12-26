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
import com.loopstation.audio.TrackState
import com.loopstation.data.AudioImport
import com.loopstation.data.Storage
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.Locale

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

    /** Mode multi-pistes : montre la seconde banque (pistes 6 à 10). */
    var multiTrack by mutableStateOf(prefs.getBoolean("multiTrack", false))
        private set

    /** Vrai si une piste de la seconde banque contient quelque chose. */
    fun upperTracksUsed(): Boolean =
        engine.tracks.drop(LoopEngine.BANK_SIZE).any { it.state != TrackState.EMPTY }

    fun updateMultiTrack(on: Boolean) {
        if (!on && upperTracksUsed()) {
            // sinon des pistes continueraient de jouer sans qu'on puisse les voir ni les arrêter une à une
            message = S.clearUpperTracksFirst
            return
        }
        multiTrack = on
        prefs.edit().putBoolean("multiTrack", on).apply()
    }

    /** Langue de l'interface ; par défaut celle du téléphone si c'est le français, sinon l'anglais. */
    var language by mutableStateOf(
        prefs.getString("lang", null)?.let { saved -> Lang.entries.firstOrNull { it.name == saved } }
            ?: if (Locale.getDefault().language == "fr") Lang.FR else Lang.EN
    )
        private set

    fun updateLanguage(lang: Lang) {
        language = lang
        I18n.lang = lang
        prefs.edit().putString("lang", lang.name).apply()
    }

    private val taps = ArrayList<Long>()

    init {
        I18n.lang = language
        engine.latencyFrames = prefs.getInt("latencyMs", 100) * engine.sampleRate / 1000
        engine.clickOn = prefs.getBoolean("click", false)
        engine.countIn = prefs.getBoolean("countIn", false)
        engine.clickVolume = prefs.getFloat("clickVolume", 0.6f)
        engine.reverbSize = prefs.getFloat("reverbSize", 0.5f)
        engine.reverbSeconds = prefs.getFloat("reverbSeconds", 1.2f)
        engine.limiterOn = prefs.getBoolean("limiter", true)
        engine.limiterCeiling = prefs.getFloat("limiterCeiling", -1f)
        engine.limiterRelease = prefs.getFloat("limiterRelease", 150f)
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
            .putFloat("reverbSize", engine.reverbSize)
            .putFloat("reverbSeconds", engine.reverbSeconds)
            .putBoolean("limiter", engine.limiterOn)
            .putFloat("limiterCeiling", engine.limiterCeiling)
            .putFloat("limiterRelease", engine.limiterRelease)
            .putInt("quantize", engine.quantize.ordinal)
            .putFloat("bpm", engine.bpm)
            .putInt("beats", engine.beats)
            .apply()
    }

    fun pressMain(i: Int) {
        if (!engine.pressMain(i)) message = S.outOfMemory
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
                try {
                    work()
                } catch (e: Exception) {
                    S.error(e.message ?: e.javaClass.simpleName)
                } catch (e: OutOfMemoryError) {
                    S.outOfMemory
                }
            }
            busy = false
            if (msg != null) message = msg
            sessions = withContext(Dispatchers.IO) { storage.listSessions() }
        }
    }

    fun saveSession(name: String) = background {
        if (storage.save(name, engine)) S.memorySaved(name.trim()) else S.nothingToSave
    }

    fun loadSession(name: String) = background { storage.load(name, engine) ?: S.memoryLoaded(name) }

    fun deleteSession(name: String) = background { storage.delete(name); null }

    fun exportWav() = background {
        storage.exportWav(engine)?.let { S.mixExported(it) } ?: S.nothingToExport
    }

    /** Exporte chaque piste non vide dans son propre fichier WAV. */
    fun exportStems() = background {
        val files = storage.exportStems(engine)
        when (files.size) {
            0 -> S.nothingToExport
            1 -> S.oneTrackExported(files[0])
            else -> S.tracksExported(files.size, files[0].substringBeforeLast('/'))
        }
    }

    /** Applique une hauteur (demi-tons) et un tempo (%) à une piste ; le calcul prend une seconde ou deux. */
    fun transformTrack(track: Int, semitones: Int, tempoPercent: Int) = background {
        when (engine.transformTrack(track, semitones, tempoPercent)) {
            0 -> S.trackTransformed(track + 1)
            1 -> S.transformRefused(track + 1)
            2 -> S.transformTooLong
            else -> S.outOfMemory
        }
    }

    /** Fichier décodé en attente de découpe : l'utilisateur choisit le segment à garder. */
    class PendingImport(
        val track: Int, val samples: FloatArray, val truncated: Boolean,
        /** Tempo détecté sur l'ensemble du fichier, 0 s'il n'a pas de pulsation nette. */
        val bpm: Float,
    )

    var pendingImport by mutableStateOf<PendingImport?>(null)
        private set

    /** Décode un fichier audio choisi par l'utilisateur, puis ouvre l'écran de découpe pour la piste [track]. */
    fun importAudio(track: Int, uri: Uri) = background {
        val audio = AudioImport.decode(getApplication(), uri, engine.sampleRate, IMPORT_MAX_SECONDS)
        pendingImport = PendingImport(track, audio.samples, audio.truncated, engine.detectTempo(audio.samples))
        null
    }

    /** Joue en boucle le segment [start, end) du fichier en attente. */
    fun previewImport(start: Int, end: Int) {
        val p = pendingImport ?: return
        if (end > start) engine.previewStart(p.samples, start, end - start)
    }

    fun stopPreview() = engine.previewStop()

    fun cancelImport() {
        engine.previewStop()
        pendingImport = null
    }

    /** Place le segment [start, end) du fichier en attente dans sa piste. */
    fun confirmImport(start: Int, end: Int) {
        val p = pendingImport ?: return
        engine.previewStop()
        pendingImport = null
        val track = p.track
        background {
            val ratio = engine.importTrack(track, p.samples.copyOfRange(start, end), stretchImport, p.bpm)
            if (ratio == 0f) return@background S.importImpossible(track + 1)
            // rapport de durée → variation de vitesse, plus parlante pour un musicien
            val speed = (1f / ratio - 1f) * 100f
            buildString {
                append(S.segmentImported(track + 1))
                if (speed >= 0.5f) append(S.faster(Math.round(speed)))
                if (speed <= -0.5f) append(S.slower(Math.round(-speed)))
            }
        }
    }

    override fun onCleared() {
        io.stop()
    }

    companion object {
        /** Durée de fichier décodée pour la découpe ; au-delà, la mémoire nécessaire devient déraisonnable. */
        const val IMPORT_MAX_SECONDS = 300
    }
}

package com.loopstation.data

import android.content.ContentValues
import android.content.Context
import android.os.Build
import android.os.Environment
import android.provider.MediaStore
import com.loopstation.S
import com.loopstation.audio.LoopEngine
import com.loopstation.audio.TrackData
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.OutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** Mémoires (sessions sauvegardées dans le stockage privé) et export WAV. */
class Storage(private val context: Context) {

    private val root: File get() = File(context.filesDir, "sessions").apply { mkdirs() }

    fun listSessions(): List<String> =
        root.listFiles { f -> f.isDirectory && File(f, "meta.json").exists() }
            ?.sortedByDescending { it.lastModified() }?.map { it.name } ?: emptyList()

    private fun safeName(name: String) = name.trim().replace(Regex("[^\\p{L}\\p{N} _-]"), "_").take(40)

    fun save(name: String, engine: LoopEngine): Boolean {
        val data = engine.snapshotTracks()
        if (data.all { it == null }) return false
        val dir = File(root, safeName(name).ifEmpty { return false })
        dir.deleteRecursively()
        dir.mkdirs()
        val arr = JSONArray()
        data.forEachIndexed { i, d ->
            if (d == null) { arr.put(JSONObject.NULL); return@forEachIndexed }
            val bytes = ByteBuffer.allocate(d.len * 4).order(ByteOrder.LITTLE_ENDIAN)
            bytes.asFloatBuffer().put(d.buf, 0, d.len)
            File(dir, "track$i.f32").writeBytes(bytes.array())
            arr.put(
                JSONObject().put("len", d.len).put("origin", d.originT)
                    .put("volume", d.volume.toDouble()).put("reverse", d.reverse).put("pan", d.pan.toDouble()).put("reverb", d.reverb.toDouble())
                    .put("eqLow", d.eqLow.toDouble()).put("eqMid", d.eqMid.toDouble()).put("eqHigh", d.eqHigh.toDouble())
                    .put("eqLowHz", d.eqLowHz.toDouble()).put("eqMidHz", d.eqMidHz.toDouble()).put("eqHighHz", d.eqHighHz.toDouble())
                    .put("compThreshold", d.compThreshold.toDouble()).put("compRatio", d.compRatio.toDouble())
                    .put("compAttack", d.compAttack.toDouble()).put("compRelease", d.compRelease.toDouble())
                    .put("compMakeup", d.compMakeup.toDouble()).put("compKnee", d.compKnee.toDouble())
            )
        }
        val meta = JSONObject()
            .put("sampleRate", engine.sampleRate)
            .put("measureLen", engine.measureLen)
            .put("loopLen", engine.loopLen)
            .put("bpm", engine.bpm.toDouble())
            .put("beats", engine.beats)
            .put("tracks", arr)
        File(dir, "meta.json").writeText(meta.toString())
        return true
    }

    /** Renvoie null si OK, sinon un message d'erreur. */
    fun load(name: String, engine: LoopEngine): String? {
        val dir = File(root, name)
        val meta = try { JSONObject(File(dir, "meta.json").readText()) } catch (e: Exception) { return S.memoryUnreadable }
        if (meta.optInt("sampleRate") != engine.sampleRate) {
            return S.memoryWrongRate(meta.optInt("sampleRate"))
        }
        val arr = meta.getJSONArray("tracks")
        val data = ArrayList<TrackData?>()
        try {
            for (i in 0 until arr.length()) {
                val o = arr.optJSONObject(i)
                val f = File(dir, "track$i.f32")
                if (o == null || !f.exists()) { data.add(null); continue }
                val len = o.getInt("len")
                val buf = FloatArray(len)
                ByteBuffer.wrap(f.readBytes()).order(ByteOrder.LITTLE_ENDIAN).asFloatBuffer().get(buf, 0, len)
                data.add(
                    TrackData(
                        buf, len, o.getLong("origin"), o.getDouble("volume").toFloat(), o.getBoolean("reverse"),
                        o.optDouble("pan", 0.0).toFloat(), o.optDouble("reverb", 0.0).toFloat(),
                        o.optDouble("eqLow", 0.0).toFloat(), o.optDouble("eqMid", 0.0).toFloat(),
                        o.optDouble("eqHigh", 0.0).toFloat(),
                        o.optDouble("eqLowHz", 200.0).toFloat(), o.optDouble("eqMidHz", 1000.0).toFloat(),
                        o.optDouble("eqHighHz", 4000.0).toFloat(),
                        o.optDouble("compThreshold", 0.0).toFloat(), o.optDouble("compRatio", 4.0).toFloat(),
                        o.optDouble("compAttack", 5.0).toFloat(), o.optDouble("compRelease", 120.0).toFloat(),
                        o.optDouble("compMakeup", -1.0).toFloat(), o.optDouble("compKnee", 0.0).toFloat(),
                    )
                )
            }
        } catch (e: Exception) {
            return S.memoryCorrupt
        } catch (e: OutOfMemoryError) {
            return S.outOfMemory
        }
        engine.load(data, meta.getInt("measureLen"), meta.getInt("loopLen"), meta.getDouble("bpm").toFloat(), meta.getInt("beats"))
        return null
    }

    fun delete(name: String) { File(root, name).deleteRecursively() }

    /** Exporte le mix en WAV 16 bits stéréo. Renvoie l'emplacement lisible, ou null s'il n'y a rien à exporter. */
    fun exportWav(engine: LoopEngine): String? {
        val mix = engine.renderMix() ?: return null
        return saveWav("loop_${timestamp()}.wav", mix, engine.sampleRate, channels = 2)
    }

    /**
     * Exporte chaque piste non vide dans son propre WAV 16 bits mono (voir [LoopEngine.renderStems]).
     * Renvoie les emplacements des fichiers écrits, vide s'il n'y a rien à exporter.
     */
    fun exportStems(engine: LoopEngine): List<String> {
        val stamp = timestamp()
        return engine.renderStems().mapNotNull { (track, pcm) ->
            saveWav("loop_${stamp}_${S.trackFileWord}${track + 1}.wav", pcm, engine.sampleRate, channels = 1)
        }
    }

    private fun timestamp() = SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(Date())

    /** Écrit un WAV dans Music/LoopStation (ou le dossier privé de l'appli avant Android 10). */
    private fun saveWav(name: String, pcm: FloatArray, sr: Int, channels: Int): String? {
        if (Build.VERSION.SDK_INT >= 29) {
            val values = ContentValues().apply {
                put(MediaStore.Audio.Media.DISPLAY_NAME, name)
                put(MediaStore.Audio.Media.MIME_TYPE, "audio/wav")
                put(MediaStore.Audio.Media.RELATIVE_PATH, Environment.DIRECTORY_MUSIC + "/LoopStation")
            }
            val resolver = context.contentResolver
            val uri = resolver.insert(MediaStore.Audio.Media.EXTERNAL_CONTENT_URI, values) ?: return null
            resolver.openOutputStream(uri)?.use { writeWav(it, pcm, sr, channels) } ?: return null
            return "Music/LoopStation/$name"
        }
        val dir = context.getExternalFilesDir(Environment.DIRECTORY_MUSIC) ?: return null
        val file = File(dir, name)
        file.outputStream().use { writeWav(it, pcm, sr, channels) }
        return file.absolutePath
    }

    /** [pcm] : échantillons entrelacés s'il y a plusieurs canaux. */
    private fun writeWav(out: OutputStream, pcm: FloatArray, sr: Int, channels: Int) {
        val dataLen = pcm.size * 2
        val b = ByteBuffer.allocate(44 + dataLen).order(ByteOrder.LITTLE_ENDIAN)
        b.put("RIFF".toByteArray()).putInt(36 + dataLen).put("WAVE".toByteArray())
        b.put("fmt ".toByteArray()).putInt(16).putShort(1).putShort(channels.toShort())
            .putInt(sr).putInt(sr * channels * 2).putShort((channels * 2).toShort()).putShort(16)
        b.put("data".toByteArray()).putInt(dataLen)
        for (s in pcm) b.putShort((s.coerceIn(-1f, 1f) * 32767).toInt().toShort())
        out.write(b.array())
    }
}

package com.loopstation.data

import android.content.Context
import android.media.AudioFormat
import android.media.MediaCodec
import android.media.MediaExtractor
import android.media.MediaFormat
import android.net.Uri
import java.nio.ByteOrder

/** Fichier décodé : mono, à la fréquence demandée ; `truncated` si le fichier dépassait la durée maximale. */
class ImportedAudio(val samples: FloatArray, val truncated: Boolean)

/**
 * Décode un fichier audio (tout format lisible par l'appareil : MP3, M4A, WAV, OGG, FLAC…),
 * le réduit en mono et le rééchantillonne à la fréquence du moteur.
 */
object AudioImport {

    /** @throws Exception si le fichier est illisible ou ne contient pas d'audio. */
    fun decode(context: Context, uri: Uri, targetRate: Int, maxSeconds: Int): ImportedAudio {
        val extractor = MediaExtractor()
        var codec: MediaCodec? = null
        try {
            extractor.setDataSource(context, uri, null)
            val trackIndex = (0 until extractor.trackCount).firstOrNull {
                extractor.getTrackFormat(it).getString(MediaFormat.KEY_MIME)?.startsWith("audio/") == true
            } ?: throw IllegalArgumentException("aucune piste audio dans ce fichier")
            val format = extractor.getTrackFormat(trackIndex)
            extractor.selectTrack(trackIndex)
            codec = MediaCodec.createDecoderByType(format.getString(MediaFormat.KEY_MIME)!!)
            codec.configure(format, null, null, 0)
            codec.start()

            var srcRate = format.getInteger(MediaFormat.KEY_SAMPLE_RATE)
            var channels = format.getInteger(MediaFormat.KEY_CHANNEL_COUNT)
            var encoding = AudioFormat.ENCODING_PCM_16BIT
            var mono = FloatArray(srcRate * 10)
            var count = 0
            var truncated = false
            val info = MediaCodec.BufferInfo()
            var inputDone = false
            var outputDone = false
            var idleRounds = 0

            while (!outputDone) {
                if (!inputDone) {
                    val inIndex = codec.dequeueInputBuffer(10_000)
                    if (inIndex >= 0) {
                        val size = extractor.readSampleData(codec.getInputBuffer(inIndex)!!, 0)
                        if (size < 0) {
                            codec.queueInputBuffer(inIndex, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM)
                            inputDone = true
                        } else {
                            codec.queueInputBuffer(inIndex, 0, size, extractor.sampleTime, 0)
                            extractor.advance()
                        }
                    }
                }
                val outIndex = codec.dequeueOutputBuffer(info, 10_000)
                if (outIndex == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    val out = codec.outputFormat
                    srcRate = out.getInteger(MediaFormat.KEY_SAMPLE_RATE)
                    channels = out.getInteger(MediaFormat.KEY_CHANNEL_COUNT)
                    if (out.containsKey(MediaFormat.KEY_PCM_ENCODING)) {
                        encoding = out.getInteger(MediaFormat.KEY_PCM_ENCODING)
                    }
                } else if (outIndex >= 0) {
                    idleRounds = 0
                    val limit = maxSeconds.toLong() * srcRate
                    if (info.size > 0 && !truncated) {
                        val buf = codec.getOutputBuffer(outIndex)!!
                        buf.position(info.offset).limit(info.offset + info.size)
                        buf.order(ByteOrder.LITTLE_ENDIAN)
                        val bytesPerSample = when (encoding) {
                            AudioFormat.ENCODING_PCM_16BIT -> 2
                            AudioFormat.ENCODING_PCM_FLOAT, AudioFormat.ENCODING_PCM_32BIT -> 4
                            AudioFormat.ENCODING_PCM_24BIT_PACKED -> 3
                            AudioFormat.ENCODING_PCM_8BIT -> 1
                            else -> throw IllegalArgumentException("format PCM non pris en charge")
                        }
                        val frames = info.size / (bytesPerSample * channels)
                        for (f in 0 until frames) {
                            if (count >= limit) { truncated = true; break }
                            var sum = 0f
                            for (c in 0 until channels) {
                                sum += when (encoding) {
                                    AudioFormat.ENCODING_PCM_16BIT -> buf.short / 32768f
                                    AudioFormat.ENCODING_PCM_FLOAT -> buf.float
                                    AudioFormat.ENCODING_PCM_32BIT -> buf.int / 2147483648f
                                    AudioFormat.ENCODING_PCM_24BIT_PACKED -> {
                                        val b0 = buf.get().toInt() and 0xFF
                                        val b1 = buf.get().toInt() and 0xFF
                                        val b2 = buf.get().toInt()
                                        ((b2 shl 16) or (b1 shl 8) or b0) / 8388608f
                                    }
                                    else -> ((buf.get().toInt() and 0xFF) - 128) / 128f
                                }
                            }
                            if (count == mono.size) mono = mono.copyOf(mono.size * 2)
                            mono[count++] = sum / channels
                        }
                    }
                    codec.releaseOutputBuffer(outIndex, false)
                    if (info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0 || truncated) outputDone = true
                } else if (inputDone && ++idleRounds > 500) {
                    break // le décodeur ne rend plus rien : on garde ce qui a été lu
                }
            }
            if (count == 0) throw IllegalArgumentException("fichier audio vide ou illisible")
            return ImportedAudio(resample(mono, count, srcRate, targetRate), truncated)
        } finally {
            try { codec?.stop() } catch (_: Exception) {}
            codec?.release()
            extractor.release()
        }
    }

    /** Rééchantillonnage par interpolation linéaire. */
    private fun resample(src: FloatArray, count: Int, srcRate: Int, dstRate: Int): FloatArray {
        if (srcRate == dstRate) return src.copyOf(count)
        val outLen = (count.toLong() * dstRate / srcRate).toInt().coerceAtLeast(1)
        val step = srcRate.toDouble() / dstRate
        return FloatArray(outLen) { i ->
            val pos = i * step
            val k = pos.toInt().coerceAtMost(count - 1)
            val frac = (pos - k).toFloat()
            val next = src[(k + 1).coerceAtMost(count - 1)]
            src[k] + (next - src[k]) * frac
        }
    }
}

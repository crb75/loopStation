package com.loopstation.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.drag
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.systemGestureExclusion
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.loopstation.LoopViewModel
import com.loopstation.audio.LoopEngine
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/** Niveau crête par colonne d'affichage pour la portion [from, to) du fichier. */
private fun peaks(samples: FloatArray, from: Int, to: Int, columns: Int): FloatArray {
    val out = FloatArray(columns)
    val span = (to - from).toDouble()
    for (c in 0 until columns) {
        val a = from + (span * c / columns).toInt()
        val b = max(a + 1, from + (span * (c + 1) / columns).toInt()).coerceAtMost(to)
        val step = max(1, (b - a) / 64) // inutile de lire chaque échantillon d'une colonne très large
        var pk = 0f
        var i = a
        while (i < b) {
            val v = abs(samples[i])
            if (v > pk) pk = v
            i += step
        }
        out[c] = pk
    }
    return out
}

private fun formatTime(frames: Int, sr: Int): String {
    val cs = (frames.toLong() * 100 / sr).toInt()
    return "%d:%02d,%02d".format(cs / 6000, cs / 100 % 60, cs % 100)
}

/**
 * Découpe d'un fichier importé : on déplace les curseurs de début et de fin sur la forme d'onde,
 * le segment est rejoué en boucle à chaque déplacement, puis on valide pour l'ajouter à la piste.
 */
@Composable
fun TrimDialog(vm: LoopViewModel, pending: LoopViewModel.PendingImport, tick: State<Long>) {
    val engine = vm.engine
    val sr = engine.sampleRate
    val samples = pending.samples
    val total = samples.size
    val minLen = min(total, sr / 10)
    val maxLen = min(total, sr * LoopEngine.MAX_SECONDS)

    var start by remember(pending) { mutableIntStateOf(0) }
    var end by remember(pending) { mutableIntStateOf(maxLen) }
    var viewFrom by remember(pending) { mutableIntStateOf(0) }
    var viewTo by remember(pending) { mutableIntStateOf(total) }
    var playing by remember(pending) { mutableStateOf(true) }
    var widthPx by remember { mutableIntStateOf(0) }

    fun replay() {
        playing = true
        vm.previewImport(start, end)
    }

    fun moveStart(frame: Int) {
        start = frame.coerceIn(max(0, end - maxLen), end - minLen)
    }

    fun moveEnd(frame: Int) {
        end = frame.coerceIn(start + minLen, min(total, start + maxLen))
    }

    LaunchedEffect(pending) { vm.previewImport(start, end) }
    DisposableEffect(pending) { onDispose { vm.stopPreview() } }

    Dialog(onDismissRequest = { vm.cancelImport() }, 
        // un appui à côté ne doit pas faire perdre le réglage en cours : seuls Annuler et Retour ferment
        properties = DialogProperties(usePlatformDefaultWidth = false, dismissOnClickOutside = false),
    ) {
        Column(
            Modifier.fillMaxWidth().padding(12.dp).clip(RoundedCornerShape(16.dp)).background(Panel).padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            Text("Piste ${pending.track + 1} — choisir le segment", color = TextHi, fontSize = 18.sp, fontWeight = FontWeight.Bold)
            Text(
                "Faites glisser les curseurs de début et de fin : le segment est rejoué en boucle à chaque déplacement." +
                    if (pending.truncated) " Seules les ${LoopViewModel.IMPORT_MAX_SECONDS / 60} premières minutes du fichier sont chargées." else "",
                color = TextDim, fontSize = 12.sp,
            )

            val columns = (widthPx / 3).coerceAtLeast(1)
            val wave = remember(pending, viewFrom, viewTo, columns) { peaks(samples, viewFrom, viewTo, columns) }
            val doReplay by rememberUpdatedState(::replay)
            Canvas(
                Modifier.fillMaxWidth().height(150.dp).clip(RoundedCornerShape(10.dp)).background(Color.Black)
                    .onSizeChanged { widthPx = it.width }
                    // le curseur de fin touche le bord de l'écran : sans cela, le glisser déclenche le geste Retour
                    .systemGestureExclusion()
                    .pointerInput(pending) {
                        awaitEachGesture {
                            val down = awaitFirstDown()
                            down.consume()
                            fun frameAt(x: Float) =
                                viewFrom + ((x / size.width).coerceIn(0f, 1f) * (viewTo - viewFrom)).roundToInt()
                            fun xOf(frame: Int) = (frame - viewFrom).toFloat() / (viewTo - viewFrom) * size.width
                            // le curseur le plus proche du doigt est celui qu'on déplace
                            val onStart = abs(down.position.x - xOf(start)) <= abs(down.position.x - xOf(end))
                            fun move(x: Float) = if (onStart) moveStart(frameAt(x)) else moveEnd(frameAt(x))
                            move(down.position.x)
                            drag(down.id) {
                                move(it.position.x)
                                it.consume()
                            }
                            doReplay()
                        }
                    }
            ) {
                tick.value
                val w = size.width
                val h = size.height
                val span = (viewTo - viewFrom).toFloat()
                fun xOf(frame: Int) = (frame - viewFrom) / span * w
                val xs = xOf(start).coerceIn(0f, w)
                val xe = xOf(end).coerceIn(0f, w)
                drawRect(Cyan.copy(alpha = 0.16f), Offset(xs, 0f), Size(xe - xs, h))
                val colW = w / wave.size
                for (c in wave.indices) {
                    val x = (c + 0.5f) * colW
                    val half = (wave[c].coerceAtMost(1f) * h * 0.46f).coerceAtLeast(1f)
                    drawLine(if (x in xs..xe) Cyan else TextDim, Offset(x, h / 2 - half), Offset(x, h / 2 + half), colW * 0.7f)
                }
                // tête de lecture de la pré-écoute
                val pos = engine.previewPos
                if (pos >= 0) {
                    val xp = xOf(start + pos)
                    if (xp in 0f..w) drawLine(Color.White, Offset(xp, 0f), Offset(xp, h), 1.5.dp.toPx())
                }
                for ((x, color) in listOf(xs to Green, xe to Red)) {
                    drawLine(color, Offset(x, 0f), Offset(x, h), 2.5.dp.toPx())
                    drawCircle(color, 7.dp.toPx(), Offset(x.coerceIn(7.dp.toPx(), w - 7.dp.toPx()), 9.dp.toPx()))
                }
            }

            tick.value
            val len = end - start
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text("Début ${formatTime(start, sr)}", color = Green, fontSize = 12.sp, fontFamily = FontFamily.Monospace)
                Spacer(Modifier.weight(1f))
                Text("Fin ${formatTime(end, sr)}", color = Red, fontSize = 12.sp, fontFamily = FontFamily.Monospace)
            }
            Text("Durée %.2f s".format(len.toFloat() / sr), color = TextHi, fontSize = 13.sp)
            if (pending.bpm > 0f) {
                // nombre de temps du segment au tempo du fichier : un nombre rond donne une boucle qui tombe juste
                val beatCount = len.toFloat() / sr * pending.bpm / 60f
                Text(
                    "Tempo détecté : %.1f BPM · segment de %.1f temps".format(pending.bpm, beatCount) +
                        if (engine.locked) " · sera calé sur %.1f BPM".format(engine.bpm) else "",
                    color = Cyan, fontSize = 12.sp,
                )
            } else {
                val measures = if (engine.locked && engine.measureLen > 0) len.toFloat() / engine.measureLen else 0f
                Text(
                    "Tempo non détecté" + if (measures > 0f) " · %.2f mesure(s) au tempo actuel".format(measures) else "",
                    color = TextDim, fontSize = 12.sp,
                )
            }

            // réglage fin, par pas de 10 ms
            val nudge = sr / 100
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Text("Début", color = Green, fontSize = 12.sp, modifier = Modifier.width(44.dp))
                Chip("◀", false) { moveStart(start - nudge); replay() }
                Chip("▶", false) { moveStart(start + nudge); replay() }
                Spacer(Modifier.weight(1f))
                Text("Fin", color = Red, fontSize = 12.sp)
                Chip("◀", false) { moveEnd(end - nudge); replay() }
                Chip("▶", false) { moveEnd(end + nudge); replay() }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Chip("ZOOM", false, Modifier.weight(1f)) {
                    val margin = max(len / 4, sr / 20)
                    viewFrom = max(0, start - margin)
                    viewTo = min(total, end + margin)
                }
                Chip("VUE ENTIÈRE", false, Modifier.weight(1f), enabled = viewFrom != 0 || viewTo != total) {
                    viewFrom = 0
                    viewTo = total
                }
                Chip(if (playing) "■ STOP" else "▶ ÉCOUTER", playing, Modifier.weight(1f), color = Green) {
                    if (playing) { playing = false; vm.stopPreview() } else replay()
                }
            }

            Row(verticalAlignment = Alignment.CenterVertically) {
                TextButton(onClick = { vm.cancelImport() }) { Text("Annuler") }
                Spacer(Modifier.weight(1f))
                Button(onClick = { vm.confirmImport(start, end) }) { Text("Ajouter à la piste ${pending.track + 1}") }
            }
        }
    }
}

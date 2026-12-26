package com.loopstation.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.loopstation.Lang
import com.loopstation.LoopViewModel
import com.loopstation.S
import com.loopstation.audio.CalState
import com.loopstation.audio.Track
import com.loopstation.audio.TrackState
import kotlin.math.exp
import kotlin.math.ln
import kotlin.math.roundToInt
import com.loopstation.audio.COMP_AUTO_MAKEUP
import com.loopstation.audio.COMP_MAX_MAKEUP_DB
import com.loopstation.audio.COMP_MAX_KNEE_DB
import com.loopstation.audio.COMP_MAX_RATIO
import com.loopstation.audio.COMP_MIN_THRESHOLD_DB
import com.loopstation.audio.CompTime
import com.loopstation.audio.EQ_MAX_DB
import com.loopstation.audio.LoopEngine
import com.loopstation.audio.EqBand

@Composable
fun SettingsDialog(vm: LoopViewModel, tick: State<Long>, onClose: () -> Unit) {
    val engine = vm.engine
    LaunchedEffect(Unit) { engine.resetCalState() }
    AlertDialog(
        onDismissRequest = onClose,
        confirmButton = { TextButton(onClick = { vm.saveLatency(); vm.savePrefs(); onClose() }) { Text(S.close) } },
        title = { Text(S.settingsTitle) },
        text = {
            tick.value
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                // la langue change à chaud : tout l'écran, ce dialogue compris, se redessine aussitôt
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(S.language, Modifier.weight(1f), fontWeight = FontWeight.SemiBold, color = TextHi)
                    for (l in Lang.entries) Chip(l.label, vm.language == l) { vm.updateLanguage(l) }
                }

                Text(S.latencyComp(vm.latencyMs), fontWeight = FontWeight.SemiBold, color = TextHi)
                Text(S.latencyHelp, fontSize = 12.sp)
                Slider(
                    value = vm.latencyMs.toFloat(), valueRange = 0f..500f,
                    onValueChange = { vm.setLatencyMs(it.roundToInt()) },
                )
                val cal = engine.calState
                OutlinedButton(
                    onClick = { engine.calibrate() },
                    enabled = cal != CalState.RUNNING && !engine.running,
                    modifier = Modifier.fillMaxWidth(),
                ) { Text(if (cal == CalState.RUNNING) S.measuring else S.measureAuto) }
                Text(
                    when (cal) {
                        CalState.OK -> S.calOk(vm.latencyMs)
                        CalState.FAILED -> S.calFailed
                        CalState.RUNNING -> S.calRunning
                        CalState.IDLE -> if (engine.running) S.calStopLoops else S.calIdle
                    },
                    fontSize = 12.sp, color = if (cal == CalState.FAILED) Red else if (cal == CalState.OK) Green else TextDim,
                )
                if (cal == CalState.OK) LaunchedEffect(engine.latencyFrames) { vm.saveLatency() }

                val info = vm.io.info.split('|')
                if (info.size == 5) {
                    Text(
                        S.nativeEngine(S.audioInfo(info[0], info[1], info[2], info[3] == "1", info[4].toIntOrNull() ?: 0)),
                        fontSize = 11.sp, color = TextDim,
                    )
                }

                Text(S.clickVolume, fontWeight = FontWeight.SemiBold, color = TextHi)
                Slider(value = engine.clickVolume, onValueChange = { engine.clickVolume = it })

                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text(S.limiterTitle, fontWeight = FontWeight.SemiBold, color = TextHi)
                        Text(S.limiterHelp, fontSize = 12.sp)
                    }
                    Switch(checked = engine.limiterOn, onCheckedChange = { engine.limiterOn = it })
                }
                if (engine.limiterOn) {
                    val ceiling = engine.limiterCeiling
                    Text(S.limiterCeilingLabel(ceiling), color = TextHi)
                    Slider(
                        value = ceiling, valueRange = LoopEngine.LIMITER_MIN_CEILING_DB..0f, steps = 23,
                        onValueChange = { engine.limiterCeiling = (it * 2).roundToInt() / 2f },
                    )
                    val release = engine.limiterRelease
                    Text(S.limiterReleaseLabel(release.roundToInt()), color = TextHi)
                    val span = ln(LoopEngine.LIMITER_MAX_RELEASE_MS / LoopEngine.LIMITER_MIN_RELEASE_MS)
                    Slider(
                        value = (ln(release / LoopEngine.LIMITER_MIN_RELEASE_MS) / span).coerceIn(0f, 1f),
                        onValueChange = {
                            // échelle logarithmique, arrondie à 5 ms près sous 200 ms et à 10 ms près au-dessus
                            val raw = LoopEngine.LIMITER_MIN_RELEASE_MS * exp(it * span)
                            val step = if (raw < 200f) 5f else 10f
                            engine.limiterRelease = ((raw / step).roundToInt() * step)
                                .coerceIn(LoopEngine.LIMITER_MIN_RELEASE_MS, LoopEngine.LIMITER_MAX_RELEASE_MS)
                        },
                    )
                    Text(S.limiterReduction(engine.limiterReductionDb), fontSize = 12.sp, color = TextDim)
                }

                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text(S.stretchTitle, fontWeight = FontWeight.SemiBold, color = TextHi)
                        Text(S.stretchHelp, fontSize = 12.sp)
                    }
                    Switch(checked = vm.stretchImport, onCheckedChange = { vm.updateStretchImport(it) })
                }

                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text(S.multiTrackTitle, fontWeight = FontWeight.SemiBold, color = TextHi)
                        Text(S.multiTrackHelp, fontSize = 12.sp)
                    }
                    Switch(checked = vm.multiTrack, onCheckedChange = { vm.updateMultiTrack(it) })
                }

                Text(S.tip, fontSize = 12.sp)
                OutlinedButton(onClick = { engine.clearAll(); onClose() }, modifier = Modifier.fillMaxWidth()) {
                    Text(S.clearAll, color = Red)
                }
            }
        },
    )
}

@Composable
fun MemoriesDialog(vm: LoopViewModel, onClose: () -> Unit) {
    var name by remember { mutableStateOf("") }
    AlertDialog(
        onDismissRequest = onClose,
        confirmButton = { TextButton(onClick = onClose) { Text(S.close) } },
        title = { Text(S.memoriesTitle) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedTextField(
                        value = name, onValueChange = { name = it.take(40) }, singleLine = true,
                        label = { Text(S.name) }, modifier = Modifier.weight(1f),
                    )
                    Button(onClick = { vm.saveSession(name); name = "" }, enabled = name.isNotBlank() && !vm.busy) {
                        Text(S.save)
                    }
                }
                if (vm.sessions.isEmpty()) {
                    Text(S.noMemories, fontSize = 13.sp)
                } else {
                    Column(Modifier.heightIn(max = 280.dp).verticalScroll(rememberScrollState())) {
                        for (s in vm.sessions) {
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Text(s, Modifier.weight(1f), color = TextHi, maxLines = 1)
                                TextButton(onClick = { vm.loadSession(s); onClose() }, enabled = !vm.busy) { Text(S.load) }
                                TextButton(onClick = { vm.deleteSession(s) }, enabled = !vm.busy) { Text(S.delete, color = Red) }
                            }
                        }
                    }
                }
            }
        },
    )
}

@Composable
fun ExportDialog(vm: LoopViewModel, onClose: () -> Unit) {
    AlertDialog(
        onDismissRequest = onClose,
        confirmButton = { TextButton(onClick = onClose) { Text(S.cancel) } },
        title = { Text(S.exportTitle) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Button(onClick = { vm.exportWav(); onClose() }, modifier = Modifier.fillMaxWidth()) { Text(S.exportMix) }
                Text(S.exportMixHelp, fontSize = 12.sp)
                Button(onClick = { vm.exportStems(); onClose() }, modifier = Modifier.fillMaxWidth()) {
                    Text(S.exportStems)
                }
                Text(S.exportStemsHelp, fontSize = 12.sp)
                Text(S.exportWhere, fontSize = 12.sp, color = TextDim)
            }
        },
    )
}

/**
 * Réglages d'une piste : la réverbération, qui agit aussitôt, puis la hauteur et le tempo, deux réglages
 * indépendants calculés ensemble à la validation.
 */
@Composable
fun TrackEditDialog(vm: LoopViewModel, track: Track, tick: State<Long>, onClose: () -> Unit) {
    var pitch by remember(track.index) { mutableIntStateOf(track.pitch) }
    var tempo by remember(track.index) { mutableIntStateOf(track.tempo) }
    val engine = vm.engine
    tick.value
    // hauteur et tempo ne se changent que sur une boucle au repos ou en lecture
    val state = track.state
    val editable = state == TrackState.PLAYING || state == TrackState.STOPPED
    AlertDialog(
        onDismissRequest = onClose,
        title = { Text(S.trackEditTitle(track.index + 1)) },
        confirmButton = {
            Button(
                onClick = { vm.transformTrack(track.index, pitch, tempo); onClose() },
                enabled = editable && !vm.busy && (pitch != track.pitch || tempo != track.tempo),
            ) { Text(S.apply) }
        },
        dismissButton = {
            Row {
                TextButton(onClick = { pitch = 0; tempo = 100 }, enabled = editable) { Text(S.reset) }
                TextButton(onClick = onClose) { Text(S.close) }
            }
        },
        text = {
            val now = tick.value
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                val reverb = track.reverb
                Text(S.reverbLabel((reverb * 100).roundToInt()), fontWeight = FontWeight.SemiBold, color = TextHi)
                Slider(value = reverb, onValueChange = { track.reverb = it })
                Text(S.reverbHelp, fontSize = 12.sp)
                Text(S.reverbRoomSection, fontSize = 12.sp, color = TextDim, modifier = Modifier.padding(top = 4.dp))
                val size = engine.reverbSize
                Text(S.reverbSizeLabel((size * 100).roundToInt()), color = TextHi)
                Slider(value = size, onValueChange = { engine.reverbSize = it }, onValueChangeFinished = { vm.savePrefs() })
                val seconds = engine.reverbSeconds
                Text(S.reverbTimeLabel(seconds), color = TextHi)
                Slider(
                    value = seconds, valueRange = LoopEngine.REVERB_MIN_SECONDS..LoopEngine.REVERB_MAX_SECONDS,
                    onValueChange = { engine.reverbSeconds = (it * 10).roundToInt() / 10f },
                    onValueChangeFinished = { vm.savePrefs() },
                )

                Row(Modifier.fillMaxWidth().padding(top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                    Text(S.eqSection, fontSize = 12.sp, color = TextDim, modifier = Modifier.weight(1f))
                    Chip(S.eqFlat, false, enabled = track.eqActive || !track.eqDefaultFreqs) {
                        track.eqLow = 0f; track.eqMid = 0f; track.eqHigh = 0f
                        track.eqLowHz = EqBand.LOW.defaultHz
                        track.eqMidHz = EqBand.MID.defaultHz
                        track.eqHighHz = EqBand.HIGH.defaultHz
                    }
                }
                EqBandControls(S.eqLowLabel(track.eqLow.roundToInt()), EqBand.LOW, track.eqLow, track.eqLowHz,
                    { track.eqLow = it }, { track.eqLowHz = it })
                EqBandControls(S.eqMidLabel(track.eqMid.roundToInt()), EqBand.MID, track.eqMid, track.eqMidHz,
                    { track.eqMid = it }, { track.eqMidHz = it })
                EqBandControls(S.eqHighLabel(track.eqHigh.roundToInt()), EqBand.HIGH, track.eqHigh, track.eqHighHz,
                    { track.eqHigh = it }, { track.eqHighHz = it })

                Row(Modifier.fillMaxWidth().padding(top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                    Text(S.compSection, fontSize = 12.sp, color = TextDim, modifier = Modifier.weight(1f))
                    Chip(S.compOff, false, enabled = track.compActive) { track.compThreshold = 0f }
                }
                val threshold = track.compThreshold.roundToInt()
                Text(S.compThresholdLabel(threshold), color = TextHi)
                Slider(
                    value = threshold.toFloat(), valueRange = COMP_MIN_THRESHOLD_DB..0f, steps = 39,
                    onValueChange = { track.compThreshold = it.roundToInt().toFloat() },
                )
                val ratio = track.compRatio
                Text(S.compRatioLabel(ratio), color = TextHi)
                Slider(
                    value = ratio, valueRange = 1f..COMP_MAX_RATIO, steps = 17,
                    onValueChange = { track.compRatio = (it * 2).roundToInt() / 2f },
                )
                CompTimeSlider(S.compAttackLabel(track.compAttack.roundToInt()), CompTime.ATTACK, track.compAttack) {
                    track.compAttack = it
                }
                CompTimeSlider(S.compReleaseLabel(track.compRelease.roundToInt()), CompTime.RELEASE, track.compRelease) {
                    track.compRelease = it
                }
                val knee = track.compKnee.roundToInt()
                Text(S.compKneeLabel(knee), color = TextHi)
                Slider(
                    value = knee.toFloat(), valueRange = 0f..COMP_MAX_KNEE_DB, steps = 23,
                    onValueChange = { track.compKnee = it.roundToInt().toFloat() },
                )
                // gain de compensation : automatique tant qu'on n'a pas touché au curseur ; AUTO y revient
                val autoMakeup = track.compMakeup < 0f
                val makeup = if (autoMakeup) track.compAutoMakeupDb else track.compMakeup
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(S.compMakeupLabel(makeup, autoMakeup), color = TextHi, modifier = Modifier.weight(1f))
                    Chip("AUTO", autoMakeup) { track.compMakeup = COMP_AUTO_MAKEUP }
                }
                Slider(
                    value = makeup.coerceIn(0f, COMP_MAX_MAKEUP_DB), valueRange = 0f..COMP_MAX_MAKEUP_DB, steps = 47,
                    onValueChange = { track.compMakeup = (it * 2).roundToInt() / 2f },
                )
                // vumètre de réduction, avec maintien de crête : la plus forte réduction récente reste affichée un instant
                val compHold = remember(track.index) { PeakHold() }
                // (maintien calculé sur 40 dB, plus que la réduction maximale possible, pour ne pas plafonner la valeur)
                val compHeld = -40f * compHold.update(-track.compReductionDb / 40f, now)
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(
                        S.compReduction(compHeld), fontSize = 12.sp,
                        color = if (compHeld <= -0.05f) Amber else TextDim, modifier = Modifier.width(150.dp),
                    )
                    ReductionBar(track.compReductionDb, Modifier.weight(1f), fullDb = 24f, heldDb = compHeld)
                }
                Text(S.compHelp, fontSize = 12.sp)

                Text(S.pitchTempoSection, fontSize = 12.sp, color = TextDim, modifier = Modifier.padding(top = 8.dp))
                Text(S.pitchLabel(pitch), fontWeight = FontWeight.SemiBold, color = if (editable) TextHi else TextDim)
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    Chip("−", false, enabled = editable) { pitch = (pitch - 1).coerceAtLeast(-12) }
                    Slider(
                        value = pitch.toFloat(), valueRange = -12f..12f, steps = 23, enabled = editable,
                        onValueChange = { pitch = it.roundToInt() }, modifier = Modifier.weight(1f),
                    )
                    Chip("+", false, enabled = editable) { pitch = (pitch + 1).coerceAtMost(12) }
                }

                Text(S.tempoLabel(tempo), fontWeight = FontWeight.SemiBold, color = if (editable) TextHi else TextDim)
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    Chip("−", false, enabled = editable) { tempo = (tempo - 1).coerceAtLeast(50) }
                    Slider(
                        value = tempo.toFloat(), valueRange = 50f..200f, enabled = editable,
                        onValueChange = { tempo = it.roundToInt() }, modifier = Modifier.weight(1f),
                    )
                    Chip("+", false, enabled = editable) { tempo = (tempo + 1).coerceAtMost(200) }
                }
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    for ((label, value) in listOf("×½" to 50, "×¾" to 75, "×1" to 100, "×1½" to 150, "×2" to 200)) {
                        Chip(label, tempo == value, Modifier.weight(1f), enabled = editable) { tempo = value }
                    }
                }

                if (editable) {
                    // durée d'origine de la boucle, déduite de sa durée actuelle et du tempo déjà appliqué
                    val sr = vm.engine.sampleRate.toFloat()
                    val original = track.len / sr * track.tempo / 100f
                    Text(S.lengthChange(track.len / sr, original * 100f / tempo), color = TextHi, fontSize = 13.sp)
                }
                Text(S.tempoSyncHint, fontSize = 12.sp)
                Text(S.trackEditHelp, fontSize = 12.sp, color = TextDim)
            }
        },
    )
}

/** Une bande de l'égaliseur : son gain par pas de 1 dB, puis sa fréquence sur une échelle logarithmique. */
@Composable
private fun EqBandControls(
    label: String, band: EqBand, db: Float, hz: Float, onDb: (Float) -> Unit, onHz: (Float) -> Unit,
) {
    Text(label, color = TextHi)
    Slider(
        value = db.roundToInt().toFloat(), valueRange = -EQ_MAX_DB..EQ_MAX_DB, steps = 23,
        onValueChange = { onDb(it.roundToInt().toFloat()) },
    )
    Text(S.eqFreqLabel(hz.roundToInt()), fontSize = 12.sp)
    val span = ln(band.maxHz / band.minHz)
    Slider(
        value = (ln(hz / band.minHz) / span).coerceIn(0f, 1f),
        onValueChange = {
            // arrondi lisible : à 10 Hz près sous 1 kHz, à 100 Hz près au-dessus
            val raw = band.minHz * exp(it * span)
            val step = if (raw < 1000f) 10f else 100f
            onHz(((raw / step).roundToInt() * step).coerceIn(band.minHz, band.maxHz))
        },
    )
}

/** Un temps du compresseur, sur une échelle logarithmique. */
@Composable
private fun CompTimeSlider(label: String, time: CompTime, ms: Float, onMs: (Float) -> Unit) {
    Text(label, color = TextHi)
    val span = ln(time.maxMs / time.minMs)
    Slider(
        value = (ln(ms / time.minMs) / span).coerceIn(0f, 1f),
        onValueChange = {
            // arrondi lisible : à 1 ms près sous 20 ms, à 5 ms près sous 200 ms, à 10 ms près au-dessus
            val raw = time.minMs * exp(it * span)
            val step = if (raw < 20f) 1f else if (raw < 200f) 5f else 10f
            onMs(((raw / step).roundToInt() * step).coerceIn(time.minMs, time.maxMs))
        },
    )
}

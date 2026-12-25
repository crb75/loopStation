package com.loopstation.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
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
import kotlin.math.roundToInt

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

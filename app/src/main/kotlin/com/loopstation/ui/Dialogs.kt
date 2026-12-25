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
import com.loopstation.LoopViewModel
import com.loopstation.audio.CalState
import kotlin.math.roundToInt

@Composable
fun SettingsDialog(vm: LoopViewModel, tick: State<Long>, onClose: () -> Unit) {
    val engine = vm.engine
    LaunchedEffect(Unit) { engine.resetCalState() }
    AlertDialog(
        onDismissRequest = onClose,
        confirmButton = { TextButton(onClick = { vm.saveLatency(); vm.savePrefs(); onClose() }) { Text("Fermer") } },
        title = { Text("Réglages") },
        text = {
            tick.value
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text("Compensation de latence : ${vm.latencyMs} ms", fontWeight = FontWeight.SemiBold, color = TextHi)
                Text(
                    "Décale les enregistrements pour qu'ils retombent en place sur la boucle. " +
                        "À mesurer une fois par appareil (et à refaire avec un casque Bluetooth).",
                    fontSize = 12.sp,
                )
                Slider(
                    value = vm.latencyMs.toFloat(), valueRange = 0f..500f,
                    onValueChange = { vm.setLatencyMs(it.roundToInt()) },
                )
                val cal = engine.calState
                OutlinedButton(
                    onClick = { engine.calibrate() },
                    enabled = cal != CalState.RUNNING && !engine.running,
                    modifier = Modifier.fillMaxWidth(),
                ) { Text(if (cal == CalState.RUNNING) "Mesure en cours…" else "Mesurer automatiquement") }
                Text(
                    when (cal) {
                        CalState.OK -> "Latence mesurée : ${vm.latencyMs} ms."
                        CalState.FAILED -> "Mesure impossible : débranchez le casque, montez le volume et restez au calme."
                        CalState.RUNNING -> "Des clics sont émis par le haut-parleur et réécoutés par le micro."
                        CalState.IDLE -> if (engine.running) "Arrêtez les boucles pour lancer la mesure."
                        else "Sans casque, volume assez fort, dans un endroit calme."
                    },
                    fontSize = 12.sp, color = if (cal == CalState.FAILED) Red else if (cal == CalState.OK) Green else TextDim,
                )
                if (cal == CalState.OK) LaunchedEffect(engine.latencyFrames) { vm.saveLatency() }

                val info = vm.io.info
                if (info.isNotEmpty()) Text("Moteur natif : $info", fontSize = 11.sp, color = TextDim)

                Text("Volume du clic", fontWeight = FontWeight.SemiBold, color = TextHi)
                Slider(value = engine.clickVolume, onValueChange = { engine.clickVolume = it })

                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text("Étirer les fichiers importés", fontWeight = FontWeight.SemiBold, color = TextHi)
                        Text(
                            "Cale le fichier sur un nombre entier de mesures, sans changer sa hauteur. " +
                                "Désactivé, il est complété par du silence ou coupé.",
                            fontSize = 12.sp,
                        )
                    }
                    Switch(checked = vm.stretchImport, onCheckedChange = { vm.updateStretchImport(it) })
                }

                Text(
                    "Conseil : jouez au casque. Sur haut-parleur, le micro réenregistre les boucles et le clic " +
                        "à chaque overdub. MONITOR renvoie le micro dans le casque (à éviter sur haut-parleur : larsen).",
                    fontSize = 12.sp,
                )
                OutlinedButton(onClick = { engine.clearAll(); onClose() }, modifier = Modifier.fillMaxWidth()) {
                    Text("Effacer toutes les pistes", color = Red)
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
        confirmButton = { TextButton(onClick = onClose) { Text("Fermer") } },
        title = { Text("Mémoires") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedTextField(
                        value = name, onValueChange = { name = it.take(40) }, singleLine = true,
                        label = { Text("Nom") }, modifier = Modifier.weight(1f),
                    )
                    Button(onClick = { vm.saveSession(name); name = "" }, enabled = name.isNotBlank() && !vm.busy) {
                        Text("Sauver")
                    }
                }
                if (vm.sessions.isEmpty()) {
                    Text("Aucune mémoire enregistrée.", fontSize = 13.sp)
                } else {
                    Column(Modifier.heightIn(max = 280.dp).verticalScroll(rememberScrollState())) {
                        for (s in vm.sessions) {
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Text(s, Modifier.weight(1f), color = TextHi, maxLines = 1)
                                TextButton(onClick = { vm.loadSession(s); onClose() }, enabled = !vm.busy) { Text("Charger") }
                                TextButton(onClick = { vm.deleteSession(s) }, enabled = !vm.busy) { Text("Suppr.", color = Red) }
                            }
                        }
                    }
                }
            }
        },
    )
}

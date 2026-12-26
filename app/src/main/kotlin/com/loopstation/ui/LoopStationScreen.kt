package com.loopstation.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.systemBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.loopstation.I18n
import com.loopstation.LoopViewModel
import com.loopstation.S
import com.loopstation.audio.LoopEngine
import com.loopstation.audio.Quantize
import com.loopstation.audio.Track
import com.loopstation.audio.TrackState
import kotlinx.coroutines.delay
import kotlin.math.floor
import kotlin.math.roundToInt

private val Scheme = darkColorScheme(
    primary = Cyan, onPrimary = Color.Black, background = Bg, surface = Panel,
    onBackground = TextHi, onSurface = TextHi, surfaceContainerHigh = Panel, onSurfaceVariant = TextDim,
)

@Composable
fun LoopStationApp(vm: LoopViewModel, micGranted: Boolean, onAskMic: () -> Unit) {
    MaterialTheme(colorScheme = Scheme) {
        Box(Modifier.fillMaxSize().background(Bg).systemBarsPadding()) {
            if (!micGranted) {
                Column(
                    Modifier.fillMaxSize().padding(32.dp),
                    verticalArrangement = Arrangement.Center,
                    horizontalAlignment = Alignment.CenterHorizontally,
                ) {
                    Text("LOOP STATION", color = TextHi, fontSize = 24.sp, fontWeight = FontWeight.Black)
                    Spacer(Modifier.height(16.dp))
                    Text(
                        S.micNeeded,
                        color = TextDim, textAlign = TextAlign.Center,
                    )
                    Spacer(Modifier.height(24.dp))
                    Button(onClick = onAskMic) { Text(S.allowMic) }
                }
            } else {
                MainScreen(vm)
            }
            val msg = vm.message
            if (msg != null) {
                LaunchedEffect(msg) {
                    delay(3500)
                    vm.message = null
                }
                Text(
                    msg,
                    Modifier.align(Alignment.BottomCenter).padding(16.dp)
                        .clip(RoundedCornerShape(10.dp)).background(Color(0xFF3A3D45)).padding(14.dp),
                    color = TextHi, fontSize = 13.sp,
                )
            }
        }
    }
}

@Composable
private fun MainScreen(vm: LoopViewModel) {
    val engine = vm.engine
    // Le moteur n'expose pas d'état Compose : on relit ses champs à chaque image.
    val tick = remember { mutableLongStateOf(0L) }
    // Banque affichée (0 : pistes 1–5, 1 : pistes 6–10). La seconde n'existe qu'en mode multi-pistes,
    // ou si une mémoire chargée y a placé des boucles : on ne cache jamais une piste qui joue.
    var bank by rememberSaveable { mutableIntStateOf(0) }
    var upperUsed by remember { mutableStateOf(false) }
    LaunchedEffect(Unit) {
        while (true) withFrameNanos {
            tick.longValue = it
            upperUsed = vm.upperTracksUsed()
        }
    }
    val showBanks = vm.multiTrack || upperUsed
    val shownBank = if (showBanks) bank else 0

    var showSettings by remember { mutableStateOf(false) }
    var showMemories by remember { mutableStateOf(false) }
    var showExport by remember { mutableStateOf(false) }
    var editTrack by remember { mutableIntStateOf(-1) }
    // piste visée par l'import en cours ; conservée pendant que le sélecteur de fichier est affiché
    var importTarget by rememberSaveable { mutableIntStateOf(-1) }
    val pickAudio = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null && importTarget >= 0) vm.importAudio(importTarget, uri)
    }

    Column(Modifier.fillMaxSize().padding(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        TopBar(
            vm, tick,
            onMemories = { vm.refreshSessions(); showMemories = true },
            onExport = { showExport = true },
            onSettings = { showSettings = true },
        )
        TransportPanel(vm, tick)
        Row(Modifier.weight(1f).fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            for (tr in engine.tracks.drop(shownBank * LoopEngine.BANK_SIZE).take(LoopEngine.BANK_SIZE)) {
                TrackStrip(vm, tr, tick, Modifier.weight(1f).fillMaxHeight(), onEdit = { editTrack = tr.index }) {
                    importTarget = tr.index
                    pickAudio.launch(arrayOf("audio/*"))
                }
            }
        }
        FxPanel(engine, tick)
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            if (showBanks) {
                for (b in 0..1) BankButton(engine, tick, b, selected = shownBank == b) { bank = b }
            }
            AllButton(engine, tick, Modifier.weight(1f))
        }
    }

    if (showSettings) SettingsDialog(vm, tick) { showSettings = false }
    if (showMemories) MemoriesDialog(vm) { showMemories = false }
    if (showExport) ExportDialog(vm) { showExport = false }
    if (editTrack >= 0) TrackEditDialog(vm, engine.tracks[editTrack], tick) { editTrack = -1 }
    vm.pendingImport?.let { TrimDialog(vm, it, tick) }
}

@Composable
private fun TopBar(
    vm: LoopViewModel, tick: State<Long>, onMemories: () -> Unit, onExport: () -> Unit, onSettings: () -> Unit,
) {
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        Column(Modifier.weight(1f)) {
            // sur une seule ligne : la place gagnée sert aux vumètres, sans raccourcir les faders
            Text(
                "LOOP STATION", color = TextHi, fontSize = 13.sp, fontWeight = FontWeight.Black, letterSpacing = 1.sp,
                maxLines = 1, softWrap = false, modifier = Modifier.padding(bottom = 3.dp),
            )
            val now = tick.value
            val err = vm.io.error
            if (err != null) {
                Text(S.audioError(err), color = Red, fontSize = 10.sp, maxLines = 1)
            } else {
                // Trois lignes serrées, pour ne pas prendre de hauteur aux faders : entrée, sortie (après
                // limiteur) et réduction du limiteur, dont la barre et la valeur n'apparaissent que lorsqu'il agit.
                MeterRow("IN", TextDim) { LevelBar(vm.engine.inputPeak, Modifier.width(58.dp), nowNanos = now) }
                MeterRow("OUT", TextDim) {
                    // stéréo : gauche au-dessus, droite en dessous
                    Column(Modifier.width(58.dp), verticalArrangement = Arrangement.spacedBy(1.dp)) {
                        LevelBar(vm.engine.outputPeakL, height = 4.dp, nowNanos = now)
                        LevelBar(vm.engine.outputPeakR, height = 4.dp, nowNanos = now)
                    }
                }
                if (vm.engine.limiterOn) {
                    val reduction = vm.engine.limiterReductionDb
                    // maintien de crête : le repère et la valeur gardent un instant la plus forte réduction
                    val limHold = remember { PeakHold() }
                    val held = -12f * limHold.update(-reduction / 12f, now)
                    val acting = held <= -0.1f
                    MeterRow("LIM", if (acting) Amber else TextDim) {
                        ReductionBar(reduction, Modifier.width(58.dp), heldDb = held)
                        if (acting) {
                            Text(
                                " " + I18n.fmt("%.1f", held), color = Amber, fontSize = 8.sp, lineHeight = 9.sp,
                                fontFamily = FontFamily.Monospace, maxLines = 1, softWrap = false,
                            )
                        }
                    }
                }
            }
        }
        Chip(S.memories, false, onClick = onMemories)
        Chip(if (vm.busy) "…" else S.exportWav, false, enabled = !vm.busy, onClick = onExport)
        Chip(S.settings, false, onClick = onSettings)
    }
}

/** Une ligne de vumètre de la barre du haut : libellé à largeur fixe, puis la barre. */
@Composable
private fun MeterRow(label: String, color: Color, content: @Composable RowScope.() -> Unit) {
    Row(Modifier.height(11.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(label, color = color, fontSize = 8.sp, lineHeight = 9.sp, maxLines = 1, modifier = Modifier.width(22.dp))
        content()
    }
}

@Composable
private fun TransportPanel(vm: LoopViewModel, tick: State<Long>) {
    val engine = vm.engine
    tick.value
    val locked = engine.locked
    Column(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).background(Panel).padding(8.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Chip("−", false, enabled = !locked, onLongClick = { vm.setBpm(engine.bpm - 10) }) { vm.setBpm(engine.bpm.roundToInt() - 1f) }
            Column(Modifier.width(76.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Text(
                    I18n.fmt("%.1f", engine.bpm),
                    color = if (locked) Amber else TextHi, fontSize = 24.sp,
                    fontWeight = FontWeight.Bold, fontFamily = FontFamily.Monospace,
                )
                Text(if (locked) S.bpmLocked else "BPM", color = TextDim, fontSize = 9.sp)
            }
            Chip("+", false, enabled = !locked, onLongClick = { vm.setBpm(engine.bpm + 10) }) { vm.setBpm(engine.bpm.roundToInt() + 1f) }
            Chip("TAP", false, enabled = !locked, immediate = true) { vm.tapTempo() }
            Chip("${engine.beats}/4", false, enabled = !locked) {
                engine.beats = if (engine.beats >= 7) 2 else engine.beats + 1
                vm.savePrefs()
            }
            Spacer(Modifier.weight(1f))
            BeatLeds(engine)
        }
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Chip(S.click, engine.clickOn, Modifier.weight(1f)) { engine.clickOn = !engine.clickOn; vm.savePrefs() }
            Chip(S.countIn, engine.countIn, Modifier.weight(1.3f)) { engine.countIn = !engine.countIn; vm.savePrefs() }
            val q = engine.quantize
            Chip(
                when (q) { Quantize.OFF -> S.syncFree; Quantize.MEASURE -> S.syncMeasure; Quantize.LOOP -> S.syncLoop },
                q != Quantize.OFF, Modifier.weight(1.7f),
            ) {
                engine.quantize = Quantize.entries[(q.ordinal + 1) % 3]
                vm.savePrefs()
            }
            Chip("MONITOR", engine.monitor, Modifier.weight(1.2f), color = Amber) { engine.monitor = !engine.monitor }
        }
    }
}

@Composable
private fun BeatLeds(engine: LoopEngine) {
    val beats = engine.beats
    val running = engine.running
    val tau = engine.transport
    val beatLen = engine.measureLen.toDouble() / beats
    val showBeat = running && (engine.locked || engine.clickOn || tau < 0)
    val beat = if (showBeat && beatLen >= 1) Math.floorMod(floor(tau / beatLen).toLong(), beats.toLong()).toInt() else -1
    Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
        for (i in 0 until beats) {
            val on = i == beat
            val c = if (tau < 0) Amber else if (i == 0) Red else Green
            Box(Modifier.size(10.dp).clip(CircleShape).background(if (on) c else PanelHi))
        }
    }
}

private enum class Disp(val color: Color) {
    EMPTY(Red), COUNT_IN(Amber), RECORDING(Red), PLAYING(Green), OVERDUB(Amber), STOPPED(Green);

    val label: String
        get() = when (this) {
            EMPTY -> S.stateEmpty
            COUNT_IN -> S.stateReady
            RECORDING -> "REC"
            PLAYING -> "PLAY"
            OVERDUB -> "DUB"
            STOPPED -> "STOP"
        }
}

@Composable
private fun TrackStrip(
    vm: LoopViewModel, tr: Track, tick: State<Long>, modifier: Modifier, onEdit: () -> Unit, onImport: () -> Unit,
) {
    val engine = vm.engine
    val now = tick.value
    val st = tr.state
    val len = tr.len
    val tau = engine.transport
    val running = engine.running
    val disp = when (st) {
        TrackState.EMPTY -> Disp.EMPTY
        TrackState.RECORDING -> if (running && tau < tr.originT) Disp.COUNT_IN else Disp.RECORDING
        TrackState.PLAYING -> Disp.PLAYING
        TrackState.OVERDUBBING -> Disp.OVERDUB
        TrackState.STOPPED -> Disp.STOPPED
    }
    val sr = engine.sampleRate.toFloat()
    val openRec = st == TrackState.RECORDING && len == 0
    val progress = when {
        openRec -> ((tau - tr.originT).coerceAtLeast(0) % engine.sampleRate) / sr
        len > 0 && running -> Math.floorMod(tau - tr.originT, len.toLong()) / len.toFloat()
        else -> 0f
    }
    val time = when {
        disp == Disp.COUNT_IN -> ""
        openRec -> I18n.fmt("%.1f s", (tau - tr.originT) / sr)
        len > 0 -> I18n.fmt("%.1f s", len / sr)
        else -> "—"
    }
    val lit = st == TrackState.RECORDING || st == TrackState.PLAYING || st == TrackState.OVERDUBBING

    Column(
        modifier.clip(RoundedCornerShape(12.dp)).background(Panel).padding(horizontal = 4.dp, vertical = 6.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(5.dp),
    ) {
        // L'en-tête ouvre les réglages de la piste : réverbération, égaliseur, compresseur, hauteur et tempo.
        val editable = true
        val edit by rememberUpdatedState(onEdit)
        val reverb = (tr.reverb * 100).roundToInt()
        val pitch = tr.pitch
        val tempo = tr.tempo
        Column(
            Modifier.fillMaxWidth().clip(RoundedCornerShape(8.dp))
                .background(if (editable) PanelHi.copy(alpha = 0.5f) else Color.Transparent)
                .pointerInput(editable) { if (editable) detectTapGestures { edit() } },
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(5.dp),
        ) {
            Text(
                "${tr.index + 1}" + if (editable) " ✎" else "",
                color = TextHi, fontSize = 18.sp, fontWeight = FontWeight.Black, maxLines = 1,
            )
            Text(disp.label, color = if (st == TrackState.EMPTY || st == TrackState.STOPPED) TextDim else disp.color,
                fontSize = 11.sp, fontWeight = FontWeight.Bold, maxLines = 1)
            if (pitch != 0 || tempo != 100) {
                // piste transformée : on affiche ses réglages à la place de la durée
                Text(
                    (if (pitch > 0) "+$pitch" else "$pitch") + "♪ $tempo%",
                    color = Cyan, fontSize = 10.sp, fontFamily = FontFamily.Monospace, maxLines = 1,
                )
            } else if (reverb > 0 && st != TrackState.RECORDING) {
                Text("RVB $reverb%", color = Cyan, fontSize = 10.sp, fontFamily = FontFamily.Monospace, maxLines = 1)
            } else if ((tr.eqActive || tr.compActive) && st != TrackState.RECORDING) {
                Text(listOfNotNull("EQ".takeIf { tr.eqActive }, "CMP".takeIf { tr.compActive }).joinToString(" "), color = Cyan, fontSize = 10.sp, fontFamily = FontFamily.Monospace, maxLines = 1)
            } else {
                Text(time, color = TextDim, fontSize = 10.sp, fontFamily = FontFamily.Monospace, maxLines = 1)
            }
        }

        val hasLayer = tr.hasLayer
        if (st == TrackState.EMPTY) {
            // une piste vide n'a rien à annuler : le bouton sert à y importer un fichier audio
            Chip("IMPORT", false, Modifier.fillMaxWidth(), enabled = !vm.busy, onClick = onImport)
        } else {
            Chip(if (hasLayer && !tr.layerOn) "REDO" else "UNDO", false, Modifier.fillMaxWidth(), enabled = hasLayer) {
                engine.undoRedo(tr.index)
            }
        }
        Chip("REV", tr.reverse, Modifier.fillMaxWidth(), color = Amber, enabled = len > 0 && st != TrackState.RECORDING) {
            engine.toggleReverse(tr.index)
        }

        PanBar(tr.pan) { tr.pan = it }

        Fader(
            tr.volume, tr.peak, disp.color, Modifier.weight(1f).fillMaxWidth(), nowNanos = now,
            reductionDb = if (tr.compActive) tr.compReductionDb else 0f,
        ) { tr.volume = it }

        LoopButton(disp.color, lit, progress, openRec, 62.dp, onPress = { vm.pressMain(tr.index) }) {
            Text(
                when (st) {
                    TrackState.EMPTY, TrackState.RECORDING -> "●"
                    TrackState.PLAYING -> "●+"
                    TrackState.OVERDUBBING, TrackState.STOPPED -> "▶"
                },
                color = if (lit) Color.Black else disp.color, fontSize = 18.sp, fontWeight = FontWeight.Bold,
            )
        }
        // appui : stop immédiat ; appui maintenu : vide la piste
        Chip(
            "■ STOP", false, Modifier.fillMaxWidth(), color = Red, immediate = true,
            onLongClick = { if (tr.state != TrackState.EMPTY) engine.clear(tr.index) },
        ) {
            if (st == TrackState.STOPPED) vm.message = S.holdStopToClear(tr.index + 1)
            engine.pressStop(tr.index)
        }
    }
}

@Composable
private fun FxPanel(engine: LoopEngine, tick: State<Long>) {
    val fx = engine.fx
    var sel by remember { mutableIntStateOf(0) }
    tick.value
    Row(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).background(Panel).padding(horizontal = 8.dp, vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Text("FX", color = TextDim, fontSize = 11.sp, fontWeight = FontWeight.Bold)
        Chip(S.filter, fx.filterOn) { fx.filterOn = !fx.filterOn; sel = 0 }
        Chip("DELAY", fx.delayOn) { fx.delayOn = !fx.delayOn; sel = 1 }
        Chip("LO-FI", fx.lofiOn) { fx.lofiOn = !fx.lofiOn; sel = 2 }
        Slider(
            value = when (sel) { 0 -> fx.filterAmt; 1 -> fx.delayAmt; else -> fx.lofiAmt },
            onValueChange = { when (sel) { 0 -> fx.filterAmt = it; 1 -> fx.delayAmt = it; else -> fx.lofiAmt = it } },
            modifier = Modifier.weight(1f).height(36.dp),
            colors = SliderDefaults.colors(thumbColor = Cyan, activeTrackColor = Cyan, inactiveTrackColor = PanelHi),
        )
    }
}

/** Sélecteur de banque ; un point signale qu'au moins une de ses pistes tourne. */
@Composable
private fun BankButton(engine: LoopEngine, tick: State<Long>, bank: Int, selected: Boolean, onClick: () -> Unit) {
    tick.value
    val first = bank * LoopEngine.BANK_SIZE
    val active = engine.tracks.drop(first).take(LoopEngine.BANK_SIZE).any {
        it.state == TrackState.RECORDING || it.state == TrackState.PLAYING || it.state == TrackState.OVERDUBBING
    }
    Box(
        Modifier.width(62.dp).height(48.dp).clip(RoundedCornerShape(12.dp))
            .background(if (selected) Cyan.copy(alpha = 0.22f) else PanelHi)
            .onPress { onClick() },
        contentAlignment = Alignment.Center,
    ) {
        Text(
            "${first + 1}–${first + LoopEngine.BANK_SIZE}" + if (active) " ●" else "",
            color = if (selected) Cyan else if (active) Green else TextHi,
            fontSize = 13.sp, fontWeight = FontWeight.Bold, maxLines = 1,
        )
    }
}

@Composable
private fun AllButton(engine: LoopEngine, tick: State<Long>, modifier: Modifier = Modifier) {
    tick.value
    val active = engine.anyActive
    val hasLoops = engine.tracks.any { it.len > 0 }
    Box(
        modifier.height(48.dp).clip(RoundedCornerShape(12.dp))
            .background(if (active) Green.copy(alpha = 0.25f) else PanelHi)
            .onPress(active || hasLoops) { engine.allStartStop() },
        contentAlignment = Alignment.Center,
    ) {
        Text(
            if (active) "■  ALL STOP" else "▶  ALL START",
            color = if (active) Green else if (hasLoops) TextHi else TextDim,
            fontSize = 15.sp, fontWeight = FontWeight.Black, letterSpacing = 2.sp,
        )
    }
}

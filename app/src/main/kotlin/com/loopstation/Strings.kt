package com.loopstation

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import java.util.Locale

enum class Lang(val label: String, val locale: Locale) {
    FR("FRANÇAIS", Locale.FRENCH),
    EN("ENGLISH", Locale.ENGLISH),
}

/**
 * Langue de l'interface, modifiable à chaud : [lang] est un état Compose, donc tout écran qui lit [S]
 * se redessine dès qu'elle change, sans recréer l'activité ni fermer les dialogues ouverts.
 */
object I18n {
    var lang by mutableStateOf(Lang.FR)

    /** Formate avec les conventions de la langue courante (virgule ou point décimal). */
    fun fmt(pattern: String, vararg args: Any?): String = String.format(lang.locale, pattern, *args)
}

/** Textes de l'interface dans la langue courante. */
val S: Strings get() = if (I18n.lang == Lang.EN) En else Fr

private fun hertz(hz: Int) = if (hz >= 1000) I18n.fmt("%.1f kHz", hz / 1000f) else "$hz Hz"

private fun signed(v: Int) = if (v > 0) "+$v" else "$v"

interface Strings {
    // Écran principal
    val micNeeded: String
    val allowMic: String
    val memories: String
    val exportWav: String
    val settings: String
    val bpmLocked: String
    val click: String
    val countIn: String
    val syncFree: String
    val syncMeasure: String
    val syncLoop: String
    val stateEmpty: String
    val stateReady: String
    val filter: String
    fun holdStopToClear(track: Int): String

    // Audio
    fun audioError(raw: String): String
    fun audioInfo(api: String, rate: String, burst: String, exclusive: Boolean, xruns: Int): String

    // Réglages
    val close: String
    val cancel: String
    val settingsTitle: String
    val language: String
    fun latencyComp(ms: Int): String
    val latencyHelp: String
    val measuring: String
    val measureAuto: String
    fun calOk(ms: Int): String
    val calFailed: String
    val calRunning: String
    val calStopLoops: String
    val calIdle: String
    fun nativeEngine(info: String): String
    val clickVolume: String
    val stretchTitle: String
    val stretchHelp: String
    val tip: String
    val clearAll: String
    val limiterTitle: String
    val limiterHelp: String
    fun limiterCeilingLabel(db: Float): String
    fun limiterReduction(db: Float): String
    fun limiterReleaseLabel(ms: Int): String
    val multiTrackTitle: String
    val multiTrackHelp: String
    val clearUpperTracksFirst: String

    // Mémoires
    val memoriesTitle: String
    val name: String
    val save: String
    val noMemories: String
    val load: String
    val delete: String
    fun memorySaved(name: String): String
    fun memoryLoaded(name: String): String
    val nothingToSave: String
    val memoryUnreadable: String
    fun memoryWrongRate(hz: Int): String
    val memoryCorrupt: String

    // Export
    val exportTitle: String
    val exportMix: String
    val exportMixHelp: String
    val exportStems: String
    val exportStemsHelp: String
    val exportWhere: String
    fun mixExported(path: String): String
    val nothingToExport: String
    fun oneTrackExported(path: String): String
    fun tracksExported(count: Int, dir: String): String
    /** Mot utilisé dans le nom des fichiers exportés par piste. */
    val trackFileWord: String

    // Import et découpe
    fun trimTitle(track: Int): String
    val trimHelp: String
    fun trimTruncated(minutes: Int): String
    val start: String
    val end: String
    fun duration(seconds: Float): String
    fun tempoDetected(bpm: Float, beats: Float): String
    fun willMatch(bpm: Float): String
    val tempoUnknown: String
    fun measuresAtTempo(measures: Float): String
    val fullView: String
    val listen: String
    fun addToTrack(track: Int): String
    fun importImpossible(track: Int): String
    fun segmentImported(track: Int): String
    fun faster(percent: Int): String
    fun slower(percent: Int): String
    val noAudioTrack: String
    val unsupportedPcm: String
    val emptyAudio: String

    // Hauteur et tempo d'une piste
    fun trackEditTitle(track: Int): String
    fun reverbLabel(percent: Int): String
    val reverbHelp: String
    val reverbRoomSection: String
    val eqSection: String
    fun eqLowLabel(db: Int): String
    fun eqMidLabel(db: Int): String
    fun eqHighLabel(db: Int): String
    val eqFlat: String
    fun eqFreqLabel(hz: Int): String
    val compSection: String
    val compOff: String
    fun compThresholdLabel(db: Int): String
    fun compRatioLabel(ratio: Float): String
    fun compAttackLabel(ms: Int): String
    fun compReleaseLabel(ms: Int): String
    fun compReduction(db: Float): String
    fun compMakeupLabel(db: Float, auto: Boolean): String
    fun compKneeLabel(db: Int): String
    val compHelp: String
    fun reverbSizeLabel(percent: Int): String
    fun reverbTimeLabel(seconds: Float): String
    val pitchTempoSection: String
    fun pitchLabel(semitones: Int): String
    fun tempoLabel(percent: Int): String
    fun lengthChange(before: Float, after: Float): String
    val tempoSyncHint: String
    val trackEditHelp: String
    val reset: String
    val apply: String
    fun trackTransformed(track: Int): String
    fun transformRefused(track: Int): String
    val transformTooLong: String

    // Divers
    val outOfMemory: String
    fun error(detail: String): String
    val decimalSeparator: String
}

private fun stage(raw: String, output: String, input: String, start: String): String {
    val detail = raw.substringAfter(':', "")
    val name = when (raw.substringBefore(':')) {
        "output" -> output
        "input" -> input
        "start" -> start
        else -> return raw
    }
    return "$name ($detail)"
}

private object Fr : Strings {
    override val micNeeded = "L'accès au micro est nécessaire pour enregistrer des boucles."
    override val allowMic = "Autoriser le micro"
    override val memories = "MÉMOIRES"
    override val exportWav = "EXPORT WAV"
    override val settings = "RÉGLAGES"
    override val bpmLocked = "BPM · FIXÉ"
    override val click = "CLIC"
    override val countIn = "DÉCOMPTE"
    override val syncFree = "SYNC : LIBRE"
    override val syncMeasure = "SYNC : MESURE"
    override val syncLoop = "SYNC : BOUCLE"
    override val stateEmpty = "VIDE"
    override val stateReady = "PRÊT…"
    override val filter = "FILTRE"
    override fun holdStopToClear(track: Int) = "Maintenir STOP pour vider la piste $track"

    override fun audioError(raw: String) = "Audio : " + stage(raw, "sortie", "micro", "démarrage")
    override fun audioInfo(api: String, rate: String, burst: String, exclusive: Boolean, xruns: Int) =
        "$api · $rate Hz · rafale $burst frames · ${if (exclusive) "exclusif" else "partagé"} · $xruns décrochage(s)"

    override val close = "Fermer"
    override val cancel = "Annuler"
    override val settingsTitle = "Réglages"
    override val language = "Langue"
    override fun latencyComp(ms: Int) = "Compensation de latence : $ms ms"
    override val latencyHelp = "Décale les enregistrements pour qu'ils retombent en place sur la boucle. " +
        "À mesurer une fois par appareil (et à refaire avec un casque Bluetooth)."
    override val measuring = "Mesure en cours…"
    override val measureAuto = "Mesurer automatiquement"
    override fun calOk(ms: Int) = "Latence mesurée : $ms ms."
    override val calFailed = "Mesure impossible : débranchez le casque, montez le volume et restez au calme."
    override val calRunning = "Des clics sont émis par le haut-parleur et réécoutés par le micro."
    override val calStopLoops = "Arrêtez les boucles pour lancer la mesure."
    override val calIdle = "Sans casque, volume assez fort, dans un endroit calme."
    override fun nativeEngine(info: String) = "Moteur natif : $info"
    override val clickVolume = "Volume du clic"
    override val stretchTitle = "Étirer les fichiers importés"
    override val stretchHelp = "Cale le fichier sur le tempo du projet, sans changer sa hauteur. " +
        "Désactivé, il est complété par du silence ou coupé."
    override val tip = "Conseil : jouez au casque. Sur haut-parleur, le micro réenregistre les boucles et le clic " +
        "à chaque overdub. MONITOR renvoie le micro dans le casque (à éviter sur haut-parleur : larsen)."
    override val clearAll = "Effacer toutes les pistes"
    override val limiterTitle = "Limiteur de sortie"
    override val limiterHelp = "Empêche le mix de dépasser le plafond, sans saturation. S'applique aussi à l'export du mix."
    override fun limiterCeilingLabel(db: Float) = "Plafond : ${I18n.fmt("%.1f", db)} dB"
    override fun limiterReleaseLabel(ms: Int) = "Relâchement : $ms ms"
    override fun limiterReduction(db: Float) =
        if (db > -0.05f) "Réduction en cours : aucune" else "Réduction en cours : ${I18n.fmt("%.1f", db)} dB"
    override val multiTrackTitle = "Mode multi-pistes (10 pistes)"
    override val multiTrackHelp = "Ajoute les pistes 6 à 10. Les boutons 1–5 et 6–10, en bas de l'écran, " +
        "changent les pistes affichées ; toutes continuent de jouer."
    override val clearUpperTracksFirst = "Videz d'abord les pistes 6 à 10"

    override val memoriesTitle = "Mémoires"
    override val name = "Nom"
    override val save = "Sauver"
    override val noMemories = "Aucune mémoire enregistrée."
    override val load = "Charger"
    override val delete = "Suppr."
    override fun memorySaved(name: String) = "Mémoire « $name » enregistrée"
    override fun memoryLoaded(name: String) = "Mémoire « $name » chargée"
    override val nothingToSave = "Rien à enregistrer"
    override val memoryUnreadable = "Mémoire illisible"
    override fun memoryWrongRate(hz: Int) = "Mémoire enregistrée à $hz Hz, incompatible avec cet appareil"
    override val memoryCorrupt = "Mémoire corrompue"

    override val exportTitle = "Exporter en WAV"
    override val exportMix = "Le mix"
    override val exportMixHelp =
        "Un fichier stéréo, avec les volumes, les panoramiques, la réverbération, les effets actifs " +
            "(FILTRE, DELAY, LO-FI) et le limiteur, sur la durée de la piste la plus longue."
    override val exportStems = "Chaque piste séparément"
    override val exportStemsHelp = "Un fichier mono par piste, sur un cycle de la piste, sans volume, panoramique ni effets du mix, " +
        "pour les remixer ailleurs ; son égaliseur, son compresseur et sa réverbération sont conservés. Les fichiers démarrent tous au même instant."
    override val exportWhere = "Les fichiers vont dans Music/LoopStation."
    override fun mixExported(path: String) = "Mix exporté : $path"
    override val nothingToExport = "Rien à exporter"
    override fun oneTrackExported(path: String) = "1 piste exportée : $path"
    override fun tracksExported(count: Int, dir: String) = "$count pistes exportées dans $dir"
    override val trackFileWord = "piste"

    override fun trimTitle(track: Int) = "Piste $track — choisir le segment"
    override val trimHelp =
        "Faites glisser les curseurs de début et de fin : le segment est rejoué en boucle à chaque déplacement."
    override fun trimTruncated(minutes: Int) = " Seules les $minutes premières minutes du fichier sont chargées."
    override val start = "Début"
    override val end = "Fin"
    override fun duration(seconds: Float) = I18n.fmt("Durée %.2f s", seconds)
    override fun tempoDetected(bpm: Float, beats: Float) =
        I18n.fmt("Tempo détecté : %.1f BPM · segment de %.1f temps", bpm, beats)
    override fun willMatch(bpm: Float) = I18n.fmt(" · sera calé sur %.1f BPM", bpm)
    override val tempoUnknown = "Tempo non détecté"
    override fun measuresAtTempo(measures: Float) = I18n.fmt(" · %.2f mesure(s) au tempo actuel", measures)
    override val fullView = "VUE ENTIÈRE"
    override val listen = "▶ ÉCOUTER"
    override fun addToTrack(track: Int) = "Ajouter à la piste $track"
    override fun importImpossible(track: Int) = "Import impossible : la piste $track n'est pas vide"
    override fun segmentImported(track: Int) = "Segment importé dans la piste $track"
    override fun faster(percent: Int) = ", accéléré de $percent %"
    override fun slower(percent: Int) = ", ralenti de $percent %"
    override val noAudioTrack = "aucune piste audio dans ce fichier"
    override val unsupportedPcm = "format PCM non pris en charge"
    override val emptyAudio = "fichier audio vide ou illisible"

    override fun trackEditTitle(track: Int) = "Piste $track — réglages"
    override fun reverbLabel(percent: Int) = "Réverbération : $percent %"
    override val reverbHelp = "S'entend aussitôt. Suit le volume et le panoramique de la piste."
    override val reverbRoomSection = "Salle — commune à toutes les pistes"
    override val eqSection = "Égaliseur — s'entend aussitôt"
    override fun eqLowLabel(db: Int) = "Graves : ${signed(db)} dB"
    override fun eqMidLabel(db: Int) = "Médiums : ${signed(db)} dB"
    override fun eqHighLabel(db: Int) = "Aigus : ${signed(db)} dB"
    override val eqFlat = "À PLAT"
    override fun eqFreqLabel(hz: Int) = "Fréquence : ${hertz(hz)}"
    override val compSection = "Compresseur — s'entend aussitôt"
    override val compOff = "COUPER"
    override fun compThresholdLabel(db: Int) = if (db == 0) "Seuil : 0 dB (inactif)" else "Seuil : $db dB"
    override fun compRatioLabel(ratio: Float) = "Ratio : ${I18n.fmt("%.1f", ratio)}:1"
    override fun compAttackLabel(ms: Int) = "Attaque : $ms ms"
    override fun compReleaseLabel(ms: Int) = "Relâchement : $ms ms"
    override fun compReduction(db: Float) =
        if (db > -0.05f) "Réduction : aucune" else "Réduction : ${I18n.fmt("%.1f", db)} dB"
    override fun compMakeupLabel(db: Float, auto: Boolean) =
        "Compensation : +${I18n.fmt("%.1f", db)} dB" + if (auto) " (auto)" else ""
    override fun compKneeLabel(db: Int) = if (db == 0) "Genou : dur" else "Genou : $db dB"
    override val compHelp = "Au-dessus du seuil, le son est tassé selon le ratio ; la compensation rend le " +
        "volume perdu, ce qui remonte les passages faibles (AUTO la règle d'après le seuil et le ratio). Une attaque longue laisse passer le début " +
        "des notes ; un relâchement long rend le volume plus lentement."
    override fun reverbSizeLabel(percent: Int) = "Taille : $percent %"
    override fun reverbTimeLabel(seconds: Float) = "Durée : ${I18n.fmt("%.1f", seconds)} s"
    override val pitchTempoSection = "Hauteur et tempo — pris en compte avec « Appliquer »"
    override fun pitchLabel(semitones: Int) =
        "Hauteur : " + (if (semitones > 0) "+" else "") + "$semitones demi-ton" + if (kotlin.math.abs(semitones) > 1) "s" else ""
    override fun tempoLabel(percent: Int) = "Tempo : $percent %"
    override fun lengthChange(before: Float, after: Float) = I18n.fmt("Durée de la boucle : %.2f s → %.2f s", before, after)
    override val tempoSyncHint = "À ×½, ×1 ou ×2, la piste reste calée sur les autres ; à un autre tempo, " +
        "elle tourne à son propre rythme."
    override val trackEditHelp = "Les deux réglages sont indépendants et s'appliquent au son d'origine de la piste : " +
        "0 et 100 % le restituent tel quel. Un overdub enregistré ensuite devient le nouveau son d'origine."
    override val reset = "Réinitialiser"
    override val apply = "Appliquer"
    override fun trackTransformed(track: Int) = "Piste $track modifiée"
    override fun transformRefused(track: Int) = "Piste $track : arrêtez l'enregistrement avant de la modifier"
    override val transformTooLong = "Boucle trop longue ou trop courte à ce tempo"

    override val outOfMemory = "Mémoire insuffisante"
    override fun error(detail: String) = "Erreur : $detail"
    override val decimalSeparator = ","
}

private object En : Strings {
    override val micNeeded = "Microphone access is required to record loops."
    override val allowMic = "Allow microphone"
    override val memories = "MEMORIES"
    override val exportWav = "EXPORT WAV"
    override val settings = "SETTINGS"
    override val bpmLocked = "BPM · LOCKED"
    override val click = "CLICK"
    override val countIn = "COUNT-IN"
    override val syncFree = "SYNC: FREE"
    override val syncMeasure = "SYNC: BAR"
    override val syncLoop = "SYNC: LOOP"
    override val stateEmpty = "EMPTY"
    override val stateReady = "READY…"
    override val filter = "FILTER"
    override fun holdStopToClear(track: Int) = "Hold STOP to clear track $track"

    override fun audioError(raw: String) = "Audio: " + stage(raw, "output", "microphone", "start")
    override fun audioInfo(api: String, rate: String, burst: String, exclusive: Boolean, xruns: Int) =
        "$api · $rate Hz · burst of $burst frames · ${if (exclusive) "exclusive" else "shared"} · $xruns dropout(s)"

    override val close = "Close"
    override val cancel = "Cancel"
    override val settingsTitle = "Settings"
    override val language = "Language"
    override fun latencyComp(ms: Int) = "Latency compensation: $ms ms"
    override val latencyHelp = "Shifts recordings so they land in place on the loop. " +
        "Measure it once per device (and again with Bluetooth headphones)."
    override val measuring = "Measuring…"
    override val measureAuto = "Measure automatically"
    override fun calOk(ms: Int) = "Measured latency: $ms ms."
    override val calFailed = "Measurement failed: unplug headphones, turn the volume up and keep quiet."
    override val calRunning = "Clicks are played through the speaker and picked up by the microphone."
    override val calStopLoops = "Stop the loops to start the measurement."
    override val calIdle = "No headphones, volume fairly high, in a quiet place."
    override fun nativeEngine(info: String) = "Native engine: $info"
    override val clickVolume = "Click volume"
    override val stretchTitle = "Stretch imported files"
    override val stretchHelp = "Fits the file to the project tempo without changing its pitch. " +
        "When off, it is padded with silence or cut."
    override val tip = "Tip: play with headphones. Through the speaker, the microphone re-records the loops and the " +
        "click on every overdub. MONITOR sends the microphone to the headphones (avoid on speaker: feedback)."
    override val clearAll = "Clear all tracks"
    override val limiterTitle = "Output limiter"
    override val limiterHelp = "Keeps the mix under the ceiling, without distortion. Also applies to the mix export."
    override fun limiterCeilingLabel(db: Float) = "Ceiling: ${I18n.fmt("%.1f", db)} dB"
    override fun limiterReleaseLabel(ms: Int) = "Release: $ms ms"
    override fun limiterReduction(db: Float) =
        if (db > -0.05f) "Current reduction: none" else "Current reduction: ${I18n.fmt("%.1f", db)} dB"
    override val multiTrackTitle = "Multitrack mode (10 tracks)"
    override val multiTrackHelp = "Adds tracks 6 to 10. The 1–5 and 6–10 buttons at the bottom of the screen " +
        "switch the tracks shown; all of them keep playing."
    override val clearUpperTracksFirst = "Clear tracks 6 to 10 first"

    override val memoriesTitle = "Memories"
    override val name = "Name"
    override val save = "Save"
    override val noMemories = "No saved memory."
    override val load = "Load"
    override val delete = "Delete"
    override fun memorySaved(name: String) = "Memory “$name” saved"
    override fun memoryLoaded(name: String) = "Memory “$name” loaded"
    override val nothingToSave = "Nothing to save"
    override val memoryUnreadable = "Unreadable memory"
    override fun memoryWrongRate(hz: Int) = "Memory recorded at $hz Hz, incompatible with this device"
    override val memoryCorrupt = "Corrupt memory"

    override val exportTitle = "Export to WAV"
    override val exportMix = "The mix"
    override val exportMixHelp = "One stereo file, with volumes, panning, reverb, the active effects " +
        "(FILTER, DELAY, LO-FI) and the limiter, as long as the longest track."
    override val exportStems = "Each track separately"
    override val exportStemsHelp = "One mono file per track, one cycle of the track, without volume, panning or mix effects, " +
        "to remix elsewhere; its equalizer, compressor and reverb are kept. All files start at the same instant."
    override val exportWhere = "Files go to Music/LoopStation."
    override fun mixExported(path: String) = "Mix exported: $path"
    override val nothingToExport = "Nothing to export"
    override fun oneTrackExported(path: String) = "1 track exported: $path"
    override fun tracksExported(count: Int, dir: String) = "$count tracks exported to $dir"
    override val trackFileWord = "track"

    override fun trimTitle(track: Int) = "Track $track — choose the segment"
    override val trimHelp = "Drag the start and end cursors: the segment is replayed in a loop after each move."
    override fun trimTruncated(minutes: Int) = " Only the first $minutes minutes of the file are loaded."
    override val start = "Start"
    override val end = "End"
    override fun duration(seconds: Float) = I18n.fmt("Length %.2f s", seconds)
    override fun tempoDetected(bpm: Float, beats: Float) =
        I18n.fmt("Detected tempo: %.1f BPM · %.1f-beat segment", bpm, beats)
    override fun willMatch(bpm: Float) = I18n.fmt(" · will be fitted to %.1f BPM", bpm)
    override val tempoUnknown = "Tempo not detected"
    override fun measuresAtTempo(measures: Float) = I18n.fmt(" · %.2f bar(s) at the current tempo", measures)
    override val fullView = "FULL VIEW"
    override val listen = "▶ LISTEN"
    override fun addToTrack(track: Int) = "Add to track $track"
    override fun importImpossible(track: Int) = "Import failed: track $track is not empty"
    override fun segmentImported(track: Int) = "Segment imported into track $track"
    override fun faster(percent: Int) = ", sped up by $percent%"
    override fun slower(percent: Int) = ", slowed down by $percent%"
    override val noAudioTrack = "no audio track in this file"
    override val unsupportedPcm = "unsupported PCM format"
    override val emptyAudio = "empty or unreadable audio file"

    override fun trackEditTitle(track: Int) = "Track $track — settings"
    override fun reverbLabel(percent: Int) = "Reverb: $percent%"
    override val reverbHelp = "Heard immediately. Follows the track's volume and panning."
    override val reverbRoomSection = "Room — shared by all tracks"
    override val eqSection = "Equalizer — heard immediately"
    override fun eqLowLabel(db: Int) = "Low: ${signed(db)} dB"
    override fun eqMidLabel(db: Int) = "Mid: ${signed(db)} dB"
    override fun eqHighLabel(db: Int) = "High: ${signed(db)} dB"
    override val eqFlat = "FLAT"
    override fun eqFreqLabel(hz: Int) = "Frequency: ${hertz(hz)}"
    override val compSection = "Compressor — heard immediately"
    override val compOff = "OFF"
    override fun compThresholdLabel(db: Int) = if (db == 0) "Threshold: 0 dB (off)" else "Threshold: $db dB"
    override fun compRatioLabel(ratio: Float) = "Ratio: ${I18n.fmt("%.1f", ratio)}:1"
    override fun compAttackLabel(ms: Int) = "Attack: $ms ms"
    override fun compReleaseLabel(ms: Int) = "Release: $ms ms"
    override fun compReduction(db: Float) =
        if (db > -0.05f) "Reduction: none" else "Reduction: ${I18n.fmt("%.1f", db)} dB"
    override fun compMakeupLabel(db: Float, auto: Boolean) =
        "Makeup gain: +${I18n.fmt("%.1f", db)} dB" + if (auto) " (auto)" else ""
    override fun compKneeLabel(db: Int) = if (db == 0) "Knee: hard" else "Knee: $db dB"
    override val compHelp = "Above the threshold, the sound is squeezed by the ratio; the makeup gain gives back " +
        "the lost volume, which lifts the quiet parts (AUTO sets it from threshold and ratio). A long attack lets the start of notes through; " +
        "a long release gives the volume back more slowly."
    override fun reverbSizeLabel(percent: Int) = "Size: $percent%"
    override fun reverbTimeLabel(seconds: Float) = "Decay: ${I18n.fmt("%.1f", seconds)} s"
    override val pitchTempoSection = "Pitch and tempo — taken into account with “Apply”"
    override fun pitchLabel(semitones: Int) =
        "Pitch: " + (if (semitones > 0) "+" else "") + "$semitones semitone" + if (kotlin.math.abs(semitones) > 1) "s" else ""
    override fun tempoLabel(percent: Int) = "Tempo: $percent%"
    override fun lengthChange(before: Float, after: Float) = I18n.fmt("Loop length: %.2f s → %.2f s", before, after)
    override val tempoSyncHint = "At ×½, ×1 or ×2 the track stays aligned with the others; at any other tempo " +
        "it runs at its own pace."
    override val trackEditHelp = "Both settings are independent and apply to the track's original sound: " +
        "0 and 100% restore it as it was. An overdub recorded afterwards becomes the new original."
    override val reset = "Reset"
    override val apply = "Apply"
    override fun trackTransformed(track: Int) = "Track $track changed"
    override fun transformRefused(track: Int) = "Track $track: stop recording before changing it"
    override val transformTooLong = "Loop too long or too short at this tempo"

    override val outOfMemory = "Not enough memory"
    override fun error(detail: String) = "Error: $detail"
    override val decimalSeparator = "."
}

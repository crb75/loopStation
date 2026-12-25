# Loop Station

Looper multipiste pour Android, inspiré des loop stations de scène : on enregistre une boucle, elle tourne, et on empile d'autres pistes et overdubs par-dessus, en rythme.

Application native en Kotlin et Jetpack Compose, sans dépendance audio externe.

## Fonctionnalités

- **5 pistes synchronisées**, chacune avec son bouton REC → PLAY → OVERDUB, son fader de volume, son panoramique et son vumètre.
- **Par piste** : STOP, UNDO / REDO du dernier overdub, lecture inversée (REV), effacement (appui long sur STOP).
- **Tempo** : BPM réglable, tap tempo, signature de 2/4 à 7/4, métronome (CLIC) et décompte d'une mesure.
- **Synchronisation** des pistes suivantes sur la mesure, sur la longueur de la première boucle, ou libre.
- **Effets sur le mix** : filtre passe-bas, delay calé sur le tempo, lo-fi.
- **ALL START / STOP**, écoute du micro (MONITOR).
- **Mémoires** : sauvegarde et rechargement de sessions complètes.
- **Sortie stéréo** ; **export WAV** stéréo du mix dans `Music/LoopStation`.
- **Compensation de latence**, réglable à la main ou mesurée automatiquement.

## Prise en main

1. Au premier lancement, autoriser le micro, puis ouvrir **RÉGLAGES → Mesurer automatiquement** (sans casque, volume assez fort, au calme). Sans cette mesure, les overdubs retombent décalés.
2. Appuyer sur le rond rouge d'une piste pour enregistrer, rappuyer pour fermer la boucle : elle se met à tourner.
3. Rappuyer pour superposer un overdub, encore une fois pour revenir en lecture.
4. Enregistrer d'autres pistes : leur longueur est calée selon le mode SYNC.

### Comment le tempo est fixé

- **Sans clic ni décompte**, la première boucle est libre et le tempo en est déduit (entre 70 et 140 BPM).
- **Avec CLIC ou DÉCOMPTE**, la première boucle est arrondie à un nombre entier de mesures au BPM affiché.

Dans les deux cas, le tempo est ensuite verrouillé jusqu'à ce que toutes les pistes soient vidées.

### Conseils

- Jouer **au casque** : sur haut-parleur, le micro réenregistre les boucles et le clic à chaque overdub.
- Refaire la mesure de latence en changeant de sortie audio (casque Bluetooth notamment).
- N'activer MONITOR qu'au casque, sinon larsen.

## Compilation

Prérequis : JDK 17 et le SDK Android (les plateformes manquantes sont téléchargées automatiquement si les licences sont acceptées). Indiquer le chemin du SDK dans `local.properties` (`sdk.dir=…`) ou dans la variable `ANDROID_HOME`.

Compiler l'APK debug :

```bash
./gradlew assembleDebug
```

Installer sur un téléphone branché en USB, débogage activé :

```bash
./gradlew installDebug
```

Lancer les tests unitaires du moteur audio :

```bash
./gradlew testDebugUnitTest
```

Android 8.0 (API 26) minimum.

## Organisation du code

| Fichier | Rôle |
| --- | --- |
| `audio/LoopEngine.kt` | Cœur du looper, indépendant d'Android : transport, pistes, enregistrement, overdub, métronome, effets, calibration. |
| `audio/AudioIo.kt` | Thread temps réel reliant le micro et la sortie du téléphone au moteur. |
| `data/Storage.kt` | Mémoires de session et export WAV. |
| `LoopViewModel.kt` | Réglages persistants, tap tempo, tâches de fond. |
| `ui/` | Interface Compose : écran principal, composants, dialogues. |

Les chemins sont relatifs à `app/src/main/kotlin/com/loopstation/`.

Toutes les pistes partagent un même transport (compteur de frames) : une piste lit `tampon[(transport − origine) mod longueur]`, ce qui les garde en phase quelles que soient leurs longueurs. Chaque piste est mono et placée dans le champ stéréo par son panoramique (loi à puissance constante). L'entrée du micro est écrite avec un décalage égal à la latence aller-retour, pour que ce qui a été joué sur un temps retombe sur ce temps.

## Limites connues

- Entrée **mono** (micro) ; la stéréo vient du panoramique de chaque piste.
- **2 minutes** maximum par boucle.
- Le tempo ne peut plus être modifié une fois la première boucle enregistrée (pas d'étirement temporel).
- Le moteur audio est en Kotlin (`AudioRecord` / `AudioTrack`) : la latence est plus élevée qu'avec un moteur natif.
- L'audio s'arrête quand l'application passe en arrière-plan ; les boucles restent en mémoire.

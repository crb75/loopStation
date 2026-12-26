# Loop Station

Looper multipiste pour Android, inspiré des loop stations de scène : on enregistre une boucle, elle tourne, et on empile d'autres pistes et overdubs par-dessus, en rythme.

Interface en Kotlin et Jetpack Compose ; moteur audio temps réel en C++, avec [Oboe](https://github.com/google/oboe) pour des flux à faible latence.

## Fonctionnalités

- **5 pistes synchronisées**, ou **10 en mode multi-pistes** (deux banques, 1–5 et 6–10, qu'on affiche tour à tour pendant que toutes jouent), chacune avec son bouton REC → PLAY → OVERDUB, son fader de volume, son panoramique et son vumètre.
- **Par piste** : STOP, UNDO / REDO du dernier overdub, lecture inversée (REV), effacement (appui long sur STOP).
- **Égaliseur par piste** : trois bandes (graves, médiums, aigus) de −12 à +12 dB, chacune à fréquence réglable (par défaut 200 Hz, 1 kHz et 4 kHz), réglables en direct dans les réglages de la piste et sauvegardées dans les mémoires.
- **Compresseur par piste** : seuil (jusqu'à −40 dB), ratio (jusqu'à 10:1), attaque (1 à 100 ms), relâchement (20 ms à 1 s) et genou (de dur à 24 dB), placé après l'égaliseur, avec gain de compensation automatique ou réglable (0 à 24 dB) et vumètre de réduction dans les réglages de la piste, repris sur la tranche par une fine barre ambre à droite du vumètre du fader ; réglable en direct et sauvegardé dans les mémoires.
- **Réverbération par piste** : chaque piste dose son envoi vers une réverbération stéréo commune ; le réglage s'entend aussitôt et se trouve dans les réglages de la piste (en touchant son en-tête). La taille de la salle et la durée de la queue (0,3 à 6 s), communes à toutes les pistes, se règlent au même endroit.
- **Hauteur et tempo par piste**, indépendants l'un de l'autre : transposition de ±12 demi-tons et tempo de 50 à 200 %, en touchant l'en-tête de la piste. Les réglages s'appliquent toujours au son d'origine, qu'on retrouve intact en revenant à 0 et 100 %.
- **Tempo** : BPM réglable, tap tempo, signature de 2/4 à 7/4, métronome (CLIC) et décompte d'une mesure.
- **Synchronisation** des pistes suivantes sur la mesure, sur la longueur de la première boucle, ou libre.
- **Effets sur le mix** : filtre passe-bas, delay calé sur le tempo, lo-fi.
- **ALL START / STOP**, écoute du micro (MONITOR).
- **Import** d'un fichier audio (MP3, M4A, WAV, OGG, FLAC…) dans une piste vide :
  - un écran de découpe permet de choisir le segment à garder (curseurs de début et de fin sur la forme d'onde, réécoute en boucle à chaque déplacement) ;
  - le **tempo du fichier est détecté** automatiquement et affiché, avec le nombre de temps du segment ;
  - le segment est **étiré** sans changer de hauteur pour passer au tempo du projet (désactivable dans les réglages).
- **Mémoires** : sauvegarde et rechargement de sessions complètes.
- **Limiteur de sortie** : empêche le mix de dépasser un plafond réglable (−12 à 0 dB, −1 dB par défaut) sans saturation, avec un relâchement réglable (20 ms à 1 s, 150 ms par défaut) ; actif par défaut, il se règle dans les réglages, et un indicateur LIM sous le niveau d'entrée, sur l'écran principal, montre la réduction en cours.
- **Vumètres** d'entrée (IN) et de sortie stéréo (OUT, gauche au-dessus, droite en dessous) sur l'écran principal, avec maintien de crête : un repère reste un peu plus d'une seconde au niveau le plus haut atteint. Les vumètres des faders de piste et l'indicateur LIM ont le même repère.
- **Sortie stéréo** ; **export WAV** dans `Music/LoopStation` : le mix en stéréo, ou chaque piste dans son propre fichier mono (sans volume ni panoramique, toutes calées sur le même instant de départ). L'égaliseur, le compresseur et la réverbération de chaque piste sont inclus dans les deux cas, et les effets actifs (FILTRE, DELAY, LO-FI) ainsi que le limiteur dans le mix ; ils sont rendus comme à l'écoute en boucle : la queue et les échos de la fin reviennent au début du fichier.
- **Compensation de latence**, réglable à la main ou mesurée automatiquement.
- **Interface en français ou en anglais**, basculable à tout moment dans les réglages, sans redémarrage.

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

## Installation

Deux APK prêts à installer sont fournis dans le dépôt :

- [`dist/loopstation-release.apk`](dist/loopstation-release.apk) — version optimisée (environ 6 Mo), à préférer pour l'usage ;
- [`dist/loopstation-debug.apk`](dist/loopstation-debug.apk) — version de débogage (environ 18 Mo), non optimisée.

Les deux sont signées avec une clé de développement : Android demandera d'autoriser l'installation d'applications de source inconnue, et elles ne sont pas publiables sur le Play Store. Elles correspondent au code du commit qui les a ajoutées ou mises à jour.

## Compilation

Prérequis : JDK 17 et le SDK Android. Les plateformes, le NDK et CMake manquants sont téléchargés automatiquement à la première compilation si les licences sont acceptées (prévoir plusieurs centaines de Mo). Indiquer le chemin du SDK dans `local.properties` (`sdk.dir=…`) ou dans la variable `ANDROID_HOME`.

Compiler l'APK debug :

```bash
./gradlew assembleDebug
```

Compiler l'APK release (code réduit par R8, signé avec la clé de débogage ; pour publier, remplacer la signature dans `app/build.gradle.kts`) :

```bash
./gradlew assembleRelease
```

Installer sur un téléphone branché en USB, débogage activé :

```bash
./gradlew installDebug
```

Lancer les tests du moteur audio. Ils tournent directement sur la machine de développement, sans Android, avec les vérifications mémoire du compilateur :

```bash
app/src/main/cpp/run_tests.sh
```

Android 8.0 (API 26) minimum.

## Organisation du code

| Fichier | Rôle |
| --- | --- |
| `cpp/LoopEngine.h`, `.cpp` | Cœur du looper en C++, indépendant d'Android : transport, pistes, enregistrement, overdub, métronome, effets, calibration. |
| `cpp/Tempo.h`, `.cpp` | Détection du tempo des fichiers importés (courbe d'attaques + autocorrélation). |
| `cpp/Eq.h`, `.cpp` | Égaliseur 3 bandes d'une piste. |
| `cpp/Compressor.h`, `.cpp` | Compresseur d'une piste. |
| `cpp/Limiter.h` | Limiteur de la sortie du mix. |
| `cpp/Reverb.h`, `.cpp` | Réverbération stéréo temps réel, partagée par les pistes. |
| `cpp/TimeStretch.h`, `.cpp` | Étirement temporel hors-ligne (WSOLA) et changement de hauteur ; sert à l'import et aux réglages par piste. |
| `cpp/native-lib.cpp` | Flux Oboe (micro + sortie stéréo dans un même callback temps réel) et pont JNI. |
| `cpp/engine_test.cpp` | Tests du moteur. |
| `kotlin/…/audio/LoopEngine.kt` | Façade Kotlin du moteur natif : lecture de l'état, envoi des commandes. |
| `kotlin/…/audio/AudioIo.kt` | Ouverture, fermeture et reprise des flux audio. |
| `kotlin/…/data/Storage.kt` | Mémoires de session et export WAV. |
| `kotlin/…/data/AudioImport.kt` | Décodage d'un fichier audio importé (mono, fréquence du moteur). |
| `kotlin/…/Strings.kt` | Textes de l'interface en français et en anglais, et langue courante. |
| `kotlin/…/LoopViewModel.kt` | Réglages persistants, tap tempo, tâches de fond. |
| `kotlin/…/ui/` | Interface Compose : écran principal, composants, dialogues, découpe des fichiers importés. |

Les chemins sont relatifs à `app/src/main/` ; `…` vaut `com/loopstation`.

Au point de bouclage, la fin d'un enregistrement est raccordée au son capté juste avant son début : pas de baisse de niveau ni de fondu sur l'attaque du premier temps. La lecture d'une piste démarre à plein volume en une milliseconde environ.

Le callback audio ne fait ni allocation, ni libération, ni verrou : l'application lui passe les tampons déjà alloués par une file sans verrou, et récupère de la même façon ceux à libérer.

Toutes les pistes partagent un même transport (compteur de frames) : une piste lit `tampon[(transport − origine) mod longueur]`, ce qui les garde en phase quelles que soient leurs longueurs. Chaque piste est mono et placée dans le champ stéréo par son panoramique (loi à puissance constante). L'entrée du micro est écrite avec un décalage égal à la latence aller-retour, pour que ce qui a été joué sur un temps retombe sur ce temps.

## Limites connues

- Entrée **mono** (micro) ; la stéréo vient du panoramique de chaque piste.
- **2 minutes** maximum par boucle. À l'import, seules les 5 premières minutes du fichier sont chargées pour la découpe.
- Un fichier importé est réduit en mono.
- La détection de tempo peut se tromper d'un facteur 2 (sans conséquence sur l'étirement) et échoue sur les sons sans pulsation nette ; le fichier est alors étiré vers le nombre entier de mesures le plus proche.
- Au-delà d'environ ±30 % de variation de vitesse, l'étirement produit des artefacts audibles ; il en va de même pour les fortes transpositions.
- Les effets du mix (FILTRE, DELAY, LO-FI) s'appliquent à l'export du mix, pas aux pistes exportées séparément.
- Hauteur et tempo d'une piste sont calculés à la validation (une seconde ou deux), pas en continu pendant le jeu. À un tempo autre que ×½, ×1 ou ×2, la piste n'est plus calée sur les autres.
- Le tempo ne peut plus être modifié une fois la première boucle enregistrée (pas d'étirement temporel).
- La latence dépend de l'appareil et du périphérique (très élevée en Bluetooth) : la mesure automatique reste nécessaire.
- L'audio s'arrête quand l'application passe en arrière-plan ; les boucles restent en mémoire.

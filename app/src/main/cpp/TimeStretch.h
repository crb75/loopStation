// Étirement temporel hors-ligne : change la durée d'un son sans changer sa hauteur.
#pragma once

namespace loop {

/**
 * Étire ou comprime `in` (inLen frames mono) pour remplir exactement `out` (outLen frames).
 * Méthode WSOLA : des fenêtres du signal sont recollées à un autre rythme, chacune étant décalée
 * de quelques millisecondes pour se raccorder au mieux à la précédente. Adaptée aux rapports
 * modérés (environ 0,7 à 1,4) ; au-delà, des artefacts deviennent audibles.
 * Renvoie false si la mémoire manque.
 */
bool timeStretch(const float *in, int inLen, float *out, int outLen, int sampleRate);

/**
 * Change la hauteur et la durée d'une boucle, indépendamment l'une de l'autre.
 * `out` (outLen frames) reçoit `in` (inLen frames) ramené à cette durée et transposé de `pitchFactor`
 * (2 = une octave au-dessus, 0,5 = une octave en dessous, 1 = hauteur inchangée).
 *
 * Méthode : étirement temporel (timeStretch) vers une durée intermédiaire, puis rééchantillonnage vers
 * la durée voulue ; c'est le rééchantillonnage qui déplace la hauteur. La boucle est traitée comme
 * cyclique. Renvoie false si la mémoire manque.
 */
bool pitchTempo(const float *in, int inLen, float *out, int outLen, double pitchFactor, int sampleRate);

}  // namespace loop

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

}  // namespace loop

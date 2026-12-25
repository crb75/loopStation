// Estimation du tempo d'un enregistrement.
#pragma once

namespace loop {

/**
 * Estime le tempo de `x` (n frames mono) en battements par minute, entre 50 et 200.
 * Renvoie 0 si le son est trop court (moins de 2 s) ou sans pulsation régulière détectable.
 *
 * Méthode : on extrait une courbe des attaques (hausses d'énergie dans le grave et dans le reste
 * du spectre), puis on cherche par autocorrélation la période à laquelle cette courbe se répète.
 * Entre un tempo et son double ou sa moitié, le choix est guidé par une préférence pour les
 * tempos proches de 120 : le résultat peut donc être juste à un facteur 2 près.
 */
float detectTempo(const float *x, int n, int sampleRate);

}  // namespace loop

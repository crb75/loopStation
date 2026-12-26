#!/bin/sh
# Compile et lance les tests du moteur sur la machine de développement (pas besoin d'Android).
# Les sanitizers vérifient au passage les accès mémoire et les libérations.
set -e
cd "$(dirname "$0")"
out="${TMPDIR:-/tmp}/loopstation_engine_test"
flags=""
if command -v xcrun >/dev/null 2>&1; then
    # macOS : on pointe explicitement la libc++ du SDK, celle des outils en ligne de commande pouvant être périmée
    sdk="$(xcrun --show-sdk-path)"
    flags="-isysroot $sdk -nostdinc++ -isystem $sdk/usr/include/c++/v1"
fi
${CXX:-c++} $flags -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
    LoopEngine.cpp TimeStretch.cpp Tempo.cpp Reverb.cpp Eq.cpp Compressor.cpp engine_test.cpp -o "$out"
"$out"

// Cœur du looper, sans dépendance Android : compilable et testable sur la machine de développement.
//
// Toutes les pistes partagent un transport (compteur de frames). Une piste joue
// buf[(transport - originT) mod len], ce qui garde les pistes en phase quelles que soient leurs
// longueurs. L'entrée est écrite avec un décalage de compensation de latence : ce qui arrive du
// micro à l'instant t a été joué en entendant la boucle à l'instant t - latence.
//
// Fils d'exécution : process() tourne sur le fil audio temps réel et ne fait ni allocation,
// ni libération, ni verrou. Toutes les autres méthodes publiques sont appelées par l'application
// et sérialisées par un mutex ; elles communiquent avec le fil audio par une file sans verrou.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

#include "Compressor.h"
#include "Eq.h"
#include "Limiter.h"
#include "Reverb.h"

namespace loop {

enum class TrackState : int { Empty = 0, Recording, Playing, Overdubbing, Stopped };
enum class Quantize : int { Off = 0, Measure, Loop };
enum class CalState : int { Idle = 0, Running, Ok, Failed };

constexpr int kMaxTracks = 12;
constexpr int kMaxSeconds = 120;
constexpr int kCalClicks = 7;
constexpr int kMaxSeam = 512;  // longueur maximale du raccord de bouclage, en frames

/** Tampon audio dont la taille voyage avec le pointeur (échange atomique entre fils). */
struct Block {
    int size = 0;
    float *data = nullptr;
    static Block *make(int size);  // mis à zéro ; nullptr si mémoire insuffisante
    static void free(Block *b);
};

struct Track {
    std::atomic<TrackState> state{TrackState::Empty};
    std::atomic<Block *> buf{nullptr};    // premier enregistrement ; immuable une fois capturé
    std::atomic<Block *> layer{nullptr};  // dernier overdub, séparé pour undo / redo
    std::atomic<bool> layerOn{false};
    std::atomic<int> len{0};              // 0 tant que le premier enregistrement est ouvert
    std::atomic<int64_t> originT{0};      // position du transport de l'index 0
    std::atomic<int64_t> recTo{INT64_MAX};
    std::atomic<float> volume{0.8f};
    std::atomic<float> pan{0.f};          // -1 gauche … 1 droite
    std::atomic<float> reverb{0.f};       // part du signal envoyée à la réverbération, 0 à 1
    // Égaliseur de la piste, en dB par bande ; appliqué avant le volume, le panoramique et la réverbération
    std::atomic<float> eqLow{0.f};
    std::atomic<float> eqMid{0.f};
    std::atomic<float> eqHigh{0.f};
    std::atomic<float> eqLowHz{Eq3::kLowHz};  // fréquence de chaque bande
    std::atomic<float> eqMidHz{Eq3::kMidHz};
    std::atomic<float> eqHighHz{Eq3::kHighHz};
    // Compresseur de la piste, après l'égaliseur : seuil en dB (0 = inactif) et ratio (1 = inactif)
    std::atomic<float> compThreshold{0.f};
    std::atomic<float> compRatio{4.f};
    std::atomic<float> compAttack{Compressor::kAttackMs};    // millisecondes
    std::atomic<float> compRelease{Compressor::kReleaseMs};
    std::atomic<float> compMakeup{Compressor::kAutoMakeup};  // dB ; négatif = automatique
    std::atomic<float> compKnee{0.f};  // largeur du genou en dB ; 0 = cassure nette
    std::atomic<float> compGain{1.f};  // plus petit gain de compression récent, pour l'affichage (1 = rien de retiré)
    std::atomic<bool> reverse{false};
    std::atomic<float> peak{0.f};
    std::atomic<bool> needsTrim{false};
    // Transformation hauteur / tempo en cours : `orig` garde le son d'avant, pour repartir de lui à chaque
    // nouveau réglage au lieu d'empiler les traitements. Nul quand la piste n'est pas transformée.
    std::atomic<Block *> orig{nullptr};
    std::atomic<float> pitch{0.f};    // demi-tons
    std::atomic<float> tempo{100.f};  // pour cent de la vitesse d'origine
    std::atomic<int> generation{0};   // change à chaque remplacement du contenu de la piste

    // fil audio uniquement
    float gainL = 0, gainR = 0;
    Eq3 eq;
    Compressor comp;
    bool fastStart = false;           // la lecture vient de (re)démarrer : montée de volume quasi immédiate
    float pre[kMaxSeam] = {};         // son capté juste avant le début de la boucle, pour le raccord de bouclage
    bool recActive = false;
    int64_t recFrom = 0;
    int recComp = 0;
    bool guided = false;
    bool stopAfterRec = false;
    bool dubActive = false;
    int64_t dubFrom = 0, dubTo = INT64_MAX;
    int dubComp = 0;
};

/** Effets appliqués au mix stéréo des boucles (pas au métronome). */
class MasterFx {
public:
    explicit MasterFx(int sampleRate);
    void process(float *l, float *r, int n, double beatLen);
    /** Vrai si au moins un effet est actif. */
    bool anyOn() const { return filterOn.load() || delayOn.load() || lofiOn.load(); }
    /** Frames au bout desquelles les effets ont atteint leur régime établi sur un son en boucle. */
    int settleFrames(double beatLen) const;

    std::atomic<bool> filterOn{false};
    std::atomic<float> filterAmt{0.4f};
    std::atomic<bool> delayOn{false};
    std::atomic<float> delayAmt{0.4f};
    std::atomic<bool> lofiOn{false};
    std::atomic<float> lofiAmt{0.5f};

private:
    struct Chan {
        float ic1 = 0, ic2 = 0;
        std::vector<float> dline;
        int dpos = 0, dtail = 0;
        float hold = 0;
        int holdCount = 0;
    };
    void processChan(Chan &c, float *buf, int n, double beatLen);
    int delayTime(double beatLen) const;
    int sr_;
    Chan left_, right_;
};

/**
 * Effets du mix appliqués hors-ligne à un son destiné à tourner en boucle, pour les exports :
 * l / r (n frames) sont remplacés par ce qu'on entend une fois la boucle installée, avec les
 * réglages de « settings ». Les échos de la fin du son se retrouvent donc au début.
 */
void renderFxLoop(const MasterFx &settings, int sampleRate, double beatLen, float *l, float *r, int n);

/** Gains gauche / droite à puissance constante, unitaires au centre. */
void panGains(float pan, float &l, float &r);

class LoopEngine {
public:
    LoopEngine(int sampleRate, int trackCount);
    ~LoopEngine();

    // ---- fil audio ----
    /** in : n frames mono (peut être nullptr) ; out : n frames stéréo entrelacées. */
    void process(const float *in, float *out, int n);

    // ---- application ----
    /** Bouton principal : REC → PLAY → OVERDUB → PLAY… Renvoie false si mémoire insuffisante. */
    bool pressMain(int i);
    void pressStop(int i);
    void clear(int i);
    void undoRedo(int i);
    void toggleReverse(int i);
    void allStartStop();
    void clearAll();
    bool anyActive() const;
    /** Mesure la latence aller-retour haut-parleur → micro. Uniquement à l'arrêt. */
    bool calibrate();
    void resetCalState();
    /** À appeler périodiquement : réduit les tampons surdimensionnés et libère la mémoire retirée. */
    void maintenance();
    /** Copie la piste (overdub actif fusionné). Renvoie false si elle est vide ou en cours d'enregistrement. */
    bool snapshot(int i, std::vector<float> &out);
    /**
     * Place un fichier audio (mono, déjà à la fréquence du moteur) dans une piste vide.
     * `sourceBpm` est le tempo du fichier s'il est connu (voir detectTempo), sinon 0.
     *
     * Premier son du projet, il fixe le tempo ; `sourceBpm` sert alors à compter ses mesures.
     * Sinon sa longueur est calée selon `quantize` :
     *  - avec `stretch` et un tempo connu, il est étiré (sans changer de hauteur) pour passer au tempo
     *    du projet, à un facteur 2 près ; s'il tombe alors à moins de 4 % d'un nombre entier de
     *    mesures il est ajusté pour durer exactement cela, sinon complété par du silence ou coupé ;
     *  - avec `stretch` sans tempo connu, il est étiré vers le nombre entier de mesures le plus proche
     *    (ou 1/2, 1/4, 1/8 de mesure s'il est court) ;
     *  - sans `stretch`, il est complété par du silence ou coupé.
     * Renvoie le rapport d'étirement appliqué (1 = inchangé), ou 0 si la piste n'est pas vide ou
     * faute de mémoire.
     */
    float importTrack(int i, const float *data, int len, bool stretch = false, float sourceBpm = 0);

    /**
     * Change la hauteur (en demi-tons, -12 à +12) et le tempo (en pour cent, 50 à 200) d'une piste,
     * indépendamment l'un de l'autre. Les valeurs sont absolues : elles s'appliquent au son d'origine
     * de la piste, pas au résultat du réglage précédent, et (0, 100) le restitue tel quel.
     * Un autre tempo que 100 change la longueur de la boucle. Un overdub enregistré après coup devient
     * le nouveau son d'origine (hauteur et tempo reviennent à 0 et 100).
     * Renvoie 0 si la transformation est lancée, 1 si la piste est vide ou en cours d'enregistrement,
     * 2 si la boucle obtenue serait trop longue ou trop courte, 3 faute de mémoire.
     */
    int transformTrack(int i, float semitones, float tempoPercent);

    /**
     * Pré-écoute : joue `data` en boucle par-dessus le mix, jusqu'à previewStop() ou un nouvel appel.
     * Sert à écouter un segment de fichier avant de l'importer.
     */
    bool previewStart(const float *data, int len);
    void previewStop();
    /** Position de lecture dans le segment pré-écouté, ou -1 s'il n'y en a pas. */
    std::atomic<int> previewPos{-1};
    // Réverbération commune : taille de la salle (0 à 1) et durée de la queue (secondes)
    std::atomic<float> reverbSize{Reverb::kDefaultSize};
    std::atomic<float> reverbSeconds{Reverb::kDefaultSeconds};
    // Limiteur de sortie : quand il est actif, il remplace l'écrêtage doux de la sortie
    std::atomic<bool> limiterOn{false};
    std::atomic<float> limiterCeiling{Limiter::kDefaultCeilingDb};  // dB
    std::atomic<float> limiterRelease{Limiter::kReleaseMs};         // millisecondes
    std::atomic<float> limiterGain{1.f};  // plus petit gain appliqué récemment (1 = rien de retiré)

    /** Chargement d'une session : loadTrack() pour chaque piste, puis loadCommit(). */
    bool loadTrack(int i, const float *data, int len, int64_t originT, float volume, float pan, bool reverse,
                   float reverb = 0);
    void loadCommit(int measureLen, int loopLen, float bpm, int beats);

    int sampleRate() const { return sr_; }
    int trackCount() const { return trackCount_; }
    int maxFrames() const { return sr_ * kMaxSeconds; }
    int measureLen() const;
    /** Position du transport, négative pendant le décompte. */
    int64_t transport() const { return now.load() - tStart.load(); }

    Track tracks[kMaxTracks];
    MasterFx fx;

    std::atomic<int64_t> now{0};
    std::atomic<bool> running{false};
    std::atomic<int64_t> tStart{0};

    std::atomic<float> bpm{120.f};
    std::atomic<int> beats{4};
    std::atomic<bool> locked{false};
    std::atomic<int> loopLen{0};

    std::atomic<bool> clickOn{false};
    std::atomic<float> clickVolume{0.6f};
    std::atomic<bool> countIn{false};
    std::atomic<Quantize> quantize{Quantize::Measure};
    std::atomic<bool> monitor{false};
    std::atomic<int> latencyFrames{0};

    std::atomic<float> inputPeak{0.f};
    std::atomic<float> outputPeak{0.f};   // le plus fort des deux canaux
    std::atomic<float> outputPeakL{0.f};
    std::atomic<float> outputPeakR{0.f};
    std::atomic<CalState> calState{CalState::Idle};

private:
    enum class CmdType {
        StartRec, CloseRec, StartDub, EndDub, Play, Stop, Clear, UndoRedo,
        StopAll, StartAll, SwapBase, Load, Calibrate, Import, Preview, PreviewStop, Transform
    };
    struct LoadData {
        Block *buf[kMaxTracks] = {};
        int len[kMaxTracks] = {};
        int64_t originT[kMaxTracks] = {};
        float volume[kMaxTracks] = {};
        float pan[kMaxTracks] = {};
        float reverb[kMaxTracks] = {};
        bool reverse[kMaxTracks] = {};
        int measureLen = 0, loopLen = 0, beats = 4;
        float bpm = 120;
    };
    struct Cmd {
        CmdType type;
        int track = 0;
        int64_t t = 0;
        Block *a = nullptr;
        Block *b = nullptr;
        int len = 0;
        bool exact = false;  // Import : longueur déjà calée, à prendre telle quelle
        float bpmHint = 0;   // Import : tempo du fichier s'il est connu
        float pitch = 0, tempo = 100;  // Transform
        int generation = 0;            // Transform : contenu de la piste sur lequel le calcul a porté
        LoadData *load = nullptr;
    };
    struct Garbage {
        Block *block = nullptr;
        LoadData *load = nullptr;
    };

    /** File à un producteur (protégé par apiMutex_) et un consommateur. */
    template <typename T, int N>
    struct Ring {
        T items[N];
        std::atomic<unsigned> head{0}, tail{0};
        bool push(const T &v) {
            unsigned h = head.load(std::memory_order_relaxed);
            if (h - tail.load(std::memory_order_acquire) >= (unsigned) N) return false;
            items[h % N] = v;
            head.store(h + 1, std::memory_order_release);
            return true;
        }
        bool pop(T &v) {
            unsigned t = tail.load(std::memory_order_relaxed);
            if (t == head.load(std::memory_order_acquire)) return false;
            v = items[t % N];
            tail.store(t + 1, std::memory_order_release);
            return true;
        }
    };

    bool snapshotLocked(int i, std::vector<float> &out);  // apiMutex_ déjà pris
    bool post(const Cmd &c);  // libère les tampons de la commande si la file est pleine
    static void freeLoad(LoadData *d);
    void discard(Block *b);   // fil audio : remet un tampon à l'application pour libération

    void processChunk(const float *in, float *out, int n);
    void drainCommands();
    void mixTrack(Track &tr, int64_t tau0, int n);
    void capture(Track &tr, const float *in, int64_t tau0, int n);
    void fadeEdges(float *buf, int len);
    void seamCrossfade(Track &tr, float *buf, int len);
    void updateStates(int64_t tauEnd);
    void addClick(int64_t tau0, int n);
    void startRec(Track &tr, int64_t t, Block *buf);
    void closeRec(Track &tr, int64_t t);
    int64_t decideLength(int64_t dur, int64_t maxLen, bool guided, float bpmHint = 0);
    void play(Track &tr, int64_t t);
    void stop(Track &tr, int64_t t);
    void clearTrack(Track &tr);
    void processCalibration(const float *in, float *out, int n);
    int analyzeCalibration(const float *buf);

    const int sr_;
    const int trackCount_;
    std::atomic<int> lockedMeasureLen_{0};

    std::mutex apiMutex_;
    Ring<Cmd, 256> commands_;
    Ring<Garbage, 256> garbage_;
    LoadData *staging_ = nullptr;  // protégé par apiMutex_

    static constexpr int kChunk = 2048;
    float mixL_[kChunk];
    float mixR_[kChunk];
    // Réverbération partagée : chaque piste y envoie une part de son signal.
    Reverb reverb_;
    Limiter limiter_;
    float meterDecay_ = 0.9f;  // retombée des vumètres sur un bloc
    float sendL_[kChunk];
    float sendR_[kChunk];
    bool sendUsed_ = false;  // une piste a alimenté la réverbération dans ce bloc
    int reverbTail_ = 0;     // frames restant à traiter après la dernière alimentation
    float zeros_[kChunk] = {};
    float rampCoef_;
    float attackCoef_;
    int fadeLen_;
    int seamLen_;
    static constexpr int kRing = 4096;  // puissance de 2
    float ring_[kRing] = {};            // dernières frames d'entrée, indexées par instant d'arrivée

    Block *preview_ = nullptr;  // fil audio
    int previewCursor_ = 0;

    Block *cal_ = nullptr;
    int calPos_ = 0;
    int calPeriod_;
};

}  // namespace loop

#pragma once

#include "beatbox/stages.h"

#include <array>
#include <memory>

namespace beatbox {

// What a voice sounds like, as signed evidence the acoustic fit weighs per drum. Absolute features read the centroid;
// relative ones place the voice among the take's other voices of its kind (voiced or unvoiced), so they say "darkest
// here" rather than "dark". Each is about -1..1 (hiss ones 0..1); 0 is no information.
enum Feature : int {
    kOne,        // constant: a per-drum bias
    kVoiced,     // unvoiced -1 .. voiced 1
    kHissBright, // unvoiced and bright ("ts", "ch"), 0..1
    kHissDark,   // unvoiced and less bright ("psh", "kh"), 0..1
    kAttack,     // consonant: dark ("b", "m") -1 .. bright ("t", "k") 1
    kOpen,       // vowel: closed ("oo", "u", "o") -1 .. open ("a") 1; 0 when unvoiced
    kLow,        // share of energy below 200 Hz, low -1 .. high 1
    kLong,       // log duration: short -1 .. long 1
    kHissLong,   // kLong of a hiss, 0 otherwise
    kDarkest,    // among voiced voices: brightest -1 .. darkest 1 (dark consonant, closed vowel, low)
    kBrighter,   // among unvoiced voices: darkest -1 .. brightest 1
    kLonger,     // among unvoiced voices: shortest -1 .. longest 1
    kHigher,     // among voiced voices: lowest pitch -1 .. highest 1
    kFeatureCount
};

using FeatureWeights = std::array<float, kFeatureCount>;

// Scores are in nats, on the scale of the context prior's log probabilities. The weights that matter most: the
// acoustic rows of kick, snare and closed hat (kAttack, kOpen, kHissBright, kDarkest), contextLiteral and
// contextProduced against them, and profileWeight.
struct InterpreterConfig {
    // Feature scales: the descriptor value at -1 and at 1 (smoothstep between).
    float attackDark = 0.3f, attackBright = 0.7f; // attackBrightness
    float openClosed = 0.12f, openOpen = 0.36f;   // energy share of 600..1600 Hz within 150..1600 Hz, voiced only
    float lowLow = 0.1f, lowHigh = 0.5f;          // lowEnergy
    float hissFrom = 0.45f, hissFull = 0.6f;      // brightness: an unvoiced voice under this is no hiss but tonal
    float hissDull = 0.65f, hissBright = 0.85f;   // brightness of a hiss: dark hiss .. bright hiss
    float voicedLow = 0.3f, voicedHigh = 0.7f;    // voicing: unvoiced .. voiced
    float longCentre = 0.2f;                      // s, kLong 0
    float longOctaves = 2;                        // kLong reaches +-1 this many octaves either side
    // Relative features fade in as the spread in the take reaches these; below, voices count as alike.
    float darkSpread = 1.5f;   // of the darkness sum (-attack - open + low, unsaturated)
    float brightSpread = 0.1f; // brightness
    float lengthSpread = 1;    // octaves of duration
    float pitchSpread = 3;     // semitones

    // Acoustic fit per drum: dot product with the features.
    // clang-format off
    std::array<FeatureWeights, kDrumCount> weights{{
        //  one   voiced hissB  hissD  attack  open   low    long   hissL  dark   bright longer higher
        {   0.0f, 0.5f, -3.0f, -2.0f, -1.25f, -1.0f, 0.75f, 0.0f,  0.0f,  1.5f,  0.0f,  0.0f,  0.0f}, // Kick
        {   0.0f, 0.0f, -1.0f,  1.5f,  1.0f,   1.25f,-0.5f,  0.0f,  0.0f, -0.75f,-1.0f,  0.0f,  0.0f}, // Snare
        {  -0.5f, 0.0f, -1.0f,  0.5f,  1.0f,   1.0f, -0.75f,-1.5f,  0.0f, -0.5f,  0.0f,  0.0f,  0.0f}, // Rim
        {   0.0f, 0.0f,  3.0f,  0.5f,  0.0f,   0.0f,  0.0f,  0.0f, -1.0f,  0.0f,  1.0f, -1.5f,  0.0f}, // ClosedHat
        {  -0.75f,0.0f,  3.0f,  0.5f,  0.0f,   0.0f,  0.0f,  0.0f,  1.5f,  0.0f,  0.5f,  1.5f,  0.0f}, // OpenHat
        {  -1.0f, 0.5f, -3.0f, -2.0f,  0.5f,  -1.5f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  1.0f}, // TomHigh
        {  -1.0f, 0.5f, -3.0f, -2.0f,  0.5f,  -1.5f,  0.25f, 0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f}, // TomMid
        {  -1.0f, 0.5f, -3.0f, -2.0f,  0.5f,  -1.5f,  0.5f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f, -1.0f}, // TomLow
        {  -0.5f, 0.0f,  2.0f,  1.5f,  0.0f,   0.0f,  0.0f,  0.0f,  2.5f,  0.0f,  0.0f,  1.0f,  0.0f}, // Crash
    }};
    // clang-format on

    // Two voices on toms: pitch order against tom order (higher pitch on the lower tom) pays up to tomOrder when they
    // are tomStep semitones apart; the same tom on voices this far apart pays up to sameTomSpread. Penalties only, so
    // more voices on toms earn nothing.
    float tomOrder = 2;
    float tomStep = 2; // semitones
    float sameTomSpread = 1;
    float sameTomFrom = 2, sameTomFull = 5; // semitones

    // Two voices closer than alikeRadius in distance() on drums of different families (kick; snare and rim; hats and
    // crash; toms) pay up to alike, fading with distance. Same syllable ~0.07, different syllables ~0.75 and up.
    float alike = 2;
    float alikeRadius = 0.6f;

    float pairWeight = 1;     // times ContextPrior::pairScore, per pair of drums present
    float profileWeight = 12; // times Profile::match: an explicit teach (~0.86) decides the voice, an approval leans

    // w(dial) on the context prior: dial 0 (literal) .. 1 (produced).
    float contextLiteral = 0.5f;
    float contextProduced = 1;

    // Beam search over voices; exhaustive while 9^(voices - 1) fits.
    int beamWidth = 2048;
    // Drums scoring this far under a voice's best are not tried for it.
    float pruneMargin = 12;
};

std::unique_ptr<Interpreter> makeInterpreter(const InterpreterConfig& config);

// Where a voice hits, as the context prior expects it: 16th steps summed over bars, wrapped into the loop.
VoiceContext voiceContext(const Analysis& analysis, const Voice& voice, const Grid& grid);

}

#include "metrics.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <sstream>

using namespace beatbox;
using namespace beatbox::eval;
using Catch::Approx;

namespace {

std::vector<int> drums(const std::string& tokens) {
    std::vector<int> out;
    std::istringstream in(tokens);
    for (std::string t; in >> t;)
        out.push_back(parseToken(t).drum);
    return out;
}

std::vector<Op> ops(const Alignment& a) {
    std::vector<Op> out;
    for (const Step& s : a.steps)
        out.push_back(s.op);
    return out;
}

}

TEST_CASE("tokens parse to drums, rolls and unknowns", "[eval]") {
    CHECK(parseToken("K").drum == int(Drum::Kick));
    CHECK(parseToken("T3").drum == int(Drum::TomLow));
    CHECK(parseToken("C").drum == int(Drum::Crash));
    const Label roll = parseToken("S~");
    CHECK(roll.drum == int(Drum::Snare));
    CHECK(roll.roll);
    CHECK_FALSE(parseToken("H").roll);
    CHECK(parseToken("clap").drum == kNoDrum);
    CHECK(parseToken("").drum == kNoDrum);
    for (int d = 0; d < kDrumCount; ++d)
        CHECK(parseToken(drumToken(d)).drum == d);
    CHECK(drumToken(kNoDrum) == "?");
}

TEST_CASE("alignment of identical sequences matches everything", "[eval]") {
    const auto l = drums("K H S H");
    const Alignment a = align(l, l);
    CHECK(a.cost == 0);
    CHECK(a.matches == 4);
    CHECK(ops(a) == std::vector<Op>(4, Op::Match));
}

TEST_CASE("alignment counts substitutions, misses and extras", "[eval]") {
    SECTION("substitution") {
        const Alignment a = align(drums("K H S H"), drums("K H K H"));
        CHECK(a.cost == 1);
        CHECK(a.matches == 3);
        CHECK(ops(a) == std::vector{Op::Match, Op::Match, Op::Sub, Op::Match});
    }
    SECTION("missed sound") {
        const Alignment a = align(drums("K H S H"), drums("K S H"));
        CHECK(a.cost == 1);
        CHECK(a.matches == 3);
        CHECK(ops(a) == std::vector{Op::Match, Op::Miss, Op::Match, Op::Match});
        CHECK(a.steps[1].label == 1);
        CHECK(a.steps[1].detected == -1);
    }
    SECTION("split sound") {
        const Alignment a = align(drums("K S"), drums("K K S"));
        CHECK(a.cost == 1);
        CHECK(a.matches == 2);
        const auto o = ops(a);
        CHECK(std::count(o.begin(), o.end(), Op::Extra) == 1);
    }
    SECTION("ties prefer more matches") {
        // Two substitutions or a deletion plus an insertion both cost 2; the second keeps a match.
        const Alignment a = align(drums("K S"), drums("S K"));
        CHECK(a.cost == 2);
        CHECK(a.matches == 1);
    }
    SECTION("unknown labels never match") {
        const Alignment a = align(drums("K clap"), drums("K K"));
        CHECK(a.matches == 1);
        CHECK(a.cost == 1);
    }
    SECTION("empty sides") {
        CHECK(align(drums(""), drums("K S")).cost == 2);
        CHECK(ops(align(drums("K S"), drums(""))) == std::vector{Op::Miss, Op::Miss});
        CHECK(align(drums(""), drums("")).steps.empty());
    }
}

TEST_CASE("best relabelling separates grouping from interpretation", "[eval]") {
    const auto labels = drums("K H S H K H S H");
    SECTION("perfect lanes on wrong drums") {
        const std::vector voiceOf{0, 1, 2, 1, 0, 1, 2, 1};
        const std::vector current{int(Drum::Snare), int(Drum::Kick), int(Drum::Crash)};
        const Relabelling r = bestRelabelling(labels, voiceOf, current);
        CHECK(r.exact);
        CHECK(r.alignment.matches == 8);
        CHECK(r.voiceDrums == drums("K H S"));
    }
    SECTION("two lanes merged: the bigger one wins") {
        const std::vector voiceOf{0, 1, 0, 1, 0, 1, 0, 1};
        const Relabelling r = bestRelabelling(labels, voiceOf, drums("C C"));
        CHECK(r.alignment.matches == 6);
        CHECK(r.voiceDrums[1] == int(Drum::ClosedHat));
    }
    SECTION("split lane maps many voices to one drum") {
        const std::vector voiceOf{0, 1, 2, 3, 0, 1, 2, 1};
        const Relabelling r = bestRelabelling(labels, voiceOf, drums("K K K K"));
        CHECK(r.alignment.matches == 8);
        CHECK(r.voiceDrums == drums("K H S H"));
    }
    SECTION("never worse than the engine's mapping") {
        const std::vector voiceOf{0, 1, 2, 1, 0, 1, 2, 1};
        const Relabelling r = bestRelabelling(labels, voiceOf, drums("K H S"));
        CHECK(r.alignment.matches == 8);
    }
    SECTION("works with a wrong sound count") {
        const auto three = drums("K H S");
        const std::vector voiceOf{0, 1, 1, 2};
        const Relabelling r = bestRelabelling(three, voiceOf, drums("S S S"));
        CHECK(r.alignment.matches == 3);
        CHECK(r.alignment.cost == 1);
    }
    SECTION("too many voices for an exhaustive search falls back to local search") {
        std::vector<int> many, voiceOf;
        for (int i = 0; i < 200; ++i) {
            many.push_back(i % kDrumCount);
            voiceOf.push_back(i % 40);
        }
        const Relabelling r = bestRelabelling(many, voiceOf, std::vector<int>(40, 0));
        CHECK_FALSE(r.exact);
        CHECK(r.alignment.matches >= align(many, std::vector<int>(200, 0)).matches);
    }
}

TEST_CASE("tempo error allows half and double time when asked", "[eval]") {
    CHECK(tempoError(92, 92).strict == Approx(0));
    CHECK(tempoError(96.6, 92).strict == Approx(0.05));
    CHECK(tempoError(87.4, 92).strict == Approx(-0.05));
    const TempoError dbl = tempoError(184, 92);
    CHECK(dbl.strict == Approx(1));
    CHECK(dbl.octave == Approx(0).margin(1e-12));
    const TempoError half = tempoError(47, 92);
    CHECK(half.octave == Approx(1.0 / 46));
    CHECK(tempoError(120, 92).octave == Approx(28.0 / 92));
}

TEST_CASE("rolls pair through the alignment", "[eval]") {
    const auto labels = drums("K S K S");
    const auto detected = drums("K S S K S");
    const Alignment a = align(labels, detected);
    const RollCounts c = countRolls(a, {false, true, false, false}, {false, true, true, false, false});
    CHECK(c.labelled == 1);
    CHECK(c.detected == 2);
    CHECK(c.hits == 1);
}

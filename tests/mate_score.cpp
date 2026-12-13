#include "tt.h"
#include <iostream>
#include <string>

namespace {
bool expect(bool condition, const std::string& message) {
    if (!condition)
        std::cerr << "FAIL: " << message << "\n";
    return condition;
}

bool testMateConversions() {
    bool passed = true;

    for (int ply = 0; ply < MAX_PLY; ++ply) {
        for (int mate = 1; mate <= 16; ++mate) {
            // A positive mate score represents an odd number of plies
            // remaining; a negative mate score represents an even number.
            if (ply + (mate * 2 - 1) <= MAX_PLY) {
                const int score = mateInToScore(mate, ply);
                passed &= expect(scoreToMateIn(score, ply) == mate,
                    "positive mate conversion round-trip at ply " +
                    std::to_string(ply) + ", mate " + std::to_string(mate));
            }

            if (ply + mate * 2 <= MAX_PLY) {
                const int score = mateInToScore(-mate, ply);
                passed &= expect(scoreToMateIn(score, ply) == -mate,
                    "negative mate conversion round-trip at ply " +
                    std::to_string(ply) + ", mate " + std::to_string(mate));
            }
        }
    }

    return passed;
}

bool testTTNormalization() {
    bool passed = true;
    TranspositionTable table;
    table.resize(1);

    constexpr U64 key = 0x123456789ABCDEF0ULL;
    const Move move = makeMove(E2, E4);
    constexpr int depth = 12;

    for (int foundPly = 0; foundPly < 16; ++foundPly) {
        for (int mate = 1; mate <= 8; ++mate) {
            const int positive = mateInToScore(mate, foundPly);
            table.store(key, scoreToTT(positive, foundPly),
                        move, depth, TT_EXACT);
            TTEntry* entry = table.probe(key);
            passed &= expect(entry != nullptr, "positive mate TT entry exists");
            if (entry) {
                for (int probePly = 0; probePly < 16; ++probePly) {
                    const int decoded = scoreFromTT(entry->score, probePly);
                    passed &= expect(decoded == mateInToScore(mate, probePly),
                        "positive TT score preserved from ply " +
                        std::to_string(foundPly) + " to ply " +
                        std::to_string(probePly));
                    passed &= expect(scoreToMateIn(decoded, probePly) == mate,
                        "positive TT mate distance preserved across plies");
                }
            }

            const int negative = mateInToScore(-mate, foundPly);
            table.store(key, scoreToTT(negative, foundPly),
                        move, depth, TT_EXACT);
            entry = table.probe(key);
            passed &= expect(entry != nullptr, "negative mate TT entry exists");
            if (entry) {
                for (int probePly = 0; probePly < 16; ++probePly) {
                    const int decoded = scoreFromTT(entry->score, probePly);
                    passed &= expect(decoded == mateInToScore(-mate, probePly),
                        "negative TT score preserved from ply " +
                        std::to_string(foundPly) + " to ply " +
                        std::to_string(probePly));
                    passed &= expect(scoreToMateIn(decoded, probePly) == -mate,
                        "negative TT mate distance preserved across plies");
                }
            }
        }
    }

    return passed;
}

bool testTerminalCheckmateNormalization() {
    bool passed = true;
    TranspositionTable table;
    table.resize(1);
    constexpr U64 key = 0x0FEDCBA987654321ULL;
    const Move noMove = NULL_MOVE;

    // A checkmated side has a root-relative score of -MATE_SCORE + ply.
    // The TT representation must be identical regardless of where the
    // same terminal position was reached in the search tree.
    for (int foundPly = 0; foundPly < MAX_PLY; ++foundPly) {
        const int terminalScore = -MATE_SCORE + foundPly;
        table.store(key, scoreToTT(terminalScore, foundPly),
                    noMove, MAX_PLY, TT_EXACT);
        TTEntry* entry = table.probe(key);
        passed &= expect(entry != nullptr, "terminal checkmate TT entry exists");
        if (!entry)
            continue;

        passed &= expect(entry->score == -MATE_SCORE,
            "terminal checkmate normalizes to a ply-independent score");

        for (int probePly = 0; probePly < MAX_PLY; ++probePly) {
            const int decoded = scoreFromTT(entry->score, probePly);
            passed &= expect(decoded == -MATE_SCORE + probePly,
                "terminal checkmate score restores at probe ply " +
                std::to_string(probePly));
            passed &= expect(scoreToMateIn(decoded, probePly) == 0,
                "already-checkmated side has zero moves remaining");
        }
    }

    return passed;
}

bool testCentipawnScoresUnchanged() {
    constexpr int scores[] = { -25000, -1200, -100, 0, 100, 1200, 25000 };
    bool passed = true;

    for (int score : scores) {
        for (int ply = 0; ply < MAX_PLY; ++ply) {
            passed &= expect(scoreToTT(score, ply) == score,
                "centipawn score unchanged when stored");
            passed &= expect(scoreFromTT(score, ply) == score,
                "centipawn score unchanged when probed");
            passed &= expect(scoreToMateIn(score, ply) == 0,
                "centipawn score is not classified as mate");
        }
    }

    return passed;
}
}

int main() {
    bool passed = true;
    passed &= testMateConversions();
    passed &= testTTNormalization();
    passed &= testTerminalCheckmateNormalization();
    passed &= testCentipawnScoresUnchanged();

    if (!passed)
        return 1;

    std::cout << "All mate-score and transposition-table tests passed.\n";
    return 0;
}

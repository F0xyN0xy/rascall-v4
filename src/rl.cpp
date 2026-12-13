#include "rl.h"
#include "training_control.h"
#include <cmath>
#include <algorithm>
#include <iostream>
#include <fstream>
#include <random>
#include <cstring>
#include <filesystem>
#include <limits>
#include <utility>

RLTrainer Trainer;


static bool saveTrainingState(const std::string& path, int nextIteration,
                              const std::vector<float>& optimizerWeights,
                              const std::vector<double>& averageSums,
                              int averageCount) {
    namespace fs = std::filesystem;
    const fs::path target(path);
    std::error_code ec;
    if (!target.parent_path().empty()) fs::create_directories(target.parent_path(), ec);
    if (ec) return false;
    const fs::path temporary = target.string() + ".tmp";
    {
        std::ofstream out(temporary, std::ios::trunc);
        if (!out) return false;
        out.precision(std::numeric_limits<double>::max_digits10);
        out << "RASCALL_SPSA_STATE 1\n" << nextIteration << ' ' << averageCount << '\n'
            << optimizerWeights.size() << '\n';
        for (float value : optimizerWeights) out << value << ' ';
        out << '\n' << averageSums.size() << '\n';
        for (double value : averageSums) out << value << ' ';
        out << '\n';
        out.flush();
        if (!out) { out.close(); fs::remove(temporary, ec); return false; }
    }
    fs::remove(target, ec);
    ec.clear();
    fs::rename(temporary, target, ec);
    if (ec) { fs::remove(temporary, ec); return false; }
    return true;
}

static bool loadTrainingState(const std::string& path, int& nextIteration,
                              std::vector<float>& optimizerWeights,
                              std::vector<double>& averageSums,
                              int& averageCount, int expectedDimensions) {
    std::ifstream in(path);
    std::string magic;
    int version = 0;
    std::size_t optimizerCount = 0, averageSize = 0;
    if (!(in >> magic >> version) || magic != "RASCALL_SPSA_STATE" || version != 1)
        return false;
    if (!(in >> nextIteration >> averageCount >> optimizerCount) ||
        nextIteration < 0 || averageCount < 0 ||
        optimizerCount != static_cast<std::size_t>(expectedDimensions)) return false;
    std::vector<float> loadedOptimizer(optimizerCount);
    for (float& value : loadedOptimizer)
        if (!(in >> value) || !std::isfinite(value)) return false;
    if (!(in >> averageSize) ||
        (averageSize != 0 && averageSize != static_cast<std::size_t>(expectedDimensions))) return false;
    std::vector<double> loadedAverage(averageSize);
    for (double& value : loadedAverage)
        if (!(in >> value) || !std::isfinite(value)) return false;
    in >> std::ws;
    if (!in.eof()) return false;
    optimizerWeights = std::move(loadedOptimizer);
    averageSums = std::move(loadedAverage);
    return true;
}

// ── Training opening positions (global, file-scope) ───────────────────────────
static std::vector<std::string> TRAINING_OPENINGS = {
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
    "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/3P4/8/PPP2PPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2",
    "rnbqkbnr/ppp1pppp/8/3p4/3P4/8/PPP2PPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/4p3/8/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2",
    "rnbqkbnr/pp1ppppp/2p5/8/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2",
    "rnbqkb1r/pppppppp/5n2/8/2PP4/8/PP2PPPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkb1r/pppp1ppp/5n2/4p3/2PP4/8/PP2PPPP/RNBQKBNR w KQkq - 0 3",
    "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/2P5/8/PP1PPPPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/ppp2ppp/4p3/3p4/3PP3/8/PPP2PPP/RNBQKBNR b KQkq - 0 3",
    "r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 0 4",
    "r1bqkb1r/pppp1ppp/2n2n2/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 0 3",
    "r1bqkb1r/pppp1ppp/2n2n2/4p3/3PP3/8/PPP2PPP/RNBQKBNR b KQkq - 0 3",
    "rnbqkbnr/ppp2ppp/8/3pp3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 3",
    "rnbqkbnr/pppp1ppp/8/4p3/4PP2/8/PPPP2PP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppppp1p/6p1/8/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2",
    "rnbqkbnr/pppppp2/6p1/7p/3PP3/8/PPP2PPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/2N5/PPPP1PPP/R1BQKBNR b KQkq - 0 2",
    "rnbqkbnr/ppp1pppp/8/3p4/4P3/2N5/PPPP1PPP/R1BQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/4p3/8/3P4/8/PPP2PPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/ppp2ppp/4p3/3p4/3PP3/2N5/PPP2PPP/R1BQKBNR b KQkq - 0 3",
    "rnbqkbnr/pppp1ppp/8/4p3/2P5/2N5/PP1PPPPP/R1BQKBNR b KQkq - 0 2",
    "r1bqkbnr/pppp1ppp/2n5/4p3/2P5/2N5/PP1PPPPP/R1BQKBNR w KQkq - 0 3",
    "rnbqkb1r/pppp1ppp/5n2/4p3/2P5/2N5/PP1PPPPP/R1BQKBNR b KQkq - 0 3",
    "rnbqkbnr/ppp2ppp/4p3/3p4/3P4/2N5/PPP2PPP/R1BQKBNR w KQkq - 0 4",
    "rnbqkbnr/pppp1ppp/8/4p3/3P1B2/8/PPP2PPP/RN1QKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/3P4/5N2/PPP2PPP/RNBQKB1R b KQkq - 0 2",
    "rnbqkb1r/pppp1ppp/5n2/4p3/3P4/5N2/PPP2PPP/RNBQKB1R w KQkq - 0 3",
    "rnbqkbnr/pppp1ppp/8/4p3/2PP4/8/PP2PPPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/ppp1pppp/8/3p4/2PP4/8/PP2PPPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pp1ppppp/2p5/8/2PP4/8/PP2PPPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/2P5/6P1/PP1PPP1P/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppppp1p/6p1/8/2P5/6P1/PP1PPP1P/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/8/5NP1/PPPPPP1P/RNBQKB1R b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/8/5N2/PPPPPPPP/RNBQKB1R w KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/8/3P4/PPP2PPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/8/2P5/PP1PPPPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/8/1P6/P1PPPPPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/8/P7/1PPPPPPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/8/4P3/PPPP1PPP/RNBQK1NR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/8/N7/PPPPPPPP/R1BQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/8/7N/PPPPPPPP/RNBQKB1R b KQkq - 0 2",
    "rnbqkb1r/pppp1ppp/5n2/4p3/8/4P3/PPPP1PPP/RNBQK1NR w KQkq - 0 3",
    "rnbqkbnr/ppp2ppp/4p3/3p4/3P4/4P3/PPP3PP/RNBQKBNR b KQkq - 0 3",
    "rnbqkbnr/pp1ppppp/8/2p5/3P4/8/PPP2PPP/RNBQKBNR w KQkq - 0 2",
    "rnbqkbnr/pp1ppppp/8/2p5/2PP4/8/PP2PPPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/ppp1pppp/8/3p4/2PP4/8/PP2PPPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppppp1p/6p1/8/2PP4/8/PP2PPPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/2P5/2N5/PP1PPPPP/R1BQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/2PP4/2N5/PP2PPPP/R1BQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/3P1P2/8/PPP3PP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/3P2P1/8/PPP1P1PP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/3P4/P7/1PP1PPPP/RNBQKBNR b KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/3P4/1P6/P1P1PPPP/RNBQKBNR b KQkq - 0 2",
};

// ── Weight serialization ──────────────────────────────────────────────────────
// NOTE: PST removed from tunable weights. Only material, pawn structure,
// mobility, and king safety are tuned via SPSA now.
void RLTrainer::weightsToVec(const EvalWeights& w, std::vector<float>& v) {
    v.clear();
    for (int i = 0; i < 5; i++) v.push_back(float(w.material[i]));
    v.push_back(float(w.doubledPawnPenalty));
    v.push_back(float(w.isolatedPawnPenalty));
    // Only ranks 2-7 are used by eval; omit the two dead edge entries.
    for (int i = 1; i < 7; i++) v.push_back(float(w.passedPawnBonus[i]));
    // Only knight through queen mobility is evaluated.
    for (int i = KNIGHT; i <= QUEEN; i++) v.push_back(float(w.mobilityBonus[i]));
    v.push_back(float(w.kingShieldBonus));
}

void RLTrainer::vecToWeights(const std::vector<float>& v, EvalWeights& w) {
    int idx = 0;
    for (int i = 0; i < 5; i++) w.material[i] = static_cast<int>(std::lround(v[idx++]));
    w.doubledPawnPenalty  = static_cast<int>(std::lround(v[idx++]));
    w.isolatedPawnPenalty = static_cast<int>(std::lround(v[idx++]));
    for (int i = 1; i < 7; i++) w.passedPawnBonus[i] = static_cast<int>(std::lround(v[idx++]));
    for (int i = KNIGHT; i <= QUEEN; i++) w.mobilityBonus[i] = static_cast<int>(std::lround(v[idx++]));
    w.kingShieldBonus = static_cast<int>(std::lround(v[idx++]));
}

int RLTrainer::weightDim() {
    // Material(5) + doubled(1) + isolated(1) + passed ranks 2-7(6)
    // + mobility knight-queen(4) + shield(1) = 18 active parameters.
    return 5 + 1 + 1 + 6 + 4 + 1;
}

// ── Game-over detection ───────────────────────────────────────────────────────
bool RLTrainer::isGameOver(Board& b, GameResult& result, int moveCount) {
    // 50-move rule
    if (b.halfmoveClock >= 100) { result = DRAW_RESULT; return true; }

    // Move limit (avoid infinite games)
    if (moveCount >= 500) { result = DRAW_RESULT; return true; }

    // Check for legal moves
    MoveList ml;
    generateMoves(b, ml);
    bool hasLegal = false;
    for (int i = 0; i < ml.count; i++) {
        b.makeMove(ml.moves[i]);
        bool legal = !b.isAttacked(b.kingSquare(~b.sideToMove), b.sideToMove);
        b.unmakeMove();
        if (legal) { hasLegal = true; break; }
    }

    if (!hasLegal) {
        if (b.inCheck()) {
            // Checkmate: current side to move loses
            result = (b.sideToMove == WHITE) ? BLACK_WIN : WHITE_WIN;
        } else {
            result = DRAW_RESULT;  // Stalemate
        }
        return true;
    }

    // Repetition detection (simple: check hash in history)
    int reps = 0;
    for (int i = (int)b.history.size()-2; i >= 0; i -= 2)
        if (b.history[i].hash == b.hash && ++reps >= 2) {
            result = DRAW_RESULT; return true;
        }

    return false;
}

// ── Play one full game from a specified opening ───────────────────────────────
GameResult RLTrainer::playGameFromFen(const EvalWeights& w1, const EvalWeights& w2,
                                      const std::string& fen, EvaluationStats* stats) {
    Board b;
    if (!b.setFEN(fen)) {
        std::cerr << "[RL] Invalid training opening FEN; game skipped\n";
        return DRAW_RESULT;
    }

    SearchLimits lim;
    lim.useBook = false;
    lim.useOpponentModel = false;
    lim.movetime = 0;
    lim.softTime = 0;

    GameResult result = DRAW_RESULT;
    int moveCount = 0;
    while (true) {
        if (isGameOver(b, result, moveCount)) break;
        const EvalWeights savedEW = EW;
        EW = (b.sideToMove == WHITE) ? w1 : w2;
        lim.depth = cfg.selfPlayDepth;
        if (cfg.asymmetricDepth && (moveCount % 4 >= 2))
            lim.depth = cfg.selfPlayDepth + 1;
        TT.clear();
        Engine.stop = false;
        SearchResult sr = Engine.search(b, lim);
        EW = savedEW;
        if (trainingStopRequested()) return DRAW_RESULT;
        if (stats) {
            ++stats->searches;
            stats->totalNodes += sr.nodes;
            stats->totalDepth += static_cast<uint64_t>(sr.depth);
            stats->minDepth = std::min(stats->minDepth, sr.depth);
            stats->maxDepth = std::max(stats->maxDepth, sr.depth);
        }
        if (sr.bestMove == NULL_MOVE) {
            result = DRAW_RESULT;
            break;
        }
        b.makeMove(sr.bestMove);
        ++moveCount;
    }
    return result;
}

GameResult RLTrainer::playGame(EvalWeights& w1, EvalWeights& w2) {
    const std::size_t index = static_cast<std::size_t>(cfg.seed) % TRAINING_OPENINGS.size();
    return playGameFromFen(w1, w2, TRAINING_OPENINGS[index]);
}

float RLTrainer::evaluateSeeded(const EvalWeights& w1, const EvalWeights& w2, int games,
                                uint32_t seed, bool reverseColors, bool validationSet, bool sealedTest, EvaluationStats* stats) {
    if (games <= 0) return 0.5f;
    std::mt19937 rng(seed);
    // Keep a deterministic holdout slice for validation so the tuner is
    // not judged only on the same opening subset used for SPSA updates.
    const std::size_t testPoolSize = std::max<std::size_t>(1, TRAINING_OPENINGS.size() / 6);
    const std::size_t validationPoolSize = std::max<std::size_t>(1, TRAINING_OPENINGS.size() / 6);
    const std::size_t trainingPoolSize = TRAINING_OPENINGS.size() - testPoolSize - validationPoolSize;
    const std::size_t validationStart = trainingPoolSize;
    const std::size_t testStart = validationStart + validationPoolSize;
    const std::size_t firstIndex = sealedTest ? testStart : (validationSet ? validationStart : 0);
    const std::size_t poolSize = sealedTest
        ? testPoolSize
        : (validationSet
            ? validationPoolSize
            : static_cast<std::size_t>(std::clamp(
                  cfg.randomOpenings, 1, static_cast<int>(trainingPoolSize))));
    std::vector<const std::string*> validOpenings;
    validOpenings.reserve(poolSize);
    for (std::size_t i = firstIndex; i < firstIndex + poolSize; ++i) {
        Board probe;
        if (probe.setFEN(TRAINING_OPENINGS[i]))
            validOpenings.push_back(&TRAINING_OPENINGS[i]);
        else
            std::cerr << "[RL] Skipping invalid opening FEN at index " << i << "\n";
    }
    if (validOpenings.empty()) {
        std::cerr << "[RL] No valid training openings available\n";
        return 0.5f;
    }
    std::shuffle(validOpenings.begin(), validOpenings.end(), rng);

    float score = 0.0f;
    for (int i = 0; i < games; ++i) {
        if (trainingStopRequested()) break;
        const std::string& fen = *validOpenings[static_cast<std::size_t>(i) % validOpenings.size()];
        if (((i % 2) == 0) != reverseColors) {
            const GameResult r = playGameFromFen(w1, w2, fen, stats);
            if (trainingStopRequested()) return 0.5f;
            if (r == WHITE_WIN) { score += 1.0f; if (stats) ++stats->wins; }
            else if (r == DRAW_RESULT) { score += 0.5f; if (stats) ++stats->draws; }
            else if (stats) ++stats->losses;
        } else {
            const GameResult r = playGameFromFen(w2, w1, fen, stats);
            if (trainingStopRequested()) return 0.5f;
            if (r == BLACK_WIN) { score += 1.0f; if (stats) ++stats->wins; }
            else if (r == DRAW_RESULT) { score += 0.5f; if (stats) ++stats->draws; }
            else if (stats) ++stats->losses;
        }
    }
    return score / static_cast<float>(games);
}

float RLTrainer::evaluate(EvalWeights& w1, EvalWeights& w2, int games) {
    const uint32_t seed = cfg.seed + static_cast<uint32_t>(evaluationCounter_++);
    return evaluateSeeded(w1, w2, games, seed);
}

// ── SPSA step ─────────────────────────────────────────────────────────────────
bool RLTrainer::spsa_step(int iter) {
    if (trainingStopRequested()) return false;
    const EvalWeights startingWeights = EW;
    const std::vector<float> startingOptimizer = optimizerWeights_;
    const EvalWeights startingBest = bestWeights_;
    const bool startingBestReady = bestWeightsReady_;
    const std::vector<double> startingAverageSums = averageWeightSums_;
    const int startingAverageCount = averageWeightCount_;
    const auto rollbackInterruptedIteration = [&]() {
        EW = startingWeights;
        optimizerWeights_ = startingOptimizer;
        bestWeights_ = startingBest;
        bestWeightsReady_ = startingBestReady;
        averageWeightSums_ = startingAverageSums;
        averageWeightCount_ = startingAverageCount;
        return false;
    };
    int n = weightDim();
    std::mt19937 rng(cfg.seed ^ (0x9E3779B9u * static_cast<uint32_t>(iter + 1)));
    std::bernoulli_distribution bern(0.5);

    // SPSA schedule
    const float ak = static_cast<float>(cfg.a / std::pow(iter + 1.0 + cfg.A, cfg.alpha));
    const float ck = static_cast<float>(cfg.c / std::pow(iter + 1.0, cfg.gamma));

    // Random ±1 perturbation vector (Bernoulli)
    std::vector<float> delta(n);
    for (auto& d : delta) d = bern(rng) ? 1.0f : -1.0f;

    // Keep fractional SPSA updates between iterations. EvalWeights stores
    // integers, so rebuilding this vector from EW every iteration would
    // silently discard almost every small update.
    if (optimizerWeights_.size() != static_cast<std::size_t>(n))
        weightsToVec(EW, optimizerWeights_);
    std::vector<float> w = optimizerWeights_;

    const auto clampVector = [](std::vector<float>& values) {
        constexpr float materialMin[5] = { 50.0f, 200.0f, 200.0f, 300.0f, 500.0f };
        constexpr float materialMax[5] = { 200.0f, 500.0f, 500.0f, 800.0f, 1500.0f };
        for (int i = 0; i < 5; ++i)
            values[i] = std::clamp(values[i], materialMin[i], materialMax[i]);
        values[5] = std::clamp(values[5], -100.0f, 0.0f);
        values[6] = std::clamp(values[6], -200.0f, 0.0f);
        for (int i = 7; i < 13; ++i)
            values[i] = std::clamp(values[i], 0.0f, 300.0f);
        for (int i = 13; i < 17; ++i)
            values[i] = std::clamp(values[i], -20.0f, 20.0f);
        values[17] = std::clamp(values[17], -50.0f, 100.0f);
    };

    // w+ and w-
    std::vector<float> wPlus(n), wMinus(n);
    for (int i = 0; i < n; i++) {
        wPlus[i]  = w[i] + ck * delta[i];
        wMinus[i] = w[i] - ck * delta[i];
    }

    clampVector(wPlus);
    clampVector(wMinus);
    EvalWeights ewPlus, ewMinus;
    vecToWeights(wPlus, ewPlus);
    vecToWeights(wMinus, ewMinus);

    // Estimate gradient
    const int gamesPerCandidate = std::max(2, cfg.gamesPerIter + (cfg.gamesPerIter % 2));
    const uint32_t matchSeed = cfg.seed + 0xA511E9B3u + static_cast<uint32_t>(iter);
    const EvalWeights incumbent = EW;
    EvaluationStats plusStats, minusStats;
    // Both perturbations face the SAME incumbent on the SAME opening sequence
    // and color schedule. This gives SPSA two comparable objective samples.
    const float yPlus = evaluateSeeded(ewPlus, incumbent, gamesPerCandidate, matchSeed, false, false, false, &plusStats);
    if (trainingStopRequested()) return false;
    const float yMinus = evaluateSeeded(ewMinus, incumbent, gamesPerCandidate, matchSeed, false, false, false, &minusStats);
    if (trainingStopRequested()) return false;
    const float yDiff = yPlus - yMinus;  // Positive = w+ is better

    std::cout << "[RL] iter=" << iter+1
              << " ak=" << ak << " ck=" << ck
              << " games_per_candidate=" << gamesPerCandidate
              << " paired_games=" << (gamesPerCandidate * 2)
              << " score_plus=" << yPlus << " score_minus=" << yMinus
              << " winrate_diff=" << yDiff << "\n";
    const auto printSearchStats = [](const char* label, const EvaluationStats& stats) {
        const double avgDepth = stats.searches
            ? double(stats.totalDepth) / stats.searches : 0.0;
        const double avgNodes = stats.searches
            ? double(stats.totalNodes) / stats.searches : 0.0;
        std::cout << "[RL] " << label << " searches=" << stats.searches
                  << " depth_min/avg/max="
                  << (stats.searches ? stats.minDepth : 0) << "/"
                  << avgDepth << "/" << stats.maxDepth
                  << " avg_nodes=" << avgNodes << "\n";
    };
    printSearchStats("SPSA +", plusStats);
    printSearchStats("SPSA -", minusStats);

    // Update weights: retain fractional state between iterations, but report
    // how many serialized integer parameters actually changed this step.
    const std::vector<float> previousW = w;
    float maxAbsUpdate = 0.0f;
    int changedParameters = 0;
    for (int i = 0; i < n; i++) {
        // Use the effective perturbation after clamping so parameters near
        // their bounds do not get a biased denominator.
        const float perturbationSpan = wPlus[i] - wMinus[i];
        if (std::abs(perturbationSpan) > 1e-6f) {
            const float gradient = yDiff / perturbationSpan;
            w[i] += ak * gradient;
        }
    }
    clampVector(w);
    for (int i = 0; i < n; ++i) {
        maxAbsUpdate = std::max(maxAbsUpdate, std::abs(w[i] - previousW[i]));
        if (std::lround(w[i]) != std::lround(previousW[i]))
            ++changedParameters;
    }
    optimizerWeights_ = w;
    vecToWeights(w, EW);
    const EvalWeights candidateWeights = EW;
    std::cout << "[RL] optimizer_update changed_parameters=" << changedParameters
              << "/" << n << " max_abs_update=" << maxAbsUpdate << "\n";

    // Validate the candidate against the best checkpoint before promoting it.
    if (!bestWeightsReady_) {
        bestWeights_ = EW;
        bestWeightsReady_ = true;
    }

    const int validationGames = std::max(2, cfg.validationGames);
    const uint32_t validationSeed = cfg.seed + 0x63D83595u;
    EvaluationStats validationStats;
    const float validationScore = evaluateSeeded(EW, bestWeights_, validationGames,
        validationSeed + static_cast<uint32_t>(iter) * 0x9E3779B9u, false, true, false, &validationStats);
    if (trainingStopRequested()) return rollbackInterruptedIteration();
    const bool candidateKept = validationScore >= 0.50f;
    const bool promotedToBest = validationScore >= 0.55f;
    const bool acceptedForAverage = candidateKept;

    if (promotedToBest) {
        bestWeights_ = EW;
        if (!bestWeights_.save(cfg.bestWeightsFile))
            std::cerr << "[RL] Could not save best checkpoint\n";
        std::cout << "[RL] New best checkpoint (validation score "
                  << validationScore << ")\n";
    } else if (validationScore < 0.50f) {
        EW = bestWeights_;
        weightsToVec(bestWeights_, optimizerWeights_);
        std::cout << "[RL] Candidate rejected; restored best checkpoint\n";
    }

    // Maintain an online arithmetic mean of candidates that at least held
    // their own in validation. This is parameter averaging, not a neural net.
    if (acceptedForAverage) {
        std::vector<float> current;
        weightsToVec(EW, current);
        if (averageWeightSums_.size() != current.size())
            averageWeightSums_.assign(current.size(), 0.0);
        for (std::size_t i = 0; i < current.size(); ++i)
            averageWeightSums_[i] += current[i];
        ++averageWeightCount_;

        std::vector<float> mean(current.size());
        for (std::size_t i = 0; i < current.size(); ++i)
            mean[i] = float(averageWeightSums_[i] / averageWeightCount_);
        EvalWeights averaged = EW;
        vecToWeights(mean, averaged);
        if (!averaged.save(cfg.averageWeightsFile))
            std::cerr << "[RL] Could not write averaged weights\n";
    }

    if (!EW.save(cfg.weightsFile))
        std::cerr << "[RL] Could not write active weights\n";

    {
        std::error_code logError;
        const bool hasLog = std::filesystem::exists(cfg.logFile, logError);
        const auto logSize = hasLog ? std::filesystem::file_size(cfg.logFile, logError) : 0;
        const bool needsHeader = !hasLog || logError || logSize == 0;
        std::ofstream log(cfg.logFile, std::ios::app);
        if (!log) {
            std::cerr << "[RL] Could not append " << cfg.logFile << "\n";
        } else {
            if (needsHeader)
                log << "iteration,seed,match_seed,validation_seed,score_plus,score_minus,score_difference,plus_wins,plus_draws,plus_losses,minus_wins,minus_draws,minus_losses,changed_parameters,max_abs_update,validation_score,candidate_kept,best_checkpoint_updated,validation_wins,validation_draws,validation_losses,validation_min_depth,validation_max_depth,validation_avg_depth,validation_avg_nodes,candidate_pawn,candidate_knight,candidate_bishop,candidate_rook,candidate_queen,candidate_doubled_penalty,candidate_isolated_penalty,candidate_king_shield\n";
            const double avgDepth = validationStats.searches
                ? double(validationStats.totalDepth) / validationStats.searches : 0.0;
            const double avgNodes = validationStats.searches
                ? double(validationStats.totalNodes) / validationStats.searches : 0.0;
            log << (iter + 1) << ',' << cfg.seed << ',' << matchSeed << ','
                << (validationSeed + static_cast<uint32_t>(iter) * 0x9E3779B9u) << ','
                << yPlus << ',' << yMinus << ',' << yDiff << ','
                << plusStats.wins << ',' << plusStats.draws << ',' << plusStats.losses << ','
                << minusStats.wins << ',' << minusStats.draws << ',' << minusStats.losses << ','
                << changedParameters << ',' << maxAbsUpdate << ','
                << validationScore << ',' << (candidateKept ? 1 : 0) << ',' << (promotedToBest ? 1 : 0) << ','
                << validationStats.wins << ',' << validationStats.draws << ',' << validationStats.losses << ','
                << (validationStats.searches ? validationStats.minDepth : 0) << ','
                << validationStats.maxDepth << ',' << avgDepth << ',' << avgNodes << ','
                << candidateWeights.material[PAWN] << ',' << candidateWeights.material[KNIGHT] << ','
                << candidateWeights.material[BISHOP] << ',' << candidateWeights.material[ROOK] << ','
                << candidateWeights.material[QUEEN] << ',' << candidateWeights.doubledPawnPenalty << ','
                << candidateWeights.isolatedPawnPenalty << ',' << candidateWeights.kingShieldBonus << '\n';
        }
    }
    const double validationAvgDepth = validationStats.searches
        ? double(validationStats.totalDepth) / validationStats.searches : 0.0;
    const double validationAvgNodes = validationStats.searches
        ? double(validationStats.totalNodes) / validationStats.searches : 0.0;
    std::cout << "[RL] validation_score=" << validationScore
              << " W/D/L=" << validationStats.wins << "/"
              << validationStats.draws << "/" << validationStats.losses
              << " search_depth_min/avg/max="
              << (validationStats.searches ? validationStats.minDepth : 0) << "/"
              << validationAvgDepth << "/" << validationStats.maxDepth
              << " avg_nodes=" << validationAvgNodes << "\n";
    if (onIterCallback) onIterCallback(iter, validationScore, EW);
    return true;
}

// ── Main training loop ────────────────────────────────────────────────────────
void RLTrainer::train(int totalIter) {
    if (totalIter < 0) totalIter = cfg.iterations;
    evaluationCounter_ = 0;
    const std::filesystem::path weightsPath(cfg.weightsFile);
    if (!weightsPath.parent_path().empty())
        std::filesystem::create_directories(weightsPath.parent_path());
    const std::filesystem::path logPath(cfg.logFile);
    if (!logPath.parent_path().empty())
        std::filesystem::create_directories(logPath.parent_path());
    const std::filesystem::path metadataPath = weightsPath.parent_path() / "run_metadata.txt";
    if (!std::filesystem::exists(metadataPath)) {
        std::ofstream metadata(metadataPath);
        if (metadata) {
            metadata << "Rascall V4 evaluation tuning\n"
                     << "algorithm=SPSA\n"
                     << "compute_backend=CPU (current search has no CUDA implementation)\n"
                     << "seed=" << cfg.seed << "\n"
                     << "iterations=" << totalIter << "\n"
                     << "depth=" << cfg.selfPlayDepth << "\n"
                     << "games_per_candidate=" << std::max(2, cfg.gamesPerIter + (cfg.gamesPerIter % 2)) << "\n"
                     << "paired_training_games_per_iteration=" << (2 * std::max(2, cfg.gamesPerIter + (cfg.gamesPerIter % 2))) << "\n"
                     << "spsa_a=" << cfg.a << "\n"
                     << "spsa_c=" << cfg.c << "\n"
                     << "validation_games=" << cfg.validationGames << "\n"
                     << "baseline_games=" << cfg.baselineGames << "\n"
                     << "opening_sampling=seeded shuffle without replacement within each pool cycle\n"
                     << "validation_seed_policy=deterministic per iteration\n"
                     << "validation_seed=" << (cfg.seed + 0x63D83595u) << "\n"
                     << "baseline_seed=" << (cfg.seed + 0x7F4A7C15u) << "\n"
                     << "random_openings=" << cfg.randomOpenings << "\n"
                     
                     << "spsa_A=" << cfg.A << "\n"
                     << "spsa_alpha=" << cfg.alpha << "\n"
                     << "spsa_gamma=" << cfg.gamma << "\n"
                     << "training_opening_pool_size=" << std::min(cfg.randomOpenings, static_cast<int>(TRAINING_OPENINGS.size() - 2 * std::max<std::size_t>(1, TRAINING_OPENINGS.size() / 6))) << "\n"
                     << "validation_opening_pool_size=" << std::max<std::size_t>(1, TRAINING_OPENINGS.size() / 6) << "\n"
                      << "sealed_test_opening_pool_size=" << std::max<std::size_t>(1, TRAINING_OPENINGS.size() / 6) << "\n"
                      << "asymmetric_depth=" << (cfg.asymmetricDepth ? "true" : "false") << "\n"
                     << "weights_file=" << cfg.weightsFile << "\n"
                     << "best_weights_file=" << cfg.bestWeightsFile << "\n"
                     << "baseline_weights_file=" << cfg.baselineWeightsFile << "\n";
        }
    }


    bool averageFileCleared = false;
    if (cfg.resume) {
        if (!EW.load(cfg.weightsFile) ||
            !bestWeights_.load(cfg.bestWeightsFile) ||
            !baselineWeights_.load(cfg.baselineWeightsFile) ||
            !loadTrainingState(cfg.stateFile, nextIteration_, optimizerWeights_,
                               averageWeightSums_, averageWeightCount_, weightDim())) {
            std::cerr << "[RL] Resume failed: missing or invalid checkpoint files in "
                      << weightsPath.parent_path().string() << "\n";
            return;
        }
        bestWeightsReady_ = true;
        vecToWeights(optimizerWeights_, EW);
        averageFileCleared = false;
        if (averageWeightCount_ > 0 &&
            averageWeightSums_.size() == static_cast<std::size_t>(weightDim())) {
            std::vector<float> mean(averageWeightSums_.size());
            for (std::size_t i = 0; i < mean.size(); ++i)
                mean[i] = static_cast<float>(averageWeightSums_[i] / averageWeightCount_);
            EvalWeights reconstructedAverage = EW;
            vecToWeights(mean, reconstructedAverage);
            averageFileCleared = reconstructedAverage.save(cfg.averageWeightsFile);
        } else {
            std::error_code averageError;
            std::filesystem::remove(cfg.averageWeightsFile, averageError);
            averageFileCleared = !averageError;
        }
        std::cout << "[RL] Resumed at iteration " << nextIteration_ + 1
                  << " from " << cfg.stateFile << "\n";
    } else {
        nextIteration_ = 0;
        EW = EvalWeights{};
        const bool activeLoaded = EW.load(cfg.weightsFile);
        bestWeightsReady_ = bestWeights_.load(cfg.bestWeightsFile);
        if (!activeLoaded && bestWeightsReady_) EW = bestWeights_;
        if (!activeLoaded && !bestWeightsReady_) {
            std::cout << "[RL] Starting from default evaluation weights\n";
            if (!EW.save(cfg.weightsFile))
                std::cerr << "[RL] Could not create " << cfg.weightsFile << "\n";
        } else if (activeLoaded) {
            std::cout << "[RL] Loaded " << cfg.weightsFile << "\n";
        }

        baselineWeights_ = EW;
        weightsToVec(EW, optimizerWeights_);
        if (!baselineWeights_.save(cfg.baselineWeightsFile))
            std::cerr << "[RL] Could not save original baseline weights\n";

        if (!bestWeightsReady_) {
            bestWeights_ = EW;
            bestWeightsReady_ = true;
            if (!bestWeights_.save(cfg.bestWeightsFile))
                std::cerr << "[RL] Could not create best checkpoint\n";
        }

        averageWeightSums_.clear();
        averageWeightCount_ = 0;
        std::error_code averageError;
        std::filesystem::remove(cfg.averageWeightsFile, averageError);
        averageFileCleared = !averageError;
    }

    if (!EW.save(cfg.weightsFile) ||
        !saveTrainingState(cfg.stateFile, nextIteration_, optimizerWeights_,
                           averageWeightSums_, averageWeightCount_)) {
        std::cerr << "[RL] Could not create the initial durable checkpoint. Training aborted.\n";
        return;
    }

    std::cout << "=== RL Training: SPSA self-play ===\n";
    const int gamesPerCandidate = std::max(2, cfg.gamesPerIter + (cfg.gamesPerIter % 2));
    std::cout << "Depth: " << cfg.selfPlayDepth
              << "  Games/candidate: " << gamesPerCandidate
              << "  Paired games/iteration: " << (gamesPerCandidate * 2)
              << "  Iterations: " << (totalIter == 0 ? std::string("unlimited") : std::to_string(totalIter))
              << "  Resume: " << (cfg.resume ? "yes" : "no") << "\n"
              << "Stop safely with Ctrl+C. A checkpoint is saved after every completed iteration.\n\n";

    {
        std::ofstream status(weightsPath.parent_path() / "training_status.txt", std::ios::trunc);
        if (status) status << "status=running\ncompleted_iterations=" << nextIteration_ << "\n";
    }

    bool interrupted = false;
    for (int i = nextIteration_; totalIter == 0 || i < totalIter; ++i) {
        if (trainingStopRequested()) {
            interrupted = true;
            break;
        }
        std::cout << "--- Iteration " << i + 1
                  << (totalIter == 0 ? " (unlimited)" : "/" + std::to_string(totalIter))
                  << " ---\n";
        if (!spsa_step(i)) {
            interrupted = true;
            break;
        }

        nextIteration_ = i + 1;
        if (!EW.save(cfg.weightsFile) ||
            !saveTrainingState(cfg.stateFile, nextIteration_, optimizerWeights_,
                               averageWeightSums_, averageWeightCount_)) {
            std::cerr << "[RL] Checkpoint write failed; stopping to protect the last recoverable state.\n";
            interrupted = true;
            break;
        }

        {
            std::ofstream status(weightsPath.parent_path() / "training_status.txt", std::ios::trunc);
            if (status) status << "status=running\ncompleted_iterations=" << nextIteration_ << "\n";
        }
        std::cout << "[RL] Checkpoint saved. Completed iterations: " << nextIteration_ << "\n";
        std::cout << "[RL] Weights: P=" << EW.material[PAWN]
                  << " N=" << EW.material[KNIGHT]
                  << " B=" << EW.material[BISHOP]
                  << " R=" << EW.material[ROOK]
                  << " Q=" << EW.material[QUEEN] << "\n\n";
    }

    if (trainingStopRequested()) interrupted = true;
    if (interrupted) {
        EW.save(cfg.weightsFile);
        saveTrainingState(cfg.stateFile, nextIteration_, optimizerWeights_,
                          averageWeightSums_, averageWeightCount_);
        std::ofstream status(weightsPath.parent_path() / "training_status.txt", std::ios::trunc);
        if (status) {
            status << "status=stopped_or_interrupted\n"
                   << "completed_iterations=" << nextIteration_ << "\n"
                   << "resume_command=rascall-v4.exe train-resume "
                   << weightsPath.parent_path().string() << " 0\n";
        }
        std::cout << "\n[RL] Training stopped safely. Completed iterations: "
                  << nextIteration_ << "\n"
                  << "[RL] State saved to " << cfg.stateFile << "\n"
                  << "[RL] Resume with: rascall-v4.exe train-resume "
                  << weightsPath.parent_path().string() << " 0\n";
        return;
    }

    // Compare the session average with the best checkpoint before using it.
    std::string finalWeightsSource = "best_checkpoint";
    double averageValidationScore = -1.0;
    EvalWeights averaged;
    if (averageFileCleared && averaged.load(cfg.averageWeightsFile)) {
        averageValidationScore = evaluateSeeded(averaged, bestWeights_,
            std::max(2, cfg.validationGames), cfg.seed + 0xB5297A4Du, false, true);
        if (averageValidationScore >= 0.55f) {
            EW = averaged;
            finalWeightsSource = "averaged_weights";
            std::cout << "[RL] Averaged weights passed validation ("
                      << averageValidationScore << ")\n";
        } else {
            EW = bestWeights_;
            std::cout << "[RL] Keeping best checkpoint; average validation score="
                      << averageValidationScore << "\n";
        }
    } else {
        EW = bestWeights_;
    }

    if (!EW.save(cfg.weightsFile))
        std::cerr << "[RL] Could not save final active weights\n";

    const int comparisonGames = std::max(2, cfg.baselineGames + (cfg.baselineGames % 2));
    const uint32_t selectedSeed = cfg.seed + 0x7F4A7C15u;
    const uint32_t bestSeed = selectedSeed; // Paired baseline comparisons use identical openings/colors.
    EvaluationStats selectedStats, bestStats;
    const float selectedScore = evaluateSeeded(EW, baselineWeights_,
        comparisonGames, selectedSeed, false, false, true, &selectedStats);
    const float bestScore = evaluateSeeded(bestWeights_, baselineWeights_,
        comparisonGames, bestSeed, false, false, true, &bestStats);

    const auto printComparison = [](const char* label, float score, const EvaluationStats& stats) {
        const double avgDepth = stats.searches
            ? double(stats.totalDepth) / stats.searches : 0.0;
        const double avgNodes = stats.searches
            ? double(stats.totalNodes) / stats.searches : 0.0;
        std::cout << "[RL] " << label << " vs original baseline: score=" << score
                  << " W/D/L=" << stats.wins << "/" << stats.draws << "/" << stats.losses
                  << " depth_min/avg/max="
                  << (stats.searches ? stats.minDepth : 0) << "/" << avgDepth << "/" << stats.maxDepth
                  << " avg_nodes=" << avgNodes << "\n";
    };
    printComparison("Selected final weights", selectedScore, selectedStats);
    printComparison("Best checkpoint", bestScore, bestStats);
    std::cout << "[RL] Final weights source: " << finalWeightsSource << "\n";

    {
        std::ofstream report(std::filesystem::path(cfg.weightsFile).parent_path() / "baseline_comparison.txt");
        if (report) {
            const auto writeComparison = [&report](const char* label, float score,
                                                    const EvaluationStats& stats, uint32_t seed) {
                const double avgDepth = stats.searches
                    ? double(stats.totalDepth) / stats.searches : 0.0;
                const double avgNodes = stats.searches
                    ? double(stats.totalNodes) / stats.searches : 0.0;
                report << "[" << label << "]\n"
                       << "score=" << score << "\n"
                       << "wins=" << stats.wins << "\n"
                       << "draws=" << stats.draws << "\n"
                       << "losses=" << stats.losses << "\n"
                       << "games=" << (stats.wins + stats.draws + stats.losses) << "\n"
                       << "search_count=" << stats.searches << "\n"
                       << "search_depth_min=" << (stats.searches ? stats.minDepth : 0) << "\n"
                       << "search_depth_avg=" << avgDepth << "\n"
                       << "search_depth_max=" << stats.maxDepth << "\n"
                       << "average_nodes_per_search=" << avgNodes << "\n"
                       << "seed=" << seed << "\n";
            };
            report << "baseline_weights_file=" << cfg.baselineWeightsFile << "\n"
                   << "best_weights_file=" << cfg.bestWeightsFile << "\n"
                   << "final_weights_file=" << cfg.weightsFile << "\n"
                   << "final_weights_source=" << finalWeightsSource << "\n"
                   << "average_validation_score=" << averageValidationScore << "\n"
                   << "games_per_comparison=" << comparisonGames << "\n";
            writeComparison("selected_final_vs_original", selectedScore, selectedStats, selectedSeed);
            writeComparison("best_checkpoint_vs_original", bestScore, bestStats, bestSeed);
        }
    }

    weightsToVec(EW, optimizerWeights_);
    saveTrainingState(cfg.stateFile, nextIteration_, optimizerWeights_,
                      averageWeightSums_, averageWeightCount_);
    {
        std::ofstream status(weightsPath.parent_path() / "training_status.txt", std::ios::trunc);
        if (status) status << "status=completed\ncompleted_iterations=" << nextIteration_ << "\n";
    }
    std::cout << "=== Training complete! Active weights saved to "
              << cfg.weightsFile << " ===\n";
}

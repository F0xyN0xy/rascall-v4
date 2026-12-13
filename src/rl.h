#pragma once
#include "board.h"
#include "search.h"
#include "eval.h"
#include <vector>
#include <string>
#include <functional>
#include <cstdint>
#include <csignal>

// ── Game outcome ──────────────────────────────────────────────────────────────
enum GameResult { WHITE_WIN = 1, BLACK_WIN = -1, DRAW_RESULT = 0 };

// ── Self-play game record ─────────────────────────────────────────────────────
struct GameRecord {
    std::vector<Move> moves;
    GameResult        result;
};

struct EvaluationStats {
    int wins = 0, draws = 0, losses = 0;
    uint64_t searches = 0, totalNodes = 0, totalDepth = 0;
    int minDepth = MAX_PLY, maxDepth = 0;
};

// ── RL Trainer ────────────────────────────────────────────────────────────────
//
// Uses SPSA (Simultaneous Perturbation Stochastic Approximation) to tune
// evaluation weights. This is the same technique used by Stockfish (Fishtest).
//
// Algorithm:
//   For each iteration:
//     1. Perturb weights +delta and -delta
//     2. Evaluate both perturbations against the same incumbent on paired openings
//     3. Estimate gradient from win-rate difference
//     4. Update weights in gradient direction
//
class RLTrainer {
public:
    struct Config {
        int   selfPlayDepth = 4;      // Search depth for self-play games
        int   gamesPerIter  = 20;     // Games per candidate per SPSA iteration (plus and minus each get this many)
        int   iterations    = 100;    // Total SPSA iterations
        float a             = 100.0f; // SPSA step size; fractional updates accumulate between iterations
        float c             = 10.0f;  // SPSA perturbation size in evaluation-weight units
        float A             = 10.0f;  // Stability constant
        float alpha         = 0.602f; // Step decay exponent
        float gamma         = 0.101f; // Gradient decay exponent
        bool  useBookInTraining = false;   // Never use book for RL
        int   randomOpenings    = 50;      // Number of random FENs to use
        bool  asymmetricDepth   = false;
        std::string weightsFile = "weights.bin";
        std::string bestWeightsFile = "weights.best.bin";
        std::string baselineWeightsFile = "weights.baseline.txt";
        std::string averageWeightsFile = "weights.avg.bin";
        int validationGames = 60;
        int baselineGames = 100;
        uint32_t seed = 20261213;
        std::string logFile = "training_log.csv";
        std::string stateFile = "training_state.txt";
        bool resume = false;
    };

    Config cfg;

    // Run full RL training loop
    void train(int totalIter = -1);

    // Play a single game between two weight configs, return result
    GameResult playGame(EvalWeights& w1, EvalWeights& w2);

    // Evaluate w1 vs w2 over N games, return w1's score (wins + 0.5*draws)
    float evaluate(EvalWeights& w1, EvalWeights& w2, int games);

    // One SPSA iteration
    bool spsa_step(int iter);

    // Callback called after each iteration (for logging/UI)
    std::function<void(int iter, float winrate, const EvalWeights&)> onIterCallback;

private:
    // Get weight values as a flat float array for SPSA perturbation
    void   weightsToVec(const EvalWeights& w, std::vector<float>& v);
    void   vecToWeights(const std::vector<float>& v, EvalWeights& w);
    int    weightDim();
    EvalWeights bestWeights_;
    EvalWeights baselineWeights_;
    std::vector<float> optimizerWeights_;
    std::vector<double> averageWeightSums_;
    int averageWeightCount_ = 0;
    bool bestWeightsReady_ = false;
    int nextIteration_ = 0;

    // Detect game end: returns true if game is over
    bool   isGameOver(Board& b, GameResult& result, int moveCount);
    GameResult playGameFromFen(const EvalWeights& w1, const EvalWeights& w2, const std::string& fen, EvaluationStats* stats = nullptr);
    float evaluateSeeded(const EvalWeights& w1, const EvalWeights& w2, int games, uint32_t seed, bool reverseColors = false, bool validationSet = false, bool sealedTest = false, EvaluationStats* stats = nullptr);
    uint64_t evaluationCounter_ = 0;
};

extern RLTrainer Trainer;
extern std::vector<std::string> OPENING_FENS;

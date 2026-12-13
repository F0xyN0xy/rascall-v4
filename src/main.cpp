#include "uci.h"
#include "bitboard.h"
#include "tt.h"
#include "rl.h"
#include "training_control.h"
#include "pgn_recorder.h"
#include <iostream>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <csignal>
#include <string>
#include <unordered_map>

volatile std::sig_atomic_t g_trainingStopRequested = 0;

static void handleTrainingSignal(int) {
    g_trainingStopRequested = 1;
}

static bool loadTrainingMetadata(const std::filesystem::path& runDir, RLTrainer::Config& cfg) {
    std::ifstream input(runDir / "run_metadata.txt");
    if (!input) return false;

    std::unordered_map<std::string, std::string> values;
    std::string line;
    while (std::getline(input, line)) {
        const std::size_t split = line.find('=');
        if (split != std::string::npos)
            values[line.substr(0, split)] = line.substr(split + 1);
    }

    const auto get = [&values](const char* key) -> const std::string* {
        const auto it = values.find(key);
        return it == values.end() ? nullptr : &it->second;
    };

    try {
        const auto* seed = get("seed");
        const auto* depth = get("depth");
        const auto* games = get("games_per_candidate");
        const auto* validation = get("validation_games");
        const auto* baseline = get("baseline_games");
        if (!seed || !depth || !games || !validation || !baseline) return false;

        cfg.seed = static_cast<uint32_t>(std::stoul(*seed));
        cfg.selfPlayDepth = std::stoi(*depth);
        cfg.gamesPerIter = std::stoi(*games);
        cfg.validationGames = std::stoi(*validation);
        cfg.baselineGames = std::stoi(*baseline);
        if (const auto* v = get("random_openings")) cfg.randomOpenings = std::stoi(*v);
        if (const auto* v = get("spsa_a")) cfg.a = std::stof(*v);
        if (const auto* v = get("spsa_c")) cfg.c = std::stof(*v);
        if (const auto* v = get("spsa_A")) cfg.A = std::stof(*v);
        if (const auto* v = get("spsa_alpha")) cfg.alpha = std::stof(*v);
        if (const auto* v = get("spsa_gamma")) cfg.gamma = std::stof(*v);
        if (const auto* v = get("asymmetric_depth"))
            cfg.asymmetricDepth = (*v == "true" || *v == "1");
    } catch (...) {
        return false;
    }
    return cfg.selfPlayDepth > 0 && cfg.gamesPerIter >= 2 &&
           cfg.validationGames >= 2 && cfg.baselineGames >= 2;
}

static void configureTrainingPaths(RLTrainer::Config& cfg, const std::string& runDir) {
    cfg.weightsFile = runDir + "/weights.active.txt";
    cfg.bestWeightsFile = runDir + "/weights.best.txt";
    cfg.baselineWeightsFile = runDir + "/weights.baseline.txt";
    cfg.averageWeightsFile = runDir + "/weights.average.txt";
    cfg.logFile = runDir + "/training_log.csv";
    cfg.stateFile = runDir + "/training_state.txt";
}

static void beginTrainingSignals() {
    g_trainingStopRequested = 0;
    std::signal(SIGINT, handleTrainingSignal);
#ifdef SIGTERM
    std::signal(SIGTERM, handleTrainingSignal);
#endif
#ifdef SIGBREAK
    std::signal(SIGBREAK, handleTrainingSignal);
#endif
}

int main(int argc, char* argv[]) {
    std::error_code pathError;
    const auto executablePath = std::filesystem::absolute(argc > 0 ? argv[0] : "rascall-v4", pathError);
    if (!pathError && executablePath.has_parent_path())
        GameRecorder.setOutputDirectory(executablePath.parent_path() / "games");
    else
        std::cerr << "[PGN] Could not resolve executable directory; using ./games\n";

    initAttacks();
    Zobrist::init();
    TT.resize(64);

    if (argc >= 2 && std::string(argv[1]) == "train") {
        // Zero iterations means run continuously until Ctrl+C.
        const int iters = (argc >= 3) ? std::stoi(argv[2]) : 0;
        const int depth = (argc >= 4) ? std::stoi(argv[3]) : 4;
        int games = (argc >= 5) ? std::stoi(argv[4]) : 12;
        games = std::max(2, games);
        if (games % 2 != 0) ++games;
        const uint32_t seed = (argc >= 6) ? static_cast<uint32_t>(std::stoul(argv[5])) : 20261213u;
        const std::string runDir = (argc >= 7) ? argv[6]
            : ("training/runs/continuous-" + std::to_string(seed));
        const int validationGamesArg = (argc >= 8) ? std::stoi(argv[7]) : 20;
        const int baselineGamesArg = (argc >= 9) ? std::stoi(argv[8]) : 100;
        const int validationGames = std::max(2, validationGamesArg + (validationGamesArg % 2));
        const int baselineGames = std::max(2, baselineGamesArg + (baselineGamesArg % 2));

        if (iters < 0 || depth < 1 || std::filesystem::exists(runDir)) {
            std::cerr << "Invalid training arguments or run directory already exists: " << runDir
                      << "\nUse 0 iterations for continuous training and choose a new run directory.\n";
            return 2;
        }

        Trainer.cfg = RLTrainer::Config{};
        Trainer.cfg.iterations = iters;
        Trainer.cfg.selfPlayDepth = depth;
        Trainer.cfg.gamesPerIter = games;
        Trainer.cfg.seed = seed;
        Trainer.cfg.randomOpenings = 50;
        Trainer.cfg.validationGames = validationGames;
        Trainer.cfg.baselineGames = baselineGames;
        Trainer.cfg.resume = false;
        configureTrainingPaths(Trainer.cfg, runDir);

        std::cout << "Starting SPSA training: "
                  << (iters == 0 ? "unlimited iterations" : std::to_string(iters) + " iterations")
                  << ", depth " << depth << ", " << games << " games/candidate, validation "
                  << validationGames << ", sealed final test pool, seed " << seed
                  << "\nCompute backend: CPU (no CUDA search implementation)"
                  << "\nRun directory: " << runDir
                  << "\nPress Ctrl+C to stop safely.\n";
        beginTrainingSignals();
        Trainer.train(iters);
        return 0;
    }

    if (argc >= 2 && std::string(argv[1]) == "train-resume") {
        if (argc < 3) {
            std::cerr << "Usage: rascall-v4.exe train-resume <run_dir> [total_iterations]\n";
            return 2;
        }
        const std::string runDir = argv[2];
        const int totalIterations = (argc >= 4) ? std::stoi(argv[3]) : 0;
        if (totalIterations < 0) {
            std::cerr << "Total iterations must be zero (unlimited) or a positive target.\n";
            return 2;
        }

        Trainer.cfg = RLTrainer::Config{};
        if (!loadTrainingMetadata(runDir, Trainer.cfg)) {
            std::cerr << "Could not load compatible run metadata from " << runDir
                      << "\nThis resume command requires a run created by the continuous trainer.\n";
            return 2;
        }
        Trainer.cfg.iterations = totalIterations;
        Trainer.cfg.resume = true;
        configureTrainingPaths(Trainer.cfg, runDir);

        std::cout << "Resuming training from " << runDir
                  << "\nTarget iterations: "
                  << (totalIterations == 0 ? "unlimited" : std::to_string(totalIterations))
                  << "\nPress Ctrl+C to stop safely.\n";
        beginTrainingSignals();
        Trainer.train(totalIterations);
        return 0;
    }

    std::cerr << "Rascall v4 ready. Waiting for UCI commands.\n";
    uciLoop();
    return 0;
}

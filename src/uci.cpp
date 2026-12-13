#include "uci.h"
#include "movegen.h"
#include "gensfen.h"
#include "pgn_recorder.h"
#include "opponent_model.h"
#include <algorithm>
#include <string>
#include <iostream>
#include <sstream>
#include <thread>
#include <fstream>
#include <chrono>
#include <set>
#include <utility>

// ── Global state ──────────────────────────────────────────────────────────────
static Board gBoard;
static std::thread searchThread;
static bool isPondering = false;
static int ponderSoftTime = 0;
static int ponderHardTime = 0;
static SearchLimits currentLimits;
static bool useBook = true;
static bool usePonder = true;
static bool useOpponentModel = true;
static int configuredDepth = 0; // 0 = no fixed depth cap
static Color engineColor = WHITE;
static bool engineColorKnown = false;
static std::string pgnOpponentName = "Opponent";
static std::string uciOpponentName;
static std::set<std::pair<uint64_t, Move>> observedOpponentMoves;

// ── Parse position ────────────────────────────────────────────────────────────
static std::string inferTerminalResult(const Board& position);

static void parsePosition(const std::string& line) {
    std::istringstream ss(line);
    std::string token;
    ss >> token; // "position"

    ss >> token;
    std::string recordingStartFen;
    if (token == "startpos") {
        gBoard.setStartPos();
        recordingStartFen = gBoard.getFEN();
        ss >> token; // might be "moves"
    } else if (token == "fen") {
        std::string fen;
        while (ss >> token && token != "moves")
            fen += token + " ";
        gBoard.setFEN(fen);
        recordingStartFen = gBoard.getFEN();
    }

    GameRecorder.reset(recordingStartFen.empty() ? gBoard.getFEN() : recordingStartFen);
    while (ss >> token) {
        if (token == "moves") continue;
        Move m = strToMove(gBoard, token);
        if (m != NULL_MOVE) {
            if (engineColorKnown && gBoard.sideToMove != engineColor &&
                gBoard.fullmoveNum <= 20) {
                const auto key = std::make_pair(gBoard.hash, m);
                if (observedOpponentMoves.insert(key).second)
                    Opponent.recordMove(gBoard.hash, m);
            }
            GameRecorder.append(gBoard, m);
            gBoard.makeMove(m);
        }
    }
    GameRecorder.saveActive();
    if (GameRecorder.hasMoves()) {
        const std::string result = inferTerminalResult(gBoard);
        if (result != "*") GameRecorder.setResult(result);
    }
}

static std::string inferTerminalResult(const Board& position) {
    Board board = position;
    MoveList moves;
    generateMoves(board, moves);

    bool hasLegalMove = false;
    for (int i = 0; i < moves.count; ++i) {
        board.makeMove(moves.moves[i]);
        const bool legal =
            !board.isAttacked(board.kingSquare(~board.sideToMove), board.sideToMove);
        board.unmakeMove();
        if (legal) {
            hasLegalMove = true;
            break;
        }
    }

    if (!hasLegalMove) {
        if (!board.inCheck()) return "1/2-1/2";
        return board.sideToMove == WHITE ? "0-1" : "1-0";
    }

    // Only infer automatic draw rules. Threefold and the 50-move rule are
    // claimable, so reaching their thresholds alone does not prove a result.
    if (board.halfmoveClock >= 150 || board.repetitionCount() >= 5)
        return "1/2-1/2";

    return "*";
}

// ── FAST game phase estimate (no movegen!) ────────────────────────────────────
static int estimateGamePhaseFast(const Board& b) {
    int npm = popcount(b.occ[2] & ~b.pieceBB(WHITE, PAWN) & ~b.pieceBB(BLACK, PAWN)
                          & ~b.pieceBB(WHITE, KING) & ~b.pieceBB(BLACK, KING));
    return npm;
}

// ── FAST complexity estimate (no movegen!) ────────────────────────────────────
static int estimateComplexityFast(const Board& b) {
    int complexity = 0;
    complexity += popcount(b.occ[2]) * 2;
    complexity += popcount(b.pieceBB(WHITE, PAWN) | b.pieceBB(BLACK, PAWN));
    if (b.inCheck()) complexity += 30;
    complexity += std::abs(popcount(b.occ[WHITE]) - popcount(b.occ[BLACK])) * 3;
    return complexity;
}

// ── Calculate adaptive time allocation ──────────────────────────────────────
static void calculateTimeLimits(int myTime, int myInc, int movestogo,
                                int& softMs, int& hardMs, const Board& b) {
    softMs = hardMs = 0;
    if (myTime <= 0) return;

    // Reserve a small amount for GUI/UCI overhead and returning bestmove.
    const int overhead = std::min(100, std::max(20, myTime / 100));
    const int usable = std::max(1, myTime - overhead);

    const int phase = estimateGamePhaseFast(b);
    const int complexity = estimateComplexityFast(b);

    // Use the GUI's explicit moves-to-go when available. Otherwise estimate
    // remaining moves conservatively from the size of the clock.
    int expectedMoves = movestogo > 0
        ? std::clamp(movestogo, 1, 80)
        : (myTime < 30'000 ? 42 : myTime < 120'000 ? 38 :
           myTime < 600'000 ? 42 : 48);

    // Preserve more time in the opening; allow more precise endgame decisions.
    if (phase > 24) expectedMoves += 5;
    else if (phase <= 6) expectedMoves = std::max(18, expectedMoves - 7);
    else if (phase <= 12) expectedMoves = std::max(22, expectedMoves - 3);

    double complexityFactor = 1.0;
    if (b.inCheck()) complexityFactor += 0.20;
    if (complexity >= 55) complexityFactor += 0.15;
    else if (complexity >= 40) complexityFactor += 0.08;
    else if (complexity < 18) complexityFactor -= 0.12;
    complexityFactor = std::clamp(complexityFactor, 0.80, 1.35);

    const double incrementContribution =
        std::min(double(myInc) * 0.80, double(usable) * 0.04);
    const double optimum =
        (double(usable) / expectedMoves + incrementContribution) * complexityFactor;

    // Short clocks get stricter per-move caps to reduce flagging risk.
    const double softFractionCap = myTime <= 120'000 ? 0.06 : 0.08;
    const double hardFractionCap = myTime <= 120'000 ? 0.12 : 0.18;
    const int softCap = std::max(1, int(usable * softFractionCap));
    const int hardCap = std::max(softCap, int(usable * hardFractionCap));

    softMs = std::clamp(int(optimum), 1, softCap);
    const double hardMultiplier = myTime <= 30'000 ? 2.4 : 3.0;
    const double incrementFloor = std::min(250.0, double(myInc));
    hardMs = std::clamp(
        int(std::max(optimum * hardMultiplier, optimum + incrementFloor)),
        softMs, hardCap);

    softMs = std::min(softMs, usable);
    hardMs = std::min(std::max(hardMs, softMs), usable);
}

// ── Search lifecycle and legal fallback ───────────────────────────────────────
static void stopSearch() {
    if (searchThread.joinable()) {
        Engine.stop = true;
        searchThread.join();
    }
}

static bool isLegalMove(Board& board, Move move) {
    MoveList moves;
    generateMoves(board, moves);
    for (int i = 0; i < moves.count; ++i) {
        if (moves.moves[i] != move) continue;
        board.makeMove(move);
        bool legal = !board.isAttacked(board.kingSquare(~board.sideToMove), board.sideToMove);
        board.unmakeMove();
        return legal;
    }
    return false;
}

static Move firstLegalMove(Board b) {
    MoveList moves;
    generateMoves(b, moves);
    for (int i = 0; i < moves.count; ++i) {
        if (isLegalMove(b, moves.moves[i])) return moves.moves[i];
    }
    return NULL_MOVE;
}

// Obtain a legal predicted reply from the transposition table's child position.
// UCI's "bestmove X ponder Y" means Y is the opponent's predicted response.
static Move findPonderReply(Board board, Move bestMove) {
    if (bestMove == NULL_MOVE || !isLegalMove(board, bestMove)) return NULL_MOVE;

    board.makeMove(bestMove);
    TTEntry* entry = TT.probe(board.hash);
    if (!entry || entry->move == NULL_MOVE) {
        board.unmakeMove();
        return NULL_MOVE;
    }

    Move reply = entry->move;
    bool legal = isLegalMove(board, reply);
    board.unmakeMove();
    return legal ? reply : NULL_MOVE;
}

// ── Start search thread ───────────────────────────────────────────────────────
static void startSearch(const SearchLimits& lim) {
    stopSearch();
    Engine.stop = false;
    if (lim.ponder) Engine.setTimeLimits(0, 0);
    currentLimits = lim;

    // Snapshot the position before launching the worker. The UCI thread may
    // receive another command while the search is running.
    Board searchBoard = gBoard;
    searchThread = std::thread([lim, searchBoard]() mutable {
        SearchResult result = Engine.search(searchBoard, lim);
        Move bestMove = result.bestMove;

        // A stop during the first iteration can leave the search without a PV.
        // UCI still requires a bestmove response, so return a legal fallback.
        // Validate the root result before returning it to the GUI. A stale
        // or corrupted PV/TT move must never be played.
        if (bestMove == NULL_MOVE || !isLegalMove(searchBoard, bestMove))
            bestMove = firstLegalMove(searchBoard);

        if (bestMove == NULL_MOVE) {
            std::cout << "bestmove 0000" << std::endl;
        } else {
            Move reply = result.ponderMove;
            if (reply == NULL_MOVE) reply = findPonderReply(searchBoard, bestMove);
            else {
                Board afterBest = searchBoard;
                afterBest.makeMove(bestMove);
                if (!isLegalMove(afterBest, reply)) reply = NULL_MOVE;
            }
            std::cout << "bestmove " << moveToStr(bestMove);
            if (reply != NULL_MOVE) std::cout << " ponder " << moveToStr(reply);
            std::cout << std::endl;
            // Keep the internal board and PGN in sync even if this move ends
            // the game and the GUI never sends another position command.
            GameRecorder.append(searchBoard, bestMove);
            GameRecorder.saveActive();
            gBoard.makeMove(bestMove);
        }
    });
}

// ── Parse go command ──────────────────────────────────────────────────────────
static void parseGo(const std::string& line) {
    stopSearch();
    std::istringstream ss(line);
    std::string token;
    ss >> token; // "go"

    SearchLimits lim;
    lim.depth = configuredDepth > 0 ? configuredDepth : MAX_PLY;
    lim.useOpponentModel = useOpponentModel;
    if (!engineColorKnown) {
        engineColor = gBoard.sideToMove;
        engineColorKnown = true;
    }
    const std::string opponentName = !uciOpponentName.empty()
        ? uciOpponentName
        : (Opponent.name() == "default" ? pgnOpponentName : Opponent.name());
    GameRecorder.setPlayers(
        engineColor == WHITE ? "Rascall v4" : opponentName,
        engineColor == BLACK ? "Rascall v4" : opponentName);
    int wtime = 0, btime = 0, winc = 0, binc = 0, movestogo = 0;
    bool doPonder = false;
    bool depthSet = false;

    while (ss >> token) {
        if (token == "depth")     { ss >> lim.depth; depthSet = true; }
        if (token == "movetime")  { ss >> lim.movetime; }
        if (token == "infinite")  { lim.infinite = true; }
        if (token == "wtime")     { ss >> wtime; }
        if (token == "btime")     { ss >> btime; }
        if (token == "winc")      { ss >> winc; }
        if (token == "binc")      { ss >> binc; }
        if (token == "movestogo") { ss >> movestogo; }
        if (token == "ponder")    { doPonder = true; }
    }

    doPonder = doPonder && usePonder;

    // Probe the opening book, but do not return an instant move. Instead,
    // use it as the first root-search candidate so Rascall still evaluates
    // the position before choosing its move.
    if (useBook && !doPonder && !lim.infinite && lim.movetime == 0 && !depthSet) {
        Move bookMove = Book.probe(gBoard);
        if (bookMove != NULL_MOVE && isLegalMove(gBoard, bookMove))
            lim.bookMove = bookMove;
    }

    // Time management
    if (!lim.movetime && !lim.infinite && !depthSet) {
        int myTime = (gBoard.sideToMove == WHITE) ? wtime : btime;
        int myInc  = (gBoard.sideToMove == WHITE) ? winc  : binc;

        if (myTime > 0) {
            int softMs, hardMs;
            calculateTimeLimits(myTime, myInc, movestogo, softMs, hardMs, gBoard);
            lim.softTime = softMs;
            lim.movetime = hardMs;

            // Diagnostics go to stderr so they never interfere with UCI stdout.
            std::cerr << "[TimeManager] clock=" << myTime
                      << " increment=" << myInc
                      << " movesToGo=" << movestogo
                      << " soft=" << softMs
                      << " hard=" << hardMs
                      << '\n';
        }
    }

    if (doPonder) {
        isPondering = true;
        lim.ponder = true;
        lim.infinite = true;
        lim.depth = MAX_PLY;

        // Keep the clock budget calculated from the go command. It starts
        // counting only when ponderhit arrives, not while the engine thinks.
        ponderSoftTime = lim.softTime;
        ponderHardTime = lim.movetime;
        lim.movetime = 0;
        lim.softTime = 0;
    } else {
        isPondering = false;
        ponderSoftTime = 0;
        ponderHardTime = 0;
    }

    startSearch(lim);
}

// ── Main UCI loop ─────────────────────────────────────────────────────────────
void uciLoop() {
    if (!EW.load("weights.bin")) {
        if (EW.load("weights.best.bin"))
            std::cerr << "[Weights] Loaded best checkpoint as active weights\n";
        else
            std::cerr << "[Weights] No valid weight file; using built-in defaults\n";
    }

    if (!Book.loadPolyglot("book.bin")) {
        std::cerr << "info string No external book, using built-in repertoire\n";
        Book.initBuiltinRepertoire();
    }

    gBoard.setStartPos();
    std::string line;

    while (std::getline(std::cin, line)) {
        std::istringstream ss(line);
        std::string cmd;
        ss >> cmd;

        if (cmd == "uci") {
            std::cout << "id name Rascall v4" << std::endl;
            std::cout << "id author FoxyNet475" << std::endl;
            std::cout << "option name Hash type spin default 64 min 1 max 1024" << std::endl;
            std::cout << "option name Depth type spin default 0 min 0 max 64" << std::endl;
            std::cout << "option name BookFile type string default book.bin" << std::endl;
            std::cout << "option name UseBook type check default true" << std::endl;
            std::cout << "option name Ponder type check default true" << std::endl;
            std::cout << "option name OpponentName type string default default" << std::endl;
            std::cout << "option name UCI_Opponent type string default none" << std::endl;
            std::cout << "option name UseOpponentModel type check default true" << std::endl;
            std::cout << "uciok" << std::endl;
        }
        else if (cmd == "isready") {
            std::cout << "readyok" << std::endl;
        }
        else if (cmd == "ucinewgame") {
            stopSearch();
            Opponent.save();
            if (GameRecorder.hasMoves()) {
                const std::string finalResult = inferTerminalResult(gBoard);
                if (finalResult != "*") GameRecorder.setResult(finalResult);
            }
            GameRecorder.finish();
            observedOpponentMoves.clear();
            engineColorKnown = false;
            TT.clear();
            gBoard.setStartPos();
            isPondering = false;
            ponderSoftTime = 0;
            ponderHardTime = 0;
        }
        else if (cmd == "setoption") {
            stopSearch();
            std::string marker, name;
            ss >> marker >> name;
            std::string remainder;
            std::getline(ss, remainder);
            const std::size_t valuePos = remainder.find("value");
            std::string value = valuePos == std::string::npos
                ? std::string() : remainder.substr(valuePos + 5);
            const auto first = value.find_first_not_of(" \t");
            value = first == std::string::npos ? std::string() : value.substr(first);
            if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
                value = value.substr(1, value.size() - 2);
            std::string val;
            std::istringstream valueStream(value);
            valueStream >> val;
            if (name == "Hash") {
                int mb = std::stoi(val);
                TT.resize(mb);
            }
            else if (name == "BookFile") {
                if (!Book.loadPolyglot(val)) {
                    Book.initBuiltinRepertoire();
                }
            }
            else if (name == "UseBook") {
                useBook = (val == "true");
            }
            else if (name == "Ponder") {
                usePonder = (val == "true");
            }
            else if (name == "Depth") {
                const int d = std::stoi(val);
                if (d >= 0 && d <= 64) {
                    configuredDepth = d;
                    currentLimits.depth = d > 0 ? d : MAX_PLY;
                }
            }
            else if (name == "UseOpponentModel") {
                useOpponentModel = (val == "true");
            }
            else if (name == "OpponentName") {
                Opponent.setName(value);
                pgnOpponentName = value.empty() || value == "default" ? "Opponent" : value;
                observedOpponentMoves.clear();
                std::cerr << "[Opponent] Profile: " << Opponent.name() << '\n';
            }
            else if (name == "UCI_Opponent") {
                std::istringstream opponentStream(value);
                std::string title, rating;
                opponentStream >> title >> rating;
                std::getline(opponentStream, uciOpponentName);
                const auto firstNameChar = uciOpponentName.find_first_not_of(" \t");
                if (firstNameChar == std::string::npos) uciOpponentName.clear();
                else uciOpponentName = uciOpponentName.substr(firstNameChar);
                if (uciOpponentName == "none") uciOpponentName.clear();
            }
        }
        else if (cmd == "position") {
            stopSearch();
            parsePosition(line);
        }
        else if (cmd == "go") {
            parseGo(line);
        }
        else if (cmd == "stop") {
            isPondering = false;
            stopSearch();
        }
        else if (cmd == "ponderhit") {
            if (isPondering) {
                isPondering = false;
                Engine.setTimeLimits(ponderSoftTime, ponderHardTime);
            }
        }
        else if (cmd == "game_result" || cmd == "gameover") {
            stopSearch();
            std::string result;
            ss >> result;
            if (result == "win") result = engineColor == WHITE ? "1-0" : "0-1";
            else if (result == "lose") result = engineColor == WHITE ? "0-1" : "1-0";
            else if (result == "draw") result = "1/2-1/2";
            if ((result.empty() || result == "*") && GameRecorder.hasMoves())
                result = inferTerminalResult(gBoard);
            if (result != "*" && GameRecorder.hasMoves()) GameRecorder.setResult(result);
            GameRecorder.finish();
            Opponent.save();
        }
        else if (cmd == "quit") {
            isPondering = false;
            stopSearch();
            Opponent.save();
            if (GameRecorder.hasMoves()) {
                const std::string finalResult = inferTerminalResult(gBoard);
                if (finalResult != "*") GameRecorder.setResult(finalResult);
            }
            GameRecorder.finish();
            break;
        }
        else if (cmd == "perft") {
            stopSearch();
            int depth = 5;
            ss >> depth;
            gBoard.print();
            auto t0 = std::chrono::steady_clock::now();
            uint64_t nodes = gBoard.perft(depth);
            auto t1 = std::chrono::steady_clock::now();
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
            std::cout << "Perft(" << depth << ") = " << nodes
                      << "  time: " << ms << "ms";
        }
        else if (cmd == "display") {
            stopSearch();
            gBoard.print();
        }
        else if (cmd == "train") {
            stopSearch();
            int iters = 50, depth = 4, games = 10;
            ss >> iters >> depth >> games;
            Trainer.cfg.iterations = iters;
            Trainer.cfg.selfPlayDepth = depth;
            Trainer.cfg.gamesPerIter = games;
            Engine.stop = false;
            Trainer.train(iters);
        }
        else if (cmd == "eval") {
            stopSearch();
            gBoard.print();
            std::cout << "Static eval: " << evaluate(gBoard) << " cp";
        }
        else if (cmd == "gensfen") {
            stopSearch();
            GensfenOptions opts;
            std::string value;

            while (ss >> cmd) {
                if (cmd == "depth") {
                    ss >> value; opts.searchDepth = std::stoi(value);
                }
                else if (cmd == "loop") {
                    ss >> value; opts.numPositions = std::stoull(value);
                }
                else if (cmd == "output_file_name") {
                    ss >> opts.outputFile;
                }
                else if (cmd == "random_move_count") {
                    ss >> value; opts.randomMoveCount = std::stoi(value);
                }
                else if (cmd == "random_move_minply") {
                    ss >> value; opts.randomMoveMinPly = std::stoi(value);
                }
                else if (cmd == "random_move_maxply") {
                    ss >> value; opts.randomMoveMaxPly = std::stoi(value);
                }
                else if (cmd == "eval_limit") {
                    ss >> value; opts.evalLimit = std::stoi(value);
                }
                else if (cmd == "eval_count") {
                    ss >> value; opts.evalCountToAdjudicate = std::stoi(value);
                }
                else if (cmd == "write_minply") {
                    ss >> value; opts.writeMinPly = std::stoi(value);
                }
                else if (cmd == "threads") {
                    ss >> value; opts.numThreads = std::stoi(value);
                }
            }

            generateTrainingData(opts);
        }
    }
}

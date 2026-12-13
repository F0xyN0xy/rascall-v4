#include "book.h"
#include "movegen.h"
#include <fstream>
#include <iostream>
#include <random>
#include <cstring>

OpeningBook Book;

// ── Convert Polyglot move to our Move format ──────────────────────────────────
// Polyglot: fromFile(3)|fromRank(3)|toFile(3)|toRank(3)|promo(3)|0
// Promo: 0=N, 1=B, 2=R, 3=Q
Move OpeningBook::polyglotToMove(uint16_t pgMove) {
    int fromFile = (pgMove >> 9) & 0x7;
    int fromRank = (pgMove >> 6) & 0x7;
    int toFile   = (pgMove >> 3) & 0x7;
    int toRank   = (pgMove >> 0) & 0x7;
    int promo    = (pgMove >> 12) & 0x7;

    int from = makeSquare(fromFile, fromRank);
    int to   = makeSquare(toFile, toRank);

    // Polyglot encodes castling as a king move to the rook's square.
    // Convert that representation to the king's actual destination.
    if (from == E1 && to == H1) to = G1;
    else if (from == E1 && to == A1) to = C1;
    else if (from == E8 && to == H8) to = G8;
    else if (from == E8 && to == A8) to = C8;

    MoveFlag flag = QUIET;
    // Polyglot promotion codes: 1=N, 2=B, 3=R, 4=Q.
    switch (promo) {
        case 0: break;
        case 1: flag = PROMO_N; break;
        case 2: flag = PROMO_B; break;
        case 3: flag = PROMO_R; break;
        case 4: flag = PROMO_Q; break;
        default: return NULL_MOVE;
    }

    return makeMove(from, to, flag);
}

// ── Load Polyglot .bin file ───────────────────────────────────────────────────
bool OpeningBook::loadPolyglot(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        std::cerr << "[Book] Could not open: " << path << "\n";
        return false;
    }

    entries_.clear();
    PolyglotEntry pe;
    size_t count = 0;

    while (f.read(reinterpret_cast<char*>(&pe), sizeof(pe))) {
        // Polyglot stores in big-endian, convert if needed
        // On little-endian systems (x86_64):
        auto swap64 = [](uint64_t x) -> uint64_t {
            return ((x & 0xFF00000000000000ULL) >> 56) |
                   ((x & 0x00FF000000000000ULL) >> 40) |
                   ((x & 0x0000FF0000000000ULL) >> 24) |
                   ((x & 0x000000FF00000000ULL) >> 8)  |
                   ((x & 0x00000000FF000000ULL) << 8)  |
                   ((x & 0x0000000000FF0000ULL) << 24) |
                   ((x & 0x000000000000FF00ULL) << 40) |
                   ((x & 0x00000000000000FFULL) << 56);
        };
        auto swap16 = [](uint16_t x) -> uint16_t {
            return (x >> 8) | (x << 8);
        };

        uint64_t key = swap64(pe.key);
        uint16_t move = swap16(pe.move);
        uint16_t weight = swap16(pe.weight);

        Move m = polyglotToMove(move);
        if (m != NULL_MOVE) {
            entries_[key].push_back({m, weight});
            count++;
        }
    }

    std::cerr << "[Book] Loaded " << count << " entries from " << path << "\n";
    return count > 0;
}

// ── Probe book for a move ─────────────────────────────────────────────────────
Move OpeningBook::probe(const Board& b) const {
    auto it = entries_.find(b.hash);
    if (it == entries_.end() || it->second.empty())
        return NULL_MOVE;

    const auto& moves = it->second;

    // Match book entries against generated moves and reject any move that
    // leaves our king in check. Matching generated moves also restores the
    // correct capture-promotion flag.
    MoveList candidates;
    generateMoves(b, candidates);

    std::vector<BookMove> legalBookMoves;
    int totalWeight = 0;
    for (const auto& bm : moves) {
        for (int i = 0; i < candidates.count; ++i) {
            Move candidate = candidates.moves[i];
            if (fromSq(candidate) != fromSq(bm.move) ||
                toSq(candidate) != toSq(bm.move))
                continue;
            if (isPromo(bm.move) &&
                (!isPromo(candidate) || promoType(candidate) != promoType(bm.move)))
                continue;
            if (!isPromo(bm.move) && isPromo(candidate))
                continue;

            Board test = b;
            test.makeMove(candidate);
            if (test.isAttacked(test.kingSquare(~test.sideToMove), test.sideToMove))
                continue;

            legalBookMoves.push_back({candidate, bm.weight});
            totalWeight += bm.weight;
            break;
        }
    }

    if (legalBookMoves.empty()) return NULL_MOVE;
    if (totalWeight <= 0) return legalBookMoves.front().move;

    static std::mt19937 rng(std::random_device{}());
    int pick = std::uniform_int_distribution<>(0, totalWeight - 1)(rng);
    for (const auto& bm : legalBookMoves) {
        pick -= bm.weight;
        if (pick < 0) return bm.move;
    }
    return legalBookMoves.front().move;
}

bool OpeningBook::hasMoves(const Board& b) const {
    auto it = entries_.find(b.hash);
    return it != entries_.end() && !it->second.empty();
}

void OpeningBook::clear() {
    entries_.clear();
}

// ── Built-in repertoire (used if no external book) ────────────────────────────
// A broader, weighted repertoire. Every move is parsed through strToMove(),
// which checks legality before the line is added to the book.
void OpeningBook::initBuiltinRepertoire() {
    entries_.clear();

    auto addLine = [this](const std::vector<std::string>& moves, int weight = 100) {
        Board b;
        b.setStartPos();
        for (const auto& text : moves) {
            Move m = strToMove(b, text);
            if (m == NULL_MOVE) {
                std::cerr << "[Book] Skipped illegal built-in line continuation: "
                          << text << "\n";
                break;
            }
            entries_[b.hash].push_back({m, weight});
            b.makeMove(m);
        }
    };

    // Keep the built-in repertoire deliberately compact and classical.
    // These are development lines, not a substitute for a complete opening book.
    addLine({"e2e4","e7e5","g1f3","b8c6","f1b5","a7a6","b5a4","g8f6",
             "e1g1","f8e7","f1e1","b7b5","a4b3","d7d6","c2c3","e8g8"}, 120); // Ruy Lopez
    addLine({"e2e4","e7e5","g1f3","b8c6","f1c4","f8c5","d2d3","g8f6",
             "c2c3","d7d6","e1g1","e8g8","f1e1"}, 120); // Italian / Giuoco Pianissimo
    addLine({"e2e4","e7e5","g1f3","b8c6","d2d4","e5d4","f3d4","g8f6",
             "b1c3","f8b4","d4c6","b7c6"}, 100); // Scotch
    addLine({"e2e4","e7e5","g1f3","b8c6","b1c3","g8f6","f1b5","f8b4",
             "e1g1","e8g8","d2d3","d7d6"}, 80); // Four Knights

    addLine({"e2e4","c7c5","g1f3","d7d6","d2d4","c5d4","f3d4","g8f6",
             "b1c3","a7a6","c1e3","e7e6","f2f3"}, 120); // Sicilian Najdorf setup
    addLine({"e2e4","e7e6","d2d4","d7d5","b1c3","g8f6","c1g5","f8e7",
             "e4e5","f6d7","g5e7","d8e7"}, 100); // French Classical
    addLine({"e2e4","c7c6","d2d4","d7d5","b1c3","d5e4","c3e4","c8f5",
             "e4g3","f5g6","h2h4","h7h6"}, 100); // Caro-Kann Classical

    addLine({"d2d4","d7d5","c2c4","e7e6","b1c3","g8f6","c1g5","f8e7",
             "e2e3","e8g8","g1f3","h7h6"}, 120); // Queen's Gambit Declined
    addLine({"d2d4","d7d5","c2c4","c7c6","g1f3","g8f6","b1c3","d5c4",
             "a2a4","c8f5","e2e3","e7e6"}, 100); // Slav
    addLine({"d2d4","g8f6","c2c4","g7g6","b1c3","f8g7","e2e4","d7d6",
             "g1f3","e8g8","f1e2","e7e5"}, 100); // King's Indian

    std::cerr << "[Book] Built-in repertoire loaded: " << entries_.size()
              << " positions across 10 classical opening lines\n";
}

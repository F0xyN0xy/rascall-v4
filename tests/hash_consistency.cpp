#include "board.h"
#include "movegen.h"
#include <iostream>
#include <string>

namespace {
U64 recomputeHash(const Board& board) {
    U64 result = 0;
    for (int piece = 0; piece < 12; ++piece) {
        U64 pieces = board.pieces[piece];
        while (pieces) {
            const int square = lsb(pieces);
            pieces &= pieces - 1;
            result ^= Zobrist::psq[piece][square];
        }
    }

    if (board.sideToMove == BLACK)
        result ^= Zobrist::side;
    result ^= Zobrist::castle[board.castleRights];
    if (board.epSq != NO_SQ)
        result ^= Zobrist::ep[fileOf(board.epSq)];
    return result;
}

bool checkPosition(const std::string& fen, const char* label) {
    Board board;
    if (!board.setFEN(fen)) {
        std::cerr << "FAIL: could not parse test FEN: " << label << "\n";
        return false;
    }

    const std::string originalFen = board.getFEN();
    const U64 originalHash = board.hash;
    if (board.hash != recomputeHash(board)) {
        std::cerr << "FAIL: initial hash mismatch: " << label << "\n";
        return false;
    }

    MoveList moves;
    generateMoves(board, moves);
    for (int i = 0; i < moves.count; ++i) {
        board.makeMove(moves.moves[i]);

        if (board.hash != recomputeHash(board)) {
            std::cerr << "FAIL: hash mismatch after makeMove in " << label
                      << ", move index " << i << "\n";
            return false;
        }

        board.unmakeMove();
        if (board.hash != recomputeHash(board)) {
            std::cerr << "FAIL: hash mismatch after unmakeMove in " << label
                      << ", move index " << i << "\n";
            return false;
        }
        if (board.hash != originalHash || board.getFEN() != originalFen) {
            std::cerr << "FAIL: position did not restore after move in "
                      << label << ", move index " << i << "\n";
            return false;
        }
    }

    std::cout << "PASS: " << label << " (" << moves.count
              << " generated moves checked)\n";
    return true;
}
}

int main() {
    initAttacks();
    Zobrist::init();

    bool passed = true;
    passed &= checkPosition(
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "starting position");
    passed &= checkPosition(
        "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1",
        "castling rights");
    passed &= checkPosition(
        "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1",
        "en passant");
    passed &= checkPosition(
        "4k3/P7/8/8/8/8/8/4K3 w - - 0 1",
        "quiet promotion");
    passed &= checkPosition(
        "1r2k3/P7/8/8/8/8/8/4K3 w - - 0 1",
        "capture promotion");

    if (!passed)
        return 1;

    std::cout << "All hash consistency tests passed.\n";
    return 0;
}

#include "see.h"
#include "movegen.h"
#include <iostream>
#include <string>

namespace {
bool expectSee(const char* label, const std::string& fen,
               const char* moveText, int expected) {
    Board board;
    if (!board.setFEN(fen)) {
        std::cerr << "FAIL: FEN parse failed: " << label << "\n";
        return false;
    }

    const Move move = strToMove(board, moveText);
    if (move == NULL_MOVE) {
        std::cerr << "FAIL: move parse failed: " << label << "\n";
        return false;
    }

    const int actual = staticExchangeEval(board, move);
    if (actual != expected) {
        std::cerr << "FAIL: " << label << ": expected " << expected
                  << ", got " << actual << "\n";
        return false;
    }

    std::cout << "PASS: " << label << " (SEE " << actual << ")\n";
    return true;
}
}

int main() {
    initAttacks();
    Zobrist::init();

    bool passed = true;
    passed &= expectSee(
        "undefended pawn capture",
        "4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1",
        "e4d5", 100);
    passed &= expectSee(
        "equal pawn exchange",
        "4k3/8/2p5/3p4/4P3/8/8/4K3 w - - 0 1",
        "e4d5", 0);
    passed &= expectSee(
        "winning queen capture",
        "4k3/8/2p5/3q4/4P3/8/8/4K3 w - - 0 1",
        "e4d5", 800);
    passed &= expectSee(
        "losing bishop capture",
        "4k3/8/2p5/3p4/4B3/8/8/4K3 w - - 0 1",
        "e4d5", -230);
    passed &= expectSee(
        "en passant with recapture",
        "4k3/2p5/8/3pP3/8/8/8/4K3 w - d6 0 1",
        "e5d6", 0);
    passed &= expectSee(
        "capture promotion",
        "4k2r/6P1/8/8/8/8/8/4K3 w - - 0 1",
        "g7h8q", 1300);

    if (!passed)
        return 1;

    std::cout << "All SEE tests passed.\n";
    return 0;
}

#include "pv.h"
#include <iostream>
#include <string>

namespace {
bool expect(bool condition, const std::string& message) {
    if (!condition)
        std::cerr << "FAIL: " << message << "\n";
    return condition;
}

bool playLegal(Board& board, Move move) {
    MoveList moves;
    generateMoves(board, moves);
    for (int i = 0; i < moves.count; ++i) {
        if (moves.moves[i] != move)
            continue;
        board.makeMove(move);
        if (board.isAttacked(board.kingSquare(~board.sideToMove),
                             board.sideToMove)) {
            board.unmakeMove();
            return false;
        }
        return true;
    }
    return false;
}

bool testExactTTContinuation() {
    bool passed = true;
    TT.clear();
    Board root;
    root.setStartPos();

    Move pv[MAX_PLY] = {};
    pv[0] = strToMove(root, "e2e4");
    passed &= expect(pv[0] != NULL_MOVE, "starting move parses");
    int pvLength = 1;

    Board afterE4 = root;
    passed &= expect(playLegal(afterE4, pv[0]), "starting PV move is legal");

    const Move e7e5 = strToMove(afterE4, "e7e5");
    passed &= expect(e7e5 != NULL_MOVE, "second move parses");
    TT.store(afterE4.hash, 0, e7e5, 8, TT_EXACT);

    Board afterE5 = afterE4;
    passed &= expect(playLegal(afterE5, e7e5), "second move is legal");
    const Move g1f3 = strToMove(afterE5, "g1f3");
    passed &= expect(g1f3 != NULL_MOVE, "third move parses");
    TT.store(afterE5.hash, 0, g1f3, 7, TT_EXACT);

    pvLength = extendPvFromTT(root, pv, pvLength, MAX_PLY);
    passed &= expect(pvLength == 3, "PV extends through two exact TT entries");
    if (pvLength >= 3) {
        passed &= expect(pv[0] == strToMove(root, "e2e4"),
                         "root PV prefix is preserved");
        passed &= expect(pv[1] == e7e5, "first TT continuation is appended");
        passed &= expect(pv[2] == g1f3, "second TT continuation is appended");
    }

    Board replay = root;
    for (int i = 0; i < pvLength; ++i)
        passed &= expect(playLegal(replay, pv[i]),
                         "reconstructed PV move " + std::to_string(i) + " is legal");

    return passed;
}

bool testRejectIllegalTTContinuation() {
    TT.clear();
    Board root;
    root.setStartPos();

    Move pv[MAX_PLY] = {};
    pv[0] = strToMove(root, "e2e4");
    Board child = root;
    if (!playLegal(child, pv[0]))
        return false;

    // a1a8 is not a legal move in this position.
    const Move illegal = makeMove(A1, A8);
    TT.store(child.hash, 0, illegal, 8, TT_EXACT);

    const int length = extendPvFromTT(root, pv, 1, MAX_PLY);
    return expect(length == 1, "illegal TT continuation is rejected");
}

bool testTruncateIllegalPrefix() {
    TT.clear();
    Board root;
    root.setStartPos();

    Move pv[MAX_PLY] = {};
    pv[0] = strToMove(root, "e2e4");
    pv[1] = makeMove(A1, A8);

    const int length = extendPvFromTT(root, pv, 2, MAX_PLY);
    return expect(length == 1, "illegal existing PV suffix is truncated");
}
}

int main() {
    initAttacks();
    Zobrist::init();
    TT.resize(1);

    bool passed = true;
    passed &= testExactTTContinuation();
    passed &= testRejectIllegalTTContinuation();
    passed &= testTruncateIllegalPrefix();

    if (!passed)
        return 1;

    std::cout << "All PV reconstruction tests passed.\n";
    return 0;
}

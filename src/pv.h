#pragma once

#include "movegen.h"
#include <algorithm>
#include <vector>

// Extend a searched PV through exact transposition-table entries.
// Every appended move is checked against the current position's legal moves.
inline int extendPvFromTT(const Board& root, Move* pv, int pvLen, int maxLen) {
    if (!pv || pvLen <= 0 || maxLen <= 0)
        return 0;

    pvLen = std::min(pvLen, maxLen);
    Board cursor = root;
    std::vector<U64> visited;
    visited.reserve(maxLen + 1);
    visited.push_back(cursor.hash);

    auto playLegal = [](Board& board, Move candidate) {
        MoveList legal;
        generateMoves(board, legal);
        for (int i = 0; i < legal.count; ++i) {
            if (legal.moves[i] != candidate)
                continue;

            board.makeMove(candidate);
            if (board.isAttacked(board.kingSquare(~board.sideToMove),
                                 board.sideToMove)) {
                board.unmakeMove();
                return false;
            }
            return true;
        }
        return false;
    };

    // Replay the search-produced prefix and truncate it if it is no longer legal.
    int validLength = 0;
    for (int i = 0; i < pvLen; ++i) {
        if (pv[i] == NULL_MOVE || !playLegal(cursor, pv[i]))
            break;

        ++validLength;
        if (std::find(visited.begin(), visited.end(), cursor.hash) != visited.end())
            return validLength;
        visited.push_back(cursor.hash);
    }
    pvLen = validLength;

    // TT continuation is advisory: only exact entries are suitable for extending
    // the principal variation. Bound entries can contain useful ordering moves,
    // but do not necessarily represent the best continuation.
    while (pvLen < maxLen) {
        TTEntry* entry = TT.probe(cursor.hash);
        if (!entry || entry->flag != TT_EXACT ||
            entry->depth <= 0 || entry->move == NULL_MOVE)
            break;

        const Move candidate = entry->move;
        if (!playLegal(cursor, candidate))
            break;

        pv[pvLen++] = candidate;

        if (std::find(visited.begin(), visited.end(), cursor.hash) != visited.end())
            break;
        visited.push_back(cursor.hash);
    }

    return pvLen;
}

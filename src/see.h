#pragma once

#include "board.h"
#include <algorithm>

// Approximate static exchange evaluation for capture ordering.
// This follows the least-valuable-attacker exchange sequence on the target
// square. It intentionally does not fully validate pinned attackers or king
// recaptures, so use it as an ordering heuristic, not as a legality test.
inline int seePieceValue(PieceType type) {
    static constexpr int values[6] = { 100, 320, 330, 500, 900, 20000 };
    return values[type];
}

inline U64 seeAttackersTo(
    int square,
    U64 occupied,
    Color side,
    const U64 pieceBoards[12]
) {
    const U64 pawns = pieceBoards[makePiece(side, PAWN)];
    const U64 knights = pieceBoards[makePiece(side, KNIGHT)];
    const U64 bishops = pieceBoards[makePiece(side, BISHOP)];
    const U64 rooks = pieceBoards[makePiece(side, ROOK)];
    const U64 queens = pieceBoards[makePiece(side, QUEEN)];
    const U64 kings = pieceBoards[makePiece(side, KING)];

    return (PAWN_ATTACKS[~side][square] & pawns)
        | (KNIGHT_ATTACKS[square] & knights)
        | (KING_ATTACKS[square] & kings)
        | (bishopAttacks(square, occupied) & (bishops | queens))
        | (rookAttacks(square, occupied) & (rooks | queens));
}

inline int staticExchangeEval(const Board& board, Move move) {
    if (move == NULL_MOVE || !isCapture(move))
        return 0;

    const int from = fromSq(move);
    const int target = toSq(move);
    const Piece movingPiece = board.mailbox[from];
    if (movingPiece == EMPTY)
        return 0;

    const Color us = board.sideToMove;
    const Color them = ~us;
    const int capturedSquare = isEP(move)
        ? target + (us == WHITE ? -8 : 8)
        : target;
    const Piece capturedPiece = board.mailbox[capturedSquare];
    if (capturedPiece == EMPTY)
        return 0;

    U64 pieceBoards[12];
    for (int i = 0; i < 12; ++i)
        pieceBoards[i] = board.pieces[i];

    U64 occupied = board.occ[2];
    const U64 fromBit = bit(from);
    const U64 targetBit = bit(target);
    const U64 capturedBit = bit(capturedSquare);

    pieceBoards[movingPiece] &= ~fromBit;
    pieceBoards[capturedPiece] &= ~capturedBit;
    occupied &= ~fromBit;
    occupied &= ~capturedBit;

    PieceType occupantType = isPromo(move)
        ? promoType(move)
        : typeOf(movingPiece);
    const int promotionGain = isPromo(move)
        ? seePieceValue(occupantType) - seePieceValue(PAWN)
        : 0;
    pieceBoards[makePiece(us, occupantType)] |= targetBit;
    occupied |= targetBit;

    int gains[32] = {};
    gains[0] = seePieceValue(typeOf(capturedPiece)) + promotionGain;

    Color side = them;
    int depth = 0;

    while (depth < 30) {
        const U64 attackers = seeAttackersTo(target, occupied, side, pieceBoards);
        if (!attackers)
            break;

        int attackerSquare = -1;
        PieceType attackerType = NO_PIECE_TYPE;
        for (int type = PAWN; type <= KING; ++type) {
            const U64 candidates =
                attackers & pieceBoards[makePiece(side, PieceType(type))];
            if (candidates) {
                attackerSquare = lsb(candidates);
                attackerType = PieceType(type);
                break;
            }
        }
        if (attackerSquare < 0)
            break;

        const bool promotes = attackerType == PAWN &&
            ((side == WHITE && rankOf(target) == 7) ||
             (side == BLACK && rankOf(target) == 0));
        const PieceType resultingType = promotes ? QUEEN : attackerType;
        const int recapturePromotionGain = promotes
            ? seePieceValue(QUEEN) - seePieceValue(PAWN)
            : 0;

        ++depth;
        gains[depth] = seePieceValue(occupantType)
            + recapturePromotionGain - gains[depth - 1];

        // Remove the piece currently occupying the exchange square, then
        // move the least valuable attacker onto it.
        pieceBoards[makePiece(~side, occupantType)] &= ~targetBit;
        pieceBoards[makePiece(side, attackerType)] &= ~bit(attackerSquare);
        occupied &= ~bit(attackerSquare);
        pieceBoards[makePiece(side, resultingType)] |= targetBit;

        occupantType = resultingType;
        side = ~side;
    }

    while (depth > 0) {
        gains[depth - 1] = -std::max(-gains[depth - 1], gains[depth]);
        --depth;
    }

    return gains[0];
}

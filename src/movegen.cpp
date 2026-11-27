/*
  Stockfish, a UCI chess playing engine derived from Glaurung 2.1
  Copyright (C) 2004-2026 The Stockfish developers (see AUTHORS file)

  Stockfish is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  Stockfish is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "movegen.h"

#include <cassert>

#include "attacks.h"
#include "bitboard.h"
#include "position.h"

namespace Stockfish {

namespace {

// Adds the legal moves from 'from' to the targets. The destination squares must
// be pseudo-legal for the piece, the king safety is verified here.
struct LegalityMasks {
    bool     fast;  // not in check and no bikjang: the masks below are usable
    Bitboard blockFrom, dangerTo;
};

inline Move* splat_moves(const Position& pos, const LegalityMasks& lm, Move* moveList, Square from,
                         Bitboard targets) {
    if (lm.fast && !(lm.blockFrom & from))
    {
        // Only destinations that can become a cannon screen need the full test
        const Bitboard slow = lm.dangerTo;
        while (targets)
        {
            Move m = Move(from, pop_lsb(targets));
            if (!(slow & m.to_sq()) || pos.legal_unchecked(m))
                *moveList++ = m;
        }
        return moveList;
    }
    while (targets)
    {
        Move m = Move(from, pop_lsb(targets));
        if (pos.legal_unchecked(m))
            *moveList++ = m;
    }
    return moveList;
}

}  // namespace

// <CAPTURES>     Generates all legal captures
// <QUIETS>       Generates all legal non-captures (including the pass)
// <EVASIONS>     Generates all legal check evasions (including the pass if the
//                kings face each other, since this is the only case where it is legal)
//
// Returns a pointer to the end of the move list.
template<GenType Type>
Move* generate(const Position& pos, Move* moveList) {

    static_assert(Type != ALL, "Unsupported type in generate()");
    assert((Type == EVASIONS) == bool(pos.checkers()));

    const Color    us       = pos.side_to_move();
    const Bitboard occupied = pos.pieces();
    const Bitboard cannons  = pos.pieces(CANNON);

    const Bitboard target = Type == CAPTURES ? pos.pieces(~us)
                          : Type == QUIETS   ? ~occupied
                                             : ~pos.pieces(us);

    const Bitboard bounded = target & AllSquaresBB;

    LegalityMasks lm{!pos.checkers() && !pos.bikjang(), 0, 0};
    if (lm.fast)
        pos.legality_masks(lm.blockFrom, lm.dangerTo);
    const LegalityMasks none{false, 0, 0};

    Bitboard bb = pos.pieces(us, PAWN);
    while (bb)
    {
        Square from = pop_lsb(bb);
        moveList    = splat_moves(pos, lm, moveList, from, Attacks::pawn_attacks_bb(us, from) & bounded);
    }

    bb = pos.pieces(us, KNIGHT);
    while (bb)
    {
        Square from = pop_lsb(bb);
        moveList    = splat_moves(pos, lm, moveList, from, Attacks::horse_attacks_bb(from, occupied) & bounded);
    }

    bb = pos.pieces(us, BISHOP);
    while (bb)
    {
        Square from = pop_lsb(bb);
        moveList = splat_moves(pos, lm, moveList, from, Attacks::elephant_attacks_bb(from, occupied) & bounded);
    }

    bb = pos.pieces(us, ROOK);
    while (bb)
    {
        Square from = pop_lsb(bb);
        moveList    = splat_moves(pos, lm, moveList, from, Attacks::rook_attacks_bb(from, occupied) & bounded);
    }

    bb = pos.pieces(us, CANNON);
    while (bb)
    {
        Square from = pop_lsb(bb);
        moveList = splat_moves(pos, lm, moveList, from, Attacks::cannon_attacks_bb(from, occupied, cannons) & bounded);
    }

    bb = pos.pieces(us, ADVISOR);
    while (bb)
    {
        Square from = pop_lsb(bb);
        moveList    = splat_moves(pos, lm, moveList, from, Attacks::PalaceStepBB[from] & PalaceBB[us] & bounded);
    }

    const Square ksq = pos.king_square(us);
    moveList         = splat_moves(pos, none, moveList, ksq, Attacks::PalaceStepBB[ksq] & PalaceBB[us] & bounded);

    // The pass is encoded as a king move to its own square
    if (Type != CAPTURES)
    {
        Move pass = Move(ksq, ksq);
        if (pos.legal_unchecked(pass))
            *moveList++ = pass;
    }

    return moveList;
}

// Explicit template instantiations
template Move* generate<CAPTURES>(const Position&, Move*);
template Move* generate<QUIETS>(const Position&, Move*);
template Move* generate<EVASIONS>(const Position&, Move*);

// generate<ALL> generates all the legal moves in the given position

// After bikjang in two consecutive positions or two consecutive passes the game is
// over, and (like Fairy-Stockfish) no moves are generated.
template<>
Move* generate<ALL>(const Position& pos, Move* moveList) {
    if (pos.is_immediate_game_end())
        return moveList;
    return pos.checkers() ? generate<EVASIONS>(pos, moveList)
                          : generate<QUIETS>(pos, generate<CAPTURES>(pos, moveList));
}

}  // namespace Stockfish

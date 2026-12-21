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

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <iostream>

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


// Squares on which a non-king move can answer a single check: the
// checker's square and the squares that can interpose (the whole segment, screen
// square included, for rook and cannon; the leg squares for horse and elephant).
// Returns false if the position needs the unfiltered generation.
bool evasion_targets(const Position& pos, Square ksq, Bitboard& T) {

    using namespace Attacks;

    const Bitboard checkers = pos.checkers();
    assert(checkers);
    if (more_than_one(checkers))
        return false;

    const Square   s  = lsb(checkers);
    const PieceType pt = type_of(pos.piece_on(s));
    T                  = checkers;
    switch (pt)
    {
    case PAWN :
        return true;
    case KNIGHT :
        T |= LeapLeg1[0][s][ksq];
        return true;
    case BISHOP :
        T |= LeapLeg1[1][s][ksq] | LeapLeg2[1][s][ksq];
        return true;
    case ROOK :
    case CANNON :
        for (int d = 0; d < 4; ++d)
            if (RayBB[d][ksq] & s)
            {
                T |= RayBB[d][ksq] ^ RayBB[d][s];
                return true;
            }
        for (int k = 0; k < 4; ++k)
        {
            Square p0 = DiagPath[ksq][k][0], p1 = DiagPath[ksq][k][1];
            if (p0 != SQ_NONE && (p0 == s || p1 == s))
            {
                T |= square_bb(p0);
                if (p1 != SQ_NONE)
                    T |= square_bb(p1);
                return true;
            }
        }
        return false;
    default :
        return false;
    }
}

}  // namespace

// <CAPTURES>     Generates all legal captures
// <QUIETS>       Generates all legal non-captures (including the pass)
// <EVASIONS>     Generates all legal check evasions (including the pass if the
//                kings face each other, since this is the only case where it is legal)
//
// Returns a pointer to the end of the move list.
template<GenType Type>
static Move* generate_impl(const Position& pos, Move* moveList, bool filter) {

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

    // In check a non-king move is only legal if it goes to T or its piece is in F
    Bitboard T = AllSquaresBB, F = 0;
    if (Type == EVASIONS && filter)
    {
        if (!evasion_targets(pos, pos.king_square(us), T))
            T = AllSquaresBB;
        else
        {
            Bitboard unused;
            pos.legality_masks(F, unused);
        }
    }
    auto tgt = [&](Square from, Bitboard t) { return (F & from) ? t : t & T; };

    Bitboard bb = pos.pieces(us, PAWN);
    while (bb)
    {
        Square from = pop_lsb(bb);
        moveList    = splat_moves(pos, lm, moveList, from, tgt(from, Attacks::pawn_attacks_bb(us, from) & bounded));
    }

    bb = pos.pieces(us, KNIGHT);
    while (bb)
    {
        Square from = pop_lsb(bb);
        moveList    = splat_moves(pos, lm, moveList, from, tgt(from, Attacks::horse_attacks_bb(from, occupied) & bounded));
    }

    bb = pos.pieces(us, BISHOP);
    while (bb)
    {
        Square from = pop_lsb(bb);
        moveList = splat_moves(pos, lm, moveList, from, tgt(from, Attacks::elephant_attacks_bb(from, occupied) & bounded));
    }

    bb = pos.pieces(us, ROOK);
    while (bb)
    {
        Square from = pop_lsb(bb);
        moveList    = splat_moves(pos, lm, moveList, from, tgt(from, Attacks::rook_attacks_bb(from, occupied) & bounded));
    }

    bb = pos.pieces(us, CANNON);
    while (bb)
    {
        Square from = pop_lsb(bb);
        moveList = splat_moves(pos, lm, moveList, from, tgt(from, Attacks::cannon_attacks_bb(from, occupied, cannons) & bounded));
    }

    bb = pos.pieces(us, ADVISOR);
    while (bb)
    {
        Square from = pop_lsb(bb);
        moveList    = splat_moves(pos, lm, moveList, from, tgt(from, Attacks::PalaceStepBB[from] & PalaceBB[us] & bounded));
    }

    const Square   ksq    = pos.king_square(us);
    const Bitboard kingTo = Attacks::PalaceStepBB[ksq] & PalaceBB[us] & bounded;

    // A quiet king move out of check and confrontation is legal iff the target is
    // not attacked with our king removed, which is what the threat map holds. The
    // enemy king and advisors are left out, as in attackers_to(): they cannot
    // reach our palace.
    if (Type == QUIETS && lm.fast)
    {
        auto attacked = [&] {
            return pos.threats_by(PAWN) | pos.threats_by(KNIGHT) | pos.threats_by(BISHOP)
                 | pos.threats_by(ROOK) | pos.threats_by(CANNON);
        };
#ifdef KING_VERIFY
        for (Bitboard b = kingTo; b;)
        {
            Square to = pop_lsb(b);
            if (pos.legal_unchecked(Move(ksq, to)) == bool(attacked() & to))
                std::cerr << "KING MISMATCH " << pos.fen() << std::endl, std::abort();
        }
#endif
        if (kingTo)
            for (Bitboard b = kingTo & ~attacked(); b;)
                *moveList++ = Move(ksq, pop_lsb(b));
    }
    else
        moveList = splat_moves(pos, none, moveList, ksq, kingTo);

    // The pass is encoded as a king move to its own square
    if (Type != CAPTURES)
    {
        Move pass = Move(ksq, ksq);
        if (pos.legal_unchecked(pass))
            *moveList++ = pass;
    }

    return moveList;
}

template<GenType Type>
Move* generate(const Position& pos, Move* moveList) {
#ifdef EVASION_VERIFY
    if (Type == EVASIONS)
    {
        Move  full[MAX_MOVES];
        Move* e = generate_impl<Type>(pos, full, false);
        Move* r = generate_impl<Type>(pos, moveList, true);
        if (e - full != r - moveList || !std::equal(full, e, moveList))
        {
            std::cerr << "EVASION MISMATCH " << pos.fen() << std::endl;
            std::abort();
        }
        return r;
    }
#endif
    return generate_impl<Type>(pos, moveList, true);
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

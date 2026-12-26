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

// Moves from blockFrom and moves to dangerTo need the full king safety test
struct LegalityMasks {
    Bitboard blockFrom, dangerTo;
};

// Appends the moves from 'from' to all targets, a1 first
sf_always_inline Move* splat(Move* moveList, Square from, Bitboard targets) {
    for (u64 b = u64(targets); b; b &= b - 1)
        *moveList++ = Move(from, Square(__builtin_ctzll(b)));
    for (u64 b = u64(targets >> 64); b; b &= b - 1)
        *moveList++ = Move(from, Square(64 + __builtin_ctzll(b)));
    return moveList;
}

// The two kinds of output of the generation: a list of moves, or per piece the set of its targets
struct MoveSink {
    Move* end;
    void  add(Square from, Bitboard targets) { end = splat(end, from, targets); }
};

struct TargetSink {
    PieceTargets* end;
    void          add(Square from, Bitboard targets) {
        *end = {from, targets};
        end += bool(targets);
    }
};

// The targets for which a pseudo-legal move from 'from' is illegal
Bitboard illegal_targets(const Position& pos, Square from, Bitboard targets) {
    Bitboard illegal = 0;
    while (targets)
    {
        const Square to = pop_lsb(targets);
        if (!pos.legal_unchecked(Move(from, to)))
            illegal |= to;
    }
    return illegal;
}

// Adds the legal moves from 'from' to the targets. The destination squares must
// be pseudo-legal for the piece, the king safety is verified here.
template<typename Sink>
sf_always_inline void add_legal(
  const Position& pos, const LegalityMasks& lm, Sink& sink, Square from, Bitboard targets) {
    if (!targets)
        return;
    if (const Bitboard slow = lm.blockFrom & from ? targets : targets & lm.dangerTo)
        targets ^= illegal_targets(pos, from, slow);
    sink.add(from, targets);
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
        T |= BetweenBB[ksq][s];
        return true;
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
// The moves go to 'sink', piece by piece.
template<GenType Type, typename Sink>
static void generate_impl(const Position& pos, Sink& sink, bool filter) {

    static_assert(Type != ALL, "Unsupported type in generate()");
    assert((Type == EVASIONS) == bool(pos.checkers()));

    const Color    us       = pos.side_to_move();
    const Bitboard occupied = pos.pieces();
    const Bitboard cannons  = pos.pieces(CANNON);

    const Bitboard target = Type == CAPTURES ? pos.pieces(~us)
                          : Type == QUIETS   ? ~occupied
                                             : ~pos.pieces(us);

    const Bitboard bounded = target & AllSquaresBB;

    // In check or with bikjang every move needs the full test
    const bool    fast = Type != EVASIONS && !pos.bikjang();
    LegalityMasks lm{AllSquaresBB, 0};
    if (fast)
        pos.legality_masks(lm.blockFrom, lm.dangerTo);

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
        add_legal(pos, lm, sink, from, tgt(from, Attacks::pawn_attacks_bb(us, from) & bounded));
    }

    // LeaperFromBB is symmetric, so it is also the set of squares a leaper can reach
    // on an empty board: most of them have nothing to capture there
    bb = pos.pieces(us, KNIGHT);
    while (bb)
    {
        Square from = pop_lsb(bb);
        if (Type == CAPTURES && !(Attacks::LeaperFromBB[0][from] & target))
            continue;
        add_legal(pos, lm, sink, from, tgt(from, Attacks::horse_attacks_bb(from, occupied) & bounded));
    }

    bb = pos.pieces(us, BISHOP);
    while (bb)
    {
        Square from = pop_lsb(bb);
        if (Type == CAPTURES && !(Attacks::LeaperFromBB[1][from] & target))
            continue;
        add_legal(pos, lm, sink, from, tgt(from, Attacks::elephant_attacks_bb(from, occupied) & bounded));
    }

    bb = pos.pieces(us, ROOK);
    while (bb)
    {
        Square from = pop_lsb(bb);
        const Bitboard to =
          Type == CAPTURES ? Attacks::rook_links(from, target, occupied)
                           : tgt(from, Attacks::rook_attacks_bb(from, occupied) & bounded);
        add_legal(pos, lm, sink, from, to);
    }

    bb = pos.pieces(us, CANNON);
    while (bb)
    {
        Square from = pop_lsb(bb);
        const Bitboard to =
          Type == CAPTURES ? Attacks::cannon_links(from, target & ~cannons, occupied, cannons)
                           : tgt(from, Attacks::cannon_attacks_bb(from, occupied, cannons) & bounded);
        add_legal(pos, lm, sink, from, to);
    }

    // King and advisors stay in the palace: usually there is nothing to capture
    if (Type == CAPTURES && !(PalaceBB[us] & target))
        return;

    bb = pos.pieces(us, ADVISOR);
    while (bb)
    {
        Square from = pop_lsb(bb);
        add_legal(pos, lm, sink, from, tgt(from, Attacks::PalaceStepBB[from] & PalaceBB[us] & bounded));
    }

    const Square   ksq    = pos.king_square(us);
    const Bitboard kingTo = Attacks::PalaceStepBB[ksq] & PalaceBB[us] & bounded;

    // A quiet king move out of check and confrontation is legal iff the target is
    // not attacked with our king removed, which is what the threat map holds. The
    // enemy king and advisors are left out, as in attackers_to(): they cannot
    // reach our palace.
    if (Type == QUIETS && fast)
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
            sink.add(ksq, kingTo & ~attacked());
    }
    else
        add_legal(pos, LegalityMasks{AllSquaresBB, 0}, sink, ksq, kingTo);

    // The pass is encoded as a king move to its own square
    if (Type == QUIETS || (Type == EVASIONS && pos.bikjang()))
        sink.add(ksq, square_bb(ksq));
}

template<GenType Type>
Move* generate(const Position& pos, Move* moveList) {
#ifdef EVASION_VERIFY
    if (Type == EVASIONS)
    {
        Move     full[MAX_MOVES];
        MoveSink a{full}, b{moveList};
        generate_impl<Type>(pos, a, false);
        generate_impl<Type>(pos, b, true);
        Move *e = a.end, *r = b.end;
        if (e - full != r - moveList || !std::equal(full, e, moveList))
        {
            std::cerr << "EVASION MISMATCH " << pos.fen() << std::endl;
            std::abort();
        }
        return r;
    }
#endif
    MoveSink sink{moveList};
    generate_impl<Type>(pos, sink, true);
    return sink.end;
}

// Explicit template instantiations
template Move* generate<CAPTURES>(const Position&, Move*);
template Move* generate<QUIETS>(const Position&, Move*);
template Move* generate<EVASIONS>(const Position&, Move*);

PieceTargets* generate_quiet_targets(const Position& pos, PieceTargets* list) {
    TargetSink sink{list};
    generate_impl<QUIETS>(pos, sink, true);
    return sink.end;
}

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

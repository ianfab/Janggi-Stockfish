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

#ifndef ATTACKS_H_INCLUDED
#define ATTACKS_H_INCLUDED

#include <cassert>

#include "bitboard.h"
#include "misc.h"
#include "types.h"

// Attack generation for Janggi.
//
// Rook, cannon: straight rays (found with first-blocker lookups on 128-bit
//   bitboards) plus the diagonals of the two palaces.
// Horse (KNIGHT) and Elephant (BISHOP): blockable leapers, handled with shifts.
// King, Advisor (both move one step along the palace lines).
// Soldier (PAWN): forward and sideways, plus forward diagonals inside the enemy palace.
//
// All tables are filled once by Attacks::init(), which must be called at startup.

namespace Stockfish::Attacks {

void init();

// Ray tables: 0 = north, 1 = east, 2 = south, 3 = west (origin excluded)
extern Bitboard RayBB[4][SQUARE_NB];

// Squares along the palace diagonals starting from s, one list per diagonal
// direction (NE, NW, SE, SW), terminated by SQ_NONE (at most two squares each)
extern Square DiagPath[SQUARE_NB][4][2];

// One step along the palace lines (orthogonal and diagonal) inside the palace.
// Used by king and advisor.
extern Bitboard PalaceStepBB[SQUARE_NB];

// Empty-board rook rays (including palace diagonals)
extern Bitboard RookPseudoBB[SQUARE_NB];

extern Bitboard PawnAttackBB[COLOR_NB][SQUARE_NB];
extern Bitboard PawnAttackersBB[COLOR_NB][SQUARE_NB];

// For the pair (from, to) of a horse (index 0) or elephant (index 1) move,
// the squares that must be empty. Only meaningful if to is in LeaperToBB[idx][from]
extern Square LeapLeg1[2][SQUARE_NB][SQUARE_NB];
extern Square LeapLeg2[2][SQUARE_NB][SQUARE_NB];
// squares from which a horse/elephant could reach s on an empty board
extern Bitboard LeaperFromBB[2][SQUARE_NB];
// Squares strictly between two squares on a common rook line (rank, file or palace
// diagonal). Only meaningful if b is in RookPseudoBB[a]
extern Bitboard BetweenBB[SQUARE_NB][SQUARE_NB];

enum Dir {
    DIR_N,
    DIR_E,
    DIR_S,
    DIR_W
};

template<int D>
inline Square first_blocker(Bitboard b) {
    return D < 2 ? lsb(b) : msb(b);
}

// All squares up to and including the lowest one of b, the whole board if b is empty.
// b ^ (b - 1) on 64-bit halves, for the same reason as pop_lsb()
inline Bitboard up_to_lsb(Bitboard b) {
    const u64 lo = u64(b), hi = u64(b >> 64);
    return (Bitboard(hi ^ (hi - (lo == 0))) << 64) | (lo ^ (lo - 1));
}

// The highest square of b, or a1 if b is empty (rays 2 and 3 are empty there)
inline Square msb_or_a1(Bitboard b) {
    const u64 lo = u64(b), hi = u64(b >> 64);
    const int l = 63 ^ __builtin_clzll(lo | 1), h = 127 ^ __builtin_clzll(hi | 1);
    return Square(hi ? h : l);
}

// The ray up to and including the first blocker, without branches: how far a ray goes
// is hard to predict
template<int D>
inline Bitboard ray_attack(Square s, Bitboard occupied) {
    const Bitboard r = RayBB[D][s];
    if constexpr (D < 2)
        return r & up_to_lsb(r & occupied);
    else
        return r ^ RayBB[D][msb_or_a1(r & occupied)];
}

// Rook attacks along ranks and files only
inline Bitboard rook_orth_attacks_bb(Square s, Bitboard occupied) {
    return ray_attack<DIR_N>(s, occupied) | ray_attack<DIR_E>(s, occupied)
         | ray_attack<DIR_S>(s, occupied) | ray_attack<DIR_W>(s, occupied);
}

inline Bitboard rook_diag_attacks_bb(Square s, Bitboard occupied) {
    Bitboard b = 0;
    for (int k = 0; k < 4; ++k)
        for (int i = 0; i < 2; ++i)
        {
            Square t = DiagPath[s][k][i];
            if (t == SQ_NONE)
                break;
            b |= t;
            if (occupied & t)
                break;
        }
    return b;
}

inline Bitboard rook_attacks_bb(Square s, Bitboard occupied) {
    Bitboard b = rook_orth_attacks_bb(s, occupied);
    if (DiagNodesBB & s)
        b |= rook_diag_attacks_bb(s, occupied);
    return b;
}

template<int D>
inline Bitboard cannon_ray_attack(Square s, Bitboard occupied, Bitboard cannons) {
    const Bitboard r = RayBB[D][s], b = r & occupied;
    if constexpr (D < 2)
    {
        const Bitboard screen = up_to_lsb(b);
        if (b & screen & cannons)  // a cannon can never be jumped
            return 0;
        return r & ~screen & up_to_lsb(b & ~screen);
    }
    else
    {
        const Square screen = msb_or_a1(b);
        if (b & cannons & screen)
            return 0;
        const Bitboard r2 = RayBB[D][screen];
        return r2 ^ RayBB[D][msb_or_a1(r2 & occupied)];
    }
}

// Squares a Janggi cannon on s can move to or capture on, ignoring the colour of
// the occupant: it needs exactly one screen that is not a cannon and it can
// not land on (capture) a cannon. 'cannons' holds the cannons of both colours.
inline Bitboard cannon_attacks_bb(Square s, Bitboard occupied, Bitboard cannons) {
    Bitboard b = cannon_ray_attack<DIR_N>(s, occupied, cannons)
               | cannon_ray_attack<DIR_E>(s, occupied, cannons)
               | cannon_ray_attack<DIR_S>(s, occupied, cannons)
               | cannon_ray_attack<DIR_W>(s, occupied, cannons);
    if (DiagNodesBB & s)
        for (int k = 0; k < 4; ++k)
        {
            Square screen = DiagPath[s][k][0];
            Square target = DiagPath[s][k][1];
            if (target != SQ_NONE && (occupied & screen) && !(cannons & screen))
                b |= target;
        }
    return b & ~cannons;
}

// The squares of 'candidates' linked to s by a rook move: on a line with s and nothing in
// between. Cheaper than rook_attacks_bb() for a few candidates (attackers, captures).
sf_always_inline Bitboard rook_links(Square s, Bitboard candidates, Bitboard occupied) {
    Bitboard b = 0;
    for (Bitboard c = RookPseudoBB[s] & candidates; c;)
    {
        const Square t = pop_lsb(c);
        if (!(BetweenBB[s][t] & occupied))
            b |= t;
    }
    return b;
}

// The same for a cannon move: exactly one piece in between, which is not a cannon.
// 'cannons' holds the cannons of both colours.
sf_always_inline Bitboard
cannon_links(Square s, Bitboard candidates, Bitboard occupied, Bitboard cannons) {
    Bitboard b = 0;
    for (Bitboard c = RookPseudoBB[s] & candidates; c;)
    {
        const Square   t      = pop_lsb(c);
        const Bitboard screen = BetweenBB[s][t] & occupied;
        if (screen && !(screen & cannons) && !more_than_one(screen))
            b |= t;
    }
    return b;
}

// Horse and elephant: the squares s-29..s+29 hold all their legs and destinations.
// They are moved to a 64-bit word with s on bit 29, where a shift by +-8 or +-10 is
// a diagonal step. For both pieces the first leg is an orthogonal neighbour, and one
// (horse) or two (elephant) diagonal steps lead from there to the destination.
// LeaperFromBB (symmetric, so also the destinations on an empty board) removes the
// squares outside the board.
constexpr int LeaperCenter = 29;

inline u64 leaper_window(Square s, Bitboard occupied) {
    return u64((occupied << LeaperCenter) >> int(s));
}

inline Bitboard leaper_unblocked(int idx, Square s, u64 blocked) {
    return ((Bitboard(~blocked) << int(s)) >> LeaperCenter) & LeaperFromBB[idx][s];
}

// The given squares relative to s
template<int... Offsets>
constexpr u64 LeaperBits = ((u64(1) << (LeaperCenter + Offsets)) | ...);

inline Bitboard horse_attacks_bb(Square s, Bitboard occupied) {
    const u64 x = leaper_window(s, occupied);
    return leaper_unblocked(0, s,
                            ((x & LeaperBits<9, -1>) << 8) | ((x & LeaperBits<9, 1>) << 10)
                              | ((x & LeaperBits<-9, 1>) >> 8) | ((x & LeaperBits<-9, -1>) >> 10));
}

inline Bitboard elephant_attacks_bb(Square s, Bitboard occupied) {
    const u64 x = leaper_window(s, occupied);
    // The second leg is where the horse would go: blocked there if either leg is occupied
    return leaper_unblocked(1, s,
                            (((x | (x << 8)) & LeaperBits<17, 7>) << 8)
                              | (((x | (x << 10)) & LeaperBits<19, 11>) << 10)
                              | (((x | (x >> 8)) & LeaperBits<-17, -7>) >> 8)
                              | (((x | (x >> 10)) & LeaperBits<-19, -11>) >> 10));
}

// Squares attacked by a soldier of the given colour standing on s
inline Bitboard pawn_attacks_bb(Color c, Square s) { return PawnAttackBB[c][s]; }

// Squares attacked by any of the soldiers of the given colour on 'pawns'
inline Bitboard pawns_attacks_bb(Color c, Bitboard pawns) {
    Bitboard b = ((pawns & ~FileIBB) << 1) | ((pawns & ~FileABB) >> 1)
               | (c == WHITE ? pawns << int(FILE_NB) : pawns >> int(FILE_NB));
    // The diagonals of the palaces
    for (Bitboard d = pawns & DiagNodesBB; d;)
        b |= PawnAttackBB[c][pop_lsb(d)];
    return b & AllSquaresBB;
}

// Squares from which a soldier of the given colour attacks s
inline Bitboard pawn_attackers_bb(Color c, Square s) { return PawnAttackersBB[c][s]; }

// Does the piece pc on s attack any of the targets? For a few targets near each other: the
// empty-board tables settle most cases.
inline bool
attacks_any(Piece pc, Square s, Bitboard targets, Bitboard occupied, Bitboard cannons) {
    switch (type_of(pc))
    {
    case PAWN :
        return bool(PawnAttackBB[color_of(pc)][s] & targets);
    case KNIGHT :
        return (LeaperFromBB[0][s] & targets) && (horse_attacks_bb(s, occupied) & targets);
    case BISHOP :
        return (LeaperFromBB[1][s] & targets) && (elephant_attacks_bb(s, occupied) & targets);
    case ROOK :
        return bool(rook_links(s, targets, occupied));
    case CANNON :
        return bool(cannon_links(s, targets & ~cannons, occupied, cannons));
    default :  // KING, ADVISOR
        return bool(PalaceStepBB[s] & targets);
    }
}

// Horse/elephant: is the move from -> to unobstructed?
inline bool leaper_path_clear(PieceType pt, Square from, Square to, Bitboard occupied) {
    const int idx = pt == BISHOP;
    return !(occupied & LeapLeg1[idx][from][to]) && !(occupied & LeapLeg2[idx][from][to]);
}

}  // namespace Stockfish::Attacks

#endif  // #ifndef ATTACKS_H_INCLUDED

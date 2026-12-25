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

#ifndef BITBOARD_H_INCLUDED
#define BITBOARD_H_INCLUDED

#include <algorithm>
#include <array>
#include <cassert>
#include <string>

#include "misc.h"
#include "types.h"

namespace Stockfish {

namespace Bitboards {

std::string pretty(Bitboard b);

}  // namespace Stockfish::Bitboards

constexpr auto SquareBB = [] {
    std::array<Bitboard, SQUARE_NB> table{};
    for (Square s = SQ_A1; s <= SQ_I10; ++s)
        table[s] = (Bitboard(1) << u8(s));
    return table;
}();

constexpr Bitboard square_bb(Square s) {
    assert(is_ok(s));
    return SquareBB[s];
}

constexpr Bitboard AllSquaresBB = (Bitboard(1) << SQUARE_NB) - 1;

constexpr Bitboard FileABB = [] {
    Bitboard b = 0;
    for (int r = 0; r < RANK_NB; ++r)
        b |= Bitboard(1) << (r * FILE_NB);
    return b;
}();
constexpr Bitboard FileBBB = FileABB << 1;
constexpr Bitboard FileCBB = FileABB << 2;
constexpr Bitboard FileDBB = FileABB << 3;
constexpr Bitboard FileEBB = FileABB << 4;
constexpr Bitboard FileFBB = FileABB << 5;
constexpr Bitboard FileGBB = FileABB << 6;
constexpr Bitboard FileHBB = FileABB << 7;
constexpr Bitboard FileIBB = FileABB << 8;

constexpr Bitboard Rank1BB  = 0x1FF;
constexpr Bitboard Rank2BB  = Rank1BB << (FILE_NB * 1);
constexpr Bitboard Rank3BB  = Rank1BB << (FILE_NB * 2);
constexpr Bitboard Rank4BB  = Rank1BB << (FILE_NB * 3);
constexpr Bitboard Rank5BB  = Rank1BB << (FILE_NB * 4);
constexpr Bitboard Rank6BB  = Rank1BB << (FILE_NB * 5);
constexpr Bitboard Rank7BB  = Rank1BB << (FILE_NB * 6);
constexpr Bitboard Rank8BB  = Rank1BB << (FILE_NB * 7);
constexpr Bitboard Rank9BB  = Rank1BB << (FILE_NB * 8);
constexpr Bitboard Rank10BB = Rank1BB << (FILE_NB * 9);

// The two palaces: files d-f, ranks 1-3 (white) and 8-10 (black)
constexpr Bitboard PalaceBB[COLOR_NB] = {
  (Rank1BB | Rank2BB | Rank3BB) & (FileDBB | FileEBB | FileFBB),
  (Rank8BB | Rank9BB | Rank10BB) & (FileDBB | FileEBB | FileFBB)};
constexpr Bitboard AnyPalaceBB = PalaceBB[WHITE] | PalaceBB[BLACK];

// Palace squares that lie on a diagonal line (corners and center)
constexpr Bitboard DiagNodesBB = [] {
    Bitboard b = 0;
    for (Rank r : {RANK_1, RANK_3, RANK_8, RANK_10})
        b |= (Bitboard(1) << (r * FILE_NB + FILE_D)) | (Bitboard(1) << (r * FILE_NB + FILE_F));
    b |= Bitboard(1) << (RANK_2 * FILE_NB + FILE_E);
    b |= Bitboard(1) << (RANK_9 * FILE_NB + FILE_E);
    return b;
}();

// Overloads of bitwise operators between a Bitboard and a Square for testing
// whether a given bit is set in a bitboard, and for setting and clearing bits.

constexpr Bitboard  operator&(Bitboard b, Square s) { return b & square_bb(s); }
constexpr Bitboard  operator|(Bitboard b, Square s) { return b | square_bb(s); }
constexpr Bitboard  operator^(Bitboard b, Square s) { return b ^ square_bb(s); }
constexpr Bitboard& operator|=(Bitboard& b, Square s) { return b |= square_bb(s); }
constexpr Bitboard& operator^=(Bitboard& b, Square s) { return b ^= square_bb(s); }

constexpr Bitboard operator&(Square s, Bitboard b) { return b & s; }
constexpr Bitboard operator|(Square s, Bitboard b) { return b | s; }
constexpr Bitboard operator^(Square s, Bitboard b) { return b ^ s; }

constexpr Bitboard operator|(Square s1, Square s2) { return square_bb(s1) | s2; }

// On 64-bit halves for the same reason as pop_lsb()
constexpr bool more_than_one(Bitboard b) {
    const u64 lo = u64(b), hi = u64(b >> 64);
    return (lo & (lo - 1)) || (hi & (hi - 1)) || (lo && hi);
}

// rank_bb() and file_bb() return a bitboard representing all the squares on
// the given file or rank.

constexpr Bitboard rank_bb(Rank r) { return Rank1BB << (FILE_NB * r); }

constexpr Bitboard rank_bb(Square s) { return rank_bb(rank_of(s)); }

constexpr Bitboard file_bb(File f) { return FileABB << u8(f); }

constexpr Bitboard file_bb(Square s) { return file_bb(file_of(s)); }

// Counts the number of non-zero bits in a bitboard
inline int popcount(Bitboard b) { return __builtin_popcountll(u64(b >> 64)) + __builtin_popcountll(u64(b)); }

// Return the least significant bit in a non-zero bitboard
inline Square lsb(Bitboard b) {
    assert(b);
    if (u64(b))
        return Square(__builtin_ctzll(u64(b)));
    return Square(__builtin_ctzll(u64(b >> 64)) + 64);
}

// Return the most significant bit in a non-zero bitboard
inline Square msb(Bitboard b) {
    assert(b);
    if (u64(b >> 64))
        return Square(64 + (63 ^ __builtin_clzll(u64(b >> 64))));
    return Square(63 ^ __builtin_clzll(u64(b)));
}

// Finds and clears the least significant bit in a non-zero bitboard
inline Square pop_lsb(Bitboard& b) {
    assert(b);
    // Clear the bit in its 64-bit half: gcc 13 with AVX-512 miscompiles b &= b - 1 on the
    // 128-bit type at some inlined call sites (the borrow into the upper half gets lost).
    u64 lo = u64(b), hi = u64(b >> 64);
    Square s;
    if (lo)
    {
        s = Square(__builtin_ctzll(lo));
        lo &= lo - 1;
    }
    else
    {
        s = Square(__builtin_ctzll(hi) + 64);
        hi &= hi - 1;
    }
    b = (Bitboard(hi) << 64) | lo;
    return s;
}

}  // namespace Stockfish

#endif  // #ifndef BITBOARD_H_INCLUDED

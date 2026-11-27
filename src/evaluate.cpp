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

#include "evaluate.h"

#include <algorithm>
#include <cassert>
#include <iomanip>
#include <sstream>

#include "nnue.h"
#include "position.h"
#include "types.h"

namespace Stockfish::Eval {

Value PSQ[PIECE_NB][SQUARE_NB];

namespace {

// Position bonuses are written for white, from rank 1 (bottom) to rank 10 and
// from file a to file i; mirrored for black.
constexpr Value PawnBonus[RANK_NB] = {0, 0, 0, 0, 10, 40, 60, 80, 120, 40};
constexpr Value RookBonusRank[RANK_NB] = {0, 5, 5, 8, 10, 10, 12, 15, 20, 20};
constexpr Value FileCenter[FILE_NB]    = {0, 4, 8, 12, 16, 12, 8, 4, 0};

Value bonus(PieceType pt, Square s) {
    const int f = file_of(s), r = rank_of(s);
    const int centrality = FileCenter[f];
    switch (pt)
    {
    case PAWN : {
        Value b = PawnBonus[r];
        if (f >= FILE_D && f <= FILE_F)
            b += 10;
        if ((PalaceBB[BLACK] & s))
            b += 30;
        return b + (f == FILE_E ? 5 : 0);
    }
    case KNIGHT :
        return centrality * 2 + std::min(r, 9 - r) * 6;
    case BISHOP :
        return centrality / 2 + (r == RANK_1 || r == RANK_10 ? 0 : 4);
    case CANNON :
        return centrality + RookBonusRank[r] / 2;
    case ROOK :
        return RookBonusRank[r] + centrality / 2;
    default :
        return 0;
    }
}

}  // namespace

void init() {
    for (Piece pc : {W_ROOK, W_ADVISOR, W_CANNON, W_PAWN, W_KNIGHT, W_BISHOP, W_KING})
        for (Square s = SQ_A1; s <= SQ_I10; ++s)
        {
            Value v = PieceValue[pc] + bonus(type_of(pc), s);
            PSQ[pc][s] = v;
            // black sees the board upside down
            PSQ[~pc][flip_rank(s)] = v;
        }
}

Value evaluate(const Position& pos) {

    constexpr Value Tempo = 15;

    Value v;
    if (NNUE::applicable(pos))
    {
        // Same output scaling as Fairy-Stockfish: the net is trained in "FSF internal units"
        // (208 == one soldier-ish pawn); scale with the remaining major material.
        const int scale = 903 + 32 * pos.non_pawn_material() / 1024;
        v               = NNUE::evaluate(pos, true) * scale / 1024;
    }
    else
        v = pos.psq_score() + Tempo;

    // No rule50 damping: in Janggi the n-move rule ends the game by material counting (decisive),
    // not as a draw, so damping towards 0 is wrong.

    // Guarantee that the evaluation does not hit the mate range
    return std::clamp(v, VALUE_ADJUDICATED_LOSS_IN_MAX_PLY + 1, VALUE_ADJUDICATED_WIN_IN_MAX_PLY - 1);
}

std::string trace(const Position& pos) {
    std::ostringstream ss;
    const Value        hce = pos.psq_score();
    ss << "Hand-crafted evaluation (material + piece-square), side to move: " << hce
       << " (internal units)\n"
       << NNUE::trace(pos) << "Final evaluation " << evaluate(pos)
       << " (internal units, side to move) [" << (NNUE::applicable(pos) ? "NNUE" : "HCE") << "]\n";
    return ss.str();
}

}  // namespace Stockfish::Eval

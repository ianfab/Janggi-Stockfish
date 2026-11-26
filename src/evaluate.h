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

#ifndef EVALUATE_H_INCLUDED
#define EVALUATE_H_INCLUDED

#include <string>

#include "types.h"

namespace Stockfish {

class Position;

namespace Eval {

// Hand-crafted evaluation: material + piece-square tables.
//
// The evaluation is intentionally kept behind the single function evaluate() so that
// a neural network can be plugged back in later: Position::do_move() already records
// the changed pieces in StateInfo::dirtyPiece (see types.h), which is what an
// incremental NNUE accumulator needs.

// Piece-square tables (including the material value), from the owner's point of view.
// Filled by init(), which must be called at startup before any Position is set.
extern Value PSQ[PIECE_NB][SQUARE_NB];

void init();

std::string trace(const Position& pos);

// Static evaluation from the side to move's point of view
Value evaluate(const Position& pos);

}  // namespace Eval

}  // namespace Stockfish

#endif  // #ifndef EVALUATE_H_INCLUDED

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
#include <sstream>

#include "nnue.h"
#include "position.h"
#include "types.h"

namespace Stockfish::Eval {

Value evaluate(const Position& pos) {

    // Same output scaling as Fairy-Stockfish: the net is trained in "FSF internal units"
    // (208 == one soldier-ish pawn); scale with the remaining major material.
    const int   scale = 722 + 26 * pos.non_pawn_material() / 1024;
    const Value v     = NNUE::evaluate(pos, true) * scale / 1024;

    // No rule50 damping: in Janggi the n-move rule ends the game by material counting (decisive),
    // not as a draw, so damping towards 0 is wrong.

    // Guarantee that the evaluation does not hit the mate range
    return std::clamp(v, VALUE_ADJUDICATED_LOSS_IN_MAX_PLY + 1, VALUE_ADJUDICATED_WIN_IN_MAX_PLY - 1);
}

std::string trace(const Position& pos) {
    std::ostringstream ss;
    ss << NNUE::trace(pos) << "Final evaluation " << evaluate(pos)
       << " (internal units, side to move)\n";
    return ss.str();
}

}  // namespace Stockfish::Eval

/*
  Janggi-Stockfish, a Janggi engine derived from Stockfish
  Copyright (C) 2004-2026 The Stockfish developers (see AUTHORS file)

  This program is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifndef GENSFEN_H_INCLUDED
#define GENSFEN_H_INCLUDED

#include <filesystem>
#include <sstream>

#include "position.h"
#include "types.h"
#include "ucioption.h"

namespace Stockfish::Tools {

// UCI command "generate_training_data": multithreaded self-play that writes training data in the
// variant-nnue-tools ".bin" format (PackedSfenValue, 72 bytes/position for Janggi).
// Everything lives in gensfen.cpp and uses the normal engine/search
// unchanged (one single-threaded Engine instance per game thread).
void generate_training_data(std::istringstream&          is,
                            const OptionsMap&            mainOptions,
                            const std::filesystem::path& binaryDirectory);

// Packs a position into the 64 byte PackedSfen of variant-nnue-tools (janggi: DATA_SIZE 512)
void pack_sfen(const Position& pos, u8 out[64]);

}  // namespace Stockfish::Tools

#endif  // #ifndef GENSFEN_H_INCLUDED

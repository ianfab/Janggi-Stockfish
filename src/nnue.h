/*
  Janggi-Stockfish, a UCI Janggi engine derived from Stockfish.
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

// NNUE evaluation with the Fairy-Stockfish Janggi network format
// (HalfKAv2-style features, 512x2 -> 16 -> 32 -> 1, 8 or 16 layer stacks / PSQT buckets).
// The number of stacks, and with it the bucket function, is chosen at run time by the architecture hash of the
// net file: 8 stacks = material(4) x count bit, 16 stacks = material(4) x count bit x side to move.
// The exact file format is documented in docs/NNUE.md.

#ifndef NNUE_H_INCLUDED
#define NNUE_H_INCLUDED

#include <optional>
#include <string>

#include "types.h"

namespace Stockfish {

class Position;

namespace Eval::NNUE {

// Default networks, one per rule set, both embedded into the binary (unless built with NNUE_EMBEDDING_OFF)
#ifndef NNUE_DEFAULT_NET
    #define NNUE_DEFAULT_NET "janggi-fsfhka9x10-k03a-20261223-ca9e72a9.nnue"
#endif
#ifndef NNUE_MODERN_NET
    #define NNUE_MODERN_NET "janggi-fsfhka9x10-j08a16-20261226-46dca1b2.nnue"
#endif
constexpr const char* EvalFileDefaultName = NNUE_DEFAULT_NET;  // janggi
constexpr const char* EvalFileModernName  = NNUE_MODERN_NET;   // janggimodern

// Default value of the EvalFile option: use the default network of the current rule set
constexpr const char* EvalFileAuto = "<default>";

// Feature transformer outputs per perspective. Compile-time: 512 (default, the embedded net)
// or 1024 (build with `make ... nnue_l1=1024`, which defines NNUE_L1). A net file only loads in
// a binary built for its width (the width is encoded in the FT hash).
#ifndef NNUE_L1
    #define NNUE_L1 512
#endif
constexpr int FtHalfDims   = NNUE_L1;
constexpr int FtInputDims  = 10530;  // 9 king buckets * (13 piece planes * 90 squares)
// Capacity of the accumulators; a net uses 8 or 16 of them
constexpr int MaxBuckets = 16;

// Per-position accumulator (one per StateInfo). Both perspectives are updated lazily.
struct Accumulator {
    alignas(64) i16 acc[COLOR_NB][FtHalfDims];
    alignas(32) i32 psqt[COLOR_NB][MaxBuckets];
    bool computed[COLOR_NB];
};

// Cache of the last refreshed accumulator per perspective and general square ("finny table"):
// a refresh only has to apply the difference between the cached and the current board.
struct RefreshEntry {
    alignas(64) i16 acc[FtHalfDims];
    alignas(32) i32 psqt[MaxBuckets];
    Piece board[96];  // padded to whole 8-byte words
    u32   generation;  // matches the loaded network, 0 = unused
};

struct RefreshCache {
    RefreshEntry entry[COLOR_NB][9];  // [perspective][general square bucket]
};

// Global switch ("Use NNUE" option)
extern bool use;

// True if a network is loaded
bool loaded();

// Name of the loaded network ("" if none)
const std::string& loaded_name();

// Loads the network from file or, if the name equals one of the default names, from the embedded data.
// Returns an info/error message; 'ok' tells whether the requested network is now in use. On failure the
// previously loaded network is kept.
std::optional<std::string>
load(const std::string& evalFile, const std::string& binaryDirectory, bool* ok = nullptr);

// Changes whenever another network is installed (accumulators computed before are then invalid)
u32 generation();

// True if the net can evaluate this position (network loaded, both generals in their palace)
bool applicable(const Position& pos);

// Network output from the side to move's point of view in internal units
// (as Fairy-Stockfish: 208 == one soldier-ish "pawn"). 'adjusted' mixes PSQT and
// positional parts as FSF does for search. The position must be 'applicable'.
Value evaluate(const Position& pos, bool adjusted);

// Detailed per-bucket output for the "eval" command
std::string trace(const Position& pos);

}  // namespace Eval::NNUE

}  // namespace Stockfish

#endif  // #ifndef NNUE_H_INCLUDED

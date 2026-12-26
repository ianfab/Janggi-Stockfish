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

// The default networks of a universal binary, shared by the builds for all architectures

#include "../nnue_embed.h"

#if NNUE_HAVE_EMBEDDED
NNUE_INCBIN(gEmbeddedNNUEData, gEmbeddedNNUEEnd, NNUE_DEFAULT_NET)
NNUE_INCBIN(gEmbeddedModernData, gEmbeddedModernEnd, NNUE_MODERN_NET)
#endif

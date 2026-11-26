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

#include "benchmark.h"
#include "engine.h"
#include "numa.h"
#include "misc.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <vector>

namespace {

// clang-format off
// Default positions for the 'bench' command: the start position, a few special
// situations (bikjang, cannons on the palace diagonals) and positions from
// Fairy-Stockfish self-play games
const std::vector<std::string> Defaults = {
  "rnba1abnr/4k4/1c5c1/p1p1p1p1p/9/9/P1P1P1P1P/1C5C1/4K4/RNBA1ABNR w - - 0 1",
  "4k4/9/9/9/9/9/9/9/9/4K4 w - - 0 1",
  "4ka3/9/4c4/9/9/9/9/4C4/9/3AK4 w - - 0 1",
  "3k1a3/4a4/9/9/2p6/9/9/3p5/4A4/3K1R3 w - - 0 1",
  "3a1k3/9/3c5/9/9/9/9/9/4R4/4K4 b - - 0 1",
  "5k3/4a4/9/9/9/9/9/3R5/4A4/3K5 w - - 0 1",
  "1rba1abnr/4k4/2n3c2/p1p1p2pp/9/3N5/P2PPP1c1/RC4NC1/4K4/2B1AAB1R b - - 1 8",
  "2baka2r/4n4/c5nc1/pr1pp2pp/6R2/3NC4/P2PPP3/RC4N2/4K4/2B1AAB2 b - - 8 15",
  "2bakar2/4n4/c5n2/p3p2pp/3pc1R2/6C2/PN1PPP3/2C3N2/9/2BKAAB2 b - - 2 22",
  "4ka3/4a4/c4nn2/p3b4/3pp2pp/9/BP1PPP3/3N1CN2/4A4/3KA1B2 b - - 9 29",
  "4ka3/4a4/c4n3/p2nN4/7pp/4P4/BP1P4B/3N5/4A4/3KA4 b - - 0 36",
  "4k4/3a5/3c1n3/p8/6Npp/9/1PP1B4/3N5/3A5/3KA4 b - - 2 43",
  "9/3ak4/5c3/p8/7pp/9/1PP1Bn3/3A5/4A4/4K2N1 b - - 13 50",
  "3c4B/3a5/4k4/1p7/5pp2/9/1PP2n3/6N2/4AA3/5K3 b - - 27 57",
  "9/3a5/4k1c2/3p5/5p3/3B3p1/2P1P4/9/4AA3/4K4 b - - 3 64",
  "9/4a4/3ck4/B8/3p5/4pp3/3PP4/4A4/4A4/4K4 b - - 17 71",
  "9/4a4/3ck4/9/9/4p4/3P1p3/4A4/4AB3/4K4 b - - 8 78",
  "9/4a4/4ck3/9/2P6/4p4/3p5/9/3AAB3/4K4 b - - 22 85",
  "4c4/4ak3/9/3P5/9/9/6p2/4p4/3AAB3/3K5 b - - 36 92",
  "9/4k4/4a4/3P5/9/4c4/4p4/9/1B2A4/3K5 b - - 12 99",
  "3k5/9/3a5/4P4/2B6/4c4/3p5/9/3A5/3K5 b - - 26 106",
  "2ba1abnr/9/r1nc1k3/p1pp2pp1/7c1/9/P1P1P1NPP/1CC1K4/9/RNBA1AB1R b - - 15 8",
  "2ba1a1n1/3r5/r1n2k3/p1p3ppb/9/9/P2PP1NPP/8C/9/RNBK1ABR1 b - - 2 15",
  "4ka1n1/3ra4/r1n6/p1p3pp1/3b5/3N3P1/P2PP4/4C2R1/9/R1BK1AB2 b - - 5 22",
  "3k1a3/n3a4/3rr4/pp2n1pp1/3b1N3/2R4P1/1P1PP4/2R6/9/2BKCAB2 b - - 19 29",
  "3k1a3/4a1N2/2n6/pp3p3/3b5/1P5P1/3PP4/9/4A4/2BK2B2 b - - 3 36",
  "9/3kab3/2na5/p3p2N1/1p7/2PPP2P1/4B4/9/3BA4/3K5 b - - 17 43",
  "9/3kab3/2n1a4/6B2/1p1pP4/2P2B1P1/3N5/9/4A4/3K5 b - - 2 50",
  "4k4/4ab3/4a4/6B2/1p7/2P1nBP2/3N5/4K4/4A4/9 b - - 9 57",
  "5k3/4a4/5a3/5PB2/2nbN4/5B3/9/4K4/4A4/9 b - - 5 64",
  "3k5/4aa3/9/4P4/3b3B1/1N3B3/4n4/4K4/4A4/9 b - - 19 71",
  "3k1a3/6P2/5a1B1/9/9/3n5/3NB4/4K4/4A4/9 b - - 6 78",
  "5a3/6P2/4Bk3/9/9/5B3/9/3K5/4A4/9 b - - 0 85",
  "9/4a1P2/3k5/2B6/9/9/9/3K5/4A4/9 b - - 13 92",
  "r1ba1ab1r/4k4/nc2c1n2/1p2p1p2/2P4p1/9/P3BPP1P/1C4NC1/3A5/RN1K1ABR1 b - - 8 8",
  "2ba1ab1r/2r1k4/n5nc1/1PB1pp3/6p2/5P3/P6PP/1CN1c1NC1/3A5/2RK1ABR1 b - - 8 15",
  "3a1ab1r/3rk4/P5nc1/N3p4/4cp3/5B3/P3B2PP/1C4NC1/3AA4/2RK3R1 b - - 0 22",
  "1C3a3/2Rak1r2/PN4nc1/5p3/3rcp3/9/P3B2PP/2B3NC1/3AA4/3K3R1 b - - 4 29",
  "1C2ca3/3a3R1/1P1r1kr2/2R1Cp3/5p3/9/P3B3P/2B3N2/3AA4/3K5 b - - 2 36",
  "1B2ca3/3R5/1P3k3/2R1p4/4p4/9/P7P/2B6/3A5/3K1A3 b - - 0 43",
  "1B1kc4/5R3/1P1R5/9/9/9/P7P/2B6/3A5/3K1A3 b - - 0 50",
  "2baa1b1r/4k4/1cn3nc1/1pp1p1p1p/r8/2C3P2/1PP1P2P1/NC4N2/3AK4/R1B2AB1R b - - 15 8",
  "2baa1b1r/4k2c1/2C3n2/1pp1p3p/r6p1/7P1/1PP2P2P/N5NC1/3AK4/R1B2AB2 b - - 4 15",
  "2baa1b1r/5k1c1/9/1p1p1p2p/5n3/1N4rp1/1PP2P2P/2C1CKN2/3AA4/R1B3B2 b - - 7 22",
  "3aa1b1r/5k1c1/R8/3pb3p/1p3p3/3nCNr2/1PPN3p1/4CK3/3A1A3/2B3B2 b - - 5 29",
  "3aa1b1r/5k1c1/5R3/3p4p/1p5p1/3n5/1PPNB1bp1/4C4/3A5/2BKC4 b - - 0 36",
  "3aa4/9/5k3/3p3pb/1p3n1c1/2P2N3/2P4p1/9/3KA3r/2B1C4 b - - 7 43",
  "3aa4/9/5k3/3p3p1/1p1c2n2/3r5/3P2b2/4CB3/3K5/5A3 b - - 1 50"
};
// clang-format on

// clang-format off
// Positions used by the 'speedtest' command: positions of Fairy-Stockfish self-play
// games, one list per game
const std::vector<std::vector<std::string>> BenchmarkPositions = {
    {
        "1rba1abnr/4k4/2n3c2/p1p1p2pp/9/3N5/P2PPP1c1/RC4NC1/4K4/2B1AAB1R b - - 1 8",
        "1rbakaRnr/4n4/c6c1/p1p1p2pp/9/3N5/P2PPP3/RC4NC1/4K4/2B1AAB2 w - - 1 12",
        "2baka2r/4n4/c5nc1/pr1pp2pp/6R2/3NC4/P2PPP3/RC4N2/4K4/2B1AAB2 b - - 8 15",
        "2bakar2/4n4/cr4n2/p2pp2pp/4c1R2/C2N5/P2PPP3/R5N1C/9/2BKAAB2 w - - 15 19",
        "2bakar2/4n4/c5n2/p3p2pp/3pc1R2/6C2/PN1PPP3/2C3N2/9/2BKAAB2 b - - 2 22",
        "2baka3/9/c4nn2/p7p/3pp2p1/9/P2PPP3/2CN2N2/9/2BKAAB2 w - - 2 26",
        "4ka3/4a4/c4nn2/p3b4/3pp2pp/9/BP1PPP3/3N1CN2/4A4/3KA1B2 b - - 9 29",
        "4ka3/4a4/c4nn2/p3b4/4p2pp/4P4/BP1P5/3N1CN2/4A4/3KA1B2 w - - 1 33",
        "4ka3/4a4/c4n3/p2nN4/7pp/4P4/BP1P4B/3N5/4A4/3KA4 b - - 0 36",
        "4k4/3a5/c4n3/p1B1N4/7pp/4n4/1P1P5/3N5/4A4/3KA4 w - - 0 40",
        "4k4/3a5/3c1n3/p8/6Npp/9/1PP1B4/3N5/3A5/3KA4 b - - 2 43",
        "3c5/3ak4/9/p8/7pp/9/1PP1Bn3/9/3AAN3/4K4 w - - 6 47",
        "9/3ak4/5c3/p8/7pp/9/1PP1Bn3/3A5/4A4/4K2N1 b - - 13 50",
        "9/3ak4/5c3/1p4B2/5p1p1/9/1PP2n3/4A1N2/4A4/4K4 w - - 20 54",
        "3c4B/3a5/4k4/1p7/5pp2/9/1PP2n3/6N2/4AA3/5K3 b - - 27 57",
        "9/3a5/4k1c2/2p3B2/5p3/6p2/1P1P1n3/6N2/4AA3/4K4 w - - 34 61",
        "9/3a5/4k1c2/3p5/5p3/3B3p1/2P1P4/9/4AA3/4K4 b - - 3 64",
        "9/4a4/4k1c2/9/3p1p3/3B1p3/3PP4/3A5/5A3/3K5 w - - 10 68",
        "9/4a4/3ck4/B8/3p5/4pp3/3PP4/4A4/4A4/4K4 b - - 17 71",
        "9/4a4/4kc3/4B4/9/4p4/3P1p3/4A4/4A4/4K4 w - - 1 75",
        "9/4a4/3ck4/9/9/4p4/3P1p3/4A4/4AB3/4K4 b - - 8 78",
        "9/4a4/4k2c1/9/9/4p4/2P1p3B/3A5/4A4/4K4 w - - 15 82",
        "9/4a4/4ck3/9/2P6/4p4/3p5/9/3AAB3/4K4 b - - 22 85",
        "4c4/4ak3/9/9/3P5/5p1B1/4p4/9/3AA4/3K5 w - - 29 89",
        "4c4/4ak3/9/3P5/9/9/6p2/4p4/3AAB3/3K5 b - - 36 92",
        "9/4ak3/1B7/3P5/9/4c4/4p4/9/4A4/3K5 w - - 5 96",
        "9/4k4/4a4/3P5/9/4c4/4p4/9/1B2A4/3K5 b - - 12 99",
        "3k5/4a4/9/4P4/9/4c4/3p5/B8/4A4/3K5 w - - 19 103",
        "3k5/9/3a5/4P4/2B6/4c4/3p5/9/3A5/3K5 b - - 26 106",
        "3kc4/9/4a4/3P5/9/3B5/9/4p4/3A5/3K5 w - - 33 110"
    },
    {
        "2ba1abnr/9/r1nc1k3/p1pp2pp1/7c1/9/P1P1P1NPP/1CC1K4/9/RNBA1AB1R b - - 15 8",
        "2ba1abnr/9/r1n2k3/p1p3pp1/9/9/P1P1P1NPP/1C1K5/9/RNBc1ABR1 w - - 0 12",
        "2ba1a1n1/3r5/r1n2k3/p1p3ppb/9/9/P2PP1NPP/8C/9/RNBK1ABR1 b - - 2 15",
        "3aka1n1/3r5/r1n6/p1p1b1pp1/9/9/P2PP1P1P/2N4RC/9/R1BK1AB2 w - - 5 19",
        "4ka1n1/3ra4/r1n6/p1p3pp1/3b5/3N3P1/P2PP4/4C2R1/9/R1BK1AB2 b - - 5 22",
        "3k1a3/n2ra4/r5n2/pp4pp1/3bC4/R2N3P1/1P1PP4/7R1/9/2BK1AB2 w - - 12 26",
        "3k1a3/n3a4/3rr4/pp2n1pp1/3b1N3/2R4P1/1P1PP4/2R6/9/2BKCAB2 b - - 19 29",
        "3k1a3/n3a4/2r6/pp2np1N1/3b5/1PR4P1/3PP4/9/9/2BKCAB2 w - - 1 33",
        "3k1a3/4a1N2/2n6/pp3p3/3b5/1P5P1/3PP4/9/4A4/2BK2B2 b - - 3 36",
        "3k1a3/5b3/2na5/pp2p2N1/9/1P1P3P1/B3P4/9/4A4/3K2B2 w - - 10 40",
        "9/3kab3/2na5/p3p2N1/1p7/2PPP2P1/4B4/9/3BA4/3K5 b - - 17 43",
        "9/3kab3/2n1a4/2pp5/1p2P4/2PP3P1/4B4/5N3/3BA4/3K5 w - - 24 47",
        "9/3kab3/2n1a4/6B2/1p1pP4/2P2B1P1/3N5/9/4A4/3K5 b - - 2 50",
        "4k4/4ab3/4a4/5nB2/1p7/3P1B1P1/3N5/9/3KA4/9 w - - 2 54",
        "4k4/4ab3/4a4/6B2/1p7/2P1nBP2/3N5/4K4/4A4/9 b - - 9 57",
        "5k3/4ab3/1n2a4/6B2/2p1NP3/2P2B3/9/4K4/4A4/9 w - - 16 61",
        "5k3/4a4/5a3/5PB2/2nbN4/5B3/9/4K4/4A4/9 b - - 5 64",
        "4k4/4aa3/9/5P3/3bN4/5B3/4B4/1n2K4/4A4/9 w - - 12 68",
        "3k5/4aa3/9/4P4/3b3B1/1N3B3/4n4/4K4/4A4/9 b - - 19 71",
        "3k1a3/4a4/6b2/6P2/7B1/5B3/3Nn4/4K4/4A4/9 w - - 26 75",
        "3k1a3/6P2/5a1B1/9/9/3n5/3NB4/4K4/4A4/9 b - - 6 78",
        "5a3/4k1P2/4a4/9/9/1N1n1B3/4B4/3K5/4A4/9 w - - 13 82",
        "5a3/6P2/4Bk3/9/9/5B3/9/3K5/4A4/9 b - - 0 85",
        "9/4a1P2/4k4/2B6/9/9/9/5K3/4A4/9 w - - 6 89",
        "9/4a1P2/3k5/2B6/9/9/9/3K5/4A4/9 b - - 13 92"
    },
    {
        "r1ba1ab1r/4k4/nc2c1n2/1p2p1p2/2P4p1/9/P3BPP1P/1C4NC1/3A5/RN1K1ABR1 b - - 8 8",
        "r1ba1ab1r/4k4/n5nc1/1P2pp3/7p1/5P3/P3B1P1P/1C2c1NC1/3A5/RN1K1ABR1 w - - 1 12",
        "2ba1ab1r/2r1k4/n5nc1/1PB1pp3/6p2/5P3/P6PP/1CN1c1NC1/3A5/2RK1ABR1 b - - 8 15",
        "2ba1ab1r/3rk4/nP2c1nc1/2B1p4/6p2/5p3/P3B2PP/1CN3NC1/3AA4/2RK3R1 w - - 0 19",
        "3a1ab1r/3rk4/P5nc1/N3p4/4cp3/5B3/P3B2PP/1C4NC1/3AA4/2RK3R1 b - - 0 22",
        "1C1a1ab2/4k3r/PN4nc1/4p4/3rcp3/5B3/P3B2PP/6NC1/3AA4/2RK3R1 w - - 7 26",
        "1C3a3/2Rak1r2/PN4nc1/5p3/3rcp3/9/P3B2PP/2B3NC1/3AA4/3K3R1 b - - 4 29",
        "1CR1ca3/3ak4/Pc7/4np3/3r1p3/9/P3B1r1P/2B1C1N2/3AA4/3K3R1 w - - 0 33",
        "1C2ca3/3a3R1/1P1r1kr2/2R1Cp3/5p3/9/P3B3P/2B3N2/3AA4/3K5 b - - 2 36",
        "4ca3/3a3R1/1P2Bkr2/2R1p4/5p3/9/P7P/2B6/3AA4/1C1K5 w - - 2 40",
        "1B2ca3/3R5/1P3k3/2R1p4/4p4/9/P7P/2B6/3A5/3K1A3 b - - 0 43",
        "1B2c4/9/1P2ak3/2R2p3/5R3/9/P7P/2B6/3A5/3K1A3 w - - 1 47",
        "1B1kc4/5R3/1P1R5/9/9/9/P7P/2B6/3A5/3K1A3 b - - 0 50"
    },
    {
        "2baa1b1r/4k4/1cn3nc1/1pp1p1p1p/r8/2C3P2/1PP1P2P1/NC4N2/3AK4/R1B2AB1R b - - 15 8",
        "2baa1b1r/4k2c1/2C3n1c/1pp1p1p1p/r8/6P2/1PP1P2P1/N5NCR/3AK4/R1B2AB2 w - - 5 12",
        "2baa1b1r/4k2c1/2C3n2/1pp1p3p/r6p1/7P1/1PP2P2P/N5NC1/3AK4/R1B2AB2 b - - 4 15",
        "2baa1b1r/5k1c1/2C6/1pp1p3p/5nr2/7p1/1P1P1P2P/N3CKN2/3A5/R1B2AB2 w - - 0 19",
        "2baa1b1r/5k1c1/9/1p1p1p2p/5n3/1N4rp1/1PP2P2P/2C1CKN2/3AA4/R1B3B2 b - - 7 22",
        "3aa1b1r/5k1c1/R8/3pbp2p/1p7/2C3rp1/1PPN1n2P/4CKN2/3AA4/2B3B2 w - - 0 26",
        "3aa1b1r/5k1c1/R8/3pb3p/1p3p3/3nCNr2/1PPN3p1/4CK3/3A1A3/2B3B2 b - - 5 29",
        "3aa1b1r/5k1c1/R8/3pb3p/1p5p1/3nC4/1PPN1r1p1/9/3AKA3/2B1C1B2 w - - 2 33",
        "3aa1b1r/5k1c1/5R3/3p4p/1p5p1/3n5/1PPNB1bp1/4C4/3A5/2BKC4 b - - 0 36",
        "3aa1b1r/9/5k3/3p3p1/1p5c1/3n5/1PPN3p1/9/4A4/2BKC4 w - - 0 40",
        "3aa4/9/5k3/3p3pb/1p3n1c1/2P2N3/2P4p1/9/3KA3r/2B1C4 b - - 7 43",
        "3aa4/9/5k3/3p3p1/1p1c5/2Pn4r/2P3bN1/4C4/3K5/2B2A3 w - - 3 47",
        "3aa4/9/5k3/3p3p1/1p1c2n2/3r5/3P2b2/4CB3/3K5/5A3 b - - 1 50",
        "3aa4/9/5k3/3p3p1/1p7/3rn4/5cb2/4CB3/5K3/4A4 w - - 6 54"
    }
};
// clang-format on

}  // namespace

namespace Stockfish::Benchmark {

// Builds a list of UCI commands to be run by bench. There
// are five parameters: TT size in MB, number of search threads that
// should be used, the limit value spent for each position, a file name
// where to look for positions in FEN format, and the type of the limit:
// depth, perft, nodes and movetime (in milliseconds). Examples:
//
// bench                            : search default positions up to depth 13
// bench 64 1 15                    : search default positions up to depth 15 (TT = 64MB)
// bench 64 1 100000 default nodes  : search default positions for 100K nodes each
// bench 64 4 5000 current movetime : search current position with 4 threads for 5 sec
// bench 16 1 5 blah perft          : run a perft 5 on positions in file "blah"
std::vector<std::string> setup_bench(const std::string& currentFen, std::istream& is) {

    std::vector<std::string> fens, list;
    std::string              go, token;

    // Assign default values to missing arguments
    std::string ttSize    = (is >> token) ? token : "16";
    std::string threads   = (is >> token) ? token : "1";
    std::string limit     = (is >> token) ? token : "13";
    std::string fenFile   = (is >> token) ? token : "default";
    std::string limitType = (is >> token) ? token : "depth";

    go = limitType == "eval" ? "eval" : "go " + limitType + " " + limit;

    if (fenFile == "default")
        fens = Defaults;

    else if (fenFile == "current")
        fens.push_back(currentFen);

    else
    {
        std::string   fen;
        std::ifstream file(fenFile);

        if (!file.is_open())
        {
            std::cerr << "Unable to open file " << fenFile << std::endl;
            exit(EXIT_FAILURE);
        }

        while (getline(file, fen))
            if (!fen.empty())
                fens.push_back(fen);
    }

    list.emplace_back("setoption name Threads value " + threads);
    list.emplace_back("setoption name Hash value " + ttSize);
    list.emplace_back("ucinewgame");

    for (const std::string& fen : fens)
        if (fen.find("setoption") != std::string::npos)
            list.emplace_back(fen);
        else
        {
            list.emplace_back("position fen " + fen);
            list.emplace_back(go);
        }

    return list;
}

BenchmarkSetup setup_benchmark(std::istream& is) {
    // TT_SIZE_PER_THREAD is chosen such that roughly half of the hash is used all positions
    // for the current sequence have been searched.
    static constexpr int TT_SIZE_PER_THREAD = 128;

    static constexpr int DEFAULT_DURATION_S = 150;

    static constexpr int MaxDurationS = std::numeric_limits<int>::max() / 1000;

    BenchmarkSetup setup{};

    auto clamped = [](const char* what, i64 value, i64 lo, i64 hi) {
        const i64 fixed = std::clamp(value, lo, hi);
        if (fixed != value)
            std::cerr << "info string speedtest: " << what << ' ' << value << " is outside [" << lo
                      << ", " << hi << "]; using " << fixed << std::endl;
        return int(fixed);
    };

    // Assign default values to missing arguments
    i64 desiredTimeS;
    i64 requested;

    if (!(is >> requested))
        setup.threads = int(get_hardware_concurrency());
    else
    {
        setup.threads = clamped("threads", requested, 1, MaxThreads);
        setup.originalInvocation += std::to_string(setup.threads);
    }

    if (!(is >> requested))
        setup.ttSize = clamped("hash", i64(TT_SIZE_PER_THREAD) * setup.threads, 1, MaxHashMB);
    else
    {
        setup.ttSize = clamped("hash", requested, 1, MaxHashMB);
        setup.originalInvocation += " " + std::to_string(setup.ttSize);
    }

    if (!(is >> desiredTimeS))
        desiredTimeS = DEFAULT_DURATION_S;
    else
    {
        desiredTimeS = clamped("seconds", desiredTimeS, 1, MaxDurationS);
        setup.originalInvocation += " " + std::to_string(desiredTimeS);
    }

    setup.filledInvocation += std::to_string(setup.threads) + " " + std::to_string(setup.ttSize)
                            + " " + std::to_string(desiredTimeS);

    auto getCorrectedTime = [&](int ply) {
        // time per move is fit roughly based on LTC games
        // seconds = 50/{ply+15}
        // ms = 50000/{ply+15}
        // with this fit 10th move gets 2000ms
        // adjust for desired 10th move time
        return 50000.0 / (static_cast<double>(ply) + 15.0);
    };

    float totalTime = 0;
    for (const auto& game : BenchmarkPositions)
        for (usize i = 0; i < game.size(); ++i)
            totalTime += float(getCorrectedTime(int(i + 1)));

    float timeScaleFactor = static_cast<float>(desiredTimeS * 1000) / totalTime;

    for (const auto& game : BenchmarkPositions)
    {
        setup.commands.emplace_back("ucinewgame");
        int ply = 1;
        for (const std::string& fen : game)
        {
            setup.commands.emplace_back("position fen " + fen);
            const int correctedTime = static_cast<int>(getCorrectedTime(ply++) * timeScaleFactor);
            setup.commands.emplace_back("go movetime " + std::to_string(correctedTime));
        }
    }

    return setup;
}

}  // namespace Stockfish::Benchmark

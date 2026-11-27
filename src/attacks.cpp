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

#include "attacks.h"

#include <algorithm>
#include <cstdlib>

namespace Stockfish::Attacks {

Bitboard     RayBB[4][SQUARE_NB];
Square       DiagPath[SQUARE_NB][4][2];
Bitboard     PalaceStepBB[SQUARE_NB];
Bitboard     RookPseudoBB[SQUARE_NB];
Bitboard     PawnAttackBB[COLOR_NB][SQUARE_NB];
Bitboard     PawnAttackersBB[COLOR_NB][SQUARE_NB];
Bitboard     HorseDestBB[SQUARE_NB][4];
Square       HorseLegSq[SQUARE_NB][4];
ElephantMove ElephantMoves[SQUARE_NB][8];
int          ElephantMoveCount[SQUARE_NB];
Square       LeapLeg1[2][SQUARE_NB][SQUARE_NB];
Square       LeapLeg2[2][SQUARE_NB][SQUARE_NB];
Bitboard     LeaperFromBB[2][SQUARE_NB];
Bitboard     KingZoneBB[SQUARE_NB];

namespace {

bool on_board(int f, int r) { return f >= 0 && f < FILE_NB && r >= 0 && r < RANK_NB; }

Square sq(int f, int r) { return make_square(File(f), Rank(r)); }

// The two palace squares s1 -> s2 are linked by a diagonal line step
bool diag_step_ok(int f, int r, int df, int dr) {
    int nf = f + df, nr = r + dr;
    if (!on_board(nf, nr))
        return false;
    Square from = sq(f, r), to = sq(nf, nr);
    return (DiagNodesBB & from) && (DiagNodesBB & to) && ((AnyPalaceBB & from) && (AnyPalaceBB & to))
        && (rank_of(from) <= RANK_3) == (rank_of(to) <= RANK_3);
}

}  // namespace

void init() {

    static bool done = false;
    if (done)
        return;
    done = true;

    for (Square s = SQ_A1; s <= SQ_I10; ++s)
    {
        int f = file_of(s), r = rank_of(s);

        // Rays
        const int df[4] = {0, 1, 0, -1}, dr[4] = {1, 0, -1, 0};
        for (int d = 0; d < 4; ++d)
        {
            Bitboard b = 0;
            for (int nf = f + df[d], nr = r + dr[d]; on_board(nf, nr); nf += df[d], nr += dr[d])
                b |= sq(nf, nr);
            RayBB[d][s] = b;
        }

        // Palace diagonal paths: NE, NW, SE, SW
        const int ddf[4] = {1, -1, 1, -1}, ddr[4] = {1, 1, -1, -1};
        for (int k = 0; k < 4; ++k)
        {
            DiagPath[s][k][0] = DiagPath[s][k][1] = SQ_NONE;
            int cf = f, cr = r, n = 0;
            while (n < 2 && diag_step_ok(cf, cr, ddf[k], ddr[k]))
            {
                cf += ddf[k];
                cr += ddr[k];
                DiagPath[s][k][n++] = sq(cf, cr);
            }
        }

        // King / advisor steps
        Bitboard step = 0;
        if (AnyPalaceBB & s)
        {
            for (int d = 0; d < 4; ++d)
            {
                int nf = f + df[d], nr = r + dr[d];
                if (on_board(nf, nr) && (AnyPalaceBB & sq(nf, nr))
                    && (rank_of(sq(nf, nr)) <= RANK_3) == (r <= RANK_3))
                    step |= sq(nf, nr);
            }
            for (int k = 0; k < 4; ++k)
                if (DiagPath[s][k][0] != SQ_NONE)
                    step |= DiagPath[s][k][0];
        }
        PalaceStepBB[s] = step;

        // Rook pseudo attacks
        Bitboard rp = RayBB[0][s] | RayBB[1][s] | RayBB[2][s] | RayBB[3][s];
        for (int k = 0; k < 4; ++k)
            for (int i = 0; i < 2; ++i)
                if (DiagPath[s][k][i] != SQ_NONE)
                    rp |= DiagPath[s][k][i];
        RookPseudoBB[s] = rp;

        // Soldiers
        for (Color c : {WHITE, BLACK})
        {
            Bitboard b  = 0;
            int      fw = c == WHITE ? 1 : -1;
            if (on_board(f, r + fw))
                b |= sq(f, r + fw);
            if (on_board(f - 1, r))
                b |= sq(f - 1, r);
            if (on_board(f + 1, r))
                b |= sq(f + 1, r);
            // Fairy-Stockfish lets soldiers use the diagonal lines of either palace
            // (a soldier can only reach its own palace in artificial positions)
            if (AnyPalaceBB & s)
                for (int k = 0; k < 4; ++k)
                {
                    bool forward = c == WHITE ? ddr[k] > 0 : ddr[k] < 0;
                    if (forward && DiagPath[s][k][0] != SQ_NONE)
                        b |= DiagPath[s][k][0];
                }
            PawnAttackBB[c][s] = b;
        }

        // Horse: leg square is the orthogonal neighbour in the direction of the longer step
        {
            const int lf[4] = {0, 1, 0, -1}, lr[4] = {1, 0, -1, 0};
            for (int k = 0; k < 4; ++k)
            {
                HorseDestBB[s][k] = 0;
                HorseLegSq[s][k]  = SQ_NONE;
                int legf = f + lf[k], legr = r + lr[k];
                if (!on_board(legf, legr))
                {
                    HorseLegSq[s][k] = s;  // never empty: no destinations anyway
                    continue;
                }
                HorseLegSq[s][k] = sq(legf, legr);
                // destinations: leg + (forward step) + (+-1 sideways)
                for (int side : {-1, 1})
                {
                    int tf = legf + lf[k] + (lf[k] == 0 ? side : 0);
                    int tr = legr + lr[k] + (lr[k] == 0 ? side : 0);
                    if (on_board(tf, tr))
                    {
                        HorseDestBB[s][k] |= sq(tf, tr);
                        LeapLeg1[0][s][sq(tf, tr)] = sq(legf, legr);
                        LeapLeg2[0][s][sq(tf, tr)] = sq(legf, legr);
                        LeaperFromBB[0][sq(tf, tr)] |= s;
                    }
                }
            }
        }

        // Elephant: one orthogonal step, then two diagonal steps in the same
        // general direction. Both the orthogonal neighbour and the first diagonal
        // square must be empty.
        {
            int n = 0;
            for (int o = 0; o < 4; ++o)
            {
                const int of[4] = {0, 1, 0, -1}, orr[4] = {1, 0, -1, 0};
                for (int side : {-1, 1})
                {
                    int sf = of[o] == 0 ? side : of[o];   // diagonal step file component
                    int sr = orr[o] == 0 ? side : orr[o];  // diagonal step rank component
                    int l1f = f + of[o], l1r = r + orr[o];
                    int l2f = l1f + sf, l2r = l1r + sr;
                    int tf = l2f + sf, tr = l2r + sr;
                    if (!on_board(l1f, l1r) || !on_board(l2f, l2r) || !on_board(tf, tr))
                        continue;
                    ElephantMoves[s][n++] = {sq(tf, tr), square_bb(sq(l1f, l1r)) | sq(l2f, l2r)};
                    LeapLeg1[1][s][sq(tf, tr)] = sq(l1f, l1r);
                    LeapLeg2[1][s][sq(tf, tr)] = sq(l2f, l2r);
                    LeaperFromBB[1][sq(tf, tr)] |= s;
                }
            }
            ElephantMoveCount[s] = n;
        }
    }

    // Squares whose occupancy can change attackers_to(s): the rook/cannon lines
    // (incl. palace diagonals) and the horse/elephant leg squares towards s.
    for (Square s = SQ_A1; s <= SQ_I10; ++s)
    {
        Bitboard z = RookPseudoBB[s];
        for (int i = 0; i < 2; ++i)
        {
            Bitboard from = LeaperFromBB[i][s];
            while (from)
            {
                Square f = pop_lsb(from);
                z |= LeapLeg1[i][f][s];
                z |= LeapLeg2[i][f][s];
            }
        }
        KingZoneBB[s] = z;
    }

    for (Color c : {WHITE, BLACK})
        for (Square s = SQ_A1; s <= SQ_I10; ++s)
        {
            PawnAttackersBB[c][s] = 0;
            for (Square from = SQ_A1; from <= SQ_I10; ++from)
                if (PawnAttackBB[c][from] & s)
                    PawnAttackersBB[c][s] |= from;
        }
}

}  // namespace Stockfish::Attacks

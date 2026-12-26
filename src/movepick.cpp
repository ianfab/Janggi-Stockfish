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

#include "movepick.h"

#include <cassert>

#include "bitboard.h"
#include "misc.h"
#include "position.h"

namespace Stockfish {

enum Stages : i8 {
    TT,
    INIT_FIRST_STAGE,

    GOOD_CAPTURE,
    GOOD_QUIET,
    BAD_MOVES,

    QSEARCH,

    EVASION,

    PROBCUT,
};

namespace {

// Sorts moves in descending order, moves with equal values keep their order. For the few
// captures and evasions.
void insertion_sort(ExtMove* begin, ExtMove* end) {

    for (ExtMove* p = begin + 1; p < end; ++p)
    {
        ExtMove tmp = *p, *q;
        for (q = p; q != begin && *(q - 1) < tmp; --q)
            *q = *(q - 1);
        *q = tmp;
    }
}

// Sorts the first move and all with a value from the limit on in descending order, moves with
// equal values keep their order. The other moves follow, in the order that comes from
// exchanging each sorted move in turn with the first one that stays. For the longer lists of
// quiet moves: no branch depends on the values, which must be far below 2^23 for the keys.
void partial_sort(ExtMove* begin, ExtMove* end, int limit) {

    static_assert(MAX_MOVES <= 256);
    using Block = i32 __attribute__((vector_size(32), may_alias));

    const int          size = int(end - begin);
    u8                 index[MAX_MOVES + 1];
    ExtMove            moves[MAX_MOVES];
    alignas(Block) i32 key[MAX_MOVES];
    alignas(Block) i32 rank[MAX_MOVES];

    // Find the moves to be sorted: the first one and all from the limit on
    int count = 1;
    index[0]  = 0;
#pragma GCC unroll 4
    for (int i = 1; i < size; ++i)
    {
        index[count] = u8(i);
        count += begin[i].value >= limit;
    }

    // Take them out of the list. The keys hold the value and the reversed index: they are all
    // different and keep the order of moves with equal values.
#pragma GCC unroll 1
    for (int i = 0; i < count; ++i)
    {
        const ExtMove m = begin[index[i]];
        begin[index[i]] = begin[i];
        moves[i]        = m;
        key[i]          = m.value * 256 + 255 - i;
        assert(key[i] >> 8 == m.value);
    }

    // The rank of a move is the number of greater keys, counted for eight moves at a time
#pragma GCC unroll 1
    for (int i = 0; i < count; i += 8)
    {
        const Block keys = reinterpret_cast<const Block&>(key[i]);
        Block       greater{};
#pragma GCC unroll 1
        for (int k = 0; k < count; ++k)
            greater -= key[k] > keys;
        reinterpret_cast<Block&>(rank[i]) = greater;
    }

#pragma GCC unroll 1
    for (int i = 0; i < count; ++i)
        begin[rank[i]] = moves[i];
}

}  // namespace


// Constructors of the MovePicker class. As arguments, we pass information
// to decide which class of moves to emit, to help sorting the (presumably)
// good moves first, and how important move ordering is at the current node.

// MovePicker constructor for the main search and for the quiescence search
MovePicker::MovePicker(const Position&              p,
                       Move                         ttm,
                       Depth                        d,
                       const ButterflyHistory*      mh,
                       const LowPlyHistory*         lph,
                       const CapturePieceToHistory* cph,
                       const PieceToHistory**       ch,
                       const SharedHistories*       sh,
                       int                          pl) :
    pos(p),
    mainHistory(mh),
    lowPlyHistory(lph),
    captureHistory(cph),
    continuationHistory(ch),
    sharedHistory(sh),
    ttMove(ttm),
    depth(d),
    ply(pl) {

    first_stage = pos.checkers() ? EVASION : depth > 0 ? GOOD_CAPTURE : QSEARCH;

    stage = ttm && pos.legal(ttm) ? TT : INIT_FIRST_STAGE;
}

// MovePicker constructor for ProbCut: we generate captures with Static Exchange
// Evaluation (SEE) greater than or equal to the given threshold.
MovePicker::MovePicker(const Position& p, Move ttm, int th, const CapturePieceToHistory* cph) :
    pos(p),
    captureHistory(cph),
    ttMove(ttm),
    threshold(th) {

    assert(!pos.checkers());

    first_stage = PROBCUT;
    stage       = ttm && pos.capture_stage(ttm) && pos.legal(ttm) ? TT : INIT_FIRST_STAGE;
}

// Generates the captures or evasions and assigns a numerical value to each move, used for
// sorting. Captures are ordered by Most Valuable Victim (MVV), preferring captures with a
// good history.
template<GenType Type>
ExtMove* MovePicker::generate_and_score() {

    static_assert(Type == CAPTURES || Type == EVASIONS, "Wrong type");

    MoveList<Type> ml(pos);  // move generation

    ExtMove* it = cur;
    for (auto move : ml)
    {
        ExtMove& m = *it++;
        m          = move;

        const Square to            = m.to_sq();
        const Piece  pc            = pos.moved_piece(m);
        const Piece  capturedPiece = pos.piece_on(to);

        if constexpr (Type == CAPTURES)
            m.value =
              (*captureHistory)[pc][to][type_of(capturedPiece)] + 7 * PieceValue[capturedPiece];

        else if (pos.capture_stage(m))
            m.value = PieceValue[capturedPiece] + (1 << 28);
        else
            m.value =
              (*mainHistory)[pos.side_to_move()][m.raw()] + (*continuationHistory[0])[pc][to];
    }
    return it;
}

// Generates the quiet moves and assigns values from the history tables to them. All moves of a
// piece to one half of the board share most of the preparation, so it is done once for them.
ExtMove* MovePicker::generate_and_score_quiets() {

    Bitboard threatByLesser[PIECE_TYPE_NB];
    threatByLesser[PAWN]    = 0;
    threatByLesser[ADVISOR] = threatByLesser[BISHOP] = pos.threats_by(PAWN);
    threatByLesser[KNIGHT]                           = threatByLesser[CANNON] =
      pos.threats_by(ADVISOR) | pos.threats_by(BISHOP) | threatByLesser[ADVISOR];
    threatByLesser[ROOK] =
      pos.threats_by(KNIGHT) | pos.threats_by(CANNON) | threatByLesser[KNIGHT];
    threatByLesser[KING] = 0;

    PieceTargets        pieceTargets[MAX_PIECE_TARGETS];
    PieceTargets* const piecesEnd = generate_quiet_targets(pos, pieceTargets);

    Bitboard checkDirect[PIECE_TYPE_NB] = {}, checkBlockFrom, checkDangerTo;
    pos.check_masks(checkDirect, checkBlockFrom, checkDangerTo);

    // Outside bikjang, gives_check() is false for every move that the masks reject
    // (it applies the same filters), so the moves recorded below are all checks.
    quietChecksKnown = !pos.bikjang();

    struct Group {
        u64 targets, attacked, mayCheck;
        int valueSafe, valueAttacked;
        u32 move0;  // the move to bit 0
        u32 row;    // the index of bit 0 in the tables by [piece][to]
    } groups[2 * MAX_PIECE_TARGETS];
    Group* groupsEnd = groups;

    for (const PieceTargets* p = pieceTargets; p != piecesEnd; ++p)
    {
        const Square    from = p->from;
        const Piece     pc   = pos.piece_on(from);
        const PieceType pt   = type_of(pc);

        // penalty for moving to a square threatened by a lesser piece
        // or bonus for escaping an attack by a lesser piece.
        const Bitboard attacked      = threatByLesser[pt];
        const int      threatValue   = 20 * PieceValue[pt];
        const int      valueSafe     = attacked & from ? threatValue : 0;
        const int      valueAttacked = valueSafe - threatValue;

        const Bitboard mayCheck =
          checkBlockFrom & from ? AllSquaresBB : checkDirect[pt] | checkDangerTo;

        const u32 move0 = Move(from, SQ_A1).raw(), row = pc * SQUARE_NB;

        auto add = [&](int base) {
            const u64 targets = u64(p->to >> base);
            *groupsEnd        = {targets,       u64(attacked >> base), u64(mayCheck >> base), valueSafe,
                                 valueAttacked, move0 + base,          row + base};
            groupsEnd += bool(targets);
        };
        add(0);
        add(64);
    }

    const auto* mainHist = &(*mainHistory)[pos.side_to_move()][0];
    const auto* ch0      = &(*continuationHistory[0])[0][0];
    const auto* ch1      = &(*continuationHistory[1])[0][0];
    const auto* ch2      = &(*continuationHistory[2])[0][0];
    const auto* ch3      = &(*continuationHistory[3])[0][0];
    const auto* ch5      = &(*continuationHistory[5])[0][0];
    const auto* lph      = ply < LOW_PLY_HISTORY_SIZE ? &(*lowPlyHistory)[ply][0] : nullptr;

    ExtMove* it = cur;
    for (const Group* g = groups; g != groupsEnd; ++g)
        for (u64 b = g->targets; b; b &= b - 1)
        {
            const u64  bit   = b & -b;
            const u32  to    = __builtin_ctzll(b);
            const u32  raw   = g->move0 + to;
            const u32  index = g->row + to;
            const Move move  = Move(u16(raw));

            // histories
            int value = 2 * (mainHist[raw] + ch0[index] + ch1[index] + ch3[index]);
            value += ch2[index] + ch5[index];

            value += g->attacked & bit ? g->valueAttacked : g->valueSafe;

            if (lph)
                value += 8 * lph[raw] / (1 + ply);

            // bonus for checks
            if ((g->mayCheck & bit) && pos.gives_check(move))
            {
                if (quietCheckCnt < MAX_QUIET_CHECKS)
                    quietChecks[quietCheckCnt++] = move;
                else
                    quietChecksKnown = false;

                if (pos.see_ge(move, -75))
                    value += 16384;
            }

            *it       = move;
            it->value = value;
            ++it;
        }
    return it;
}

// Returns the next move satisfying a predicate function.
// This never returns the TT move, as it was emitted before.
template<typename Pred>
Move MovePicker::select(Pred filter) {

    for (; cur < endCur; ++cur)
        if (*cur != ttMove && filter())
            return *cur++;

    return Move::none();
}

// This is the most important method of the MovePicker class. We emit one
// new legal move on every call until there are no more moves left,
// picking the move with the highest score from a list of generated moves.
Move MovePicker::next_move() {

    constexpr int goodQuietThreshold = -14000;
dispatch:
    switch (stage)
    {

    case TT :
        stage = INIT_FIRST_STAGE;
        return ttMove;

    case INIT_FIRST_STAGE :
        cur = endBadMoves = moves;

        if (first_stage == EVASION)
            endCur = generate_and_score<EVASIONS>();
        else
            endCur = generate_and_score<CAPTURES>();

        insertion_sort(cur, endCur);

        stage = first_stage;
        goto dispatch;

    case GOOD_CAPTURE :
        if (Move move = select([&]() {
                if (pos.see_ge(*cur, -cur->value / 18))
                    return true;
                *endBadMoves++ = *cur;
                return false;
            }))
            return move;

        endBadCaptures = endBadMoves;

        if (!skipQuiets)
        {
            // initialize quiet moves
            cur    = endBadMoves;
            endCur = generate_and_score_quiets();

            partial_sort(cur, endCur, -3560 * depth);

            stage = GOOD_QUIET;
            [[fallthrough]];

        case GOOD_QUIET :
            if (Move move = select([&]() {
                    if (cur->value > goodQuietThreshold)
                        return true;
                    *endBadMoves++ = *cur;
                    return false;
                }))
                return move;
        }

        // Prepare the pointers to loop over the bad captures
        cur    = moves;
        endCur = endBadMoves;

        stage = BAD_MOVES;
        [[fallthrough]];

    case BAD_MOVES :
    case QSEARCH :
    case EVASION :
        return select([]() { return true; });

    case PROBCUT :
        return select([&]() { return pos.see_ge(*cur, threshold); });

    default :
        assert(false);
        sf_unreachable();
    }
}

// Same result as pos.gives_check(m) for a non-capture move m that next_move() has just
// returned. Once the quiet moves have been scored, every such move comes from that list
// (the TT move is emitted before), and the scoring already ran gives_check() on all
// candidates, so the answer is looked up instead of computed again.
bool MovePicker::quiet_gives_check(Move m) const {

    if (!quietChecksKnown)
        return pos.gives_check(m);

    for (int i = 0; i < quietCheckCnt; ++i)
        if (quietChecks[i] == m)
            return true;

    return false;
}

void MovePicker::skip_quiet_moves() {
    skipQuiets = true;
    if (stage == BAD_MOVES || stage == GOOD_QUIET)
        endCur = endBadMoves = endBadCaptures;  // discards current-stage and bad quiet moves
}

}  // namespace Stockfish

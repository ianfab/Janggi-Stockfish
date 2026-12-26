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

#ifndef POSITION_H_INCLUDED
#define POSITION_H_INCLUDED

#include <array>
#include <cassert>
#include <cstddef>
#include <iosfwd>
#include <optional>
#include <stdexcept>
#include <string>

#include "attacks.h"
#include "bitboard.h"
#include "misc.h"
#include "nnue.h"
#include "types.h"

namespace Stockfish {

struct SharedHistories;

// Runtime rule configuration (selected with the UCI option UCI_Variant).
//  janggi       : bikjang rule, 50-move rule (100 plies), 3-fold repetition
//  janggimodern : no bikjang rule, 100-move rule (200 plies), 4-fold repetition and the
//                 "move repetition is illegal" rule of Fairy-Stockfish's janggimodern
// Both use Janggi material counting for adjudication, passing and illegal perpetual check.
// Only change it while no search is running (see Engine).
struct Rules {
    bool bikjang               = true;
    int  nMoveRule             = 50;  // full moves; the game is adjudicated after 2 * nMoveRule plies
    int  nFoldRule             = 3;
    bool moveRepetitionIllegal = false;
};
extern Rules GameRules;

// StateInfo struct stores information needed to restore a Position object to
// its previous state when we retract a move. All StateInfo objects live in a
// ring buffer inside the Position (see stateInfos).

struct alignas(64) StateInfo {

    static constexpr u8 ThreatsValid = 4;

    // Copied when making a move
    Key   pawnKey;
    Key   nonPawnKey[COLOR_NB];
    Value nonPawnMaterial[COLOR_NB];  // value of rooks, cannons and horses
    int   rule50;                     // plies since the last capture
    u16   repWindow;                  // number of previous plies that can still repeat
    u16   pliesFromNull;              // plies since the last null move (or the start)

    // Not copied when making a move (will be recomputed anyhow). The first cache line ends
    // with 'repetition' and holds all that is_game_end() and the repetition scan read.
    Key        key;
    Move       move;           // the move that led to this position
    Piece      capturedPiece;
    DirtyPiece dirtyPiece;     // pieces changed by the last move (pc == NO_PIECE: null move)
    u8         lazyValid;      // bit c: blockFrom[c] and dangerTo[c] are up to date, bit 2: threats
    bool       bikjang;        // the two kings face each other on an open file
    bool       pass;           // the move that led here was a pass
    bool       noPrev;         // no predecessor state to update the accumulator from
    int        repetition;
    Bitboard   checkersBB;
    Bitboard   threats[PIECE_TYPE_NB];
    Bitboard   blockFrom[COLOR_NB];  // see Position::compute_king_danger()
    Bitboard   dangerTo[COLOR_NB];

    // NNUE accumulator, computed lazily (see nnue.cpp)
    Eval::NNUE::Accumulator acc;
};

static_assert(offsetof(StateInfo, checkersBB) == 64, "StateInfo: hot fields exceed the first cache line");

// This error should be used whenever a position is suspected to be unsupported
// by the engine. In particular positions that may cause hard errors like segmentation fault.
struct PositionSetError: std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Values for the material count that decides a game by counting, positive for white
constexpr int MaterialCountValue[PIECE_NB] = {0, 13,  3,  7,  2,  5,  3,  0,   //
                                              0, -13, -3, -7, -2, -5, -3, 0};

// Position class stores information regarding the board representation as
// pieces, side to move, hash keys, etc. Important methods are
// do_move() and undo_move(), used by the search to update node info when
// traversing the search tree.
class Position {
   public:
    static void init();

    Position()                           = default;
    Position(const Position&)            = delete;
    Position& operator=(const Position&) = delete;

    // FEN string input/output
    std::optional<PositionSetError> set(const std::string& fenStr);
    std::string                     fen() const;

    // Position representation
    Bitboard pieces() const;  // All pieces
    template<typename... PieceTypes>
    Bitboard pieces(PieceTypes... pts) const;
    Bitboard pieces(Color c) const;
    template<typename... PieceTypes>
    Bitboard                            pieces(Color c, PieceTypes... pts) const;
    Piece                               piece_on(Square s) const;
    const std::array<Piece, SQUARE_NB>& piece_array() const;
    bool                                empty(Square s) const;
    template<PieceType Pt>
    int count(Color c) const;
    template<PieceType Pt>
    int count() const;
    Square king_square(Color c) const;

    // Checking
    Bitboard checkers() const;
    bool     bikjang() const;
    bool     last_was_pass() const;

    // Attacks to/from a given square
    Bitboard attackers_to(Square s) const;
    Bitboard attackers_to(Square s, Bitboard occupied, Color c, Bitboard cannons) const;
    Bitboard threats_by(PieceType pt) const;
    Bitboard king_threats(Bitboard targets) const;

    // Properties of moves
    bool  legal(Move m) const;
    bool  legal_unchecked(Move m) const;  // for moves that are already known to be pseudo-legal
    bool  capture(Move m) const;
    bool  capture_stage(Move m) const;
    bool  gives_check(Move m) const;
    bool  is_pass(Move m) const;
    Piece moved_piece(Move m) const;
    Piece captured_piece() const;

    // Doing and undoing moves
    void do_move(Move m);
    void do_move(Move m, bool givesCheck);
    void undo_move(Move m);
    void do_null_move(bool realPass = true);
    void undo_null_move();

    // Static Exchange Evaluation
    bool see_ge(Move m, int threshold = 0) const;

    // Accessing hash keys
    Key key() const;
    Key prefetch_key(Move m) const;
    Key pawn_key() const;
    Key non_pawn_key(Color c) const;

    // Other properties of the position
    Color side_to_move() const;
    int   game_ply() const;
    int   rule50_count() const;
    Value non_pawn_material(Color c) const;
    Value non_pawn_material() const;
    int   rep_window() const;
    Value psq_score() const;  // piece-square score from the side to move's point of view

    // Game end adjudication (repetition, perpetual check, bikjang, 50-move rule).
    // Returns true if the game ends here and sets 'result' from the side to move's
    // point of view. See docs/RULES.md
    bool  is_game_end(Value& result, int ply = 0) const {
        return may_be_game_end() && is_game_end_full(result, ply);
    }
    bool  is_immediate_game_end() const;  // bikjang or pass in two consecutive positions
    Value material_counting_result() const;

    // Position consistency check, for debugging
    bool pos_is_ok() const;

    void copy_state_infos(const Position& other);
    // Forget the NNUE accumulators of all states (after another network was loaded)
    void invalidate_accumulators();

    void put_piece(Piece pc, Square s);
    void remove_piece(Square s);

    // State n plies back (0: the current state), used by the NNUE accumulator updates
    StateInfo* state(int n = 0) const { return prev_state(n); }
    Eval::NNUE::RefreshCache& refresh_cache() const { return refreshCache; }

    // For ordering: masks that bound the quiet moves that can give check. A move
    // from -> to of a piece of type pt can only give check if to is in direct[pt],
    // or from is in blockFrom, or to is in dangerTo (all supersets of the exact test).
    void check_masks(Bitboard direct[PIECE_TYPE_NB], Bitboard& blockFrom, Bitboard& dangerTo) const {
        const Color    us   = sideToMove;
        const Square   ksq  = king_square(~us);
        if (!(st->lazyValid & (1 << ~us)))
            compute_king_danger(~us);
        blockFrom = st->blockFrom[~us];
        dangerTo  = st->dangerTo[~us];
        direct[PAWN]    = Attacks::PawnAttackersBB[us][ksq];
        direct[KNIGHT]  = Attacks::LeaperFromBB[0][ksq];
        direct[BISHOP]  = Attacks::LeaperFromBB[1][ksq];
        direct[ROOK]    = direct[CANNON] = Attacks::RookPseudoBB[ksq];
        direct[KING]    = direct[ADVISOR] = Attacks::PalaceStepBB[ksq];
    }

   private:
    // Cheap necessary condition for is_game_end(), false at nearly all nodes
    bool may_be_game_end() const {
        return st->bikjang || st->pass || st->rule50 >= 2 * GameRules.nMoveRule
            || (st->repWindow >= 4
                && (st->repetition || (GameRules.moveRepetitionIllegal && may_be_move_repetition())));
    }
    // The move repetition rule needs a move that takes back the own previous one, or a previous pass
    bool may_be_move_repetition() const {
        const unsigned prev = prev_state(2)->move.raw(), move = st->move.raw();
        return !((prev ^ (move >> 7)) & 0x7F) || !((prev ^ (prev >> 7)) & 0x7F);
    }
    bool is_game_end_full(Value& result, int ply) const;

    // Initialization helpers (used while setting up a position)
    void set_state() const;
    void     compute_threats() const;
    Bitboard least_attackers(
      Square s, Bitboard occupied, Color c, bool withCannons, PieceType& pt) const;
    // Can the move from -> to change the attackers of the king of colour c?
    bool king_may_change(Color c, Square from, Square to) const {
        if (!(st->lazyValid & (1 << c)))
            compute_king_danger(c);
        return (st->blockFrom[c] & from) || (st->dangerTo[c] & to);
    }
    void compute_king_danger(Color c) const;

   public:
    // For move generation: if no check and no bikjang, a non-king move from a square
    // outside blockFrom to a square outside dangerTo is legal without further tests.
    void legality_masks(Bitboard& blockFrom, Bitboard& dangerTo) const {
        if (!(st->lazyValid & (1 << sideToMove)))
            compute_king_danger(sideToMove);
        blockFrom = st->blockFrom[sideToMove];
        dangerTo  = st->dangerTo[sideToMove];
    }

   private:
    bool kings_facing(Bitboard occupied) const;

    // Other helpers
    void move_piece(Square from, Square to);
    StateInfo* prev_state(int n = 1) const { return &stateInfos[(stateIdx - n) & (MAX_HIST - 1)]; }
    template<bool AfterMove = false>
    Key adjust_key50(Key k) const;


    // Number of positions on the current line per hash of their key, to skip the repetition
    // scan if no earlier position can have the same key
    static constexpr usize KeyFilterSize = 1024;
    u16& key_filter(Key k) { return keyFilter[k & (KeyFilterSize - 1)]; }

    // Data members
    std::array<Piece, SQUARE_NB>        board;
    std::array<Bitboard, PIECE_TYPE_NB> byTypeBB;
    std::array<Bitboard, COLOR_NB>      byColorBB;

    int        pieceCount[PIECE_NB];
    Square     lastSquare[PIECE_NB];  // where a piece of this kind was put last: exact for the kings only
    int        materialCount;         // Janggi material count, white minus black, without the komi
    int        gamePly;
    Color      sideToMove;
    u16        stateIdx;
    StateInfo* st;
    u16        keyFilter[KeyFilterSize];
    mutable StateInfo stateInfos[MAX_HIST];
    mutable Eval::NNUE::RefreshCache refreshCache;
};

std::ostream& operator<<(std::ostream& os, const Position& pos);

inline Color Position::side_to_move() const { return sideToMove; }

inline Piece Position::piece_on(Square s) const {
    assert(is_ok(s));
    return board[s];
}

inline const std::array<Piece, SQUARE_NB>& Position::piece_array() const { return board; }

inline bool Position::empty(Square s) const { return piece_on(s) == NO_PIECE; }

inline Piece Position::moved_piece(Move m) const { return piece_on(m.from_sq()); }

inline Bitboard Position::pieces() const { return byTypeBB[ALL_PIECES]; }

template<typename... PieceTypes>
inline Bitboard Position::pieces(PieceTypes... pts) const {
    return (byTypeBB[pts] | ...);
}

inline Bitboard Position::pieces(Color c) const { return byColorBB[c]; }

template<typename... PieceTypes>
inline Bitboard Position::pieces(Color c, PieceTypes... pts) const {
    return pieces(c) & pieces(pts...);
}

template<PieceType Pt>
inline int Position::count(Color c) const {
    return pieceCount[make_piece(c, Pt)];
}

template<PieceType Pt>
inline int Position::count() const {
    return count<Pt>(WHITE) + count<Pt>(BLACK);
}

// There is exactly one king per side and it is never captured, so the square it was put on last is its square
inline Square Position::king_square(Color c) const {
    const Piece king = make_piece(c, KING);
    assert(pieceCount[king] == 1 && board[lastSquare[king]] == king);
    return lastSquare[king];
}

inline Bitboard Position::attackers_to(Square s) const {
    const Bitboard cannons = pieces(CANNON);
    return attackers_to(s, pieces(), WHITE, cannons) | attackers_to(s, pieces(), BLACK, cannons);
}

// Squares attacked by the opponent's pieces of type pt, with our king taken off the board
inline Bitboard Position::threats_by(PieceType pt) const {
    assert(pt != ALL_PIECES && pt != KING && pt != ROOK);
    if (!(st->lazyValid & StateInfo::ThreatsValid))
        compute_threats();
    return st->threats[pt];
}

inline Bitboard Position::checkers() const { return st->checkersBB; }

inline bool Position::bikjang() const { return st->bikjang; }
inline bool Position::last_was_pass() const { return st->pass; }

// Decides the game by counting material: black wins a tie of the counts because of the komi (1.5 points).
inline Value Position::material_counting_result() const {
    return (materialCount > 1) == (sideToMove == WHITE) ? VALUE_MATE : -VALUE_MATE;
}

namespace Zobrist {
extern Key pass;
}

// The previous move being a pass changes the value of the position (a pass now ends the
// game by counting), so it is part of the TT key. st->key stays board-only for repetitions.
inline Key Position::key() const { return adjust_key50(st->key) ^ (st->pass ? Zobrist::pass : 0); }

template<bool AfterMove>
inline Key Position::adjust_key50(Key k) const {
    return st->rule50 < 14 - AfterMove ? k : k ^ make_key((st->rule50 - (14 - AfterMove)) / 8) << 1;
}

inline Key Position::pawn_key() const { return st->pawnKey ^ sideToMove; }


inline Key Position::non_pawn_key(Color c) const { return st->nonPawnKey[c] ^ sideToMove; }

inline Value Position::non_pawn_material(Color c) const { return st->nonPawnMaterial[c]; }

inline int Position::rep_window() const { return st->repWindow; }

inline Value Position::non_pawn_material() const {
    return non_pawn_material(WHITE) + non_pawn_material(BLACK);
}

inline int Position::game_ply() const { return gamePly; }

inline int Position::rule50_count() const { return st->rule50; }

inline bool Position::is_pass(Move m) const { return m.is_ok() && m.from_sq() == m.to_sq(); }

inline bool Position::capture(Move m) const {
    assert(m.is_ok());
    return !empty(m.to_sq()) && m.from_sq() != m.to_sq();
}

// Kept for source compatibility with the stock Stockfish search; Janggi has no
// promotions, so this is the same as capture().
inline bool Position::capture_stage(Move m) const { return capture(m); }

inline Piece Position::captured_piece() const { return st->capturedPiece; }

inline void Position::put_piece(Piece pc, Square s) {
    board[s]       = pc;
    lastSquare[pc] = s;
    byTypeBB[ALL_PIECES] |= byTypeBB[type_of(pc)] |= s;
    byColorBB[color_of(pc)] |= s;
    materialCount += MaterialCountValue[pc];
    pieceCount[pc]++;
}

inline void Position::remove_piece(Square s) {
    Piece pc = board[s];
    byTypeBB[ALL_PIECES] ^= s;
    byTypeBB[type_of(pc)] ^= s;
    byColorBB[color_of(pc)] ^= s;
    board[s] = NO_PIECE;
    materialCount -= MaterialCountValue[pc];
    pieceCount[pc]--;
}

inline void Position::move_piece(Square from, Square to) {
    Piece    pc     = board[from];
    Bitboard fromTo = from | to;
    byTypeBB[ALL_PIECES] ^= fromTo;
    byTypeBB[type_of(pc)] ^= fromTo;
    byColorBB[color_of(pc)] ^= fromTo;
    board[from]    = NO_PIECE;
    board[to]      = pc;
    lastSquare[pc] = to;
}

inline void Position::do_move(Move m) { do_move(m, gives_check(m)); }

}  // namespace Stockfish

#endif  // #ifndef POSITION_H_INCLUDED

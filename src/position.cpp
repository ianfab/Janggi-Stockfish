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

#include "position.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string_view>

#include "bitboard.h"
#include "evaluate.h"
#include "misc.h"
#include "movegen.h"
#include "types.h"
#include "uci.h"

namespace Stockfish {

Rules GameRules;

namespace Zobrist {

Key psq[PIECE_NB][SQUARE_NB];
Key side;
Key pass;

}  // namespace Zobrist

namespace {

constexpr std::string_view PieceToChar(" RACPNBK racpnbk");

Piece piece_from_char(char c) {
    switch (c)
    {
    case 'R' :
        return W_ROOK;
    case 'A' :
        return W_ADVISOR;
    case 'C' :
        return W_CANNON;
    case 'P' :
        return W_PAWN;
    case 'N' :
        return W_KNIGHT;
    case 'B' :
    case 'E' :
        return W_BISHOP;
    case 'K' :
        return W_KING;
    case 'r' :
        return B_ROOK;
    case 'a' :
        return B_ADVISOR;
    case 'c' :
        return B_CANNON;
    case 'p' :
        return B_PAWN;
    case 'n' :
        return B_KNIGHT;
    case 'b' :
    case 'e' :
        return B_BISHOP;
    case 'k' :
        return B_KING;
    default :
        return NO_PIECE;
    }
}

bool is_major(PieceType pt) { return pt == ROOK || pt == CANNON || pt == KNIGHT; }

}  // namespace

// Initializes at startup the various arrays used to compute hash keys
void Position::init() {

    PRNG rng(1070372);

    for (Piece pc : {W_ROOK, W_ADVISOR, W_CANNON, W_PAWN, W_KNIGHT, W_BISHOP, W_KING, B_ROOK,
                     B_ADVISOR, B_CANNON, B_PAWN, B_KNIGHT, B_BISHOP, B_KING})
        for (Square s = SQ_A1; s <= SQ_I10; ++s)
            Zobrist::psq[pc][s] = rng.rand<Key>();

    Zobrist::side = rng.rand<Key>();
    Zobrist::pass = rng.rand<Key>();
}

// Returns an ASCII representation of the position
std::ostream& operator<<(std::ostream& os, const Position& pos) {

    os << "\n +---+---+---+---+---+---+---+---+---+\n";

    for (Rank r = RANK_10;; --r)
    {
        for (File f = FILE_A; f <= FILE_I; ++f)
            os << " | " << PieceToChar[pos.piece_on(make_square(f, r))];

        os << " | " << (1 + r) << "\n +---+---+---+---+---+---+---+---+---+\n";

        if (r == RANK_1)
            break;
    }

    os << "   a   b   c   d   e   f   g   h   i\n"
       << "\nFen: " << pos.fen() << "\nKey: " << std::hex << std::uppercase << std::setfill('0')
       << std::setw(16) << pos.key() << std::setfill(' ') << std::dec << "\nCheckers: ";

    for (Bitboard b = pos.checkers(); b;)
        os << UCIEngine::square(pop_lsb(b)) << " ";

    return os;
}

// Initializes the position object with the given FEN string.
// This function is not very robust - make sure that input FENs are correct,
// this is assumed to be the responsibility of the GUI.
std::optional<PositionSetError> Position::set(const std::string& fenStr) {
    /*
   A FEN string defines a particular position using only the ASCII character set.

   A FEN string contains six fields separated by a space. The fields are:

   1) Piece placement (from rank 10 to rank 1). Each piece is identified by a
      letter (RACPNBK), uppercase for white (Cho) and lowercase for black (Han).
      Empty squares are denoted by digits, ranks are separated by '/'.

   2) Active color. 'w' means white moves next, 'b' means black.

   3) and 4) Castling and en passant fields. Unused in Janggi, normally '-'.

   5) Halfmove clock. The number of plies since the last capture.

   6) Fullmove number. The number of the full move. It starts at 1, and is
      incremented after Black's move.
*/

    unsigned char      token;
    std::istringstream ss(fenStr);

    board.fill(NO_PIECE);
    byTypeBB.fill(0);
    byColorBB.fill(0);
    std::fill(std::begin(pieceCount), std::end(pieceCount), 0);
    std::memset(stateInfos, 0, sizeof(stateInfos));
    stateIdx = 0;
    st       = &stateInfos[stateIdx];

    ss >> std::noskipws;

    // 1. Piece placement
    int f = FILE_A, r = RANK_10;
    while ((ss >> token) && !isspace(token))
    {
        if (isdigit(token))
        {
            int n = token - '0';
            // allow two-digit numbers (not needed for a 9-file board, but harmless)
            if (ss.peek() != EOF && isdigit(ss.peek()))
                n = n * 10 + (ss.get() - '0');
            f += n;
            if (f > FILE_NB)
                return PositionSetError("Too many squares in rank of FEN: " + fenStr);
        }
        else if (token == '/')
        {
            if (f != FILE_NB)
                return PositionSetError("Rank with wrong number of files in FEN: " + fenStr);
            f = FILE_A;
            if (--r < RANK_1)
                return PositionSetError("Too many ranks in FEN: " + fenStr);
        }
        else
        {
            Piece pc = piece_from_char(token);
            if (pc == NO_PIECE || f >= FILE_NB)
                return PositionSetError("Invalid piece placement in FEN: " + fenStr);
            put_piece(pc, make_square(File(f), Rank(r)));
            ++f;
        }
    }
    if (r != RANK_1 || f != FILE_NB)
        return PositionSetError("Incomplete piece placement in FEN: " + fenStr);

    // 2. Active color
    ss >> token;
    if (token != 'w' && token != 'b')
        return PositionSetError("Invalid side to move in FEN: " + fenStr);
    sideToMove = (token == 'w' ? WHITE : BLACK);
    ss >> token;  // skip the space

    // 3-4. Castling availability and en passant square: ignored, but consume them
    std::string dummy;
    ss >> std::skipws >> dummy >> dummy;

    // 5-6. Halfmove clock and fullmove number
    int fullmove = 1;
    ss >> std::skipws >> st->rule50 >> fullmove;
    if (st->rule50 < 0 || st->rule50 > 1000)
        st->rule50 = 0;
    fullmove = std::max(fullmove, 1);

    // Convert from fullmove starting from 1 to gamePly starting from 0,
    // handle also common incorrect FEN with fullmove = 0.
    gamePly = std::max(2 * (fullmove - 1), 0) + (sideToMove == BLACK);

    // Sanity checks: one king per side, inside the palace
    for (Color c : {WHITE, BLACK})
    {
        if (count<KING>(c) != 1)
            return PositionSetError("Each side must have exactly one king in FEN: " + fenStr);
        if (!(PalaceBB[c] & pieces(c, KING)))
            return PositionSetError("The king must be inside its palace in FEN: " + fenStr);
        if (count<ALL_PIECES>(c) > 16)
            return PositionSetError("Too many pieces in FEN: " + fenStr);
    }

    // The side not to move must not be in check, unless the kings face each other
    // (bikjang): then a player in check may pass, as in Fairy-Stockfish.
    if (!(GameRules.bikjang && kings_facing(pieces())))
    {
        const Bitboard cannons = pieces(CANNON);
        if (attackers_to(king_square(~sideToMove), pieces(), sideToMove, cannons))
            return PositionSetError("The side not to move is in check in FEN: " + fenStr);
    }

    set_state();

    assert(pos_is_ok());
    return std::nullopt;
}

// Sets king attacks and the hash keys, material etc. of the position
void Position::set_state() const {

    st->key = st->pawnKey = 0;
    st->nonPawnKey[WHITE] = st->nonPawnKey[BLACK] = 0;
    st->nonPawnMaterial[WHITE] = st->nonPawnMaterial[BLACK] = VALUE_ZERO;
    st->psq                                                  = 0;
    st->repWindow = st->pliesFromNull = 0;
    st->repetition                    = 0;
    st->capturedPiece                 = NO_PIECE;
    st->pass                          = false;
    st->noPrev                        = true;
    st->dirtyPiece.pc                 = NO_PIECE;
    st->dirtyPiece.remove_sq          = SQ_NONE;
    st->acc.computed[WHITE] = st->acc.computed[BLACK] = false;
    st->threats[ALL_PIECES]           = 0;
    st->dangerValid                   = 0;

    for (Bitboard b = pieces(); b;)
    {
        Square s  = pop_lsb(b);
        Piece  pc = piece_on(s);
        st->key ^= Zobrist::psq[pc][s];
        st->psq += color_of(pc) == WHITE ? Eval::PSQ[pc][s] : -Eval::PSQ[pc][s];

        PieceType pt = type_of(pc);
        if (pt == PAWN)
            st->pawnKey ^= Zobrist::psq[pc][s];
        else
        {
            st->nonPawnKey[color_of(pc)] ^= Zobrist::psq[pc][s];
            if (is_major(pt))
                st->nonPawnMaterial[color_of(pc)] += PieceValue[pc];
        }
    }

    if (sideToMove == BLACK)
        st->key ^= Zobrist::side;

    st->checkersBB = attackers_to(king_square(sideToMove), pieces(), ~sideToMove, pieces(CANNON));
    st->bikjang    = GameRules.bikjang && kings_facing(pieces());
}

// The two squares are on the same file with no piece between them
sf_always_inline static bool facing(Square a, Square b, Bitboard occupied) {
    if (file_of(a) != file_of(b))
        return false;
    Square lo = std::min(a, b), hi = std::max(a, b);
    Bitboard between = (Attacks::RayBB[Attacks::DIR_N][lo] ^ Attacks::RayBB[Attacks::DIR_N][hi]) & ~square_bb(hi);
    return !(between & occupied);
}

sf_always_inline bool Position::kings_facing(Bitboard occupied) const {
    return facing(king_square(WHITE), king_square(BLACK), occupied);
}

// Returns a FEN representation of the position.
std::string Position::fen() const {

    int                emptyCnt;
    std::ostringstream ss;

    for (Rank r = RANK_10;; --r)
    {
        for (File f = FILE_A; f <= FILE_I; ++f)
        {
            for (emptyCnt = 0; f <= FILE_I && empty(make_square(f, r)); ++f)
                ++emptyCnt;

            if (emptyCnt)
                ss << emptyCnt;

            if (f <= FILE_I)
                ss << PieceToChar[piece_on(make_square(f, r))];
        }

        if (r == RANK_1)
            break;
        ss << '/';
    }

    ss << (sideToMove == WHITE ? " w " : " b ") << "- - " << st->rule50 << " "
       << 1 + (gamePly - (sideToMove == BLACK)) / 2;

    return ss.str();
}

// The cannons in 'cn' attacking s. 'cannons' holds the cannons of both colours.
sf_always_inline static Bitboard cannon_attackers(Square s, Bitboard occupied, Bitboard cn, Bitboard cannons) {

    Bitboard b = 0;
    if (Attacks::RookPseudoBB[s] & cn)
    {
        // For each direction: the first piece is the screen (not a cannon),
        // the next piece must be a cannon of ours.
        auto probe = [&](auto dirTag) {
            constexpr int D  = decltype(dirTag)::value;
            Bitboard      r1 = Attacks::RayBB[D][s] & occupied;
            if (!r1)
                return;
            Square screen = Attacks::first_blocker<D>(r1);
            if (cannons & screen)
                return;
            Bitboard r2 = Attacks::RayBB[D][screen] & occupied;
            if (!r2)
                return;
            Square c2 = Attacks::first_blocker<D>(r2);
            if (cn & c2)
                b |= c2;
        };
        probe(std::integral_constant<int, Attacks::DIR_N>{});
        probe(std::integral_constant<int, Attacks::DIR_E>{});
        probe(std::integral_constant<int, Attacks::DIR_S>{});
        probe(std::integral_constant<int, Attacks::DIR_W>{});

        if (DiagNodesBB & s)
            for (int k = 0; k < 4; ++k)
            {
                Square p0 = Attacks::DiagPath[s][k][0], p1 = Attacks::DiagPath[s][k][1];
                if (p1 != SQ_NONE && (occupied & p0) && !(cannons & p0) && (cn & p1))
                    b |= p1;
            }
    }

    return b;
}

// Returns the attackers of colour c to square s, with the board occupied as in
// 'occupied'. 'cannons' contains the cannons of both colours that are on the
// board in the position being examined (a cannon can never be a screen).
Bitboard Position::attackers_to(Square s, Bitboard occupied, Color c, Bitboard cannons) const {

    Bitboard b = Attacks::pawn_attackers_bb(c, s) & pieces(c, PAWN);
    // king and advisor only move (and so attack) inside their own palace
    if (PalaceBB[c] & s)
        b |= Attacks::PalaceStepBB[s] & pieces(c, KING, ADVISOR);

    const Bitboard rooks = pieces(c, ROOK);
    if (Attacks::RookPseudoBB[s] & rooks)
        b |= Attacks::rook_attacks_bb(s, occupied) & rooks;

    Bitboard h = Attacks::LeaperFromBB[0][s] & pieces(c, KNIGHT);
    while (h)
    {
        Square from = pop_lsb(h);
        if (!(occupied & Attacks::LeapLeg1[0][from][s]))
            b |= from;
    }

    Bitboard e = Attacks::LeaperFromBB[1][s] & pieces(c, BISHOP);
    while (e)
    {
        Square from = pop_lsb(e);
        if (!(occupied & Attacks::LeapLeg1[1][from][s]) && !(occupied & Attacks::LeapLeg2[1][from][s]))
            b |= from;
    }

    return b | cannon_attackers(s, occupied, cannons & pieces(c), cannons);
}

// The least valuable attackers of colour c to square s among the pieces in
// 'occupied', in the order of the exchange evaluation: soldier, advisor,
// elephant, horse, cannon, rook, king. Returns the attackers of the first type
// found (empty if there is none) and sets 'pt' to it. This is attackers_to() cut
// off after the first hit, so the line scans are only done if needed.
Bitboard Position::least_attackers(
  Square s, Bitboard occupied, Color c, bool withCannons, PieceType& pt) const {

    const Bitboard own = pieces(c) & occupied;
    Bitboard       b;

    pt = PAWN;
    if ((b = Attacks::pawn_attackers_bb(c, s) & own & pieces(PAWN)))
        return b;

    const Bitboard palace = PalaceBB[c] & s ? Attacks::PalaceStepBB[s] & own : Bitboard(0);
    pt                    = ADVISOR;
    if ((b = palace & pieces(ADVISOR)))
        return b;

    pt = BISHOP;
    for (Bitboard e = Attacks::LeaperFromBB[1][s] & own & pieces(BISHOP); e;)
    {
        Square from = pop_lsb(e);
        if (!(occupied & Attacks::LeapLeg1[1][from][s]) && !(occupied & Attacks::LeapLeg2[1][from][s]))
            b |= from;
    }
    if (b)
        return b;

    pt = KNIGHT;
    for (Bitboard h = Attacks::LeaperFromBB[0][s] & own & pieces(KNIGHT); h;)
    {
        Square from = pop_lsb(h);
        if (!(occupied & Attacks::LeapLeg1[0][from][s]))
            b |= from;
    }
    if (b)
        return b;

    pt = CANNON;
    if (withCannons)
    {
        const Bitboard cannons = pieces(CANNON) & occupied;
        if ((b = cannon_attackers(s, occupied, cannons & own, cannons)))
            return b;
    }

    pt                   = ROOK;
    const Bitboard rooks = own & pieces(ROOK);
    if (Attacks::RookPseudoBB[s] & rooks)
        if ((b = Attacks::rook_attacks_bb(s, occupied) & rooks))
            return b;

    pt = KING;
    return palace & pieces(KING);
}

// Per-position data for the king of colour c, used to skip the full attack scan when
// testing legality (c to move) and check (the other side to move). Both sets only
// matter while no enemy piece attacks the king now.
//  blockFrom: pieces whose departure can expose the king: the first two pieces on every
//             line (rook lines and palace diagonals) that holds an enemy rook or cannon
//             (one blocker for a rook, one screen out of two for a cannon), and the leg
//             squares of enemy horses/elephants that could reach the king.
//  dangerTo:  quiet squares where a new piece can become a cannon screen: the line
//             segments up to the farthest enemy cannon (landing on a rook line, or on
//             a leg, can only block).
// A move whose origin is not in blockFrom and whose destination is not in dangerTo
// leaves the set of attackers of the king unchanged. Computed lazily, once per position.
void Position::compute_king_danger(Color c) const {

    const Square   ks   = king_square(c);
    const Color    e    = ~c;
    const Bitboard occ  = pieces();
    const Bitboard sl   = pieces(e, ROOK, CANNON);
    const Bitboard cn   = pieces(e, CANNON);
    Bitboard       from = 0, to = 0;

    if (Attacks::RookPseudoBB[ks] & sl)
    {
        auto ray = [&](auto dirTag) {
            constexpr int D   = decltype(dirTag)::value;
            Bitboard      r   = Attacks::RayBB[D][ks];
            Bitboard      hit = r & sl;
            if (hit)
            {
                Bitboard o  = r & occ;
                Square   p1 = Attacks::first_blocker<D>(o);
                from |= p1;
                o ^= square_bb(p1);
                if (o)
                    from |= Attacks::first_blocker<D>(o);
                if (Bitboard ch = r & cn)
                {
                    Square far = D < 2 ? msb(ch) : lsb(ch);
                    to |= r ^ Attacks::RayBB[D][far];
                }
            }
        };
        ray(std::integral_constant<int, Attacks::DIR_N>{});
        ray(std::integral_constant<int, Attacks::DIR_E>{});
        ray(std::integral_constant<int, Attacks::DIR_S>{});
        ray(std::integral_constant<int, Attacks::DIR_W>{});

        if (DiagNodesBB & ks)
            for (int k = 0; k < 4; ++k)
            {
                Square p0 = Attacks::DiagPath[ks][k][0], p1 = Attacks::DiagPath[ks][k][1];
                if (p0 == SQ_NONE)
                    continue;
                Bitboard path = square_bb(p0) | (p1 != SQ_NONE ? square_bb(p1) : Bitboard(0));
                if (sl & path)
                    from |= path;
                if (cn & path)
                    to |= path;
            }
    }

    Bitboard h = Attacks::LeaperFromBB[0][ks] & pieces(e, KNIGHT);
    while (h)
        from |= Attacks::LeapLeg1[0][pop_lsb(h)][ks];

    Bitboard el = Attacks::LeaperFromBB[1][ks] & pieces(e, BISHOP);
    while (el)
    {
        Square f = pop_lsb(el);
        from |= Attacks::LeapLeg1[1][f][ks];
        from |= Attacks::LeapLeg2[1][f][ks];
    }

    st->blockFrom[c] = from;
    st->dangerTo[c]  = to;
    st->dangerValid |= 1 << c;
}

void Position::compute_threats() const {

    Bitboard occ            = pieces() ^ king_square(sideToMove);
    st->threats[ALL_PIECES] = 0;
    for (PieceType pt : {PAWN, KNIGHT, BISHOP, ADVISOR, ROOK, CANNON, KING})
        st->threats[ALL_PIECES] |= st->threats[pt] = xattacks_by(pt, ~sideToMove, occ);
}

// Does the king of the side to move (or the king that would result after moving)
// get exposed to the opponent's king? Used for the bikjang rule.
// Tests whether a move leaves the own king attacked or, during bikjang, facing
// the enemy king. The move is assumed to be pseudo-legal.
bool Position::legal_unchecked(Move m) const {

    const Color  us   = sideToMove;
    const Square from = m.from_sq();
    const Square to   = m.to_sq();

    // A pass keeps the position as it is: legal if not in check. During bikjang
    // it is always allowed.
    if (from == to)
        return st->bikjang || !st->checkersBB;

    const PieceType pt = type_of(piece_on(from));
    const Square    ksq = pt == KING ? to : king_square(us);

    // Fast path: not in check, no confrontation, and the move touches no square
    // that can influence attacks on our king
    if (!st->checkersBB && !st->bikjang && pt != KING
        && !king_may_change(us, from, to))
        return true;

    const Bitboard occupied = (pieces() ^ from) | to;
    Bitboard       cannons  = pieces(CANNON);
    if (pt == CANNON)
        cannons = (cannons ^ from) | to;
    else
        cannons &= ~square_bb(to);

    // While the kings face each other, the move must break the confrontation
    if (st->bikjang && facing(ksq, king_square(~us), occupied))
        return false;

    return !(attackers_to(ksq, occupied, ~us, cannons) & ~square_bb(to));
}

// Tests whether a move is legal: the piece geometry is valid and the own king is
// not left in check. Works for arbitrary (e.g. hash table) moves.
bool Position::legal(Move m) const {

    if (!m.is_ok() || m.from_sq() >= SQUARE_NB || m.to_sq() >= SQUARE_NB)
        return false;

    const Color  us   = sideToMove;
    const Square from = m.from_sq();
    const Square to   = m.to_sq();
    const Piece  pc   = piece_on(from);

    if (pc == NO_PIECE || color_of(pc) != us)
        return false;

    const PieceType pt = type_of(pc);

    if (from == to)
        return pt == KING && (st->bikjang || !st->checkersBB);

    if (pieces(us) & to)
        return false;

    bool ok;
    switch (pt)
    {
    case PAWN :
        ok = Attacks::pawn_attacks_bb(us, from) & to;
        break;
    case CANNON :
        ok = Attacks::cannon_attacks_bb(from, pieces(), pieces(CANNON)) & to;
        break;
    default :
        ok = Attacks::attacks_bb(pt, from, pieces()) & to;
        if (pt == KING || pt == ADVISOR)
            ok = ok && (PalaceBB[us] & to);
    }
    return ok && legal_unchecked(m);
}

// Tests whether a pseudo-legal move gives check
bool Position::gives_check(Move m) const {

    const Color  us   = sideToMove;
    const Square from = m.from_sq();
    const Square to   = m.to_sq();

    if (from == to)
        return false;

    const Square    ksq = king_square(~us);
    const PieceType pt  = type_of(piece_on(from));

    // Direct check. Every test is first filtered by a static table: only squares on
    // the king's lines (cannon, rook) or leaper squares can give check from 'to'.
    switch (pt)
    {
    case PAWN :
        if (Attacks::pawn_attacks_bb(us, to) & ksq)
            return true;
        break;
    case CANNON :
        if (Attacks::RookPseudoBB[ksq] & to)
        {
            const Bitboard occupied = (pieces() ^ from) | to;
            if (Attacks::cannon_attacks_bb(to, occupied, (pieces(CANNON) ^ from) | to) & ksq)
                return true;
        }
        break;
    case KNIGHT :
    case BISHOP :
        if ((Attacks::LeaperFromBB[pt == BISHOP][ksq] & to)
            && Attacks::leaper_path_clear(pt, to, ksq, (pieces() ^ from) | to))
            return true;
        break;
    case KING :
    case ADVISOR :
        if ((Attacks::PalaceStepBB[to] & ksq) && (PalaceBB[us] & ksq))
            return true;
        break;
    default :  // ROOK
        if ((Attacks::RookPseudoBB[ksq] & to)
            && (Attacks::rook_attacks_bb(to, (pieces() ^ from) | to) & ksq))
            return true;
    }

    // Discovered check needs a change on a square that influences attacks on the king.
    // While the kings face each other, the opponent can already be in check (FEN of a
    // position after a pass in check), so do the full test then.
    if (!st->bikjang && !king_may_change(~us, from, to))
        return false;

    // Discovered check (or a check by another piece changed by the new occupancy)
    const Bitboard occupied = (pieces() ^ from) | to;
    Bitboard       cannons  = pieces(CANNON);
    if (pt == CANNON)
        cannons = (cannons ^ from) | to;
    else
        cannons &= ~square_bb(to);
    return bool(attackers_to(ksq, occupied, us, cannons) & ~square_bb(from));
}

// Makes a move, and saves all information necessary to a StateInfo object. The
// move is assumed to be legal. Pseudo-legal moves should be filtered out before
// this function is called.
void Position::do_move(Move m, bool givesCheck) {

    assert(m.is_ok());

    Key k = st->key ^ Zobrist::side;

    // Copy the part of the state that is carried over
    StateInfo* previousSt = st;
    stateIdx              = (stateIdx + 1) & (MAX_HIST - 1);
    st                    = &stateInfos[stateIdx];
    std::memcpy(st, previousSt, offsetof(StateInfo, key));

    ++gamePly;
    ++st->rule50;
    st->repWindow = std::min<int>(st->repWindow + 1, MAX_HIST - 1);
    ++st->pliesFromNull;

    const Color  us   = sideToMove;
    const Color  them = ~us;
    const Square from = m.from_sq();
    const Square to   = m.to_sq();
    const Piece  pc   = piece_on(from);
    const bool   pass = from == to;
    Piece        captured = pass ? NO_PIECE : piece_on(to);

    assert(color_of(pc) == us);
    assert(captured == NO_PIECE || color_of(captured) == them);
    assert(type_of(captured) != KING);

    st->pass                  = pass;
    st->noPrev                = false;
    st->acc.computed[WHITE] = st->acc.computed[BLACK] = false;
    st->dirtyPiece.pc         = pc;
    st->dirtyPiece.from       = from;
    st->dirtyPiece.to         = to;
    st->dirtyPiece.remove_sq  = SQ_NONE;

    if (!pass)
    {
        if (captured)
        {
            const PieceType cpt = type_of(captured);
            k ^= Zobrist::psq[captured][to];
            if (cpt == PAWN)
                st->pawnKey ^= Zobrist::psq[captured][to];
            else
            {
                st->nonPawnKey[them] ^= Zobrist::psq[captured][to];
                if (is_major(cpt))
                    st->nonPawnMaterial[them] -= PieceValue[captured];
            }
            st->psq += us == WHITE ? Eval::PSQ[captured][to] : -Eval::PSQ[captured][to];

            st->dirtyPiece.remove_sq = to;
            st->dirtyPiece.remove_pc = captured;
            remove_piece(to);
            st->rule50    = 0;
            st->repWindow = 0;
        }

        k ^= Zobrist::psq[pc][from] ^ Zobrist::psq[pc][to];
        const Key delta = Zobrist::psq[pc][from] ^ Zobrist::psq[pc][to];
        if (type_of(pc) == PAWN)
            st->pawnKey ^= delta;
        else
        {
            st->nonPawnKey[us] ^= delta;
        }
        st->psq += us == WHITE ? Eval::PSQ[pc][to] - Eval::PSQ[pc][from]
                               : -(Eval::PSQ[pc][to] - Eval::PSQ[pc][from]);

        move_piece(from, to);
    }

    st->capturedPiece = captured;
    st->key           = k;
    st->move          = m;
    sideToMove        = them;

    st->checkersBB = givesCheck ? attackers_to(king_square(them), pieces(), us, pieces(CANNON)) : 0;
    assert(givesCheck == bool(st->checkersBB));

    st->threats[ALL_PIECES] = 0;
    st->dangerValid         = 0;
    st->bikjang             = GameRules.bikjang && kings_facing(pieces());

    // Calculate the repetition info. It is the ply distance from the previous
    // occurrence of the same position, negative in the 3-fold case, or zero
    // if the position was not repeated.
    st->repetition = 0;
    for (int i = 4; i <= st->repWindow; i += 2)
    {
        const StateInfo* stp = prev_state(i);
        if (stp->key == st->key)
        {
            st->repetition = stp->repetition ? -i : i;
            break;
        }
    }

    assert(pos_is_ok());
}

// Unmakes a move. When it returns, the position should be restored to exactly
// the same state as before the move was made.
void Position::undo_move(Move m) {

    assert(m.is_ok());

    sideToMove = ~sideToMove;

    const Square from = m.from_sq();
    const Square to   = m.to_sq();

    if (from != to)
    {
        move_piece(to, from);

        if (st->capturedPiece)
            put_piece(st->capturedPiece, to);
    }

    stateIdx = (stateIdx - 1) & (MAX_HIST - 1);
    st       = &stateInfos[stateIdx];
    --gamePly;

    assert(pos_is_ok());
}

// Makes a null move: the side to move passes the turn without changing the board.
// Not to be confused with the Janggi pass, which is a regular move.
void Position::do_null_move(bool realPass) {

    assert(!checkers());

    StateInfo* previousSt = st;
    stateIdx              = (stateIdx + 1) & (MAX_HIST - 1);
    st                    = &stateInfos[stateIdx];
    std::memcpy(st, previousSt, offsetof(StateInfo, key));

    st->key           = previousSt->key ^ Zobrist::side;
    st->capturedPiece = NO_PIECE;
    st->move          = Move::null();
    st->checkersBB    = 0;
    st->bikjang       = previousSt->bikjang;
    st->pass          = realPass;  // a real Janggi pass (double pass ends the game), or a chess-style null
    st->noPrev        = false;
    st->acc.computed[WHITE] = st->acc.computed[BLACK] = false;
    st->dirtyPiece.pc = NO_PIECE;
    st->dirtyPiece.remove_sq = SQ_NONE;
    st->repetition    = 0;
    st->repWindow     = 0;
    st->pliesFromNull = previousSt->pliesFromNull + 1;
    st->threats[ALL_PIECES] = 0;
    st->dangerValid         = 0;
    ++st->rule50;

    sideToMove = ~sideToMove;
}

void Position::undo_null_move() {

    assert(!checkers());

    stateIdx   = (stateIdx - 1) & (MAX_HIST - 1);
    st         = &stateInfos[stateIdx];
    sideToMove = ~sideToMove;
}

// Computes the new hash key after the given move. Needed for speculative prefetch.
Key Position::prefetch_key(Move m) const {

    Key k = st->key ^ Zobrist::side;
    if (m.from_sq() == m.to_sq())
        return k ^ Zobrist::pass;

    Piece pc       = piece_on(m.from_sq());
    Piece captured = piece_on(m.to_sq());

    k ^= Zobrist::psq[pc][m.from_sq()] ^ Zobrist::psq[pc][m.to_sq()];
    if (captured)
        k ^= Zobrist::psq[captured][m.to_sq()];

    // Approximation of adjust_key50() after the move
    return st->rule50 + 1 < 14 || captured
           ? k
           : k ^ make_key((st->rule50 + 1 - 13) / 8) << 1;
}

// Tests if the SEE (Static Exchange Evaluation) value of move is greater or
// equal to the given threshold. We'll use an algorithm similar to alpha-beta
// pruning with a null window. Pins are not taken into account.
bool Position::see_ge(Move m, int threshold) const {

    if (m.from_sq() == m.to_sq())
        return VALUE_ZERO >= threshold;

    const Square from = m.from_sq(), to = m.to_sq();

    int swap = PieceValue[piece_on(to)] - threshold;
    if (swap < 0)
        return false;

    swap = PieceValue[piece_on(from)] - swap;
    if (swap <= 0)
        return true;

    Bitboard occupied = pieces() ^ from ^ to;  // xoring to is important for cannon screens
    Color    stm      = color_of(piece_on(from));
    int      res      = 1;

    // The piece that is currently standing on 'to'
    PieceType onTo = type_of(piece_on(from));

    while (true)
    {
        stm = ~stm;

        // Only the side to move of the exchange can capture: find its least valuable
        // attacker. A cannon cannot capture a cannon.
        PieceType      next;
        const Bitboard bb = least_attackers(to, occupied, stm, onTo != CANNON, next);
#ifdef SEE_VERIFY
        {
            Bitboard all =
              attackers_to(to, occupied, stm, pieces(CANNON) & occupied) & occupied;
            if (onTo == CANNON)
                all &= ~pieces(CANNON);
            PieceType ref = NO_PIECE_TYPE;
            for (PieceType pt : {PAWN, ADVISOR, BISHOP, KNIGHT, CANNON, ROOK, KING})
                if (all & pieces(pt))
                {
                    ref = pt;
                    break;
                }
            if (ref == NO_PIECE_TYPE ? bool(bb) : !bb || next != ref || bb != (all & pieces(ref)))
                std::abort();
        }
#endif

        // Don't allow pinned pieces to attack as long as there are
        // pinners on their original square: pins are ignored in this simplified version.
        if (!bb)
            break;

        res ^= 1;

        if (next == KING)
        {
            // If we "capture" with the king but the opponent still has attackers,
            // the capture is illegal: reverse the result.
            const Bitboard ca = pieces(CANNON) & occupied;
            Bitboard theirs   = attackers_to(to, occupied ^ bb, ~stm, ca) & occupied;
            return theirs ? res ^ 1 : res;
        }

        if ((swap = PieceValue[make_piece(WHITE, next)] - swap) < res)
            break;

        occupied ^= square_bb(lsb(bb));
        onTo = next;
    }

    return bool(res);
}

// Position::is_game_end() tests whether the position ends the game by one of the
// adjudication rules that Fairy-Stockfish applies in the "janggi" variant:
//
//  - 50-move rule (100 plies without capture), score by material counting
//  - repetition (2-fold inside the search tree, otherwise 3-fold). A repetition caused
//    by perpetual checks is lost for the checking side, otherwise it is scored by
//    material counting
//  - bikjang in two consecutive positions or two consecutive passes, scored by
//    material counting
//
// 'result' is from the point of view of the side to move.

namespace {
Value convert_mate_value(Value v, int ply) {
    // adjudicated results are decisive, but not proven mates (see types.h)
    return v == VALUE_MATE ? VALUE_ADJUDICATED - ply : v == -VALUE_MATE ? -VALUE_ADJUDICATED + ply : v;
}
}  // namespace

Value Position::material_counting_result() const {

    auto weight_count = [this](int v, auto pt) {
        return v * (count<decltype(pt)::value>(WHITE) - count<decltype(pt)::value>(BLACK));
    };

    int materialCount = weight_count(13, std::integral_constant<PieceType, ROOK>{})
                      + weight_count(7, std::integral_constant<PieceType, CANNON>{})
                      + weight_count(5, std::integral_constant<PieceType, KNIGHT>{})
                      + weight_count(3, std::integral_constant<PieceType, BISHOP>{})
                      + weight_count(3, std::integral_constant<PieceType, ADVISOR>{})
                      + weight_count(2, std::integral_constant<PieceType, PAWN>{}) - 1;

    Value result = materialCount > 0 ? VALUE_MATE : -VALUE_MATE;
    return sideToMove == WHITE ? result : -result;
}

bool Position::is_immediate_game_end() const {
    return st->pliesFromNull > 0
        && ((st->bikjang && prev_state(1)->bikjang) || (st->pass && prev_state(1)->pass));
}

bool Position::is_game_end(Value& result, int ply) const {

    // Bikjang in two consecutive positions or two consecutive passes. As in
    // Fairy-Stockfish, this ends the game immediately: no legal moves are generated.
    if (is_immediate_game_end())
    {
        result = convert_mate_value(material_counting_result(), ply);
        return true;
    }

    // n-move rule
    if (st->rule50 > 2 * GameRules.nMoveRule - 1 && (!checkers() || MoveList<ALL>(*this).size()))
    {
        result = convert_mate_value(material_counting_result(), ply);
        return true;
    }

    // n-fold repetition and the "move repetition" rule (a transliteration of
    // Fairy-Stockfish's Position::is_optional_game_end()).
    const int end = st->repWindow;

    if ((st->repetition || GameRules.moveRepetitionIllegal) && end >= 4)
    {
        // The Janggi move repetition rule: the side that just moved keeps moving a piece
        // back and forth (while the other side does the same or passes) without check
        int moveRepetition = 0;
        if (GameRules.moveRepetitionIllegal && st->move.is_ok() && !st->move.is_pass()
            && !prev_state(1)->checkersBB && !prev_state(3)->checkersBB)
        {
            const PieceType pt = type_of(piece_on(st->move.to_sq()));
            if (pt != KING && pt != ADVISOR)
            {
                const Move prev = prev_state(2)->move;
                moveRepetition  = prev == Move(st->move.to_sq(), st->move.from_sq()) ? 2
                                : prev.is_pass()                                      ? 1
                                                                                      : 0;
            }
        }

        if (st->repetition || moveRepetition)
        {
            int  cnt           = 0;
            int  k             = 2;  // stp == prev_state(k)
            bool perpetualThem = st->checkersBB && prev_state(2)->checkersBB;
            bool perpetualUs   = prev_state(1)->checkersBB && prev_state(3)->checkersBB;

            for (int i = 4; i <= end; i += 2)
            {
                if (moveRepetition > 0)
                {
                    const StateInfo* stp  = prev_state(k);
                    const StateInfo* stp2 = prev_state(k + 2);
                    if (i + 1 <= end && prev_state(k + 3)->checkersBB)
                        moveRepetition = 0;
                    else if (moveRepetition < 4)
                    {
                        const Move m = (moveRepetition == 1 ? st : stp)->move;
                        if (stp2->move == Move(m.to_sq(), m.from_sq()))
                            moveRepetition++;
                        else
                            moveRepetition = 0;
                    }
                    else
                    {
                        // stp2 can be the state of a search null move, which has no
                        // squares. The root state (Move::none()) reads as a1, like in FSF.
                        if (!stp2->capturedPiece && stp2->move != Move::null()
                            && stp->move.from_sq() == Square(stp2->move.raw() & 0x7F))
                        {
                            result = convert_mate_value(VALUE_MATE, ply);
                            return true;
                        }
                        moveRepetition = 0;
                    }
                }

                k += 2;
                const StateInfo* stp = prev_state(k);
                perpetualThem &= bool(stp->checkersBB);

                // Return a draw score if a position repeats once earlier but strictly
                // after the root, or repeats n-fold before or at the root.
                if (stp->key == st->key
                    && ++cnt + 1
                         >= (ply > i && !moveRepetition && !perpetualUs && !perpetualThem
                               ? 2
                               : GameRules.nFoldRule))
                {
                    result = convert_mate_value(
                      (perpetualThem || perpetualUs)
                        ? (!perpetualUs ? VALUE_MATE : !perpetualThem ? -VALUE_MATE : VALUE_DRAW)
                        : VALUE_DRAW,
                      ply);
                    if (result == VALUE_DRAW)
                        result = convert_mate_value(material_counting_result(), ply);
                    return true;
                }

                if (i + 1 <= end)
                    perpetualUs &= bool(prev_state(k + 1)->checkersBB);
            }
        }
    }

    return false;
}

void Position::copy_state_infos(const Position& other) {
    std::memcpy(stateInfos, other.stateInfos, sizeof(stateInfos));
    stateIdx = other.stateIdx;
    st       = &stateInfos[stateIdx];
}

void Position::invalidate_accumulators() {
    for (StateInfo& s : stateInfos)
        s.acc.computed[WHITE] = s.acc.computed[BLACK] = false;
}

// Performs some consistency checks for the position object and raise an assert
// if something wrong is detected. This is meant to be helpful when debugging.
bool Position::pos_is_ok() const {

    constexpr bool Fast = true;  // Quick (default) or full check?

    if ((sideToMove != WHITE && sideToMove != BLACK) || piece_on(king_square(WHITE)) != W_KING
        || piece_on(king_square(BLACK)) != B_KING)
        assert(0 && "pos_is_ok: Default");

    if (Fast)
        return true;

    if (pieceCount[W_KING] != 1 || pieceCount[B_KING] != 1)
        assert(0 && "pos_is_ok: Kings");

    if ((pieces(WHITE) & pieces(BLACK)) || (pieces(WHITE) | pieces(BLACK)) != pieces())
        assert(0 && "pos_is_ok: Bitboards");

    for (Piece pc : {W_ROOK, W_ADVISOR, W_CANNON, W_PAWN, W_KNIGHT, W_BISHOP, W_KING, B_ROOK,
                     B_ADVISOR, B_CANNON, B_PAWN, B_KNIGHT, B_BISHOP, B_KING})
        if (pieceCount[pc] != popcount(pieces(color_of(pc), type_of(pc)))
            || pieceCount[pc] != std::count(board.begin(), board.end(), pc))
            assert(0 && "pos_is_ok: Pieces");

    return true;
}

}  // namespace Stockfish

// Consistency tests for Position/movegen. Build and run with tests/unit_test.sh.
// Reads FENs (one per line) from stdin.
//  - Position::legal(m) must agree with the generated legal moves for every from/to pair
//  - CAPTURES + QUIETS (or EVASIONS) must be consistent with ALL
//  - do_move/undo_move must restore the position (fen and key)
//  - gives_check() must agree with the checkers after the move
//  - a few hand-made SEE tests
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <set>
#include <string>

#include "../src/attacks.h"
#include "../src/evaluate.h"
#include "../src/movegen.h"
#include "../src/nnue.h"
#include "../src/position.h"
#include "../src/uci.h"

using namespace Stockfish;

static int failures = 0;
#define CHECK(cond, msg) \
    do { \
        if (!(cond)) { \
            ++failures; \
            std::cout << "FAIL: " << msg << std::endl; \
        } \
    } while (0)

static void test_position(const std::string& fen) {
    Position pos;
    if (pos.set(fen)) {
        std::cout << "skipping invalid fen " << fen << std::endl;
        return;
    }
    std::set<u16> legalSet;
    for (const Move& m : MoveList<ALL>(pos))
        legalSet.insert(m.raw());

    if (!pos.is_immediate_game_end())
        for (Square f = SQ_A1; f <= SQ_I10; ++f)
            for (Square t = SQ_A1; t <= SQ_I10; ++t)
            {
                Move m(f, t);
                if (!m.is_ok())
                    continue;
                CHECK(pos.legal(m) == (legalSet.count(m.raw()) > 0),
                      "legal() mismatch " << UCIEngine::move(m) << " in " << fen);
            }

    // Partition of the generators
    std::set<u16> parts;
    if (pos.checkers())
        for (const Move& m : MoveList<EVASIONS>(pos))
            parts.insert(m.raw());
    else
    {
        for (const Move& m : MoveList<CAPTURES>(pos))
        {
            CHECK(pos.capture(m), "non-capture in CAPTURES " << UCIEngine::move(m) << " " << fen);
            parts.insert(m.raw());
        }
        for (const Move& m : MoveList<QUIETS>(pos))
        {
            CHECK(!pos.capture(m), "capture in QUIETS " << UCIEngine::move(m) << " " << fen);
            parts.insert(m.raw());
        }
    }
    if (!pos.is_immediate_game_end())
        CHECK(parts == legalSet, "generator partition mismatch in " << fen);

    // do/undo
    const Key        key = pos.key();
    const std::string f0 = pos.fen();
    for (const Move& m : MoveList<ALL>(pos))
    {
        bool gc = pos.gives_check(m);
        pos.do_move(m);
        CHECK(gc == bool(pos.checkers()), "gives_check mismatch " << UCIEngine::move(m) << " " << fen);
        // is the other king attacked by the mover?
        pos.undo_move(m);
        CHECK(pos.key() == key && pos.fen() == f0, "undo mismatch " << UCIEngine::move(m) << " " << fen);
    }
}


// The incrementally updated NNUE accumulators (lazy, with refreshes on general moves) must give
// the same output as a from-scratch evaluation, along random playouts with undo/redo.
static u64 rngState = 0x9E3779B97F4A7C15ULL;
static u64 rnd() {
    rngState ^= rngState << 13;
    rngState ^= rngState >> 7;
    rngState ^= rngState << 17;
    return rngState;
}

static int nnueChecks = 0;

static void test_nnue_incremental(const std::string& fen) {
    if (!Eval::NNUE::loaded())
        return;
    Position pos;
    if (pos.set(fen))
        return;
    std::vector<Move> played;
    for (int ply = 0; ply < 120; ++ply)
    {
        if (pos.is_immediate_game_end())
            break;
        MoveList<ALL> ml(pos);
        if (ml.size() == 0)
            break;
        // undo a few plies from time to time and re-evaluate before going on
        if (!played.empty() && rnd() % 8 == 0)
        {
            int n = 1 + rnd() % std::min<size_t>(3, played.size());
            while (n--)
            {
                pos.undo_move(played.back());
                played.pop_back();
            }
            continue;
        }
        Move m = *(ml.begin() + rnd() % ml.size());
        pos.do_move(m);
        played.push_back(m);

        // evaluate only some nodes so that chains of lazy updates get exercised
        if (rnd() % 3 == 0)
            continue;
        Position fresh;
        if (auto err = fresh.set(pos.fen()))
        {
            std::cout << "UNSETTABLE after " << UCIEngine::move(played.back()) << ": " << pos.fen() << std::endl;
            ++failures;
            continue;
        }
        ++nnueChecks;
        for (bool adj : {false, true})
            CHECK(Eval::NNUE::evaluate(pos, adj) == Eval::NNUE::evaluate(fresh, adj),
                  "NNUE incremental mismatch (" << adj << ") " << pos.fen());
    }
}

// Exact static exchange by brute force over all legal recaptures on one square
static int exch(Position& pos, Square to) {
    int best = 0;
    for (const Move& m : MoveList<ALL>(pos))
        if (m.to_sq() == to && pos.capture(m))
        {
            int gain = PieceValue[pos.piece_on(to)];
            pos.do_move(m);
            best = std::max(best, gain - exch(pos, to));
            pos.undo_move(m);
        }
    return best;
}

static long seeTotal = 0, seeBad = 0;

static void test_see_position(const std::string& fen)
{
    Position pos;
    if (pos.set(fen))
        return;
    for (const Move& m : MoveList<ALL>(pos))
        if (pos.capture(m))
        {
            int gain  = PieceValue[pos.piece_on(m.to_sq())];
            Square to = m.to_sq();
            pos.do_move(m);
            int exact = gain - exch(pos, to);
            pos.undo_move(m);
            ++seeTotal;
            // see_ge(m, t) must be true exactly for t <= exact (up to pins/legality artefacts)
            if (!pos.see_ge(m, exact) || pos.see_ge(m, exact + 1))
            {
                ++seeBad;
                if (seeBad <= 15)
                    std::cout << "SEE differs: " << UCIEngine::move(m) << " exact " << exact << " in " << fen
                              << std::endl;
            }
        }
}

static bool see(const std::string& fen, const std::string& mv, int thr) {
    Position pos;
    if (pos.set(fen)) { std::cout << "bad fen " << fen << std::endl; ++failures; return false; }
    Move m = UCIEngine::to_move(pos, mv);
    if (m == Move::none()) { std::cout << "illegal " << mv << " in " << fen << std::endl; ++failures; return false; }
    return pos.see_ge(m, thr);
}

int main(int argc, char** argv) {
    Attacks::init();
    Position::init();
    // NNUE_TEST_NET=<file>: test another net
    const char* testNet = std::getenv("NNUE_TEST_NET");
    const bool  modern  = argc > 1 && std::string(argv[1]) == "janggimodern";
    if (modern)
    {
        // as Engine::set_rules
        GameRules.bikjang               = false;
        GameRules.nMoveRule             = 100;
        GameRules.nFoldRule             = 4;
        GameRules.moveRepetitionIllegal = true;
    }
    if (auto msg = Eval::NNUE::load(testNet  ? testNet
                                    : modern ? Eval::NNUE::EvalFileModernName
                                             : Eval::NNUE::EvalFileDefaultName,
                                    ""))
        std::cerr << *msg << std::endl;

    std::string line;
    int n = 0;
    while (std::getline(std::cin, line))
        if (!line.empty())
        {
            test_position(line);
            test_nnue_incremental(line);
            test_see_position(line);
            ++n;
        }
    CHECK(n > 0 && nnueChecks > 0, "no position was checked");
    std::cout << n << " positions checked, " << nnueChecks << " NNUE incremental evaluations compared"
              << std::endl;
    std::cout << "SEE differs from the exact exchange in " << seeBad << " of " << seeTotal
              << " captures" << std::endl;

    // SEE
    {
        // soldier takes an undefended horse: gains 500
        const std::string f = "3k5/9/9/9/9/3n5/3P5/9/9/4K4 w - - 0 1";
        CHECK(see(f, "d4d5", 500), "see soldier x horse >= 500");
        CHECK(!see(f, "d4d5", 501), "see soldier x horse < 501");
        // horse defended by a rook on d10: soldier is lost afterwards (500 - 200)
        const std::string h = "3r1k3/9/9/9/9/3n5/3P5/9/9/4K4 w - - 0 1";
        CHECK(see(h, "d4d5", 300), "see soldier x defended horse >= 300");
        CHECK(!see(h, "d4d5", 301), "see soldier x defended horse < 301");
        // rook takes a soldier defended by a soldier: loses the rook for two soldiers
        const std::string r = "3k5/9/9/9/3p1p3/9/9/9/R8/4K4 b - - 0 1";
        (void) r;
    }

    // A cannon can neither jump over nor capture a cannon
    {
        Position pos;
        pos.set("3k5/9/3c5/9/9/3p5/9/3C5/9/4K4 w - - 0 1");
        CHECK(!pos.legal(Move(SQ_D3, SQ_D8)), "cannon must not capture a cannon");
        CHECK(pos.legal(Move(SQ_D3, SQ_D6)), "cannon jump over a soldier");
        CHECK(pos.legal(Move(SQ_D3, SQ_D7)), "cannon jump over a soldier (2)");
        pos.set("3k5/9/3c5/9/3C5/3p5/9/9/9/4K4 w - - 0 1");
        CHECK(!pos.legal(Move(SQ_D5, SQ_D9)), "cannon must not jump over a cannon");
        // palace diagonal: cannon on d1 jumps over a piece on e2 to f3
        pos.set("3k5/9/9/9/9/9/9/9/4P4/3CK4 w - - 0 1");
        CHECK(pos.legal(Move(SQ_D1, SQ_F3)), "cannon jumps e2 on the palace diagonal");
        pos.set("3k5/9/9/9/9/9/9/9/9/3CK4 w - - 0 1");
        CHECK(!pos.legal(Move(SQ_D1, SQ_F3)), "no screen on e2");
        pos.set("3k5/9/9/9/9/9/9/9/4C4/3CK4 w - - 0 1");
        CHECK(!pos.legal(Move(SQ_D1, SQ_F3)), "a cannon can not be a screen");
    }

    std::cout << (failures ? "FAILED" : "all tests passed") << std::endl;
    return failures ? 1 : 0;
}

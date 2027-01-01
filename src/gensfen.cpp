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

// Native training data generator ("generate_training_data"), the counterpart of the command of
// the same name in Fairy-Stockfish's variant-nnue-tools. Output: ".bin" files of PackedSfenValue
// records (72 bytes per position for Janggi: 64 byte PackedSfen + i16 score + u16 move +
// u16 game ply + i8 game result + 1 byte padding), which the variant-nnue-pytorch loader reads.
//
// Each game thread owns a complete single-threaded Engine (own TT and histories), so the normal
// search is used completely unchanged; this file only drives it.

#include "gensfen.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "engine.h"
#include "misc.h"
#include "movegen.h"
#include "nnue.h"
#include "position.h"
#include "search.h"

namespace Stockfish::Tools {

namespace {

// ---------------------------------------------------------------------------------------------
// PackedSfenValue (variant-nnue-tools, tools/packed_sfen.h), Janggi: DATA_SIZE = 512
// ---------------------------------------------------------------------------------------------

struct PackedSfenValue {
    u8  sfen[64];
    i16 score;
    u16 move;
    u16 gamePly;
    i8  gameResult;
    u8  padding;
};
static_assert(sizeof(PackedSfenValue) == 72, "PackedSfenValue must be 72 bytes");

struct BitStream {
    explicit BitStream(u8* d) :
        data(d) {}
    void write_one_bit(int b) {
        if (b)
            data[cursor / 8] |= u8(1 << (cursor & 7));
        ++cursor;
    }
    void write_n_bit(int d, int n) {
        for (int i = 0; i < n; ++i)
            write_one_bit(i < 31 && (d >> i) & 1);
    }
    u8* data;
    int cursor = 0;
};

// Huffman code per piece index + 1 (variant-nnue-tools huffman_table): all 5 bits, code = 2 * i + 1,
// empty square = single 0 bit. The piece index follows the Fairy-Stockfish piece type order of
// Janggi: rook, cannon, soldier, horse, elephant, advisor (king: not on the board, see below).
constexpr int huffman_index(PieceType pt) {
    switch (pt)
    {
    case ROOK :
        return 1;
    case CANNON :
        return 2;
    case PAWN :
        return 3;  // soldier
    case KNIGHT :
        return 4;  // horse
    case BISHOP :
        return 5;  // elephant
    case ADVISOR :
        return 6;
    default :
        return 0;
    }
}

// Fairy-Stockfish (largeboards) square numbering of a move's squares: rank * 12 + file
constexpr int fsf_square(Square s) { return int(rank_of(s)) * 12 + int(file_of(s)); }

u16 fsf_move(Move m) {
    // FSF stores its (32 bit) Move truncated to 16 bits: to | from << 7 | type << 14,
    // a pass is the SPECIAL move type (7) with from == to
    if (!m.is_ok())
        return 0;
    int from = fsf_square(m.from_sq()), to = fsf_square(m.to_sq());
    int type = m.is_pass() ? (7 << 14) : 0;
    return u16((from << 7) + to + type);
}

}  // namespace

void pack_sfen(const Position& pos, u8 out[64]) {
    std::memset(out, 0, 64);
    BitStream s(out);

    s.write_one_bit(int(pos.side_to_move()));  // White = 0 (the first mover)

    for (Color c : {WHITE, BLACK})
        s.write_n_bit(int(pos.king_square(c)), 7);  // 9x10 numbering rank * 9 + file

    for (int r = RANK_10; r >= RANK_1; --r)
        for (int f = FILE_A; f < FILE_NB; ++f)
        {
            Piece pc = pos.piece_on(make_square(File(f), Rank(r)));
            if (pc == NO_PIECE)
                s.write_one_bit(0);
            else if (type_of(pc) == KING)
                continue;  // the kings are written above
            else
            {
                s.write_n_bit(2 * huffman_index(type_of(pc)) - 1 + 0, 5);
                s.write_one_bit(int(color_of(pc)));
            }
        }

    // pieces in hand: 7 piece types x 2 colours x 5 bits (always 0 in Janggi)
    s.write_n_bit(0, 7 * 2 * 5);
    // castling rights (4 bits) and en passant (1 bit): none
    s.write_n_bit(0, 4);
    s.write_one_bit(0);

    const int rule50 = pos.rule50_count();
    // janggimodern reaches rule50 = 199 but the record has 7 bits: clamp
    const int r50 = std::min(rule50, 127);
    s.write_n_bit(r50 & 63, 6);
    const int fm = 1 + (pos.game_ply() - (pos.side_to_move() == BLACK)) / 2;
    s.write_n_bit(fm & 255, 8);
    s.write_n_bit(fm >> 8, 8);
    s.write_n_bit(r50 >> 6, 1);
}

namespace {

// ---------------------------------------------------------------------------------------------
// Generator
// ---------------------------------------------------------------------------------------------

struct Params {
    int         depthMin           = 3;
    int         depthMax           = -1;
    u64         nodes              = 0;
    int         evalLimit          = 3000;
    int         randomMoveMinPly   = 1;
    int         randomMoveMaxPly   = 24;
    int         randomMoveCount    = 5;
    int         randomMoveCountMax = -1;  // >= randomMoveCount: per game count drawn uniformly from [count, max]
    int         randomMultiPv      = 5;
    int         randomMultiPvDiff  = 100;
    int         randomMultiPvDepth = -1;
    int         writeMinPly        = 5;
    int         writeMaxPly        = 400;
    double      keepDraws          = 1.0;
    bool        drawByLowScore     = true;
    bool        noResign           = false;  // play to the result: no eval-limit / draw adjudication (mate scores still end the game)
    bool        filterCaptures     = true;
    bool        filterChecks       = false;
    bool        filterPendingCaps  = false;  // skip positions where the side to move has a winning capture (SEE > 0)
    int         writeScoreLimit    = 0;      // > 0: do not write positions with |score| above it (they are still played on)
    int         thinMaterial       = 0;      // > 0: positions with total material value >= this ...
    double      thinKeep           = 1.0;    // ... are written with this probability (ending-phase oversampling)
    std::string outputFileName     = "training_data";
    std::string book;
    std::string seed;
    u64         count   = 100000000;
    u64         threads = 1;
    int         hashMB  = 0;  // 0: the Hash option of the calling engine
};

constexpr u64 MaxIdleGames = 1000;

constexpr u64 HashSize = u64(1) << 25;  // duplicate filter (positions already written)

int sgn(int v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

class Generator {
   public:
    Generator(const Params& p, std::vector<std::unique_ptr<Engine>>&& e) :
        params(p),
        engines(std::move(e)),
        seen(HashSize) {

        std::string name = params.outputFileName;
        if (name.size() < 4 || name.compare(name.size() - 4, 4, ".bin") != 0)
            name += ".bin";
        outName = name;

        // New records are appended, so a partial record at the end would shift all of them
        std::error_code ec;
        const auto      path = path_from_utf8(name);
        if (const auto size = std::filesystem::file_size(path, ec);
            !ec && size % sizeof(PackedSfenValue) != 0)
        {
            std::cout << "ERROR: the size of " << name << " is not a multiple of "
                      << sizeof(PackedSfenValue) << " bytes" << std::endl;
            return;
        }
#ifdef _WIN32
        out = _wfopen(path.c_str(), L"ab");
#else
        out = std::fopen(path.c_str(), "ab");
#endif
        if (!out)
            std::cout << "ERROR: cannot open " << name << " for writing" << std::endl;
    }

    ~Generator() {
        if (out)
            std::fclose(out);
    }

    bool ok() const { return out != nullptr; }

    void run();

   private:
    void worker(usize id, u64 seed);
    bool commit(std::vector<PackedSfenValue>& recs, int result, Color resultColor);
    void report(bool final);

    // Whether this position was written before (hash filter, as in variant-nnue-tools)
    bool seenBefore(Key key) {
        Key& e = seen[key & (HashSize - 1)];
        if (e == key)
            return true;
        e = key;
        return false;
    }

    // Runs a search of the engine on 'pos' and returns its root moves
    const Search::RootMoves& search(Engine& eng, const Position& pos, int depth, u64 nodes) {
        eng.set_position(pos);
        Search::LimitsType limits;
        limits.startTime = now();
        limits.depth     = depth;
        limits.nodes     = nodes;
        eng.go(limits);
        eng.wait_for_search_finished();
        return eng.last_root_moves();
    }

    Params                                  params;
    std::vector<std::unique_ptr<Engine>>    engines;
    std::vector<Key>                        seen;
    std::vector<std::string>                bookFens;
    std::atomic<u64>                        bookIdx{0};
    std::mutex                              outMutex;
    FILE*                                   out = nullptr;
    std::string                             outName;
    std::atomic<u64>                        written{0}, draws{0}, games{0};
    std::atomic<u64>                        idleGames{0};  // games since the last written position
    std::atomic<bool>                       quit{false}, writeError{false};
    std::chrono::steady_clock::time_point   startTime;
    u64                                     lastReportCount = 0;
    std::chrono::steady_clock::time_point   lastReportTime;
    std::mutex                              reportMutex;

   public:
    void set_book(std::vector<std::string>&& b) { bookFens = std::move(b); }
};

void Generator::report(bool final) {
    std::lock_guard<std::mutex> lk(reportMutex);
    auto                        t = std::chrono::steady_clock::now();
    u64                         w = written.load();
    double                      total = std::chrono::duration<double>(t - startTime).count();
    double                      dt    = std::chrono::duration<double>(t - lastReportTime).count();
    if (!final && dt < 10.0)
        return;
    double rate = dt > 0 ? (w - lastReportCount) / dt : 0;
    std::cout << w << " sfens, " << int(rate) << " sfens/second (avg " << int(total > 0 ? w / total : 0)
              << "), games " << games.load() << ", draw rate "
              << (w ? 100 * draws.load() / w : 0) << "%, elapsed " << int(total) << "s" << std::endl;
    lastReportCount = w;
    lastReportTime  = t;
}

// Writes the records of one finished game; returns true once enough positions are written
bool Generator::commit(std::vector<PackedSfenValue>& recs, int result, Color resultColor) {
    games++;
    for (auto& r : recs)
    {
        const Color stm = Color(r.sfen[0] & 1);
        r.gameResult    = i8(stm == resultColor ? result : -result);
    }

    std::lock_guard<std::mutex> lk(outMutex);
    if (quit)
        return true;
    for (auto& r : recs)
    {
        if (written >= params.count)
        {
            quit = true;
            break;
        }
        if (std::fwrite(&r, sizeof(PackedSfenValue), 1, out) != 1)
        {
            writeError = quit = true;
            break;
        }
        ++written;
        idleGames = 0;
        draws += r.gameResult == 0;
    }
    if (written >= params.count)
        quit = true;
    if (std::fflush(out) != 0)
        writeError = quit = true;
    return quit;
}

void Generator::worker(usize id, u64 seed) {
    Engine&                      eng = *engines[id];
    std::mt19937_64              rng(seed);
    std::unique_ptr<Position>    posPtr = std::make_unique<Position>();
    Position&                    pos    = *posPtr;
    auto                         rnd    = [&](u64 n) { return n ? rng() % n : 0; };
    const std::string            startFen =
      "rnba1abnr/4k4/1c5c1/p1p1p1p1p/9/9/P1P1P1P1P/1C5C1/4K4/RNBA1ABNR w - - 0 1";

    auto set_multipv = [&](int n) {
        std::istringstream is("name MultiPV value " + std::to_string(n));
        eng.get_options().setoption(is);
    };

    while (!quit)
    {
        // For example if the openings and options always lead to the same games
        if (++idleGames > MaxIdleGames)
        {
            std::lock_guard<std::mutex> lk(outMutex);
            if (!quit)
                std::cout << "ERROR: no new position in " << MaxIdleGames << " games" << std::endl;
            quit = true;
            break;
        }

        std::string fen = startFen;
        if (!bookFens.empty())
            fen = bookFens[bookIdx++ % bookFens.size()];
        if (pos.set(fen).has_value())
            continue;

        const bool shouldResign = rnd(10) > 1;
        int        resignCount  = 0;

        // random move plies (variant-nnue-tools: random_move_count plies out of
        // [random_move_min_ply, random_move_max_ply])
        const int gameRandomCount =
          params.randomMoveCountMax > params.randomMoveCount
            ? params.randomMoveCount + int(rnd(params.randomMoveCountMax - params.randomMoveCount + 1))
            : params.randomMoveCount;
        std::vector<char> randomFlag(size_t(params.randomMoveMaxPly + gameRandomCount), 0);
        {
            std::vector<int> a;
            for (int i = std::max(params.randomMoveMinPly - 1, 0); i < params.randomMoveMaxPly; ++i)
                a.push_back(i);
            for (int i = 0; i < std::min(gameRandomCount, int(a.size())); ++i)
            {
                std::swap(a[i], a[i + rnd(a.size() - i)]);
                randomFlag[a[i]] = 1;
            }
        }

        std::vector<PackedSfenValue> recs;
        std::vector<int>             scoreHist;
        int                          result      = 0;
        Color                        resultColor = WHITE;
        bool                         finished    = false;

        for (int ply = 0; !quit; ++ply)
        {
            // --- game end by the rules (see docs/RULES.md); results from the side to move's view
            auto end = [&](int r) {
                result      = r;
                resultColor = pos.side_to_move();
                finished    = true;
            };

            Value v = VALUE_DRAW;
            if (int(scoreHist.size()) >= params.writeMaxPly)
                end(sgn(pos.material_counting_result()));
            else if (pos.is_game_end(v))
                end(sgn(v));
            else if (MoveList<ALL>(pos).size() == 0)
                end(pos.checkers() ? -1 : 0);  // checkmate (there is no stalemate: pass is legal)
            else if (!params.noResign && params.drawByLowScore && int(scoreHist.size()) >= 80)
            {
                // last 8 scores exactly 0: adjudicate (as variant-nnue-tools), by material counting
                int n = 0;
                for (auto it = scoreHist.rbegin(); it != scoreHist.rend() && *it == 0; ++it)
                    if (++n >= 8)
                        break;
                if (n >= 8)
                    end(sgn(pos.material_counting_result()));
            }
            if (finished)
                break;

            const bool randomPly =
              ply < int(randomFlag.size()) && randomFlag[ply] && params.randomMoveMinPly != -1;

            const int depth = params.depthMin + int(rnd(params.depthMax - params.depthMin + 1));

            Move  best;
            Value score;
            Move  next;

            if (randomPly && params.randomMultiPv > 0)
            {
                // MultiPV search, then a random move among the near-best candidates
                set_multipv(params.randomMultiPv);
                const auto& rm = search(eng, pos, params.randomMultiPvDepth, params.nodes);
                set_multipv(1);
                if (rm.empty())
                    break;
                best        = rm[0].pv[0];
                score       = rm[0].score;
                usize s     = std::min(rm.size(), usize(params.randomMultiPv));
                for (usize i = 1; i < s; ++i)
                    if (rm[0].score > rm[i].score + params.randomMultiPvDiff)
                    {
                        s = i;
                        break;
                    }
                next = rm[rnd(s)].pv[0];
            }
            else
            {
                const auto& rm = search(eng, pos, depth, params.nodes);
                if (rm.empty())
                    break;
                best  = rm[0].pv[0];
                score = rm[0].score;
                next  = best;
                if (randomPly)  // random_multi_pv == 0: uniformly random legal move
                {
                    MoveList<ALL> list(pos);
                    next = list.begin()[rnd(list.size())];
                }
            }

            // --- adjudication by the eval limit (as variant-nnue-tools)
            if (std::abs(score) >= (params.noResign ? 10000 : params.evalLimit))
            {
                ++resignCount;
                if ((shouldResign && resignCount >= 4) || std::abs(score) >= 10000)
                {
                    end(score > 0 ? 1 : -1);
                    break;
                }
            }
            else
                resignCount = 0;

            scoreHist.push_back(score);

            bool write = ply >= params.writeMinPly && !pos.checkers()
                      && !(params.filterCaptures && pos.capture(best))
                      && !(params.filterChecks && pos.gives_check(best));
            if (write && params.writeScoreLimit > 0 && std::abs(score) > params.writeScoreLimit)
                write = false;
            if (write && params.filterPendingCaps)
                for (const Move m : MoveList<ALL>(pos))
                    if (pos.capture(m) && pos.see_ge(m, 1))
                    {
                        write = false;
                        break;
                    }
            if (write && params.thinMaterial > 0 && params.thinKeep < 1.0)
            {
                // total material value (counting-rule values R13 C7 H5 E3 A3 P2, both sides)
                const int mat = 13 * pos.count<ROOK>() + 7 * pos.count<CANNON>() + 5 * pos.count<KNIGHT>()
                              + 3 * pos.count<BISHOP>() + 3 * pos.count<ADVISOR>() + 2 * pos.count<PAWN>();
                if (mat >= params.thinMaterial && double(rng() >> 11) / double(u64(1) << 53) >= params.thinKeep)
                    write = false;
            }
            if (write && !seenBefore(pos.key()))
            {
                PackedSfenValue r;
                std::memset(&r, 0, sizeof(r));
                pack_sfen(pos, r.sfen);
                r.score   = i16(std::clamp<int>(score, -32000, 32000));
                r.move    = fsf_move(best);
                r.gamePly = u16(ply);
                recs.push_back(r);
            }

            pos.do_move(next);
        }

        if (!finished)
            continue;  // search error or quit: discard the unfinished game

        if (result == 0 && params.keepDraws < 1.0
            && double(rng() >> 11) / double(u64(1) << 53) >= params.keepDraws)
            continue;
        if (commit(recs, result, resultColor))
            break;
        report(false);
    }
}

void Generator::run() {
    std::cout << "INFO: " << params.threads << " game threads, depth " << params.depthMin << ".."
              << params.depthMax << ", nodes " << params.nodes << ", output " << outName
              << std::endl;
    startTime = lastReportTime = std::chrono::steady_clock::now();

    std::seed_seq seq(params.seed.begin(), params.seed.end());
    std::vector<u64> seeds(params.threads + 1);
    {
        std::vector<std::uint32_t> tmp(2 * seeds.size());
        seq.generate(tmp.begin(), tmp.end());
        for (usize i = 0; i < seeds.size(); ++i)
            seeds[i] = (u64(tmp[2 * i]) << 32) | tmp[2 * i + 1];
    }

    if (!bookFens.empty())
    {
        std::mt19937_64 r(seeds[params.threads]);
        std::shuffle(bookFens.begin(), bookFens.end(), r);
    }

    std::vector<std::thread> pool;
    for (usize i = 0; i < params.threads; ++i)
        pool.emplace_back([this, i, &seeds] { worker(i, seeds[i]); });
    for (auto& t : pool)
        t.join();

    report(true);
    if (writeError)
    {
        std::cout << "ERROR: writing to " << outName << " failed, its last records are incomplete"
                  << std::endl;
        return;
    }
    std::cout << "INFO: wrote " << written.load() << " positions (" << written.load() * 72
              << " bytes) to " << outName << std::endl;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// UCI command
// ---------------------------------------------------------------------------------------------

void generate_training_data(std::istringstream&          is,
                            const OptionsMap&            mainOptions,
                            const std::filesystem::path& binaryDirectory) {

    Params      p;
    std::string token;
    while (is >> token)
    {
        const std::string name  = token;
        bool              valid = true;
        auto              get   = [&](auto& var) {
            using T = std::decay_t<decltype(var)>;
            std::string value;
            is >> value;
            std::istringstream vs(value);
            if constexpr (std::is_same_v<T, std::string>)
                var = value;
            else if constexpr (std::is_same_v<T, bool>)
            {
                var = value == "true" || value == "1";
                valid &= var || value == "false" || value == "0";
            }
            else
                valid &= bool(vs >> var) && vs.peek() == EOF
                      && !(std::is_unsigned_v<T> && value[0] == '-');
            valid &= !value.empty();
        };
        if (token == "depth")
        {
            get(p.depthMin);
            p.depthMax = p.depthMin;
        }
        else if (token == "min_depth")
            get(p.depthMin);
        else if (token == "max_depth")
            get(p.depthMax);
        else if (token == "nodes")
            get(p.nodes);
        else if (token == "count")
            get(p.count);
        else if (token == "output_file_name")
            get(p.outputFileName);
        else if (token == "eval_limit")
            get(p.evalLimit);
        else if (token == "random_move_min_ply")
            get(p.randomMoveMinPly);
        else if (token == "random_move_max_ply")
            get(p.randomMoveMaxPly);
        else if (token == "random_move_count")
            get(p.randomMoveCount);
        else if (token == "random_move_count_max")
            get(p.randomMoveCountMax);
        else if (token == "filter_pending_captures")
            get(p.filterPendingCaps);
        else if (token == "write_score_limit")
            get(p.writeScoreLimit);
        else if (token == "thin_material")
            get(p.thinMaterial);
        else if (token == "thin_keep")
            get(p.thinKeep);
        else if (token == "random_multi_pv")
            get(p.randomMultiPv);
        else if (token == "random_multi_pv_diff")
            get(p.randomMultiPvDiff);
        else if (token == "random_multi_pv_depth")
            get(p.randomMultiPvDepth);
        else if (token == "write_min_ply")
            get(p.writeMinPly);
        else if (token == "write_max_ply")
            get(p.writeMaxPly);
        else if (token == "keep_draws")
            get(p.keepDraws);
        else if (token == "adjudicate_draws_by_score")
            get(p.drawByLowScore);
        else if (token == "no_resign")
            get(p.noResign);
        else if (token == "filter_captures")
            get(p.filterCaptures);
        else if (token == "filter_checks")
            get(p.filterChecks);
        else if (token == "book")
            get(p.book);
        else if (token == "seed")
            get(p.seed);
        else if (token == "hash")
            get(p.hashMB);
        else if (token == "data_format" || token == "random_file_name"
                 || token == "eval_diff_limit" || token == "random_move_like_apery"
                 || token == "save_every" || token == "set_recommended_uci_options"
                 || token == "adjudicate_draws_by_insufficient_material"
                 || token == "filter_promotions")
        {
            // accepted for command line compatibility with variant-nnue-tools, no effect here
            if (token != "set_recommended_uci_options")
            {
                std::string ignored;
                is >> ignored;
            }
        }
        else
        {
            std::cout << "ERROR: Unknown option " << token << ". Exiting..." << std::endl;
            return;
        }
        if (!valid)
        {
            std::cout << "ERROR: Invalid value for " << name << ". Exiting..." << std::endl;
            return;
        }
    }

    const char* error =
      p.depthMin < 0 || (p.depthMin == 0 && !p.nodes) ? "the depth must be positive"
      : p.evalLimit <= 0                              ? "eval_limit must be positive"
      : p.randomMoveMaxPly < 0 || p.randomMoveCount < 0
        ? "the limits of the random moves must not be negative"
      : p.randomMultiPv < 0 || p.randomMultiPv > MAX_MOVES ? "random_multi_pv is out of range"
      : p.writeMaxPly <= 0                                 ? "write_max_ply must be positive"
                                                           : nullptr;
    if (error)
    {
        std::cout << "ERROR: " << error << ". Exiting..." << std::endl;
        return;
    }

    p.depthMax = std::max(p.depthMin, p.depthMax);
    p.evalLimit = std::min(p.evalLimit, int(mate_in(2)));
    if (p.randomMultiPvDepth <= 0)
        p.randomMultiPvDepth = p.depthMax;
    if (p.seed.empty())
        p.seed = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    p.threads = std::max(1, int(mainOptions["Threads"]));
    if (p.hashMB <= 0)
        p.hashMB = int(mainOptions["Hash"]);

    // book: one FEN (EPD) per line
    std::vector<std::string> bookFens;
    if (!p.book.empty())
    {
        // several books may be given separated by commas (merged; '#' comment lines and ' ;' suffixes are skipped)
        std::istringstream bs(p.book);
        auto               pos     = std::make_unique<Position>();
        usize              invalid = 0;
        for (std::string file; std::getline(bs, file, ',');)
        {
            std::ifstream in(path_from_utf8(file));
            if (!in)
            {
                std::cout << "ERROR: Failed to open opening book " << file << ". Exiting..."
                          << std::endl;
                return;
            }
            for (std::string line; std::getline(in, line);)
            {
                if (line.empty() || line[0] == '#')
                    continue;
                if (auto c = line.find(" ;"); c != std::string::npos)
                    line.erase(c);
                Value result;
                if (pos->set(line) || pos->is_game_end(result) || MoveList<ALL>(*pos).size() == 0)
                    ++invalid;
                else
                    bookFens.push_back(line);
            }
        }
        if (invalid)
            std::cout << "WARNING: skipped " << invalid << " invalid or decided book positions" << std::endl;
        if (bookFens.empty())
        {
            std::cout << "ERROR: no valid position in the opening book. Exiting..." << std::endl;
            return;
        }
    }

    std::cout << "INFO: Executing generate_training_data command" << std::endl;

    // One single-threaded engine per game thread. Constructing an Engine loads the (global)
    // default network, so load the network of the calling engine again afterwards.
    std::vector<std::unique_ptr<Engine>> engines;
    for (u64 i = 0; i < p.threads; ++i)
    {
        engines.push_back(std::make_unique<Engine>());
        Engine& e = *engines.back();
        e.set_on_update_no_moves([](const auto&) {});
        e.set_on_update_full([](const auto&) {});
        e.set_on_iter([](const auto&) {});
        e.set_on_bestmove([](std::string_view, std::string_view) {});
        e.set_on_start([]() {});
        auto setopt = [&](const std::string& s) {
            std::istringstream o(s);
            engines.back()->get_options().setoption(o);
        };
        setopt("name NumaPolicy value none");
        setopt("name Hash value " + std::to_string(p.hashMB));
    }
    const std::string evalFile = std::string(mainOptions["EvalFile"]);
    bool              netOk    = false;
    const bool        own      = !evalFile.empty() && evalFile != Eval::NNUE::EvalFileAuto;
    const std::string netFile  = own ? evalFile
                               : mainOptions["UCI_Variant"] == "janggimodern"
                                 ? Eval::NNUE::EvalFileModernName
                                 : Eval::NNUE::EvalFileDefaultName;
    if (auto msg = Eval::NNUE::load(netFile, binaryDirectory, &netOk))
        std::cout << *msg << std::endl;
    if (!netOk)
        return;  // no data of another network than the requested one
    std::cout << "INFO: network " << Eval::NNUE::loaded_name() << std::endl;

    Generator gen(p, std::move(engines));
    if (!gen.ok())
        return;
    gen.set_book(std::move(bookFens));
    gen.run();
}

}  // namespace Stockfish::Tools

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

// Evaluation with the Fairy-Stockfish Janggi network. See docs/NNUE.md for the
// file format and feature definition; tests/fsf_nnue_ref.py is the executable spec.

#include "nnue.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <type_traits>
#include <vector>

#include "memory.h"
#include "misc.h"
#include "position.h"

#if defined(USE_AVX512) || defined(USE_AVX2)
    #include <immintrin.h>
#endif

// ---------------------------------------------------------------------------------------
// Embedded default network
// ---------------------------------------------------------------------------------------
#if !defined(NNUE_EMBEDDING_OFF) && (defined(__GNUC__) || defined(__clang__)) \
  && !defined(_MSC_VER)

    // .incbin is resolved by the assembler, which with LTO does not run in the source
    // directory: the Makefile passes the absolute source directory in NNUE_EMBED_DIR.
    #ifndef NNUE_EMBED_DIR
        #define NNUE_EMBED_DIR .
    #endif
    #define NNUE_STR2(x) #x
    #define NNUE_STR(x) NNUE_STR2(x)
    #define NNUE_EMBED_PATH(name) NNUE_STR(NNUE_EMBED_DIR) "/" name

    #if defined(__APPLE__)
        #define NNUE_SYM(x) "_" #x
        #define NNUE_SECTION ".const_data\n"
    #elif defined(_WIN32)
        #define NNUE_SYM(x) #x
        #define NNUE_SECTION ".section .rdata,\"dr\"\n"
    #else
        #define NNUE_SYM(x) #x
        #define NNUE_SECTION ".section .rodata\n"
    #endif

    #define NNUE_INCBIN(data, end, name) \
        __asm__(NNUE_SECTION ".balign 64\n" \
                ".global " NNUE_SYM(data) "\n" NNUE_SYM(data) ":\n" \
                ".incbin \"" NNUE_EMBED_PATH(name) "\"\n" \
                ".global " NNUE_SYM(end) "\n" NNUE_SYM(end) ":\n" \
                ".byte 0\n" \
                ".text\n"); \
        extern "C" { \
        extern const unsigned char data[]; \
        extern const unsigned char end[]; \
        }

NNUE_INCBIN(gEmbeddedNNUEData, gEmbeddedNNUEEnd, NNUE_DEFAULT_NET)
NNUE_INCBIN(gEmbeddedModernData, gEmbeddedModernEnd, NNUE_MODERN_NET)

    #define NNUE_HAVE_EMBEDDED 1
#else
    #define NNUE_HAVE_EMBEDDED 0
#endif

namespace Stockfish::Eval::NNUE {

bool use = true;

namespace {

constexpr u32 FileVersion = 0x7AF32F20;
// The hashes depend on the FT width (as in Stockfish's get_hash_value chain):
// FT hash = feature set hash ^ (2 * L1); stack hash = chain over InputSlice(2 * L1) -> fc0(16) ->
// ClippedReLU -> fc1(32) -> ClippedReLU -> fc2(1); file hash = FT hash ^ stack hash.
// For L1 = 512: FT 5F2348B8, stack 633376CA, file 3C103E72.
constexpr u32 FtHashFor(int l1) { return 0x5F234CB8u ^ u32(2 * l1); }
constexpr u32 StackHashFor(int l1) {
    auto aff   = [](u32 prev, u32 out) { return (0xCC03DAE4u + out) ^ (prev >> 1) ^ (prev << 31); };
    auto crelu = [](u32 prev) { return 0x538D24C7u + prev; };
    u32  h     = 0xEC42E90Du ^ u32(2 * l1);
    h          = crelu(aff(h, 16));
    h          = crelu(aff(h, 32));
    return aff(h, 1);
}
constexpr u32 FtHash    = FtHashFor(FtHalfDims);
constexpr u32 StackHash = StackHashFor(FtHalfDims);
// The stack count is not otherwise encoded: 16-stack nets carry a different file hash
constexpr u32 FileHash8  = FtHash ^ StackHash;
constexpr u32 FileHash16 = FileHash8 ^ 0x4B303316u;
static_assert(FtHashFor(512) == 0x5F2348B8 && StackHashFor(512) == 0x633376CA
              && (FtHashFor(512) ^ StackHashFor(512)) == 0x3C103E72);
static_assert(FtHalfDims % 64 == 0, "FT width must be a multiple of 64 (SIMD blocks)");

constexpr int KingBuckets = 9;
constexpr int PlaneSize   = 13 * SQUARE_NB;  // 1170 features per king bucket
static_assert(KingBuckets * PlaneSize == FtInputDims);

constexpr int WeightScaleBits = 6;
constexpr int OutputScale     = 16;
constexpr int MaxPieces       = 32;  // pieces in the start position

constexpr int L0In = 2 * FtHalfDims, L0Out = 16, L1In = 16, L1Out = 32, L2In = 32;

// One layer stack. Weights are stored in "chunked" form [input/4][output][4] so that
// four input bytes are multiplied with four weights of every output at once.
struct Stack {
    alignas(64) i8 w0[(L0In / 4) * L0Out * 4];
    alignas(64) i32 b0[L0Out];
    alignas(64) i8 w1[(L1In / 4) * L1Out * 4];
    alignas(64) i32 b1[L1Out];
    alignas(64) i8 w2[L2In];
    i32            b2;
};

struct Network {
    int buckets;       // layer stacks = PSQT buckets of this net: 8 or 16
    int colourStride;  // added to the bucket if Black is to move: 0 (8 stacks) or 8 (16 stacks)
    alignas(64) i16 ftBias[FtHalfDims];
    alignas(64) i16 ftWeight[FtInputDims * FtHalfDims];
    alignas(64) i32 psqtWeight[FtInputDims * MaxBuckets];  // rows of 'buckets' values
    Stack stacks[MaxBuckets];
};

Network*    net = nullptr;
std::string netName;
std::string netSource;  // "embedded" or the path, to skip reloading an embedded net that is in use

// ---- Feature indexing ----------------------------------------------------------------

// Plane order = FSF piece type order: rook, cannon, soldier, horse, elephant, advisor, king
constexpr int PlaneOf(PieceType pt) {
    switch (pt)
    {
    case ROOK :
        return 0;
    case CANNON :
        return 1;
    case PAWN :
        return 2;
    case KNIGHT :
        return 3;
    case BISHOP :
        return 4;
    case ADVISOR :
        return 5;
    default :
        return 6;
    }
}

struct Tables {
    int orient[COLOR_NB][SQUARE_NB];   // square as seen from the perspective
    int pieceOff[COLOR_NB][PIECE_NB];  // plane offset of a piece as seen from the perspective
    int kingBucket[COLOR_NB][SQUARE_NB];  // feature offset of the bucket of the perspective's general
    int feat[COLOR_NB][PIECE_NB][SQUARE_NB];  // orient + pieceOff: feature index within a king bucket

    Tables() {
        for (Color c : {WHITE, BLACK})
        {
            for (Square s = SQ_A1; s <= SQ_I10; ++s)
            {
                const Square o = relative_square(c, s);
                orient[c][s]   = o;
                const int f = file_of(o), r = rank_of(o);
                kingBucket[c][s] = (r < 3 && f >= 3 && f <= 5) ? (r * 3 + f - 3) * PlaneSize : -1;
            }
            for (Color pc : {WHITE, BLACK})
                for (PieceType pt : {ROOK, ADVISOR, CANNON, PAWN, KNIGHT, BISHOP, KING})
                {
                    const int i = PlaneOf(pt);
                    pieceOff[c][make_piece(pc, pt)] =
                      (pt == KING ? 12 : 2 * i + (pc != c)) * SQUARE_NB;
                }
            for (int pc = 0; pc < PIECE_NB; ++pc)
                for (Square s = SQ_A1; s <= SQ_I10; ++s)
                    feat[c][pc][s] = orient[c][s] + pieceOff[c][pc];
        }
    }
};

const Tables T;

#if defined(USE_AVX2) && !defined(USE_AVX512)
// For every 8-bit mask the indices of its set bits, one byte each (padded), for branchless compaction
struct NnzTable {
    u64 idx[256];
    NnzTable() {
        for (int m = 0; m < 256; ++m)
        {
            idx[m] = 0;
            for (int b = 0, n = 0; b < 8; ++b)
                if (m & (1 << b))
                    idx[m] |= u64(b) << (8 * n++);
        }
    }
};
const NnzTable NT;
#endif

inline int feature(Color persp, Piece pc, Square s, int kb) {
    return T.feat[persp][pc][s] + kb;
}

// ---- Accumulator updates -------------------------------------------------------------

inline const i16* ft_row(int idx) { return net->ftWeight + usize(idx) * FtHalfDims; }
// PB = net->buckets, a template parameter so that the PSQT loops have a constant length
template<int PB>
inline const i32* psqt_row(int idx) {
    return net->psqtWeight + usize(idx) * PB;
}

u32 netGeneration = 0;  // identifies the loaded network, for the refresh caches

constexpr int Block = 64;  // int16 values processed in registers at a time

// out = in + sum(add rows) - sum(sub rows) over one half accumulator. Register tiled (as FSF's
// feature transformer): a tile is loaded once, all rows are applied in registers, then stored.
// 'out2' (optional) receives a second copy of the result. 'out' may alias 'in'. 16-bit wrap-around
// arithmetic, so the result does not depend on the order or direction of the updates.
#if defined(USE_AVX512)
using vec_t = __m512i;
    #define VEC_LOAD(p) _mm512_load_si512(p)
    #define VEC_STORE(p, v) _mm512_store_si512(p, v)
    #define VEC_ADD(a, b) _mm512_add_epi16(a, b)
    #define VEC_SUB(a, b) _mm512_sub_epi16(a, b)
#elif defined(USE_AVX2)
using vec_t = __m256i;
    #define VEC_LOAD(p) _mm256_load_si256(reinterpret_cast<const __m256i*>(p))
    #define VEC_STORE(p, v) _mm256_store_si256(reinterpret_cast<__m256i*>(p), v)
    #define VEC_ADD(a, b) _mm256_add_epi16(a, b)
    #define VEC_SUB(a, b) _mm256_sub_epi16(a, b)
#endif

#if defined(USE_AVX512) || defined(USE_AVX2)
constexpr int VecLanes = sizeof(vec_t) / sizeof(i16);
constexpr int TileRegs = 8;
static_assert(FtHalfDims % (TileRegs * VecLanes) == 0);

sf_always_inline void apply(i16* out, i16* out2, const i16* in, const i16* const* add, int na,
                  const i16* const* sub, int ns) {
    for (int j0 = 0; j0 < FtHalfDims; j0 += TileRegs * VecLanes)
    {
        vec_t t[TileRegs];
        for (int r = 0; r < TileRegs; ++r)
            t[r] = VEC_LOAD(in + j0 + r * VecLanes);
        for (int k = 0; k < na; ++k)
            for (int r = 0; r < TileRegs; ++r)
                t[r] = VEC_ADD(t[r], VEC_LOAD(add[k] + j0 + r * VecLanes));
        for (int k = 0; k < ns; ++k)
            for (int r = 0; r < TileRegs; ++r)
                t[r] = VEC_SUB(t[r], VEC_LOAD(sub[k] + j0 + r * VecLanes));
        for (int r = 0; r < TileRegs; ++r)
            VEC_STORE(out + j0 + r * VecLanes, t[r]);
        if (out2)
            for (int r = 0; r < TileRegs; ++r)
                VEC_STORE(out2 + j0 + r * VecLanes, t[r]);
    }
}
#else
sf_always_inline void apply(i16* out, i16* out2, const i16* in, const i16* const* add, int na,
                  const i16* const* sub, int ns) {
    for (int j = 0; j < FtHalfDims; ++j)
    {
        i16 t = in[j];
        for (int k = 0; k < na; ++k)
            t = i16(t + add[k][j]);
        for (int k = 0; k < ns; ++k)
            t = i16(t - sub[k][j]);
        out[j] = t;
        if (out2)
            out2[j] = t;
    }
}
#endif

template<int PB>
void refresh(const Position& pos, Accumulator& a, Color persp, int kb) {

    RefreshEntry& e = pos.refresh_cache().entry[persp][kb / PlaneSize];

    if (e.generation != netGeneration)
    {
        std::memcpy(e.acc, net->ftBias, sizeof(e.acc));
        std::memset(e.psqt, 0, sizeof(e.psqt));
        std::memset(e.board, 0, sizeof(e.board));
        e.generation = netGeneration;
    }

    // Features that differ between the cached board and the current one
    alignas(8) Piece cur[96] = {};
    std::memcpy(cur, pos.piece_array().data(), SQUARE_NB);
    const i16* addRows[32 + 2];
    const i16* subRows[32 + 2];
    const i32* addPs[32 + 2];
    const i32* subPs[32 + 2];
    int        na = 0, ns = 0;

    for (int w = 0; w < 96; w += 8)
    {
        u64 a64, b64;
        std::memcpy(&a64, e.board + w, 8);
        std::memcpy(&b64, cur + w, 8);
        if (a64 == b64)
            continue;
        for (int k = 0; k < 8; ++k)
        {
            const Square s = Square(w + k);
            const Piece  o = e.board[s], n = cur[s];
            if (o == n)
                continue;
            if (o != NO_PIECE)
            {
                const int idx = feature(persp, o, s, kb);
                subRows[ns]   = ft_row(idx);
                subPs[ns++]   = psqt_row<PB>(idx);
            }
            if (n != NO_PIECE)
            {
                const int idx = feature(persp, n, s, kb);
                addRows[na]   = ft_row(idx);
                addPs[na++]   = psqt_row<PB>(idx);
            }
        }
    }
    // the cached board holds at most 32 pieces, as does the current one
    assert(na <= 32 + 2 && ns <= 32 + 2);

    apply(e.acc, a.acc[persp], e.acc, addRows, na, subRows, ns);
    i32 psqt[PB];  // a local, so that the compiler need not check for overlap with the rows
    std::memcpy(psqt, e.psqt, sizeof(psqt));
    for (int k = 0; k < na; ++k)
        for (int b = 0; b < PB; ++b)
            psqt[b] += addPs[k][b];
    for (int k = 0; k < ns; ++k)
        for (int b = 0; b < PB; ++b)
            psqt[b] -= subPs[k][b];
    std::memcpy(e.psqt, psqt, sizeof(psqt));
    std::memcpy(e.board, cur, sizeof(e.board));

    std::memcpy(a.psqt[persp], psqt, sizeof(psqt));
    a.computed[persp] = true;
}

// Does the move that led to this state leave the features of 'persp' untouched?
inline bool no_change(const StateInfo* s) { return s->pass || s->dirtyPiece.pc == NO_PIECE; }

inline bool moves_general(const StateInfo* s, Color persp) {
    return !s->pass && s->dirtyPiece.pc == make_piece(persp, KING);
}

// Applies (Forward) or undoes (!Forward) the move recorded in 'moved' on the accumulator 'fa' of one
// perspective, writing 'ta'. Forward: fa belongs to the parent of 'moved', ta to 'moved' itself.
// Backward: fa belongs to 'moved', ta to its parent.
template<bool Forward, int PB>
void step(const StateInfo* moved, const Accumulator& fa, Accumulator& ta, Color persp, int kb) {

    if (no_change(moved))
    {
        std::memcpy(ta.acc[persp], fa.acc[persp], sizeof(ta.acc[persp]));
        std::memcpy(ta.psqt[persp], fa.psqt[persp], PB * sizeof(i32));
        ta.computed[persp] = true;
        return;
    }

    const DirtyPiece& d = moved->dirtyPiece;
    const int         fadd = feature(persp, d.pc, d.to, kb);
    const int         fsub = feature(persp, d.pc, d.from, kb);
    // rows to add / subtract to get from fa to ta
    const int  ia = Forward ? fadd : fsub, is = Forward ? fsub : fadd;
    const i16* addRows[2] = {ft_row(ia), nullptr};
    const i16* subRows[2] = {ft_row(is), nullptr};
    const i32* pa         = psqt_row<PB>(ia);
    const i32* ps         = psqt_row<PB>(is);
    const i32* pi         = fa.psqt[persp];
    i32        po[PB];  // a local, so that the compiler need not check for overlap with the rows

    // apply() is called with literal row counts, so that each case compiles to straight-line code
    if (d.remove_sq != SQ_NONE)
    {
        const int rem = feature(persp, d.remove_pc, d.remove_sq, kb);
        const i32* pr = psqt_row<PB>(rem);
        if (Forward)
        {
            subRows[1] = ft_row(rem);
            for (int b = 0; b < PB; ++b)
                po[b] = pi[b] + pa[b] - ps[b] - pr[b];
            apply(ta.acc[persp], nullptr, fa.acc[persp], addRows, 1, subRows, 2);
        }
        else
        {
            addRows[1] = ft_row(rem);
            for (int b = 0; b < PB; ++b)
                po[b] = pi[b] + pa[b] + pr[b] - ps[b];
            apply(ta.acc[persp], nullptr, fa.acc[persp], addRows, 2, subRows, 1);
        }
    }
    else
    {
        for (int b = 0; b < PB; ++b)
            po[b] = pi[b] + pa[b] - ps[b];
        apply(ta.acc[persp], nullptr, fa.acc[persp], addRows, 1, subRows, 1);
    }
    std::memcpy(ta.psqt[persp], po, sizeof(po));
    ta.computed[persp] = true;
}

constexpr int MaxWalkBack = 48;

template<int PB>
void update_accumulator(const Position& pos, Color persp) {

    StateInfo* cur = pos.state();
    if (cur->acc.computed[persp])
        return;

    const int kb = T.kingBucket[persp][pos.king_square(persp)];
    assert(kb >= 0);

    // Walk back to the most recent state with a usable accumulator; st[i] is pos.state(i)
    StateInfo* st[MaxWalkBack + 1];
    st[0] = cur;
    int n = 0;
    for (;; st[n + 1] = pos.state(n + 1), ++n)
    {
        const StateInfo* s = st[n];
        if (s->acc.computed[persp])
            break;
        if (s->noPrev || moves_general(s, persp))
        {
            // Refresh the newest state (Finny cache), then fill the states in between backwards,
            // as Fairy-Stockfish does, so that siblings/later evaluations below this state can use
            // them instead of refreshing again. State n itself is the one the general moved to
            // (or the root), its features are those of the current board with the later moves undone.
            refresh<PB>(pos, cur->acc, persp, kb);
            for (int i = 0; i < n; ++i)
                step<false, PB>(st[i], st[i]->acc, st[i + 1]->acc, persp, kb);
            return;
        }
        if (n >= MaxWalkBack)
        {
            refresh<PB>(pos, cur->acc, persp, kb);
            return;
        }
    }

    for (int i = n - 1; i >= 0; --i)
        step<true, PB>(st[i], st[i + 1]->acc, st[i]->acc, persp, kb);
}

// ---- Network propagation -------------------------------------------------------------

// Input of a layer stack: the clipped ReLU output of the feature transformer, [side to move, opponent],
// and in the SIMD builds the indices of its non-zero 4-byte chunks (it is very sparse)
#if defined(USE_AVX512)
using NnzIndex = u32;  // as written by vpcompressd
#else
using NnzIndex = std::conditional_t<L0In / 4 <= 256, u8, u16>;
#endif

struct Input {
    alignas(64) u8 x[L0In];
#if defined(USE_AVX512) || defined(USE_AVX2)
    alignas(64) NnzIndex idx[L0In / 4 + 16];  // the last store may write past the last index
    int n;
#endif
};

inline u32 load32(const u8* p) {
    u32 v;
    std::memcpy(&v, p, 4);
    return v;
}

#if defined(USE_AVX512)

inline __m512i dpbusd(__m512i acc, __m512i a, __m512i b) {
    #if defined(USE_VNNI)
    return _mm512_dpbusd_epi32(acc, a, b);
    #else
    return _mm512_add_epi32(acc, _mm512_madd_epi16(_mm512_maddubs_epi16(a, b), _mm512_set1_epi16(1)));
    #endif
}

// out[16] = b0 + W0 . x  (1024 inputs)
inline void fc0(const Stack& L, const Input& in, i32* out) {
    const u8*       x   = in.x;
    const NnzIndex* idx = in.idx;
    const int       n   = in.n;
    const __m512i*  W   = reinterpret_cast<const __m512i*>(L.w0);
    __m512i a0 = _mm512_load_si512(L.b0), a1 = _mm512_setzero_si512(), a2 = a1, a3 = a1;
    int i = 0;
    for (; i + 4 <= n; i += 4)
    {
        a0 = dpbusd(a0, _mm512_set1_epi32(int(load32(x + 4 * idx[i]))), W[idx[i]]);
        a1 = dpbusd(a1, _mm512_set1_epi32(int(load32(x + 4 * idx[i + 1]))), W[idx[i + 1]]);
        a2 = dpbusd(a2, _mm512_set1_epi32(int(load32(x + 4 * idx[i + 2]))), W[idx[i + 2]]);
        a3 = dpbusd(a3, _mm512_set1_epi32(int(load32(x + 4 * idx[i + 3]))), W[idx[i + 3]]);
    }
    for (; i < n; ++i)
        a0 = dpbusd(a0, _mm512_set1_epi32(int(load32(x + 4 * idx[i]))), W[idx[i]]);
    _mm512_store_si512(out, _mm512_add_epi32(_mm512_add_epi32(a0, a1), _mm512_add_epi32(a2, a3)));
}

// out[32] = b1 + W1 . h (16 inputs)
inline void fc1(const Stack& L, const u8* h, i32* out) {
    const __m512i* W = reinterpret_cast<const __m512i*>(L.w1);
    __m512i a0 = _mm512_load_si512(L.b1), a1 = _mm512_load_si512(L.b1 + 16);
    for (int i = 0; i < L1In / 4; ++i)
    {
        const __m512i q = _mm512_set1_epi32(int(load32(h + 4 * i)));
        a0              = dpbusd(a0, q, W[2 * i]);
        a1              = dpbusd(a1, q, W[2 * i + 1]);
    }
    _mm512_store_si512(out, a0);
    _mm512_store_si512(out + 16, a1);
}

#elif defined(USE_AVX2)

inline __m256i dpbusd(__m256i acc, __m256i a, __m256i b) {
    #if defined(USE_AVXVNNI)
    return _mm256_dpbusd_avx_epi32(acc, a, b);
    #else
    return _mm256_add_epi32(acc, _mm256_madd_epi16(_mm256_maddubs_epi16(a, b), _mm256_set1_epi16(1)));
    #endif
}

inline void fc0(const Stack& L, const Input& in, i32* out) {
    const u8*       x   = in.x;
    const NnzIndex* idx = in.idx;
    const int       n   = in.n;
    // 64-byte weight rows addressed by byte pointer: keeps the index math (zero-extend, shift) to a minimum
    const u8* W  = reinterpret_cast<const u8*>(L.w0);
    __m256i a0 = _mm256_load_si256(reinterpret_cast<const __m256i*>(L.b0));
    __m256i a1 = _mm256_load_si256(reinterpret_cast<const __m256i*>(L.b0 + 8));
    __m256i a2 = _mm256_setzero_si256(), a3 = a2;
    int     i = 0;
    for (; i + 2 <= n; i += 2)
    {
        const usize   c0 = idx[i], c1 = idx[i + 1];
        const __m256i q0 = _mm256_set1_epi32(int(load32(x + 4 * c0)));
        const __m256i q1 = _mm256_set1_epi32(int(load32(x + 4 * c1)));
        const __m256i* w0 = reinterpret_cast<const __m256i*>(W + 64 * c0);
        const __m256i* w1 = reinterpret_cast<const __m256i*>(W + 64 * c1);
        a0               = dpbusd(a0, q0, w0[0]);
        a1               = dpbusd(a1, q0, w0[1]);
        a2               = dpbusd(a2, q1, w1[0]);
        a3               = dpbusd(a3, q1, w1[1]);
    }
    if (i < n)
    {
        const usize    c0 = idx[i];
        const __m256i  q0 = _mm256_set1_epi32(int(load32(x + 4 * c0)));
        const __m256i* w0 = reinterpret_cast<const __m256i*>(W + 64 * c0);
        a0                = dpbusd(a0, q0, w0[0]);
        a1                = dpbusd(a1, q0, w0[1]);
    }
    _mm256_store_si256(reinterpret_cast<__m256i*>(out), _mm256_add_epi32(a0, a2));
    _mm256_store_si256(reinterpret_cast<__m256i*>(out + 8), _mm256_add_epi32(a1, a3));
}

inline void fc1(const Stack& L, const u8* h, i32* out) {
    const __m256i* W = reinterpret_cast<const __m256i*>(L.w1);
    __m256i        a[4];
    for (int k = 0; k < 4; ++k)
        a[k] = _mm256_load_si256(reinterpret_cast<const __m256i*>(L.b1 + 8 * k));
    for (int i = 0; i < L1In / 4; ++i)
    {
        const __m256i q = _mm256_set1_epi32(int(load32(h + 4 * i)));
        for (int k = 0; k < 4; ++k)
            a[k] = dpbusd(a[k], q, W[4 * i + k]);
    }
    for (int k = 0; k < 4; ++k)
        _mm256_store_si256(reinterpret_cast<__m256i*>(out + 8 * k), a[k]);
}

#else  // generic

inline void fc0(const Stack& L, const Input& in, i32* out) {
    const u8* x = in.x;
    for (int o = 0; o < L0Out; ++o)
        out[o] = L.b0[o];
    for (int i = 0; i < L0In / 4; ++i)
    {
        if (load32(x + 4 * i) == 0)
            continue;
        const i8* w = L.w0 + i * L0Out * 4;
        for (int o = 0; o < L0Out; ++o)
        {
            int s = 0;
            for (int k = 0; k < 4; ++k)
                s += int(x[4 * i + k]) * int(w[4 * o + k]);
            out[o] += s;
        }
    }
}

inline void fc1(const Stack& L, const u8* h, i32* out) {
    for (int o = 0; o < L1Out; ++o)
        out[o] = L.b1[o];
    for (int i = 0; i < L1In / 4; ++i)
    {
        const i8* w = L.w1 + i * L1Out * 4;
        for (int o = 0; o < L1Out; ++o)
        {
            int s = 0;
            for (int k = 0; k < 4; ++k)
                s += int(h[4 * i + k]) * int(w[4 * o + k]);
            out[o] += s;
        }
    }
}

#endif

// Clipped ReLU between the layers: out[i] = clamp(in[i] >> WeightScaleBits, 0, 127). The saturating packs clamp
// to [-128, 127] in two steps. They work within 128-bit lanes, a permutation restores the order.
template<int N>
inline void clip(const i32* in, u8* out) {
#if defined(USE_AVX512) || defined(USE_AVX2)
    static_assert(N == 16 || N == 32);
    auto pack = [&](int i) {
        const __m256i lo = _mm256_load_si256(reinterpret_cast<const __m256i*>(in + i));
        const __m256i hi = _mm256_load_si256(reinterpret_cast<const __m256i*>(in + i + 8));
        return _mm256_packs_epi32(_mm256_srai_epi32(lo, WeightScaleBits), _mm256_srai_epi32(hi, WeightScaleBits));
    };
    if constexpr (N == 32)
    {
        const __m256i r = _mm256_max_epi8(_mm256_packs_epi16(pack(0), pack(16)), _mm256_setzero_si256());
        _mm256_store_si256(reinterpret_cast<__m256i*>(out),
                           _mm256_permutevar8x32_epi32(r, _mm256_setr_epi32(0, 4, 1, 5, 2, 6, 3, 7)));
    }
    else
    {
        const __m256i p = pack(0);
        const __m128i r = _mm_packs_epi16(_mm256_castsi256_si128(p), _mm256_extracti128_si256(p, 1));
        _mm_store_si128(reinterpret_cast<__m128i*>(out),
                        _mm_shuffle_epi32(_mm_max_epi8(r, _mm_setzero_si128()), _MM_SHUFFLE(3, 1, 2, 0)));
    }
#else
    for (int i = 0; i < N; ++i)
        out[i] = u8(std::clamp(in[i] >> WeightScaleBits, 0, 127));
#endif
}

// b2 + W2 . h (32 inputs, at most 127: the 16-bit sums of two products cannot overflow)
inline int fc2(const Stack& L, const u8* h) {
#if defined(USE_AVX512) || defined(USE_AVX2)
    const __m256i p  = _mm256_maddubs_epi16(_mm256_load_si256(reinterpret_cast<const __m256i*>(h)),
                                            _mm256_load_si256(reinterpret_cast<const __m256i*>(L.w2)));
    const __m256i s8 = _mm256_madd_epi16(p, _mm256_set1_epi16(1));
    const __m128i s4 = _mm_add_epi32(_mm256_castsi256_si128(s8), _mm256_extracti128_si256(s8, 1));
    const __m128i s2 = _mm_add_epi32(s4, _mm_shuffle_epi32(s4, _MM_SHUFFLE(1, 0, 3, 2)));
    const __m128i s1 = _mm_add_epi32(s2, _mm_shuffle_epi32(s2, _MM_SHUFFLE(2, 3, 0, 1)));
    return L.b2 + _mm_cvtsi128_si32(s1);
#else
    int sum = L.b2;
    for (int i = 0; i < L2In; ++i)
        sum += int(h[i]) * int(L.w2[i]);
    return sum;
#endif
}

// Fills the layer stack input from the accumulator. The non-zero chunks are found in the same pass,
// from the register that holds the 8 or 16 chunks just produced.
inline void transform(const Accumulator& a, Color stm, Input& in) {
#if defined(USE_AVX512)
    const __m512i zero  = _mm512_setzero_si512();
    const __m512i step  = _mm512_set1_epi32(16);
    __m512i       base  = _mm512_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
    int           n     = 0;
#elif defined(USE_AVX2)
    const __m256i zero  = _mm256_setzero_si256();
    // Index of the next chunk, in every byte if the indices are bytes
    constexpr u64 Ones  = sizeof(NnzIndex) == 1 ? 0x0101010101010101ULL : 1;
    u64           base  = 0;
    NnzIndex*     idx   = in.idx;  // where to write the next index
#endif
    for (int p = 0; p < 2; ++p)
    {
        const i16* acc = a.acc[p == 0 ? stm : ~stm];
        u8*        o   = in.x + p * FtHalfDims;
        // saturating pack to int8 clamps to [-128, 127]; max with 0 gives the clipped ReLU.
        // The lanes are stored in the order that the pack needs, see order_lanes().
#if defined(USE_AVX512)
        for (int j = 0; j < FtHalfDims; j += 64)
        {
            const __m512i lo = _mm512_load_si512(acc + j);
            const __m512i hi = _mm512_load_si512(acc + j + 32);
            const __m512i r  = _mm512_max_epi8(_mm512_packs_epi16(lo, hi), zero);
            _mm512_store_si512(o + j, r);
            const __mmask16 m = _mm512_test_epi32_mask(r, r);
            _mm512_storeu_si512(in.idx + n, _mm512_maskz_compress_epi32(m, base));
            n    += _mm_popcnt_u32(m);
            base  = _mm512_add_epi32(base, step);
        }
#elif defined(USE_AVX2)
        for (int j = 0; j < FtHalfDims; j += 32)
        {
            const __m256i lo = _mm256_load_si256(reinterpret_cast<const __m256i*>(acc + j));
            const __m256i hi = _mm256_load_si256(reinterpret_cast<const __m256i*>(acc + j + 16));
            const __m256i r  = _mm256_max_epi8(_mm256_packs_epi16(lo, hi), zero);
            _mm256_store_si256(reinterpret_cast<__m256i*>(o + j), r);
            // chunks are non-negative as int32 (all bytes <= 127)
            const unsigned m =
              unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(r, zero))));
            if constexpr (sizeof(NnzIndex) == 1)
                _mm_storel_epi64(reinterpret_cast<__m128i*>(idx), _mm_cvtsi64_si128(i64(NT.idx[m] + base)));
            else
            {
                const __m128i t = _mm_cvtepu8_epi16(_mm_cvtsi64_si128(i64(NT.idx[m])));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(idx), _mm_add_epi16(t, _mm_set1_epi16(i16(base))));
            }
            idx  += _mm_popcnt_u32(m);
            base += 8 * Ones;
        }
#else
        for (int j = 0; j < FtHalfDims; ++j)
            o[j] = u8(std::clamp<int>(acc[j], 0, 127));
#endif
    }
#if defined(USE_AVX512)
    in.n = n;
#elif defined(USE_AVX2)
    in.n = int(idx - in.idx);
#endif
}

// Runs layer stack 'bucket' and returns the positional output (raw int32 sum)
inline int propagate(const Network& n, int bucket, const Input& in) {

    const Stack& L = n.stacks[bucket];

    alignas(64) i32 t0[L0Out];
    alignas(64) i32 t1[L1Out];
    alignas(64) u8  h1[L1In];
    alignas(64) u8  h2[L2In];

    fc0(L, in, t0);
    clip<L0Out>(t0, h1);
    fc1(L, h1, t1);
    clip<L1Out>(t1, h2);
    return fc2(L, h2);
}

// Layer-stack / PSQT bucket: 4 material buckets x 2 (the side to move wins the material count right now, komi
// included) x, for 16-stack nets, the side to move. -DNNUE_OLD_BUCKETS selects 8 pure material buckets for 8-stack
// nets.
inline int bucket_of(const Position& pos) {
#ifdef NNUE_OLD_BUCKETS
    if (net->buckets == 8)
        return std::min((popcount(pos.pieces()) - 1) * 8 / MaxPieces, 7);
#endif
    const int material = std::min((popcount(pos.pieces()) - 1) * 4 / MaxPieces, 3);
    return material + 4 * (pos.material_counting_result() > 0)
         + int(pos.side_to_move()) * net->colourStride;
}

// psqt part for bucket b (C-style truncating division, as in FSF)
inline int psqt_part(const Accumulator& a, Color stm, int b) {
    return (a.psqt[stm][b] - a.psqt[~stm][b]) / 2;
}

// ---- Loading -------------------------------------------------------------------------

// Lane order of the accumulator. The SIMD pack works within 128-bit lanes: packing the registers
// lo and hi gives [lo 0-7, hi 0-7, lo 8-15, hi 8-15, ...]. So the SIMD builds keep the accumulator
// (bias and weight rows) with its groups of 8 lanes arranged such that this is the natural order
// and transform() needs no permutation: group i of the file is stored as group GroupOrder[i].
#if defined(USE_AVX512)
constexpr int GroupOrder[] = {0, 4, 1, 5, 2, 6, 3, 7};
#elif defined(USE_AVX2)
constexpr int GroupOrder[] = {0, 2, 1, 3};
#else
constexpr int GroupOrder[] = {0};
#endif

void order_lanes(i16* row) {
    constexpr int Groups = int(std::size(GroupOrder));
    for (int j = 0; j < FtHalfDims; j += 8 * Groups)
    {
        i16 t[8 * Groups];
        std::memcpy(t, row + j, sizeof(t));
        for (int i = 0; i < Groups; ++i)
            std::memcpy(row + j + 8 * GroupOrder[i], t + 8 * i, 8 * sizeof(i16));
    }
}

struct Reader {
    const u8* p;
    const u8* end;
    bool      ok = true;

    template<typename T>
    bool read(T* dst, usize count) {
        const usize bytes = count * sizeof(T);
        if (usize(end - p) < bytes)
            return ok = false;
        std::memcpy(dst, p, bytes);
        p += bytes;
        return true;
    }
    bool u32v(u32& v) { return read(&v, 1); }
};

bool parse(const u8* data, usize size, Network& n, std::string& err) {

    Reader r{data, data + size};
    u32    version = 0, hash = 0, descLen = 0, ftHash = 0;

    if (!r.u32v(version) || !r.u32v(hash) || !r.u32v(descLen) || version != FileVersion
        || descLen > 4096 || usize(r.end - r.p) < descLen)
    {
        err = "unsupported header (expected a Fairy-Stockfish Janggi net, version 7AF32F20)";
        return false;
    }
    r.p += descLen;

    if (!r.u32v(ftHash) || ftHash != FtHash || (hash != FileHash8 && hash != FileHash16))
    {
        err = "feature set mismatch (not the Janggi HalfKAv2 net";
        for (int l1 : {512, 1024})
            if (ftHash == FtHashFor(l1) && l1 != FtHalfDims)
                err += ", but it has FT width " + std::to_string(l1) + "; this binary is built for "
                     + std::to_string(FtHalfDims) + " (make nnue_l1=" + std::to_string(l1) + ")";
        if (ftHash == FtHash)
            err += ", unknown architecture hash";
        err += ")";
        return false;
    }

    n.buckets      = hash == FileHash16 ? 16 : 8;
    n.colourStride = hash == FileHash16 ? 8 : 0;

    r.read(n.ftBias, FtHalfDims);
    r.read(n.ftWeight, usize(FtInputDims) * FtHalfDims);
    r.read(n.psqtWeight, usize(FtInputDims) * usize(n.buckets));
    order_lanes(n.ftBias);
    for (int f = 0; f < FtInputDims; ++f)
        order_lanes(n.ftWeight + usize(f) * FtHalfDims);

    std::vector<i8> tmp;
    for (int b = 0; b < n.buckets && r.ok; ++b)
    {
        Stack& L = n.stacks[b];
        u32    h = 0;
        if (!r.u32v(h) || h != StackHash)
        {
            err = "layer stack hash mismatch";
            return false;
        }

        tmp.resize(usize(L0Out) * L0In);
        r.read(L.b0, L0Out);
        r.read(tmp.data(), tmp.size());
        for (int o = 0; o < L0Out; ++o)
            for (int i = 0; i < L0In; ++i)
                L.w0[((i / 4) * L0Out + o) * 4 + i % 4] = tmp[usize(o) * L0In + i];

        // fc1 is stored with its 16 inputs padded to 32; the padding is ignored
        tmp.resize(usize(L1Out) * 32);
        r.read(L.b1, L1Out);
        r.read(tmp.data(), tmp.size());
        for (int o = 0; o < L1Out; ++o)
            for (int i = 0; i < L1In; ++i)
                L.w1[((i / 4) * L1Out + o) * 4 + i % 4] = tmp[usize(o) * 32 + i];

        r.read(&L.b2, 1);
        r.read(L.w2, L2In);
    }

    if (!r.ok || r.p != r.end)
    {
        err = "unexpected file size";
        return false;
    }
    return true;
}

bool install(const u8* data, usize size, const std::string& name, std::string& err) {

    auto* n = static_cast<Network*>(aligned_large_pages_alloc(sizeof(Network)));
    if (!n)
    {
        err = "out of memory";
        return false;
    }
    std::memset(n, 0, sizeof(Network));
    if (!parse(data, size, *n, err))
    {
        aligned_large_pages_free(n);
        return false;
    }
    if (net)
        aligned_large_pages_free(net);
    net     = n;
    netName = name;
    ++netGeneration;
    return true;
}

}  // namespace

bool loaded() { return net != nullptr; }

const std::string& loaded_name() { return netName; }

u32 generation() { return netGeneration; }

std::optional<std::string>
load(const std::string& evalFile, const std::string& binaryDirectory, bool* ok) {

    bool  dummy;
    bool& success = ok ? *ok : dummy;
    success       = false;

    std::string err;
    const std::string base = evalFile.substr(evalFile.find_last_of("/\\") == std::string::npos
                                               ? 0
                                               : evalFile.find_last_of("/\\") + 1);

#if NNUE_HAVE_EMBEDDED
    // 1. an embedded default network (when asked for by its plain default name)
    const bool janggi = evalFile == EvalFileDefaultName;
    if (janggi || evalFile == EvalFileModernName)
    {
        if (net && netName == evalFile && netSource == "embedded")
        {
            success = true;
            return std::nullopt;
        }
        const unsigned char* data = janggi ? gEmbeddedNNUEData : gEmbeddedModernData;
        const unsigned char* end  = janggi ? gEmbeddedNNUEEnd : gEmbeddedModernEnd;
        if (!install(data, usize(end - data), base, err))
            return "info string ERROR: cannot use the embedded network: " + err;
        netSource = "embedded";
        success   = true;
        return std::nullopt;
    }
#endif

    // 2. a network file (as given, or relative to the binary directory)
    std::vector<std::string> candidates{evalFile};
    if (!binaryDirectory.empty())
        candidates.push_back(binaryDirectory + "/" + evalFile);

    for (const auto& path : candidates)
    {
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f)
            continue;
        const std::streamsize size = f.tellg();
        std::vector<u8>       buf(usize(size > 0 ? size : 0));
        f.seekg(0);
        if (size <= 0 || !f.read(reinterpret_cast<char*>(buf.data()), size))
            continue;
        if (!install(buf.data(), buf.size(), base, err))
            return "info string ERROR: cannot use network " + path + ": " + err;
        netSource = path;
        success   = true;
        return "info string NNUE evaluation using " + path;
    }

    return "info string ERROR: network file " + evalFile + " not found";
}

bool applicable(const Position& pos) {
    if (!net || !use)
        return false;
    for (Color c : {WHITE, BLACK})
        if (pos.count<KING>(c) != 1 || T.kingBucket[c][pos.king_square(c)] < 0)
            return false;
    return true;
}

namespace {

template<int PB>
Value evaluate_impl(const Position& pos, bool adjusted) {

    update_accumulator<PB>(pos, WHITE);
    update_accumulator<PB>(pos, BLACK);

#ifdef NNUE_VERIFY
    for (Color pc : {WHITE, BLACK})
    {
        const int kb = T.kingBucket[pc][pos.king_square(pc)];
        alignas(64) i16 ref[FtHalfDims];
        i32 rp[PB] = {};
        std::memcpy(ref, net->ftBias, sizeof(ref));
        for (Square s = SQ_A1; s <= SQ_I10; ++s)
        {
            Piece p = pos.piece_on(s);
            if (p == NO_PIECE) continue;
            int idx = feature(pc, p, s, kb);
            for (int j = 0; j < FtHalfDims; ++j) ref[j] = i16(ref[j] + ft_row(idx)[j]);
            for (int j = 0; j < PB; ++j) rp[j] += psqt_row<PB>(idx)[j];
        }
        if (std::memcmp(ref, pos.state()->acc.acc[pc], sizeof(ref)) || std::memcmp(rp, pos.state()->acc.psqt[pc], sizeof(rp)))
        {
            std::cerr << "NNUE VERIFY MISMATCH" << std::endl;
            std::abort();
        }
    }
#endif
    const Accumulator& a   = pos.state()->acc;
    const Color        stm = pos.side_to_move();
    const int          b   = bucket_of(pos);

    Input in;
    transform(a, stm, in);

    const int positional = propagate(*net, b, in);
    const int psqt       = psqt_part(a, stm, b);

    const int ent = 0;
    (void) adjusted;
    const int sum = ((128 - ent) * psqt + (128 + ent) * positional) / 128;
    return Value(sum / OutputScale);
}

}  // namespace

Value evaluate(const Position& pos, bool adjusted) {

    assert(applicable(pos));

    return net->buckets == 16 ? evaluate_impl<16>(pos, adjusted)
                              : evaluate_impl<8>(pos, adjusted);
}

std::string trace(const Position& pos) {

    std::ostringstream ss;
    if (!net)
    {
        ss << "NNUE: no network loaded\n";
        return ss.str();
    }
    if (!applicable(pos))
    {
        ss << "NNUE: not applicable to this position\n";
        return ss.str();
    }

    evaluate(pos, false);  // brings the accumulators up to date
    const Accumulator& a   = pos.state()->acc;
    const Color        stm = pos.side_to_move();
    const int          cur = bucket_of(pos);

    Input in;
    transform(a, stm, in);

    ss << "NNUE network " << netName << " (internal units, side to move's point of view)\n";
    for (int b = 0; b < net->buckets; ++b)
    {
        const int positional = propagate(*net, b, in);
        const int psqt       = psqt_part(a, stm, b);
        ss << "NNUE bucket " << b << " psqt " << psqt / OutputScale << " positional "
           << positional / OutputScale << " total " << (psqt + positional) / OutputScale
           << (b == cur ? " <-- used" : "") << "\n";
    }
    ss << "NNUE evaluation " << evaluate(pos, false) << " (raw), " << evaluate(pos, true)
       << " (adjusted)\n";
    return ss.str();
}

}  // namespace Stockfish::Eval::NNUE

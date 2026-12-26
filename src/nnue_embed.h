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

// Embedding of the default networks. The data is included by nnue.cpp in a normal build and,
// once for all architectures, by universal/nnue_embed.cpp in a universal binary.

#ifndef NNUE_EMBED_H_INCLUDED
#define NNUE_EMBED_H_INCLUDED

#if !defined(NNUE_EMBEDDING_OFF) && (defined(__GNUC__) || defined(__clang__)) \
  && !defined(_MSC_VER)
    #define NNUE_HAVE_EMBEDDED 1
#else
    #define NNUE_HAVE_EMBEDDED 0
#endif

#if NNUE_HAVE_EMBEDDED

extern "C" {
extern const unsigned char gEmbeddedNNUEData[];
extern const unsigned char gEmbeddedNNUEEnd[];
extern const unsigned char gEmbeddedModernData[];
extern const unsigned char gEmbeddedModernEnd[];
}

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
                ".text\n");

#endif

#endif  // #ifndef NNUE_EMBED_H_INCLUDED

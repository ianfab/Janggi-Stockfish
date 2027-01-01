# Janggi-Stockfish

A free UCI engine for **Janggi** (Korean chess), derived from
[Stockfish](https://github.com/official-stockfish/Stockfish). The search, transposition table, threading and
UCI front end come from Stockfish; board, rules, move generation and evaluation are written for the 9x10
Janggi board. Ideas were also taken from [Pikafish](https://github.com/official-pikafish/Pikafish) (Xiangqi).
The rules follow the Janggi variants of
[Fairy-Stockfish](https://github.com/fairy-stockfish/Fairy-Stockfish), so that tools based on Fairy-Stockfish
or pyffish can be used with the engine.

Like most engines, Janggi-Stockfish is a command line program. To play or analyse with it you need a graphical
user interface (GUI) that supports UCI and Janggi.

Source code, downloads and bug reports: https://github.com/ianfab/Janggi-Stockfish

## Download and installation

1. Download the archive for your system from the [releases](https://github.com/ianfab/Janggi-Stockfish/releases) and
   unpack it. Nothing else is needed: the networks are part of the program.
2. Add the program to your GUI as a new UCI engine: the file `janggi-stockfish-...` in the unpacked folder (on Windows
   it ends in `.exe`). An example of a GUI with Janggi is [LiGround](https://github.com/ml-research/liground).
   In version 0.6.0 it offers only the rules `janggi`, does not tell the engine the previous moves, and does not end
   games that are decided by counting. A lasting score of mate in 1 can mean that the game is already over.
3. If the GUI does not choose the rules itself, set the engine option `UCI_Variant`, see below.

Starting the program directly only opens a window for typing commands.

The programs are not signed, so the system may block them at the first start:

* Windows: choose "More info" and "Run anyway".
* macOS: in a terminal, run `xattr -d com.apple.quarantine` followed by the path of the program.

## Compiling

```
cd src
make -j build ARCH=x86-64-avx2
./stockfish bench
```

`make help` lists the supported architectures and compilers.
`make install` copies the program to `/usr/local/bin/janggi-stockfish`.
`ARCH=x86-64-universal` builds one program for all x86-64 processors, which chooses the fastest code at the start.
Nothing is downloaded: the default networks are part of the repository and embedded into the binary.

## Using the engine

`UCI_Variant` selects the rule set:

* `janggi` (default): with bikjang, 50-move rule, threefold repetition
* `janggimodern`: without bikjang, 100-move rule, fourfold repetition, and moving a piece back and forth
  for too long loses

The exact rules are described in [docs/RULES.md](docs/RULES.md). Notation:

* Start position: `rnba1abnr/4k4/1c5c1/p1p1p1p1p/9/9/P1P1P1P1P/1C5C1/4K4/RNBA1ABNR w - - 0 1`
* Squares are `a1` to `i10` (file a-i, rank 1-10). White (Cho) is at the bottom and moves first.
* Pieces: `K` general, `A` advisor, `B` elephant, `N` horse, `R` chariot, `C` cannon, `P` soldier;
  upper case is White, lower case is Black (Han).
* A pass is written as the general moving to its own square, e.g. `e2e2`.

The option `Skill Level` makes the engine weaker, from 20 (full strength, default) down to 0.

In games without an increment, a higher value of `Move Overhead` protects against losses on time if the GUI or the
connection is slow.

An invalid position or an illegal move in the command `position` ends the program with an error message.

Besides the UCI commands there are `d` (show the position), `eval`, `bench` and `go perft N`.

## Evaluation

The engine evaluates positions with an efficiently updatable neural network (NNUE) in the format of the
Fairy-Stockfish Janggi networks, see [docs/NNUE.md](docs/NNUE.md).
Each rule set has its own default network.
Another network can be loaded with the option `EvalFile`.

Scores are scaled so that `cp 100` stands for a 75% chance to win, measured in games of the engine against itself at
5+0.05 s. With the option `UCI_ShowWDL` the engine also shows the chances to win and to lose. The share of draws is always 0.

## Training data

The command `generate_training_data` plays games of the engine against itself and writes the positions in the binary
format of [variant-nnue-tools](https://github.com/fairy-stockfish/variant-nnue-tools), for example:

```
setoption name Threads value 4
generate_training_data depth 8 count 1000000 book openings.epd output_file_name train.bin
```

The options are parsed at the end of `src/gensfen.cpp`. New positions are appended to an existing file; to continue a run that
set `seed`, use another seed, as the same one repeats the same games.

## Tests

* `tests/perft.sh`: move counts of a set of positions
* `tests/unit_test.sh`: consistency of move generation, legality, check detection and the accumulator updates
* `tests/uci.py`: behaviour towards a GUI, and games that end by each rule
* `tests/perft_compare.py`, `tests/gameend_compare.py`: comparison of the move generation and of the end of the game
  with Fairy-Stockfish (binary) and pyffish
* `tests/nnue_exact.py`: comparison of the network output with a reference implementation in Python

Every commit that changes the search or the evaluation states the node count of `bench` in its message.

## Terms of use

Janggi-Stockfish is free software and distributed under the
[GNU General Public License version 3](Copying.txt) (GPL v3), like Stockfish. The source code of every
release is available on its [release page](https://github.com/ianfab/Janggi-Stockfish/releases). The authors of Stockfish
are listed in [AUTHORS](AUTHORS).

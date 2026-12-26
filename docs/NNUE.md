# Network format

The networks have the format of the Janggi networks of Fairy-Stockfish, as written by
[variant-nnue-pytorch](https://github.com/fairy-stockfish/variant-nnue-pytorch). `tests/fsf_nnue_ref.py` is a complete
reference implementation in Python.

## Architecture

| Layer | Size | Notes |
|---|---|---|
| Feature transformer | 10530 -> 512 per side, 16 bit | sum of the bias and the weight rows of the active features |
| Input of the layer stack | 2 x 512, 8 bit | `clamp(x, 0, 127)`, side to move first |
| fc0 | 1024 -> 16 | `clamp((bias + W x) >> 6, 0, 127)` |
| fc1 | 16 -> 32 | same activation |
| fc2 | 32 -> 1 | positional part |
| PSQT | one 32-bit value per feature and bucket | `(own - opponent) / 2` |

The output is `(psqt + positional) / 16`, from the point of view of the side to move. A pawn of Fairy-Stockfish has
the value 208 in these units.

## Features

A feature is a combination of the square of the own general, a piece and its square: 9 palace squares x 13
planes x 90 squares = 10530.

* Squares are numbered `rank * 9 + file`. For Black the ranks are flipped; files are not mirrored.
* The palace squares are numbered in ascending order.
* Planes: chariot, cannon, soldier, horse, elephant, advisor, each for the own and then for the opponent's pieces;
  the last plane holds both generals.
* Index: `square + 90 * plane + 1170 * palace square`.

A side's accumulator has to be computed anew when its own general moves. All other moves change up to
three features. A pass changes none.

## Layer stacks

The stack also selects the PSQT bucket. With `n` pieces on the board, generals included:

* 16 stacks: `min((n - 1) / 8, 3)`, plus 4 if the side to move would win by counting, plus 8 if Black is to move
* 8 stacks: `min((n - 1) / 4, 7)`, as in Fairy-Stockfish

The default networks of both rule sets have 16 stacks. The number of stacks is recognised by the hash in the header of
the file: with 16 stacks it is the hash of Fairy-Stockfish xor `0x4B303316`. Fairy-Stockfish cannot load these files,
but its Janggi networks can be used here with the option `EvalFile`.

## File

All numbers are little-endian.

```
u32 version 0x7AF32F20, u32 hash, u32 length, description
feature transformer:
  u32 hash, i16 bias[512], i16 weight[10530][512], i32 psqt[10530][stacks]
each layer stack:
  u32 hash
  i32 bias[16], i8 weight[16][1024]
  i32 bias[32], i8 weight[32][32]      only the first 16 columns are used
  i32 bias[1],  i8 weight[1][32]
```

## Training

Networks are trained with the branch
[janggi-buckets](https://github.com/fairy-stockfish/variant-nnue-pytorch/tree/janggi-buckets) of variant-nnue-pytorch,
from data that the engine generates itself (see the [README](../README.md#training-data)). The data format is the one
of Fairy-Stockfish. The guide
[docs/janggi.md](https://github.com/fairy-stockfish/variant-nnue-pytorch/blob/janggi-buckets/docs/janggi.md) in that
branch contains the settings and commands for Janggi.

The option `--buckets=janggi`, which only exists in that branch, trains networks with 16 stacks. Without it the result
has 8 stacks and also works in Fairy-Stockfish.

# Rules

The option `UCI_Variant` selects one of two rule sets. They have the same names as in Fairy-Stockfish and follow its
rules. They share the board, the pieces, passing and the perpetual check rule, and differ in the following points:

| | `janggi` | `janggimodern` |
|---|---|---|
| Bikjang | yes | no: the generals may face each other, and a pass is legal only when not in check |
| Move rule (decided by counting) | 50 moves (100 plies) | 100 moves (200 plies) |
| Repetition | threefold | fourfold |
| Repeating a move is illegal | no | yes: a side loses by moving the same piece back and forth between two squares for too long, see below |

## Board and notation

* 9 files (a-i) and 10 ranks (1-10). White (Cho) starts on ranks 1-4 and moves first, Black (Han) starts on
  ranks 7-10.
* Start position: `rnba1abnr/4k4/1c5c1/p1p1p1p1p/9/9/P1P1P1P1P/1C5C1/4K4/RNBA1ABNR w - - 0 1`. The other setups of
  horses and elephants are given as a FEN.
* The third and fourth field of a FEN are ignored and written as `-`. `E`/`e` is accepted for the elephant `B`/`b`.
* A FEN is rejected if a side does not have exactly one general, if a general is outside its palace, or if the
  side not to move is in check (in `janggi` this is accepted while the generals face each other). More than 16 pieces
  per side are rejected as well.

## Pieces

| Piece | Movement |
|---|---|
| General `K`, advisor `A` | One step along the lines of the palace, never leaving it |
| Chariot `R` | Any distance along ranks and files, and along the diagonals inside a palace |
| Cannon `C` | Like the chariot, but it must jump over exactly one piece. It can neither jump over nor capture a cannon |
| Horse `N` | One step along a rank or file, then one step diagonally outward; blocked by a piece on the first square |
| Elephant `B` | One step along a rank or file, then two steps diagonally outward; blocked by a piece on either square in between |
| Soldier `P` | One step forward or sideways, and forward along the diagonals inside a palace |

## Passing

A side may pass if it is not in check. When the generals face each other (bikjang), a pass is always legal, even in
check. A pass is written as the general moving to its own square (`e2e2`). It counts for the move rule and
for repetitions.

## Legal moves

* A move may not leave the own general attacked. The generals do not attack each other.
* A move may bring about bikjang. While it stands, every move other than a pass must end it.

## End of the game

* A side without legal moves in check loses (checkmate). There is no stalemate, because passing is possible.
* **Counting:** chariot 13, cannon 7, horse 5, elephant 3, advisor 3, soldier 2. White wins if it is ahead by at least
  2 points, otherwise Black wins (1.5 points compensation for moving second).
* **Bikjang** in two consecutive positions, or two consecutive passes, end the game by counting. No moves are
  generated in such a position.
* **Move rule:** after 100 plies (`janggimodern`: 200 plies) without a capture the game is decided by counting, unless the side to
  move is checkmated.
* **Repetition** is decided by counting. If only one side gave check throughout the repetition (perpetual check), it
  loses.
* **Moving back and forth** (only `janggimodern`): a side loses if a piece that has just moved to a square then makes
  four moves in a row between this and a second square. A pass directly before the last of them does not help. It does
  not matter what the other side plays, and giving check is no excuse. Moves of the general and of advisors do not
  count, nor do moves out of check. The engine accepts such a move, and the game is then over.

If several rules apply at once, bikjang and passes come first, then the move rule, then the repetitions.

The search uses these results, but the engine never claims one. Inside the search tree the first repetition of a
position counts already. All results are reported as `mate`, like in Fairy-Stockfish, not only checkmate.

The engine prefers a win by checkmate to a win by counting, and a loss by counting to a loss by checkmate. This is
intended, as some tournaments give more points for them (for example 7 for a win and 4 for a win by counting, 2 for a
loss by counting and 0 for a loss). In a lost position it may therefore pass and lose by counting, although it could
have delayed the checkmate for longer. The number after `mate` is the distance to the result that the engine aims at.

## Differences to Fairy-Stockfish

An advisor outside its own palace is only possible in artificial positions. In the palace of the opponent it
restricts the moves of the enemy general in Fairy-Stockfish, here it does not. Outside both palaces it can step into a
palace in Fairy-Stockfish, here it cannot move.

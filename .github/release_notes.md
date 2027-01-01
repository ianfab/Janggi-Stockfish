Fourth public pre-release of Janggi-Stockfish, a free UCI engine for **Janggi** (Korean chess) derived from Stockfish.
It is a command line program: to play or analyse with it, add it to a graphical user interface that supports UCI and
Janggi.

## Changes since v0.1.0-rc3

The search and the networks are the same: with the same number of nodes the engine finds the same moves.

* Much faster on processors without AVX2 and on ARM, including Apple silicon: about 1.7 to 1.9 times as many positions
  per second. On x86-64 processors with AVX2 the speed has not changed
* A forced win or loss by a rule (counting the pieces after bikjang, repetition and so on) is shown as `mate`, like a
  checkmate and as in Fairy-Stockfish. Before, it was shown as a score of about 200
* `ucinewgame` during a search no longer makes the engine hang
* A file or folder in `EvalFile` that is not a suitable network gives an error message instead of a crash
* Changing `UCI_Variant` clears the hash table, as its results depend on the rules. If the position is not valid in the
  other rules, the engine says so and uses the start position
* The generator of training data checks its options and files, and stops if it finds no new positions
* Targets for 32-bit processors were removed from the Makefile

## Downloads

| System | File |
|---|---|
| Windows, 64-bit Intel or AMD | `janggi-stockfish-windows-x86-64.zip` |
| Linux, 64-bit Intel or AMD (glibc 2.35 or newer) | `janggi-stockfish-linux-x86-64.tar.gz` |
| macOS, Apple silicon | `janggi-stockfish-macos-apple-silicon.tar.gz` |

The Windows and Linux programs choose the fastest code for the processor when they start. Nothing else has to be
downloaded: the networks are included. For other systems, see the README on compiling.

The option `UCI_Variant` selects the rules, `janggi` (default) or `janggimodern`, see
[docs/RULES.md](https://github.com/ianfab/Janggi-Stockfish/blob/main/docs/RULES.md).

## Playing strength

In a match of 1000 games with the `janggi` rules at 10+0.1 on one thread, a development build with the same search and
networks scored 92.2% (about +429 Elo) against the SF19 branch of Fairy-Stockfish. Each engine used its own network.

## Known issues

* This is a pre-release. Please report problems in the [issues](https://github.com/ianfab/Janggi-Stockfish/issues).
* The programs are not signed, so Windows and macOS may show a warning at the first start.
* The Windows program does not start under Wine 9, which lacks a function that Windows provides.

Checksums of the files are in `SHA256SUMS.txt`.

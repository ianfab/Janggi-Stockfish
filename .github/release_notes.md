Second public pre-release of Janggi-Stockfish, a free UCI engine for **Janggi** (Korean chess) derived from Stockfish.
It is a command line program: to play or analyse with it, add it to a graphical user interface that supports UCI and
Janggi.

## Changes since v0.1.0-rc1

With the included networks the engine plays the same moves as before. An update is mainly useful for loading other
networks.

* Networks of Fairy-Stockfish and other networks with 8 layer stacks, loaded with the option `EvalFile`, are now evaluated
  correctly
* The included network for `janggimodern` has 16 layer stacks like the one for `janggi`. Its evaluation is unchanged, but
  about 2% slower
* The option `Use NNUE` is gone. Without a network the engine stops with an error message
* About 24 MB less memory
* The engine reports its version
* Documentation on [training networks](https://github.com/ianfab/Janggi-Stockfish/blob/main/docs/NNUE.md#training)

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

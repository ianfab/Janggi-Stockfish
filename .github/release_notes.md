Janggi-Stockfish v0.1.0-rc5 is a pre-release of a free UCI engine for **Janggi** (Korean chess) derived from Stockfish.
It is a command line program: to play or analyse with it, add it to a graphical user interface that supports UCI and
Janggi, see [Download and installation](https://github.com/ianfab/Janggi-Stockfish#download-and-installation).

## Changes since v0.1.0-rc4

* Far fewer losses on time in long games without an increment. In test matches v0.1.0-rc4 lost 38% of the games on time
  at 5 seconds (`janggimodern`) and 8% at 10 seconds (`janggi`). This version lost less than 1% at 5 seconds
* The macOS program is built for macOS 11 and newer. Before, it needed macOS 15
* An empty clock (`go wtime 0`) no longer starts an endless search, and a second `go` during `go infinite` or `go ponder`
  no longer makes the engine hang
* If the game is already over, `bestmove` is sent only after `stop` or `ponderhit`, as UCI demands
* `janggimodern`: a wrong loss by moving back and forth is corrected. It was only possible in positions set up by hand
* `make install` installs the program as `janggi-stockfish`, and compiling works in folders with spaces in their names
* The README explains how to install the program, and the rules are described more exactly

## Downloads

| System | File |
|---|---|
| Windows, 64-bit Intel or AMD | `janggi-stockfish-windows-x86-64.zip` |
| Linux, 64-bit Intel or AMD (glibc 2.35 or newer) | `janggi-stockfish-linux-x86-64.tar.gz` |
| macOS 11 or newer, Apple silicon | `janggi-stockfish-macos-apple-silicon.tar.gz` |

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

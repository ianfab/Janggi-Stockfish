# Contributing to Janggi-Stockfish

Contributions are welcome. This page describes how to report problems and how to submit changes.

## Reporting issues

Please open an issue on the [issue tracker](https://github.com/ianfab/Janggi-Stockfish/issues) and include the
version of the engine, the operating system, the rule set (`UCI_Variant`) and, if possible, the position and the
commands that lead to the problem.

Problems that also occur in chess with [Stockfish](https://github.com/official-stockfish/Stockfish) itself are best
solved there. Please do not report problems of Janggi-Stockfish to the Stockfish project.

## Building

See [Compiling](README.md#compiling) in the README.

## Submitting pull requests

- Describe what the change does and why.
- State the node count of `bench` in the commit message, in a line of its own like `Bench: 1326421`. Write "No functional
  change" if it stays the same. The release workflow compares the last stated number with the program.
- Run the tests that concern your change, see [Tests](README.md#tests) in the README. Changes to the rules or to the
  move generation should agree with Fairy-Stockfish.
- Changes to the search or the evaluation need games that show that the engine does not get weaker. Please give the
  result, the number of games, the time control and the rule set.
- Changes that should make the engine faster need a measurement.

## Code style

The code follows the style of Stockfish, defined in [.clang-format](.clang-format). `make format` applies it and needs
clang-format version 20.

To hide pure formatting commits in `git blame`:

```bash
git config blame.ignoreRevsFile .git-blame-ignore-revs
```

## License

By contributing you agree that your contributions are licensed under the GNU General Public License version 3, see
[Copying.txt](Copying.txt).

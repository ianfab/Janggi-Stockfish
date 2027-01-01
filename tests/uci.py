#!/usr/bin/env python3
"""Test the behaviour of the engine as a GUI sees it, and the end of the game by each rule.

Needs only Python. Usage: tests/uci.py [path/to/engine]
"""
import os
import queue
import re
import subprocess
import sys
import tempfile
import threading
import time

ENGINE = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "src/stockfish")
GAMES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "gameend.txt")
TIMEOUT = 30  # seconds, only reached if something hangs
OVER = "position startpos moves e2e2 e9e9"  # two passes end the game


class Engine:
    def __init__(self, *commands):
        self.p = subprocess.Popen([ENGINE], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True, bufsize=1)
        self.lines = queue.Queue()
        threading.Thread(target=self._read, daemon=True).start()
        self.send(*commands)

    def _read(self):
        for line in self.p.stdout:
            self.lines.put(line.strip())
        self.lines.put(None)

    def send(self, *commands):
        for c in commands:
            self.p.stdin.write(c + "\n")
        self.p.stdin.flush()

    def until(self, start, timeout=TIMEOUT):
        """The output up to the line that begins with 'start'"""
        out, end = [], time.time() + timeout
        while True:
            try:
                line = self.lines.get(timeout=max(0.001, end - time.time()))
            except queue.Empty:
                raise AssertionError(f"no '{start}' within {timeout} s, last output: {out[-3:]}")
            assert line is not None, f"the engine exited, last output: {out[-3:]}"
            out.append(line)
            if line.startswith(start):
                return out

    def silent(self, start, seconds=0.5):
        """No line that begins with 'start' may appear"""
        try:
            out = self.until(start, seconds)
        except AssertionError as e:
            assert "the engine exited" not in str(e), str(e)
            return
        raise AssertionError(f"unexpected: {out[-1]}")

    def quit(self):
        self.send("quit")
        assert self.p.wait(TIMEOUT) == 0, "exit code"


def test_handshake():
    e = Engine("uci")
    out = e.until("uciok")
    assert any(l.startswith("id name Janggi-Stockfish") for l in out)
    assert any(l.startswith("id author") for l in out)
    assert any("UCI_Variant" in l and "janggimodern" in l for l in out)
    e.send("isready")
    e.until("readyok")
    e.quit()


def test_game_end():
    e = Engine()
    for line in open(GAMES, encoding="utf-8"):
        if line.startswith("#"):
            continue
        variant, reason, fen, moves, result = line.strip().split(";")
        moves = moves.split()
        e.send(f"setoption name UCI_Variant value {variant}", f"position fen {fen} moves {' '.join(moves)}", "gameend")
        got = e.until("gameend")[-1].split()
        want = {"win": ["1", "32000"], "loss": ["1", "-32000"]}.get(result, ["0", "0"])
        assert got[1:] == want, f"{line}: {got}"
        if result == "mate":
            e.send("go depth 3")
            out = e.until("bestmove")
            assert out[-1] == "bestmove (none)" and "score mate 0" in out[-2], f"{line}: {out[-2:]}"
        # the game was not over before
        e.send(f"position fen {fen} moves {' '.join(moves[:-1])}" if moves[:-1] else f"position fen {fen}", "gameend")
        assert e.until("gameend")[-1] == "gameend 0 0", f"over too early: {line}"
    e.quit()


def test_stop():
    for go in ("go infinite", "go ponder wtime 1000 btime 1000"):
        for position in ("position startpos", OVER):
            e = Engine(position, go)
            e.silent("bestmove")
            e.send("stop")
            e.until("bestmove")
            e.quit()


def test_ponderhit():
    for position in ("position startpos", OVER):
        e = Engine(position, "go ponder wtime 500 btime 500")
        e.silent("bestmove")
        e.send("ponderhit")
        e.until("bestmove", 5)
        e.quit()


def test_commands_during_search():
    for command in ("ucinewgame", "setoption name Hash value 8", "setoption name Threads value 2",
                    "setoption name UCI_Variant value janggimodern", "go depth 3", "go ponder depth 3"):
        for go in ("go infinite", "go ponder wtime 1000 btime 1000"):
            e = Engine("position startpos", go)
            time.sleep(0.1)
            e.send(command)
            e.until("bestmove")
            e.send("stop", "isready")
            e.until("readyok")
            e.quit()
    for go in ("go", "go mate 1", "go movetime 0"):  # endless as well
        e = Engine("position startpos", go)
        time.sleep(0.1)
        e.send("go depth 2")
        e.until("bestmove")
        e.until("bestmove")
        e.quit()
    # the line is never empty, even if the search is stopped at once
    e = Engine("position startpos")
    for _ in range(20):
        e.send("go infinite", "stop")
        assert all(re.search(r" pv [a-i]\d", l) for l in e.until("bestmove") if " score " in l)
    e.quit()
    # a search with a limit is completed first
    e = Engine("position startpos", "go depth 6", "go depth 3")
    assert any(l.startswith("info depth 6 ") for l in e.until("bestmove"))
    e.until("bestmove")
    e.quit()


def test_clocks():
    e = Engine("position startpos")
    for go in ("go wtime 0 btime 0", "go wtime 0 btime 0 winc 1000 binc 1000", "go wtime -50 btime 100",
               "go wtime 1 btime 1", "go movetime 20", "go wtime 300 btime 300 movestogo 1",
               "go wtime 200 btime 200 winc 9000000000000000000 binc 0"):
        e.send(go)
        e.until("bestmove", 5)
    e.send("go wtime 0 btime 0 depth 5")
    assert any(l.startswith("info depth 5 ") for l in e.until("bestmove"))
    e.quit()


def test_little_time_without_increment():
    """Below 300 ms the engine has to move at once without an increment, as the game can still be long"""
    def nodes(clock):
        # with 1000 nodes counted as 1 ms the result does not depend on the speed of the machine
        e = Engine("setoption name nodestime value 1000",
                   "position fen r1ba1ab1r/4k4/1cn3nc1/p1p1p1p1p/9/9/P1P1P1P1P/1CN3NC1/4K4/R1BA1AB1R w - - 0 101",
                   f"go {clock}")
        n = [int(m[1]) for l in e.until("bestmove") if (m := re.search(r" nodes (\d+)", l))][-1]
        e.quit()
        return n

    assert nodes("wtime 280 btime 280") < 1000
    # but not earlier, as this costs strength, and not with an increment
    assert nodes("wtime 400 btime 400") > 5000
    assert nodes("wtime 280 btime 280 winc 50 binc 50") > 5000


def test_network_errors():
    with tempfile.TemporaryDirectory() as d:
        broken = os.path.join(d, "broken.nnue")
        with open(broken, "wb") as f:
            f.write(b"\x20\x2f\xf3\x7a" + bytes(5_000_000))
        for name in (d, broken, os.path.join(d, "missing.nnue")):
            e = Engine(f"setoption name EvalFile value {name}", "go depth 3")
            out = e.until("bestmove")
            assert any("ERROR" in l for l in out), name
            assert re.match(r"bestmove [a-i]\d+", out[-1]), out[-1]
            e.quit()


def test_illegal_move():
    for moves, reason in (("a4a9", "Illegal move: a4a9"), ("e2e2 e9e9 a4b4", "the game is over")):
        e = Engine(f"position startpos moves {moves}")
        out = e.p.wait(TIMEOUT)
        text = []
        while (line := e.lines.get(timeout=TIMEOUT)) is not None:
            text.append(line)
        assert out != 0 and reason in "\n".join(text), text


failed = 0
for name, test in list(globals().items()):
    if name.startswith("test_"):
        try:
            test()
            print(f"ok   {name[5:]}")
        except AssertionError as error:
            failed += 1
            print(f"FAIL {name[5:]}: {error}")
sys.exit(1 if failed else 0)

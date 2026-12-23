#!/usr/bin/env python3
"""Two engines play each other: which is stronger, and by how much.

    match.py NEW OLD [--games N] [--nodes N] [--least POINTS]

Both look at the same number of positions a move. Every opening is played twice,
colours swapped. Fails when NEW measures less than LEAST: with 1,000 games and
--least -20 an engine as strong as OLD passes 99 times in 100, one 30 points weaker
14, one 40 points weaker 1.
"""
import argparse
import concurrent.futures
import math
import os
import random
import subprocess
import sys

START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"


class Engine:
    def __init__(self, path):
        self.process = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        # Every position is spent: an answer that ends early would play with fewer.
        self.say("setoption name Explain value false")

    def say(self, text):
        self.process.stdin.write(text + "\n")

    def go(self, moves, how):
        """Its move and its score for the side to move; no move when the game is over."""
        self.say(f"position startpos moves {' '.join(moves)}" if moves else "position startpos")
        self.say(f"go {how}")
        score = 0
        for line in iter(self.process.stdout.readline, ""):
            words = line.split()
            if "score" in words:
                at = words.index("score")
                value = int(words[at + 2])
                score = value if words[at + 1] == "cp" else math.copysign(10000, value)
            if line.startswith("bestmove"):
                move = words[1] if len(words) > 1 else ""
                return ("" if move in ("", "0000", "(none)") else move), score
        raise RuntimeError("the engine died")


def opening(engine, seed):
    """Eight half moves of a weak player, kept when the position is still level."""
    pick = random.Random(seed)
    while True:
        moves = []
        engine.say(f"setoption name Style value 0 120 {pick.randint(60, 400)}")
        for _ in range(8):
            engine.say("ucinewgame")
            moves.append(engine.go(moves, "nodes 100")[0])
        engine.say("setoption name Style value off")
        if abs(engine.go(moves, "nodes 20000")[1]) < 80:
            return moves


def play(white, black, start, nodes):
    """1 when white wins, 0.5 for a draw, 0 when black wins."""
    moves, level, lost, before = list(start), 0, 0, 0
    for engine in (white, black):
        engine.say("ucinewgame")
    while len(moves) < 300:
        side = len(moves) % 2
        move, score = (white, black)[side].go(moves, f"nodes {nodes}")
        if not move:  # mated, if the other saw the mate it just gave; else stalemate
            return float(side) if abs(before) == 10000 else 0.5
        before = score
        level = level + 1 if abs(score) <= 8 and len(moves) > 70 else 0
        lost = lost + 1 if abs(score) >= 700 else 0
        if level >= 12:
            return 0.5
        if lost >= 6:
            return float((score > 0) == (side == 0))
        moves.append(move)
    return 0.5


def pair(paths, seed, nodes):
    new, old, other = (Engine(p) for p in (*paths, paths[0]))
    start = opening(other, seed)
    points = play(new, old, start, nodes) + 1 - play(old, new, start, nodes)
    for engine in (new, old, other):
        engine.process.kill()
    return points / 2


def elo(rate):
    rate = min(max(rate, 1e-3), 1 - 1e-3)
    return -400 * math.log10(1 / rate - 1)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("new")
    parser.add_argument("old")
    parser.add_argument("--games", type=int, default=1000)
    parser.add_argument("--nodes", type=int, default=8000)
    parser.add_argument("--least", type=float, default=-1e9)
    args = parser.parse_args()
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        points = list(pool.map(lambda seed: pair((args.new, args.old), seed, args.nodes), range(args.games // 2)))
    mean = sum(points) / len(points)
    error = math.sqrt(sum((p - mean) ** 2 for p in points) / len(points) / len(points))
    low, high = elo(mean - 1.96 * error), elo(mean + 1.96 * error)
    print(f"{2 * len(points)} games: {elo(mean):+.0f} points, between {low:+.0f} and {high:+.0f}")
    sys.exit(elo(mean) < args.least)


if __name__ == "__main__":
    main()

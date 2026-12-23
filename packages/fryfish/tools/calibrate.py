#!/usr/bin/env python3
"""Measures how strong each way of playing is and writes cpp/levels.h: one row
every 100 points, from 100 to 3100. Run it again whenever the network, the
search or player.cpp change: the levels then mean what they meant before.

    calibrate.py BUILD YARDSTICK FASTCHESS BOOK.epd [--top NODES] [--games N] [--anchor-games N]
                 [--log FILE]

BUILD is what build.sh made. YARDSTICK is a UCI engine that plays at a rating
(UCI_LimitStrength, UCI_Elo). It runs on this computer to say where 1400–3100
are; nothing of it, and no game of it, reaches the app or the network.

How: weakness is one road, from careless and blurred to clear and deep
(`road`). Neighbours along it play each other, which gives the distance between
any two points of it. Then several points play the yardstick at several
ratings, and one smooth curve through all those results turns a distance into
a rating. A curve, and not a point each, because each match alone is uncertain
by some 50 points; not a straight line, because two engines of different
families do not climb side by side. Below the yardstick's range a point of the
road is a point of rating, which is what its distances are.

About two hours on ten cores. Fewer --games and --anchor-games take less, and
leave each level less sure.
"""
import argparse
import math
import os
import pathlib
import re
import subprocess

HERE = pathlib.Path(__file__).parent
LEVELS = HERE / "../cpp/levels.h"
RUNGS = 41
# Ratings to ask the yardstick for, and how many positions it looks at then. It
# chooses its move at a depth that goes with the rating, and these are enough to
# get there; time would make it weaker on a busy computer. From 3000 up it needs
# millions a move: the line says where those are.
ANCHORS = {1450: 20_000, 1700: 20_000, 1950: 20_000, 2200: 20_000, 2450: 30_000, 2700: 80_000, 2900: 300_000}


def road(x, top):
    """The way of playing at x, from 0 (weakest) to 1 (`top` nodes)."""
    careless = 0.95 * max(0.0, 1 - x / 0.36)
    blur = 500 * max(0.0, 1 - x / 0.5) ** 1.6
    nodes = 50 * (top / 50) ** max(0.0, (x - 0.22) / 0.78)
    return careless, blur, round(nodes)


def text(style):
    return f"{style[0]:.3f} {style[1]:.1f} {style[2]}"


def elo(rate, games):
    rate = min(max(rate, 0.5 / games), 1 - 0.5 / games)
    return -400 * math.log10(1 / rate - 1)


GAP = r"([+-]\d+) ±"


class Known:
    """What an earlier run found, in the order this one asks for it again."""

    def __init__(self, path):
        self.path = path
        self.lines = path.read_text().splitlines() if path and path.exists() else []

    def next(self, word, play):
        """The next line with this word in it: from the log, or by playing."""
        for i, line in enumerate(self.lines):
            if word in line:
                del self.lines[: i + 1]
                return line
        line = play()
        print(line, flush=True)
        if self.path:
            with self.path.open("a") as log:
                log.write(line + "\n")
        return line


def distances(args, styles, known):
    """Points from each style to the next."""
    steps = []
    for low, high in zip(styles, styles[1:]):
        # A deep search costs more: fewer games there, where a step is also smoother.
        games = min(max(args.games * 2 // 15, round(args.games * (20_000 / high[2]) ** 0.6)), 8 * args.games)
        words = f"{text(low)} {text(high)}".split()
        command = [f"{args.build}/ladder", "styles", str(games), *words]
        threads = {**os.environ, "THREADS": str(args.concurrency)}
        line = known.next("total", lambda: subprocess.run(command, check=True, capture_output=True, text=True, env=threads).stdout.strip())
        steps.append(float(re.findall(GAP, line)[0]))
    return steps


def against(args, style, rating):
    """Points of `style` above the yardstick playing at `rating`."""
    command = [
        args.fastchess,
        "-engine", f"cmd={args.build}/uci", "name=fryfish", f"option.Style={text(style)}",
        "-engine", f"cmd={args.yardstick}", "name=yardstick", "option.UCI_LimitStrength=true", f"option.UCI_Elo={rating}", f"nodes={ANCHORS[rating]}",
        "-each", "tc=3600", "-rounds", str(args.anchor_games // 2), "-repeat",
        "-concurrency", str(args.concurrency), "-openings", f"file={args.book}", "format=epd", "order=random",
        "-draw", "movenumber=40", "movecount=8", "score=10", "-resign", "movecount=4", "score=800",
    ]  # fmt: skip
    out = subprocess.run(command, check=True, capture_output=True, text=True).stdout
    rate = float(re.findall(r"Points: [\d.]+ \(([\d.]+) %\)", out)[-1]) / 100
    return elo(rate, args.anchor_games)


def curve(points, degree=3):
    """The polynomial nearest to `points`, by least squares."""
    middle = sum(x for x, _ in points) / len(points)
    place = [((x - middle) / 500, y) for x, y in points]
    size = degree + 1
    rows = [[sum(x ** (i + j) for x, _ in place) for j in range(size)] + [sum(y * x**i for x, y in place)] for i in range(size)]
    for i in range(size):
        rows[i] = [value / rows[i][i] for value in rows[i]]
        for k in range(size):
            if k != i:
                rows[k] = [a - rows[k][i] * b for a, b in zip(rows[k], rows[i])]
    return lambda x: sum(row[-1] * ((x - middle) / 500) ** i for i, row in enumerate(rows))


def between(points, x):
    """Straight lines through `points`, the last ones carried on."""
    points = sorted(points)
    i = next((i for i in range(1, len(points) - 1) if x <= points[i][0]), len(points) - 1)
    (x0, y0), (x1, y1) = points[i - 1], points[i]
    return y0 + (y1 - y0) * (x - x0) / (x1 - x0)


def anchors(args, to_x, known):
    """Where the yardstick stands on the road, at each of its ratings: first by
    guess, then by asking the place the results point to. Only close matches
    say where it is."""
    results = []
    lowest, highest = to_x[0][0], to_x[-1][0]
    guess = highest - (3100 - min(ANCHORS))
    for rating in ANCHORS:
        close = 0
        for _ in range(5):
            guess = min(max(guess, lowest), highest)
            line = known.next("yardstick", lambda: f"yardstick {rating}: {guess:.0f} on the road is {against(args, road(between(to_x, guess), args.top), rating):+.0f}")
            ahead = int(line.split()[-1])
            if abs(ahead) <= 200:
                results.append((rating, guess - ahead))
                close += 1
            if close == 2:
                break
            guess -= ahead
        guess += 250
    return results


def main():
    parser = argparse.ArgumentParser()
    for name in ("build", "yardstick", "fastchess", "book"):
        parser.add_argument(name)
    parser.add_argument("--top", type=int, default=1_500_000)
    parser.add_argument("--games", type=int, default=1200)
    parser.add_argument("--anchor-games", type=int, default=120)
    parser.add_argument("--concurrency", type=int, default=5)
    parser.add_argument("--log", type=pathlib.Path, help="every result is written here, and the ones already here are not played again: stopped, the same command goes on")
    args = parser.parse_args()

    xs = [i / (RUNGS - 1) for i in range(RUNGS)]
    known = Known(args.log)
    steps = distances(args, [road(x, args.top) for x in xs], known)
    climbed = [0.0]
    for step in steps:
        climbed.append(climbed[-1] + max(step, 1.0))  # the road only goes up
    to_x = list(zip(climbed, xs))

    results = anchors(args, to_x, known)  # (rating, place on the road)
    at = curve(results)
    for rating, place in results:
        print(f"  {rating}: {place - at(rating):+.0f} from the curve")

    rows = []
    for level in range(100, 3101, 100):
        lowest = min(ANCHORS)
        place = at(max(level, lowest)) - max(0, lowest - level)
        if not climbed[0] <= place <= climbed[-1]:
            raise SystemExit(f"level {level} is off the road, at {place:.0f} of {climbed[-1]:.0f}: make the road longer")
        careless, blur, nodes = road(between(to_x, place), args.top)
        rows.append(f"    {{{careless:.3f}, {blur:.1f}, {nodes}}},  // {level}\n")
    LEVELS.write_text("".join(rows))
    print("".join(rows))


if __name__ == "__main__":
    main()

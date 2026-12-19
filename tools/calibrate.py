#!/usr/bin/env python3
"""Measures how strong each way of playing is and writes core/levels.h: one row
every 100 points, from 100 to 3100. Run it again whenever the network, the
search or player.cpp change: the levels then mean what they meant before.

    calibrate.py BUILD YARDSTICK FASTCHESS BOOK.epd [--top NODES] [--games N] [--anchor-games N]

BUILD is what build.sh made. YARDSTICK is a UCI engine that plays at a rating
(UCI_LimitStrength, UCI_Elo). It runs on this computer to say where 1400–3100
are; nothing of it, and no game of it, reaches the app or the network.

How: weakness is one road, from careless and blurred to clear and deep
(`road`). Neighbours along it play each other, which gives the distance between
any two points of it. Then several points play the yardstick at several
ratings, and one straight line through all those results turns a distance into
a rating. One line, and not a point each, because each match alone is uncertain
by some 50 points. Below the yardstick's range the line goes on.

About two hours on ten cores.
"""
import argparse
import math
import pathlib
import re
import subprocess

HERE = pathlib.Path(__file__).parent
LEVELS = HERE / "../cpp/core/levels.h"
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


def distances(args, styles):
    """Points from each style to the next."""
    steps = []
    for low, high in zip(styles, styles[1:]):
        # A deep search costs more: fewer games there, where a step is also smoother.
        games = max(160, round(args.games * min(1, 20_000 / high[2]) ** 0.6))
        words = f"{text(low)} {text(high)}".split()
        out = subprocess.run([f"{args.build}/ladder", "styles", str(games), *words], check=True, capture_output=True, text=True).stdout
        print(out.strip(), flush=True)
        steps.append(float(re.findall(r"([+-]\d+) ±", out)[0]))
    return steps


def against(args, style, rating):
    """Points of `style` above the yardstick playing at `rating`."""
    command = [
        args.fastchess,
        "-engine", f"cmd={args.build}/uci", "name=fryfish", f"option.Style={text(style)}",
        "-engine", f"cmd={args.yardstick}", "name=yardstick", "option.UCI_LimitStrength=true", f"option.UCI_Elo={rating}", f"nodes={ANCHORS[rating]}",
        "-each", "tc=inf", "-rounds", str(args.anchor_games // 2), "-repeat",
        "-concurrency", str(args.concurrency), "-openings", f"file={args.book}", "format=epd", "order=random",
        "-draw", "movenumber=40", "movecount=8", "score=10", "-resign", "movecount=4", "score=800",
    ]  # fmt: skip
    out = subprocess.run(command, check=True, capture_output=True, text=True).stdout
    rate = float(re.findall(r"Points: [\d.]+ \(([\d.]+) %\)", out)[-1]) / 100
    return elo(rate, args.anchor_games)


def between(points, x):
    """Straight lines through `points`, the last ones carried on."""
    points = sorted(points)
    i = next((i for i in range(1, len(points) - 1) if x <= points[i][0]), len(points) - 1)
    (x0, y0), (x1, y1) = points[i - 1], points[i]
    return y0 + (y1 - y0) * (x - x0) / (x1 - x0)


def main():
    parser = argparse.ArgumentParser()
    for name in ("build", "yardstick", "fastchess", "book"):
        parser.add_argument(name)
    parser.add_argument("--top", type=int, default=1_500_000)
    parser.add_argument("--games", type=int, default=1200)
    parser.add_argument("--anchor-games", type=int, default=120)
    parser.add_argument("--concurrency", type=int, default=5)
    args = parser.parse_args()

    xs = [i / (RUNGS - 1) for i in range(RUNGS)]
    steps = distances(args, [road(x, args.top) for x in xs])
    climbed = [0.0]
    for step in steps:
        climbed.append(climbed[-1] + max(step, 1.0))  # the road only goes up
    to_x = list(zip(climbed, xs))

    # Where the yardstick stands on the road: first by guess, then by asking the
    # place the results point to. Only close matches say where it is.
    results = []  # (rating, place on the road)
    guess = climbed[-1] - (3100 - min(ANCHORS))
    for rating in ANCHORS:
        close = 0
        for _ in range(5):
            guess = min(max(guess, climbed[0]), climbed[-1])
            ahead = against(args, road(between(to_x, guess), args.top), rating)
            print(f"yardstick {rating}: {guess:.0f} on the road is {ahead:+.0f}", flush=True)
            if abs(ahead) <= 200:
                results.append((rating, guess - ahead))
                close += 1
            if close == 2:
                break
            guess -= ahead
        guess += 250

    middle = sum(r for r, _ in results) / len(results)
    centre = sum(at for _, at in results) / len(results)
    slope = sum((r - middle) * (at - centre) for r, at in results) / sum((r - middle) ** 2 for r, _ in results)
    print(f"one point of the yardstick is {slope:.2f} on the road")
    for rating, at in results:
        print(f"  {rating}: {at - centre - slope * (rating - middle):+.0f} from the line")

    rows = []
    for level in range(100, 3101, 100):
        at = centre + slope * (level - middle)
        if not climbed[0] <= at <= climbed[-1]:
            raise SystemExit(f"level {level} is off the road, at {at:.0f} of {climbed[-1]:.0f}: make the road longer")
        careless, blur, nodes = road(between(to_x, min(max(at, climbed[0]), climbed[-1])), args.top)
        rows.append(f"    {{{careless:.3f}, {blur:.1f}, {nodes}}},  // {level}\n")
    LEVELS.write_text("".join(rows))
    print("".join(rows))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Measures how strong each way of playing is and writes cpp/levels.h: one row
every 100 points, from 100 to 3100. Run it again whenever the network, the
search or player.cpp change: the levels then mean what they meant before.

    calibrate.py BUILD YARDSTICK FASTCHESS BOOK.epd --before UCI LEVELS.h
                 [--log FILE] [--concurrency N] [--games N]

BUILD is what build.sh made. YARDSTICK is a UCI engine that plays at a rating
(UCI_LimitStrength, UCI_Elo). It runs on this computer to say where 1450–3100
are; nothing of it, and no game of it, reaches the app or the network. UCI and
LEVELS.h are the version before: its `uci` program and its levels.

How: weakness is one road, from what comes to a beginner's mind to what a deep
search finds (`road`). Neighbours along it play each other, which gives each place of it a
number. Then places of the road play others whose rating is known: the levels of
the version before, so that a number goes on saying what it said, and from 1450
up the yardstick too. (Lower it says little: at its floor it plays more than 100
points below its number.)

Below `JOIN` a level is not as strong as some engine was: it is a person. Nothing
measures 600 honestly, and to be as weak as a number said, a level had to be sent
below the weakest people anybody learnt from (`WEAKEST`), where it made up its
mistakes. So 100 plays as those do, `JOIN` where the matches put it, and between
them the rating goes up evenly. It is weaker by less at each step than 100 points,
as people are who are weak in the same ways.

A match says one thing: at this place we play like the other's rating plus what
we are ahead. One smooth curve from place to rating goes through all of them, and
a level is the place where the curve has that rating. Not "the other is at this
place minus what we are ahead": that needs a point of the road to be a point of
rating, and at the top it is about half of one.

The others' ratings are off too, and more games do not cure that. Each of the
yardstick's has an error of its own (it chooses its move at a whole depth), so
many ratings and few games each. Those of the version before came from one curve,
so near ones are off alike. And a match won by far says less than it seems, so
each is asked again until it was played from about the right place. The road is
measured only as far as the last level needs: its end would cost more than all
the rest.

About three hours on three cores, one of them for the yardstick's last rating.
With --log every result is kept: stopped, the same command goes on, and a second
time only the arithmetic is done again.
"""
import argparse
import math
import os
import pathlib
import re
import subprocess
from typing import NamedTuple

HERE = pathlib.Path(__file__).parent
LEVELS = HERE / "../cpp/levels.h"
TOP = 60_000
STRAYS, CLEAR = 0.55, 0.7  # places of the road
RUNGS = 41
# Ratings to ask the yardstick for, and how many positions it looks at then. It
# chooses its move at a depth that goes with the rating, and these are enough to
# get there; time would make it weaker on a busy computer.
YARDSTICK = {
    1450: 20_000, 1575: 20_000, 1700: 20_000, 1825: 20_000, 1950: 20_000, 2075: 20_000, 2200: 20_000,
    2325: 30_000, 2450: 30_000, 2575: 50_000, 2700: 80_000, 2800: 200_000, 2900: 300_000, 3000: 750_000,
}  # fmt: skip
BEFORE = range(100, 2901, 100)  # levels of the version before to ask: 3000 and 3100 were carried on there, not measured
JOIN = 1100  # from here up the matches say what a level is, below it people do
WEAKEST = 500  # of the people learnt from: about who is rated 100 where most beginners play
ONE_GAME = 290  # points one game is unsure by; a match of n, this / sqrt(n)
NEAR, FAR = 90, 300  # a match this near to what was aimed at is a good one; one won by more than that is left out
DOUBT = 0.1  # and one between is unsure by this much of what it was won by, however many its games
FLOOR = 1450  # lower, the version before says what a number means
# What the curve may do besides going up a point of rating for a point of the road: bend by so many
# points over such a length. And how much the others' own ratings may be off.
BENDS, LENGTHS, OWN = (60, 120, 200, 300, 450), (250, 350, 500, 700, 1000), (1, 12, 25, 40, 60)


def road(x):
    """The way of playing at x, from 0 (weakest) to 1 (`TOP` positions): rating, care, nodes, whim."""
    rating = 100 + 2400 * min(1.0, x / 0.62)
    care = 40 * (max(0.0, x - 0.3) / 0.55) ** 3
    # Straying costs more the further he looks: past here he strays less and less instead of
    # looking further, and from CLEAR on he is the search and nothing else.
    if x <= STRAYS:
        nodes = 50 * 30_000 ** (max(0.0, x - 0.4) / 0.6)
    elif x <= CLEAR:
        nodes = between([(STRAYS, math.log(1_000)), (CLEAR, math.log(2_400))], x)
    else:
        nodes = between([(CLEAR, math.log(2_400)), (1, math.log(TOP))], x)
    whim = min(1.0, max(0.0, (CLEAR - x) / (CLEAR - STRAYS)))
    return rating, care, round(nodes if x <= STRAYS else math.exp(nodes)), whim


def guess(level):
    """About where on the road a level is: only for the first question."""
    return 0.03 + 0.67 * level / 3100


def games(base, positions, least):
    """How many games to play: a deep search costs more, and there each step is also smoother."""
    return max(least, round(base * min(1, (2_000 / positions) ** 0.6)))


def text(style):
    return f"{style[0]:.0f} {style[1]:.3f} {style[2]} {style[3]:.3f}"


def rows(path):
    """The ways of playing of a levels.h, by level, as they are written there: a version may have had others."""
    found = re.findall(r"\{([\d., ]+)\},  // (\d+)", pathlib.Path(path).read_text())
    return {int(level): numbers.replace(",", "") for numbers, level in found}


def nodes(row):
    return int(row.split()[2])


def between(points, x):
    """Straight lines through `points`, the last ones carried on."""
    i = next((i for i in range(1, len(points) - 1) if x <= points[i][0]), len(points) - 1)
    (x0, y0), (x1, y1) = points[i - 1], points[i]
    return y0 + (y1 - y0) * (x - x0) / (x1 - x0)


class Match(NamedTuple):
    who: str  # "yardstick" or "before"
    rating: int
    place: int
    ahead: int
    games: int


class Log:
    """What was found so far, here and in earlier runs."""

    def __init__(self, path):
        self.path, lines = path, path.read_text().splitlines() if path and path.exists() else []
        self.steps = [line for line in lines if "total" in line]
        found = [re.match(r"(\w+) (\d+): (-?\d+) on the road is ([+-]\d+) in (\d+)", line) for line in lines]
        self.matches = [Match(m[1], *map(int, m.groups()[1:])) for m in found if m]

    def add(self, line):
        print(line, flush=True)
        if self.path:
            with self.path.open("a") as log:
                log.write(line + "\n")


class Road:
    """The number of each place: how far it is from the weakest, counted in games between neighbours."""

    def __init__(self, args, log):
        self.args, self.log, self.points = args, log, [(0.0, 0.0)]  # (number, x)
        for i, line in enumerate(log.steps, 1):
            rating, care, nodes, whim = road(i / (RUNGS - 1))
            if f"rating {rating:4.0f} care {care:6.3f} nodes {nodes:7d} whim {whim:.3f}" not in line:
                raise SystemExit(f"not step {i} of this road: {line}")
            self.climb(line)

    def climb(self, line):
        step = float(re.findall(r"([+-]\d+) ±", line)[0])
        self.points.append((self.end() + max(step, 1.0), len(self.points) / (RUNGS - 1)))  # the road only goes up

    def end(self):
        return self.points[-1][0]

    def longer(self):
        i = len(self.points)
        if i == RUNGS:
            raise SystemExit("3100 is past the end of the road: make it longer")
        low, high = road((i - 1) / (RUNGS - 1)), road(i / (RUNGS - 1))
        # A deep search costs more: fewer games there, where a step is also smoother.
        games = max(self.args.games // 8, round(self.args.games * min(8, (20_000 / high[2]) ** 0.6)))
        command = [f"{self.args.build}/ladder", "styles", str(games), *f"{text(low)} {text(high)}".split()]
        threads = {**os.environ, "THREADS": str(self.args.concurrency)}
        line = subprocess.run(command, check=True, capture_output=True, text=True, env=threads).stdout.strip()
        self.log.add(line)
        self.climb(line)

    def style(self, place):
        while place > self.end():
            self.longer()
        return road(max(0.0, between(self.points, place)))

    def place(self, x):
        while x > self.points[-1][1]:
            self.longer()
        return between([(b, a) for a, b in self.points], x)


class Curve:
    """The smooth curve from place to rating through the matches (a Gaussian process): a point of rating
    for a point of the road, plus a bend, seen through the chance of each match and through what the
    others' ratings are off by. The sizes of the three are those that make these results likeliest."""

    def __init__(self, matches):
        self.points = []
        for m in matches:
            if abs(m.ahead) <= FAR:
                rate = 1 / (1 + 10 ** (-m.ahead / 400))
                chance = ONE_GAME**2 / (m.games * 4 * rate * (1 - rate)) + (DOUBT * m.ahead) ** 2
                self.points.append((m.place, m.rating + m.ahead - m.place, chance, m[:2]))
        self.middle = sum(p[1] for p in self.points) / len(self.points)
        tries = (self.through(bend, length, own) for bend in BENDS for length in LENGTHS for own in OWN)
        _, self.sizes, self.low, self.bent = max(tries, key=lambda t: t[0])

    @staticmethod
    def same(x, z, bend, length):
        u = math.sqrt(5) * abs(x - z) / length
        return bend * bend * (1 + u + u * u / 3) * math.exp(-u) + 1e6

    @staticmethod
    def off(one, other):
        """How much of what two ratings are off by they share. Each of the yardstick's has its own; those
        of the version before came from one curve, so near ones are off alike."""
        if one[0] == other[0] == "before":
            return math.exp(-(((one[1] - other[1]) / 400) ** 2) / 2) if min(one[1], other[1]) >= FLOOR else 0
        return one == other

    def through(self, bend, length, own):
        low, bent, size = [], [], 0.0
        for i, (x, y, chance, other) in enumerate(self.points):
            row = []
            for j, (z, _, _, another) in enumerate(self.points[:i]):
                rest = self.same(x, z, bend, length) + own * own * self.off(other, another)
                row.append((rest - sum(a * b for a, b in zip(row, low[j]))) / low[j][j])
            rest = self.same(x, x, bend, length) + own * own * self.off(other, other) + chance
            row.append(math.sqrt(rest - sum(a * a for a in row)))
            bent.append((y - self.middle - sum(a * b for a, b in zip(row, bent))) / row[-1])
            low.append(row)
            size -= bent[-1] ** 2 / 2 + math.log(row[-1])
        return size, (bend, length, own), low, bent

    def at(self, x):
        """The rating at a place, and how sure it is (19 times in 20)."""
        near = []
        for (z, *_), row in zip(self.points, self.low):
            near.append((self.same(x, z, *self.sizes[:2]) - sum(a * b for a, b in zip(near, row))) / row[-1])
        sure = self.same(x, x, *self.sizes[:2]) - sum(a * a for a in near)
        return x + self.middle + sum(a * b for a, b in zip(near, self.bent)), 1.96 * math.sqrt(max(0.0, sure))

    def place(self, rating):
        low, high = -2000.0, 9000.0
        for _ in range(50):
            middle = (low + high) / 2
            low, high = (middle, high) if self.at(middle)[0] < rating else (low, middle)
        return (low + high) / 2


def ahead(args, style, who, rating, count):
    """Points of `style` above the other. Every game is played to its end: who resigns, or agrees to a draw,
    hides a player who cannot win what is won."""
    if who == "before":
        other = [f"cmd={args.before[0]}", f"option.Style={rows(args.before[1])[rating]}"]
    else:
        other = [f"cmd={args.yardstick}", "option.UCI_LimitStrength=true", f"option.UCI_Elo={rating}", f"nodes={YARDSTICK[rating]}"]
    command = [
        args.fastchess,
        "-engine", f"cmd={args.build}/uci", "name=fryfish", f"option.Style={text(style)}", "-engine", "name=other", *other,
        "-each", "tc=3600", "-rounds", str(count // 2), "-repeat",
        "-concurrency", str(args.concurrency), "-openings", f"file={args.book}", "format=epd", "order=random",
    ]  # fmt: skip
    out = subprocess.run(command, check=True, capture_output=True, text=True).stdout
    rate = float(re.findall(r"Points: [\d.]+ \(([\d.]+) %\)", out)[-1]) / 100
    rate = min(max(rate, 0.5 / count), 1 - 0.5 / count)
    return -400 * math.log10(1 / rate - 1)


def ask(args, log, way, who, rating, level):
    """Plays the other from where the curve puts `level`, until a match shows that it was about there."""
    for _ in range(4):
        if any(m[:2] == (who, rating) and abs(m.ahead - (level - rating)) <= NEAR for m in log.matches):
            return
        place = Curve(log.matches).place(level) if log.matches else way.place(guess(level))
        place = max(0, round(place))
        style = way.style(place)
        count = games(1000, style[2] + (nodes(rows(args.before[1])[rating]) if who == "before" else YARDSTICK[rating]), 120)
        match = Match(who, rating, place, round(ahead(args, style, who, rating, count)), count)
        log.matches.append(match)
        log.add(f"{who} {rating}: {place} on the road is {match.ahead:+d} in {count}")


def main():
    parser = argparse.ArgumentParser()
    for name in ("build", "yardstick", "fastchess", "book"):
        parser.add_argument(name)
    parser.add_argument("--before", nargs=2, required=True, metavar=("UCI", "LEVELS.h"))
    parser.add_argument("--games", type=int, default=400, help="between neighbours on the road")
    parser.add_argument("--concurrency", type=int, default=5)
    parser.add_argument("--log", type=pathlib.Path)
    parser.add_argument("--out", type=pathlib.Path, default=LEVELS)
    args = parser.parse_args()

    log = Log(args.log)
    way = Road(args, log)
    for level in BEFORE:
        ask(args, log, way, "before", level, level)
    for rating in YARDSTICK:
        # The last one from where the last level is, or 3100 would be past every match.
        ask(args, log, way, "yardstick", rating, 3100 if rating == max(YARDSTICK) else rating)

    curve = Curve(log.matches)
    for m in sorted(log.matches, key=lambda m: m.place):
        off = m.rating + m.ahead - curve.at(m.place)[0]
        print(f"  {m.place:5d}  {m.who} {m.rating} {m.ahead:+4d}: {off:+.0f} from the curve" + ("" if abs(m.ahead) <= FAR else ", left out"))
    table, last = [], -math.inf
    for level in range(100, 3101, 100):
        place = curve.place(level)
        if place <= last or place < 0:
            raise SystemExit(f"level {level} is off the road, at {place:.0f}")
        style = way.style(place)
        if level < JOIN:
            rating = between([(100, WEAKEST), (JOIN, way.style(curve.place(JOIN))[0])], level)
            style = (rating, 0, style[2], 1)
        table.append(f"    {{{text(style).replace(' ', ', ')}}},  // {level}\n")
        print(table[-1].rstrip(), "as people" if level < JOIN else f"±{curve.at(place)[1]:.0f}")
        last = place
    args.out.write_text("".join(table))


if __name__ == "__main__":
    main()

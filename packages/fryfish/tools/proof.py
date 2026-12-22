#!/usr/bin/env python3
"""How good, and at what cost, in one table: the same ruler for every version.

    proof.py OUT NAME ENGINE --judge STOCKFISH --openings FENS --boards FENS [--threads 5] [--only PART]

Asks everything of ENGINE (the `uci` in a folder made by build.sh) and prints the
table of all the versions found in OUT, side by side. Every answer is kept there as
soon as it is known: stopped, the same command goes on from where it was. The parts:

    strength   how many positions Stockfish needs to be as strong
    advice     its best move and its score, judged by Stockfish with 4 million positions
    energy     what an answer costs, and a whole game of 40 moves reviewed, on
               the fast and on the slow cores (a Mac only)
    puzzles    the Lichess puzzles of tests/puzzles.csv, by rating

FENS files have a position on each line. The judge runs on this computer only.
"""
import argparse
import json
import math
import pathlib
import re
import subprocess

HERE = pathlib.Path(__file__).parent
BUILD = HERE / "../build"
TESTS = HERE / "../tests"
# Positions of ours, and pairs of games to find how many of Stockfish's they are worth.
STRENGTH = {10_000: 500, 100_000: 200, 600_000: 60}
# Lines, positions: how an app asks.
ASKED = [(1, 400_000), (2, 600_000), (2, 1_000_000), (3, 100_000), (3, 3_000_000)]
JUDGE_POSITIONS = 4_000_000
REVIEW = 80  # half moves


class Known:
    """What was found so far, on disk after every step."""

    def __init__(self, path):
        self.path = path
        self.values = json.loads(path.read_text()) if path.exists() else {}

    def __getitem__(self, key):
        return self.values.get(key)

    def __setitem__(self, key, value):
        self.values[key] = value
        new = self.path.with_suffix(".new")
        new.write_text(json.dumps(self.values, indent=1))
        new.replace(self.path)


def run(*command):
    done = subprocess.run([str(c) for c in command], capture_output=True, text=True)
    if not done.stdout:
        raise SystemExit(f"{command[0]} said nothing\n{done.stderr[-2000:]}")
    return done.stdout


def even(rounds):
    """Where the two are as strong as each other, and how sure it is: a curve
    through every round (positions of the judge, points, games)."""
    middle = sum(math.log2(n) for n, _, _ in rounds) / len(rounds)
    at, slope = middle, 0.45  # of the logarithm of the odds, for each doubling
    for _ in range(200):
        g0 = g1 = 0.0
        h00 = h01 = h11 = 1e-9
        g1 -= (slope - 0.45) / 0.15**2  # what a doubling is worth is known roughly
        h11 += 1 / 0.15**2
        for n, points, games in rounds:
            x = at - math.log2(n)
            rate = 1 / (1 + math.exp(-slope * x))
            weight = games * rate * (1 - rate)
            g0 += (points - games * rate) * slope
            g1 += (points - games * rate) * x
            h00 += weight * slope * slope
            h01 += weight * slope * x
            h11 += weight * x * x
        det = h00 * h11 - h01 * h01
        at += max(-1, min(1, (h11 * g0 - h01 * g1) / det))
        slope = max(0.15, slope + max(-0.1, min(0.1, (h00 * g1 - h01 * g0) / det)))
    # Draws make a game say more than a coin does.
    return 2**at, 1.96 * math.sqrt(h11 / det) * 0.8


def strength(args, known):
    guess = 0.4
    for ours, pairs in STRENGTH.items():
        rounds = known[f"rounds {ours}"] or []
        while sum(games for _, _, games in rounds) < 2 * pairs:
            theirs = round(even(rounds)[0] if rounds else ours * guess)
            batch = max(10, pairs // 5)
            out = run(BUILD / "duel", args.engine, args.judge, args.openings, f"nodes={ours}", f"oldnodes={theirs}", f"games={2 * batch}", f"skip={sum(g for _, _, g in rounds) // 2 + ours // 100}", f"threads={args.threads}", "sure=1000")
            won, drawn, lost = map(int, re.findall(r"\+(\d+) =(\d+) -(\d+)", out)[-1])
            rounds.append([theirs, won + drawn / 2, won + drawn + lost])
            known[f"rounds {ours}"] = rounds
            print(f"{ours} against {theirs}: +{won} ={drawn} -{lost}", flush=True)
        theirs, doubt = even(rounds)
        guess = theirs / ours
        known[f"strength {ours}"] = [round(theirs), round(theirs * 2**-doubt), round(theirs * 2**doubt)]


def advice(args, known):
    judged = args.out / "judged.txt"
    files = []
    for lines, positions in ASKED:
        files.append(args.out / f"{args.name}-{lines}x{positions}.txt")
        if not files[-1].exists():
            print(run(BUILD / "exam", "ask", files[-1], args.boards, args.engine, lines, positions, 0, args.threads).strip(), flush=True)
    subprocess.run([BUILD / "exam", "judge", judged, args.judge, str(JUDGE_POSITIONS), str(args.threads), "advice", *files], check=True)
    for (lines, positions), line in zip(ASKED, run(BUILD / "exam", "tell", judged, "advice", *files).splitlines()[1:]):
        asked, nodes, lost, five, ten, bar, close = map(float, re.findall(r"[\d.]+", line.split(".txt", 1)[1])[:7])
        exact, mates = map(int, re.findall(r"(\d+)/(\d+)", line)[0])
        known[f"advice {lines}x{positions}"] = dict(asked=asked, nodes=nodes, lost=lost, five=five, ten=ten, bar=bar, close=close, exact=exact, mates=mates)


def energy(args, known):
    for cores, before in (("fast", []), ("slow", ["taskpolicy", "-b"])):
        out = run(*before, BUILD / "energy", args.engine, TESTS / "questions.txt", 3)
        kinds = {}
        for line in out.splitlines()[1:]:
            name, _, positions, ms, millijoules, *_, = line.replace("|", " ").split()
            on_fast = line.split("|")[1].split()[0]
            kinds[name] = [float(positions), float(ms), float(on_fast if cores == "fast" else millijoules)]
        known[f"energy {cores}"] = kinds


def puzzles(args, known):
    out = run(args.engine.parent / "puzzles", TESTS / "puzzles.csv", 60000, 0, args.threads)
    known["puzzles"] = {rating: [int(good), int(tried)] for rating, good, tried in re.findall(r"^ *(\d+)  (\d+) of (\d+)", out, re.M)}


def table(out):
    versions = [(path.stem, Known(path)) for path in sorted(out.glob("*.json"), key=lambda p: p.stat().st_mtime)]
    rows = []

    def row(what, value):
        cells = []
        for _, known in versions:
            try:
                cells.append(value(known))
            except (TypeError, KeyError):
                cells.append("")
        rows.append(f"| {what} | {' | '.join(cells)} |")

    for ours in STRENGTH:
        row(f"Positions Stockfish needs to match our {ours:,}", lambda k: "{:,} ({:,} to {:,})".format(*k[f"strength {ours}"]))
    for lines, positions in ASKED:
        what, key = f"{lines} line{'s' * (lines > 1)}, {positions:,}", f"advice {lines}x{positions}"
        row(f"{what}: advice over 5% / 10% worse, average", lambda k: "{five:.2f}% / {ten:.2f}%, {lost:.3f}".format(**k[key]))
        row(f"{what}: bar, average distance, within 10", lambda k: "{bar:.2f}, {close:.1f}%".format(**k[key]))
    kinds = dict.fromkeys(name for _, k in versions for name in (k["energy fast"] or {}))
    for name in kinds:
        row(f"{name}: positions, ms, mJ", lambda k: "{:,.0f}, {:.0f}, {:.0f}".format(*k["energy fast"][name]))
    for cores in ("fast", "slow"):

        def game(k):
            reviews = [v for name, v in k[f"energy {cores}"].items() if name.startswith("review")]
            return "{:.0f} J, {:.0f} s".format(*(REVIEW * sum(v[i] for v in reviews) / len(reviews) / 1000 for i in (2, 1)))

        row(f"A game of 40 moves reviewed, {cores} cores", game)
    for rating in dict.fromkeys(r for _, k in versions for r in (k["puzzles"] or {})):
        row(f"Puzzles from {rating}", lambda k: "{:.1f}%".format(100 * k["puzzles"][rating][0] / k["puzzles"][rating][1]))
    head = [name for name, _ in versions]
    print("\n".join([f"| | {' | '.join(head)} |", "| --- " * (len(head) + 1) + "|", *rows]))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("out", type=pathlib.Path)
    parser.add_argument("name", nargs="?")
    parser.add_argument("engine", nargs="?", type=pathlib.Path)
    for name in ("judge", "openings", "boards"):
        parser.add_argument(f"--{name}")
    parser.add_argument("--threads", type=int, default=5)
    parts = dict(energy=energy, puzzles=puzzles, advice=advice, strength=strength)
    parser.add_argument("--only", choices=parts)
    args = parser.parse_args()
    if args.engine:
        args.out.mkdir(parents=True, exist_ok=True)
        known = Known(args.out / f"{args.name}.json")
        for name, part in parts.items():
            if args.only in (None, name):
                part(args, known)
    table(args.out)


if __name__ == "__main__":
    main()

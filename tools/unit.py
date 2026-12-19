#!/usr/bin/env python3
"""Which score wins half of the games, by men on the board: the numbers in
`centipawns` (core/search.cpp). Run it when the network changes.

    out/selfplay games.bin 600000 8 5000
    ./unit.py games.bin
"""
import math
import struct
import sys

LIMIT = 600  # beyond it, scores say "won" and no more


def samples(path):
    """(men, score, won) of both sides. The layout is sample.h."""
    data = open(path, "rb").read()
    for at in range(0, len(data) - 31, 32):
        (occupied,) = struct.unpack_from("<Q", data, at)
        (score,) = struct.unpack_from("<h", data, at + 24)
        result = data[at + 26]
        men = bin(occupied).count("1")
        yield men, score, result == 2
        yield men, -score, result == 0


def wins_half(rows):
    """The middle of a logistic curve through wins by score (Newton's method)."""
    bins = {}
    for _, score, won in rows:
        if abs(score) <= LIMIT:
            count = bins.setdefault(score // 10 * 10 + 5, [0, 0])
            count[0] += 1
            count[1] += won
    slope, start = 1 / 60, -100 / 60
    for _ in range(60):
        g0 = g1 = h00 = h01 = h11 = 0.0
        for score, (games, won) in bins.items():
            p = 1 / (1 + math.exp(-max(-30, min(30, slope * score + start))))
            miss, weight = won - games * p, games * p * (1 - p)
            g0 += miss * score
            g1 += miss
            h00 += weight * score * score
            h01 += weight * score
            h11 += weight
        det = h00 * h11 - h01 * h01
        slope += (h11 * g0 - h01 * g1) / det
        start += (h00 * g1 - h01 * g0) / det
    return -start / slope


rows = list(samples(sys.argv[1]))
for men in (14, 18, 22, 26, 30):
    near = [row for row in rows if men - 2 <= row[0] < men + (3 if men == 30 else 2)]
    print(f"{men} men: {wins_half(near):.0f}  ({len(near) // 2} positions)")

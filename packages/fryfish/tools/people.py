#!/usr/bin/env python3
"""Teaches a small network which move a person of a given rating plays.

    people.py learn DATA OUT.npz [--channels 32] [--blocks 3] [--steps 12000]
    people.py judge DATA OUT.npz
    people.py pack OUT.npz FILE     for `People` in cpp/people.h

DATA is what tools/people.cpp wrote (DATA.boards, DATA.moves). One game in 50
is never learnt from: `judge` asks about those. Needs mlx and numpy.
"""
import argparse, math, sys, time
import numpy as np
import mlx.core as mx
import mlx.nn as nn
import mlx.optimizers as optim
from mlx.utils import tree_flatten, tree_unflatten

PLANES, KNOTS, LOWEST, STEP = 28, 11, 500, 200  # ratings 500, 700 … 2500
MOST = 127 / 64  # a weight in eight bits
LOSS_AT = np.array([0, 2, 5, 9, 15, 25, 40, 70, 120, 255], np.float32)  # tens of centipawns
SEEN = np.dtype([("planes", "<u8", PLANES), ("moves", "<u8"), ("rating", "<u2"), ("count", "<u2"), ("played", "<u2"), ("ply", "<u2"), ("game", "<u4"), ("zero", "<u4")])
LEGAL = np.dtype([("move", "<u2"), ("exchange", "u1"), ("danger", "u1"), ("check", "u1"), ("loss", "u1")])


def spread(at, x):
    """Each x as weights on the two knots around it."""
    x = np.clip(x, at[0], at[-1])
    hi = np.clip(np.searchsorted(at, x, side="right"), 1, len(at) - 1)
    t = (x - at[hi - 1]) / (at[hi] - at[hi - 1])
    out = np.zeros(x.shape + (len(at),), np.float32)
    np.put_along_axis(out, (hi - 1)[..., None], (1 - t)[..., None].astype(np.float32), -1)
    np.put_along_axis(out, hi[..., None], t[..., None].astype(np.float32), -1)
    return out


class Data:
    def __init__(self, path):
        self.boards = np.memmap(path + ".boards", SEEN, "r")
        self.moves = np.memmap(path + ".moves", LEGAL, "r")

    def pages(self, index, size=10000):
        """The boards of some pages of the file with their moves, all in memory: read one by one, disks take for ever."""
        boards, moves, at = [], [], 0
        for i in index:
            b = np.array(self.boards[i * size:(i + 1) * size])
            # Games are written many at a time, and their moves in the same order.
            low, high = int(b["moves"].min()), int((b["moves"] + b["count"]).max())
            m = np.array(self.moves[low:high])
            b["moves"] = b["moves"] - low + at
            at += len(m)
            boards.append(b), moves.append(m)
        part = object.__new__(Data)
        part.boards, part.moves = np.concatenate(boards), np.concatenate(moves)
        return part

    def half(self, held):
        return np.flatnonzero((self.boards["game"] % 50 == 0) == held)

    def batch(self, index):
        b = self.boards[index]
        n = int(b["count"].max())
        at = b["moves"].astype(np.int64)[:, None] + np.arange(n)
        there = np.arange(n) < b["count"][:, None]
        m = self.moves[np.where(there, at, b["moves"].astype(np.int64)[:, None])]
        planes = np.unpackbits(b["planes"].view(np.uint8).reshape(len(b), PLANES, 8), axis=-1, bitorder="little")
        knots = LOWEST + STEP * np.arange(KNOTS)
        return dict(
            x=mx.array(planes.reshape(len(b), PLANES, 8, 8).transpose(0, 2, 3, 1)),
            who=mx.array(spread(knots, b["rating"].astype(np.float32))),
            start=mx.array((m["move"] & 63).astype(np.int32)), to=mx.array((m["move"] >> 6 & 63).astype(np.int32)),
            becomes=mx.array((m["move"] >> 12).astype(np.int32)),
            exchange=mx.array(m["exchange"].astype(np.int32)), danger=mx.array(m["danger"].astype(np.int32)),
            check=mx.array(m["check"].astype(np.int32)), loss=mx.array(spread(LOSS_AT, m["loss"].astype(np.float32))),
            there=mx.array(there), played=mx.array(b["played"].astype(np.int32)),
        ), b, m


class People(nn.Module):
    def __init__(self, channels=32, blocks=3, width=16):
        super().__init__()
        self.enter = nn.Conv2d(PLANES, channels, 3, padding=1)
        self.blocks = [[nn.Conv2d(channels, channels, 3, padding=1), nn.Conv2d(channels, channels, 3, padding=1)] for _ in range(blocks)]
        # Who is playing: a bias for every layer, by rating.
        self.who = mx.zeros((1 + 2 * blocks, KNOTS, channels))
        self.start = nn.Linear(channels, width + 1)
        self.to = nn.Linear(channels, width + 1)
        self.places = mx.zeros((64, channels))
        self.exchange, self.danger = mx.zeros((KNOTS, 9)), mx.zeros((KNOTS, 6))
        self.check, self.loss = mx.zeros((KNOTS, 3)), mx.zeros((KNOTS, len(LOSS_AT)))
        self.becomes = mx.zeros((KNOTS, 5))

    def __call__(self, b):
        who = b["who"]
        bias = lambda i: (who @ self.who[i])[:, None, None, :]
        relu = lambda v: mx.clip(v, 0, 4)
        x = relu(self.enter(b["x"].astype(mx.float32)) + bias(0) + self.places.reshape(8, 8, -1))
        for i, (first, second) in enumerate(self.blocks):
            x = relu(x + second(relu(first(x) + bias(1 + 2 * i))) + bias(2 + 2 * i))
        x = x.reshape(x.shape[0], 64, -1)
        s = mx.take_along_axis(self.start(x), b["start"][..., None], 1)
        t = mx.take_along_axis(self.to(x), b["to"][..., None], 1)
        out = (s[..., :-1] * t[..., :-1]).sum(-1) * 0.25 + s[..., -1] + t[..., -1]
        rows = mx.arange(x.shape[0])[:, None]
        for name in ("exchange", "danger", "check", "becomes"):
            out = out + (who @ getattr(self, name))[rows, b[name]]
        out = out + (b["loss"] * (who @ self.loss)[:, None, :]).sum(-1)
        return mx.where(b["there"], out, -1e9)


def shape(path):
    d = dict(mx.load(path))
    c = d["enter.weight"].shape[0]
    n = len([k for k in d if k.startswith("blocks") and k.endswith("0.weight")])
    model = People(c, n, d["start.weight"].shape[0] - 1)
    model.update(tree_unflatten(list(d.items())))
    return model


def judge(model, data, most=200000):
    pages = np.random.default_rng(0).permutation(max(1, len(data.boards) // 10000))[:200]
    data = data.pages(pages)
    index = data.half(True)[:most]
    sums = np.zeros((KNOTS, 4))
    for i in range(0, len(index), 4096):
        b, boards, _ = data.batch(index[i:i + 4096])
        out = model(b)
        lp = mx.take_along_axis(out - mx.logsumexp(out, -1, keepdims=True), b["played"][:, None], 1)[:, 0]
        rank = (out > mx.take_along_axis(out, b["played"][:, None], 1)).sum(-1)
        lp, rank = np.array(lp), np.array(rank)
        k = np.minimum((boards["rating"].astype(int) - 400) // 200, KNOTS - 1)
        for col, v in enumerate((np.ones_like(lp), -lp, rank == 0, rank < 3)):
            np.add.at(sums[:, col], k, v)
    return sums


def show(sums):
    for k, (n, l, a, c) in enumerate(sums):
        if n: print(f"{400 + 200 * k:5d}  surprise {l / n:.3f}  same move {100 * a / n:.1f}%  in his first three {100 * c / n:.1f}%")
    n, l, a, c = sums.sum(0)
    print(f"  all  surprise {l / n:.3f}  same move {100 * a / n:.1f}%  in his first three {100 * c / n:.1f}%", flush=True)


def pack(model, path):
    """The numbers as `People` in people.h holds them."""
    d = {k: np.array(v) for k, v in tree_flatten(model.parameters())}
    out = []
    def put(v, one, kind):
        v = np.rint(v * one)
        most = np.iinfo(kind).max
        if abs(v).max() > most: print("cut:", kind.__name__, abs(v).max())
        out.append(np.clip(v, -most, most).astype(kind).tobytes())
    n = 2 * len([k for k in d if k.startswith("blocks") and k.endswith(".0.weight")])
    layers = [f"blocks.{i // 2}.{i % 2}" for i in range(n)]
    for k in ["enter"] + layers: put(d[k + ".weight"].reshape(len(d[k + ".weight"]), 9, -1), 64, np.int8)
    for k in ("start", "to"): put(d[k + ".weight"], 64, np.int8)
    put(np.stack([d[k + ".bias"] for k in ["enter"] + layers]), 2048, np.int16)
    # Their last one is the same for every move, so it says nothing, and training lets it drift out of 16 bits.
    for k in ("start", "to"): put(np.append(d[k + ".bias"][:-1], 0), 2048, np.int16)
    put(d["places"], 2048, np.int16), put(d["who"], 2048, np.int16)
    for k in ("exchange", "danger", "check", "loss", "becomes"): put(d[k], 1024, np.int16)
    raw = b"".join(out)
    open(path, "wb").write(raw)
    print(len(raw), "bytes")


def main():
    a = argparse.ArgumentParser()
    a.add_argument("what", choices=["learn", "judge", "pack"]); a.add_argument("data"); a.add_argument("out")
    for name, v in (("channels", 32), ("blocks", 3), ("width", 16), ("steps", 12000), ("batch", 2048)): a.add_argument("--" + name, type=int, default=v)
    a.add_argument("--rate", type=float, default=2e-3)
    a = a.parse_args()
    if a.what == "pack": return pack(shape(a.data), a.out)
    data = Data(a.data)
    if a.what == "judge": return show(judge(shape(a.out), data))
    model = People(a.channels, a.blocks, a.width)
    print(sum(v.size for _, v in tree_flatten(model.parameters())), "numbers,", len(data.boards), "boards", flush=True)
    warm = 200
    rate = lambda s: a.rate * mx.minimum((s + 1) / warm, 0.5 * (1 + mx.cos(math.pi * mx.minimum(s / a.steps, 1))) + 0.01)
    opt = optim.AdamW(rate, weight_decay=1e-2)

    def cost(m, b):
        return nn.losses.cross_entropy(m(b), b["played"], reduction="mean")

    both = nn.value_and_grad(model, cost)
    def step(b):
        l, g = both(model, b)
        opt.update(model, g)
        # What fits eight bits when it is packed.
        model.update(tree_unflatten([(k, mx.clip(v, -MOST, MOST)) for k, v in tree_flatten(model.parameters()) if k.endswith("weight")]))
        return l
    state = [model.state, opt.state]
    rng, t0, mean = np.random.default_rng(1), time.time(), None
    from concurrent.futures import ThreadPoolExecutor
    pool, reader = ThreadPoolExecutor(3), ThreadPoolExecutor(1)
    many = len(data.boards) // 10000
    def chapter():
        while True:
            order = rng.permutation(many)
            for i in range(0, many, 40): yield order[i:i + 40]
    pages = chapter()
    coming, after = [], reader.submit(data.pages, next(pages))
    def ask():
        nonlocal part, left, after
        if len(left) < a.batch:
            part = after.result()
            left = rng.permutation(part.half(False))
            after = reader.submit(data.pages, next(pages))
        now, left = left[:a.batch], left[a.batch:]
        return pool.submit(part.batch, now)
    part, left = None, np.zeros(0, int)
    coming = [ask() for _ in range(6)]
    for s in range(a.steps):
        b = coming.pop(0).result()[0]
        coming.append(ask())
        l = step(b)
        mx.eval(l, state)
        mean = l.item() if mean is None else mean * 0.99 + 0.01 * l.item()
        if (s + 1) % 1000 == 0:
            print(f"{s + 1}  {mean:.4f}  {time.time() - t0:.0f} s", flush=True)
            mx.save_safetensors(a.out, dict(tree_flatten(model.parameters()))) if a.out.endswith("safetensors") else mx.savez(a.out, **dict(tree_flatten(model.parameters())))
    show(judge(model, data))


main()

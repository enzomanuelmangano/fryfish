#!/usr/bin/env python3
"""Trains the network of network.h on the GPU of a Mac, a million boards a second.

    train.py OUT BOARDS... [--million 6000] [--shares 1 2 ...] [--start OUT.npz] [--rate 5e-4]

OUT.npz has the weights as they are learnt, OUT.net as the engine holds them
(embed.py, FRYFISH_NETWORK). BOARDS are files of 32-byte boards (sample.h).
Needs `build.sh ../build` and `pip install mlx numpy`.
"""
import argparse
import ctypes
import math
import pathlib
import time

import mlx.core as mx
import numpy as np

HIDDEN, BUCKETS, KINGS = 512, 8, 4  # as in network.h, and so are these
QA, QB, SCALE = 181, 512, 205
INPUTS, MEN, BATCH, HELD = KINGS * 768, 32, 16384, 1 << 19

parser = argparse.ArgumentParser()
parser.add_argument("out")
parser.add_argument("boards", nargs="+")
parser.add_argument("--million", type=float, default=6000, help="boards to look at, in all")
parser.add_argument("--shares", type=float, nargs="*", help="how much of each file, or as much as it has")
parser.add_argument("--start", help="go on from these weights")
parser.add_argument("--rate", type=float, default=1e-3, help="of learning, at the start")
parser.add_argument("--result", type=float, default=0, help="how much of the target is how the game ended")
parser.add_argument("--whole", type=float, default=0.85, help="from this part of the way on, with the weights rounded")
parser.add_argument("--every", type=float, default=250, help="millions of boards between two looks")
parser.add_argument("--threads", type=int, default=4)
o = parser.parse_args()

lib = ctypes.CDLL(str(pathlib.Path(__file__).resolve().parent / "../build/loader.so"))
u8, u16, u32, i16 = (np.ctypeslib.ndpointer(t, flags="C") for t in (np.uint8, np.uint16, np.uint32, np.int16))
lib.loader_open.restype = ctypes.c_void_p
lib.loader_open.argtypes = [ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(ctypes.c_double), ctypes.c_int, ctypes.c_size_t, ctypes.c_int, ctypes.c_uint64]
lib.loader_next.argtypes = [ctypes.c_void_p, u16, u16, u32, u8, i16, u8]
lib.loader_held.argtypes = [ctypes.c_void_p, ctypes.c_size_t, u16, u8, i16, u8]
shares = np.array(o.shares or [pathlib.Path(p).stat().st_size for p in o.boards], float)
assert len(shares) == len(o.boards), "one share for each file"
shares /= shares.sum()
files = len(o.boards)
loader = lib.loader_open((ctypes.c_char_p * files)(*[p.encode() for p in o.boards]), (ctypes.c_double * files)(*shares), files, BATCH, o.threads, 1)
assert loader, "cannot read the boards"

# The first layer by hand: of its 3,072 rows a board reads about thirty, so only those
# are added up on the way in, and only those hear of the error on the way back.
UP = 256  # what comes back goes through 16 bits this much bigger, so nothing is lost
kernel = mx.fast.metal_kernel
_sums = kernel(name="sums", input_names=["index", "rows", "bias"], output_names=["sums", "squares"], source="""
    const uint h = thread_position_in_grid.x, view = thread_position_in_grid.y, Q = HIDDEN / 4;
    const device float4* w = (const device float4*)rows;
    float4 s = ((const device float4*)bias)[h];
    for (int k = 0; k < MEN; k++) {
      const uint row = index[view * MEN + k];
      if (row == INPUTS) break;
      s += w[row * Q + h];
    }
    ((device half4*)sums)[view * Q + h] = half4(s);
    const float4 c = clamp(s, 0.0f, 1.0f);
    ((device float4*)squares)[view * Q + h] = c * c;
""")
_back = kernel(name="back", input_names=["sums", "slope"], output_names=["out"], source="""
    const uint h = thread_position_in_grid.x, view = thread_position_in_grid.y, Q = HIDDEN / 4;
    const float4 s = float4(((const device half4*)sums)[view * Q + h]);
    const float4 d = ((const device float4*)slope)[view * Q + h] * UP * 2.0f * s;
    ((device half4*)out)[view * Q + h] = half4(select(float4(0), d, s > 0.0f && s < 1.0f));
""")
_gather = kernel(name="gather", input_names=["views", "start", "slope"], output_names=["out"], source="""
    const uint h = thread_position_in_grid.x, row = thread_position_in_grid.y, Q = HIDDEN / 4;
    float4 s = 0;
    for (uint i = start[row]; i < start[row + 1]; i++) s += float4(((const device half4*)slope)[uint(views[i]) * Q + h]);
    ((device float4*)out)[row * Q + h] = s;
""")
names = [("HIDDEN", HIDDEN), ("MEN", MEN), ("INPUTS", INPUTS), ("UP", UP)]


def first(w, index):
    """The sums of each point of view, and their squares: a board's two together."""
    n, grid = index.shape[0], (HIDDEN // 4, index.shape[0], 1)
    return _sums(inputs=[index, w["features"], w["bias"]], template=names, grid=grid, threadgroup=(HIDDEN // 4, 4, 1),
                 output_shapes=[(n, HIDDEN), (n // 2, 2 * HIDDEN)], output_dtypes=[mx.float16, mx.float32])


def first_back(sums, slope, views, start):
    n = sums.shape[0]
    s = _back(inputs=[sums, slope], template=names, grid=(HIDDEN // 4, n, 1), threadgroup=(HIDDEN // 4, 4, 1),
              output_shapes=[(n, HIDDEN)], output_dtypes=[mx.float16])[0]
    rows = _gather(inputs=[views, start, s], template=names, grid=(HIDDEN // 4, INPUTS, 1), threadgroup=(HIDDEN // 4, 1, 1),
                   output_shapes=[(INPUTS, HIDDEN)], output_dtypes=[mx.float32])[0]
    return rows / UP, s.astype(mx.float32).sum(axis=0) / UP


def last(squares, out, bias, bucket):
    return mx.take_along_axis(squares @ out + bias, bucket[:, None], axis=1)[:, 0]


def loss_of(squares, out, bias, bucket, target):
    return mx.mean(mx.abs(mx.sigmoid(last(squares, out, bias, bucket)) - target) ** 2.5)


def rounded(w):
    return {k: mx.round(x * s) / s for k, x in w.items() for s in [QA if k in ("features", "bias") else QB]}


mx.random.seed(1)
if o.start:
    w = dict(mx.load(o.start))
else:
    w = dict(features=mx.random.uniform(-0.1, 0.1, (INPUTS, HIDDEN)), bias=mx.full((HIDDEN,), 0.1), outb=mx.zeros((BUCKETS,)),
             out=mx.repeat(mx.random.uniform(-1, 1, (2 * HIDDEN, 1)) / math.sqrt(2 * HIDDEN), BUCKETS, axis=1))
speed, size = {k: mx.zeros_like(x) for k, x in w.items()}, {k: mx.zeros_like(x) for k, x in w.items()}
state = [w, speed, size]
slopes = mx.value_and_grad(loss_of, argnums=(0, 1, 2))


def step(whole, index, views, start, bucket, target, rate, c1, c2):
    w, speed, size = state
    # Rounded, the slope is that of the rounded weights, and the step is made by the fine ones.
    q = rounded(w) if whole else w
    sums, squares = first(q, index)
    loss, (back, out, outb) = slopes(squares, q["out"], q["outb"], bucket, target)
    features, bias = first_back(sums, back * BATCH, views, start)
    for k, g in dict(features=features / BATCH, bias=bias / BATCH, out=out, outb=outb).items():
        speed[k] = 0.9 * speed[k] + 0.1 * g
        size[k] = 0.999 * size[k] + 0.001 * g * g
        x = w[k] * (1 - 0.01 * rate) - rate * (speed[k] / c1) / (mx.sqrt(size[k] / c2) + 1e-8)
        w[k] = x if k == "outb" else mx.clip(x, -127 / 64, 127 / 64)
    return loss


steps = [mx.compile(lambda *a, whole=whole: step(whole, *a), inputs=state, outputs=state) for whole in (False, True)]


def target_of(score, result):
    chance = 1 / (1 + np.exp(-score.astype(np.float32) / SCALE))
    return (1 - o.result) * chance + o.result * result.astype(np.float32) / 2


def arrays(n):
    return np.empty((2 * n, MEN), np.uint16), np.empty(n, np.uint8), np.empty(n, np.int16), np.empty(n, np.uint8)


held, held_buckets, held_scores, held_results = arrays(HELD)
lib.loader_held(loader, HELD, held, held_buckets, held_scores, held_results)
held_targets = target_of(held_scores, held_results)


def off_by(w):
    """Points of winning chance, on boards it has never seen."""
    total = 0
    for i in range(0, HELD, BATCH):
        said = last(first(w, mx.array(held[2 * i : 2 * (i + BATCH)]))[1], w["out"], w["outb"], mx.array(held_buckets[i : i + BATCH].astype(np.uint32)))
        total += mx.abs(mx.sigmoid(said) - mx.array(held_targets[i : i + BATCH])).sum().item()
    return 100 * total / HELD


def save():
    mx.savez(o.out + ".npz", **w)
    a = {k: np.array(x) for k, x in w.items()}
    with open(o.out + ".net", "wb") as f:
        for x, s in ((a["features"], QA), (a["bias"], QA), (a["out"].T, QB), (a["outb"], QB)):
            f.write(np.clip(np.rint(x * s), -32767, 32767).astype("<i2").tobytes())
        f.write(b"\0" * (-f.tell() % 64))


index, buckets, scores, results = arrays(BATCH)
views, start = np.empty(2 * BATCH * MEN, np.uint16), np.empty(INPUTS + 1, np.uint32)
count, every, since = int(o.million * 1e6 / BATCH), int(o.every * 1e6 / BATCH), time.time()
for n in range(1, count + 1):
    lib.loader_next(loader, index, views, start, buckets, scores, results)
    way = n / count
    rate = 5e-6 + (o.rate - 5e-6) * 0.5 * (1 + math.cos(way * math.pi))
    loss = steps[way > o.whole](*map(mx.array, (index, views, start, buckets.astype(np.uint32), target_of(scores, results), rate, 1 - 0.9**n, 1 - 0.999**n)))
    mx.async_eval(loss, state)
    if n % 4 == 0:
        loss.item()  # never far ahead of the GPU
    if n % every == 0 or n == count:
        mx.eval(state)
        print(f"{n * BATCH / 1e6:.0f}M  off by {off_by(w):.3f}, rounded {off_by(rounded(w)):.3f}  rate {rate:.1e}  {n * BATCH / (time.time() - since) / 1e6:.2f}M/s", flush=True)
        save()

"""Estimate how the right camera sits relative to the left one, from one stereo picture. A stand-in for a real calibration.

It lines up the rows. It cannot measure the sideways angle well, so distances stay approximate.
Usage: python scripts/align.py <raw.bin> <calibration.json out>       SPDX-License-Identifier: Apache-2.0
"""
import json
import sys
import numpy as np

W, H, F, CX, CY, K1, K2 = 1280, 720, 700.0, 640.0, 360.0, -0.17, 0.026
raw = np.fromfile(sys.argv[1], np.uint8).reshape(H, 2 * W).astype(float)
L, R = np.log1p(raw[:, :W]), np.log1p(raw[:, W:])                       # log helps dark pictures


def blur(a, n):
    for ax in (0, 1):
        c = np.cumsum(np.pad(a, [(n + 1, n) if k == ax else (0, 0) for k in (0, 1)], mode="edge"), ax)
        a = (np.take(c, range(2 * n + 1, c.shape[ax]), ax) - np.take(c, range(0, c.shape[ax] - 2 * n - 1), ax)) / (2 * n + 1)
    return a


L, R = blur(L, 1), blur(R, 1)
gy, gx = np.gradient(L); score = np.minimum(blur(gx * gx, 5), blur(gy * gy, 5))
pts = []
for y in range(30, H - 30, 20):
    for x in range(150, W - 30, 20):
        b = score[y - 10:y + 10, x - 10:x + 10]; j = np.unravel_index(b.argmax(), b.shape); pts.append((b.max(), x - 10 + j[1], y - 10 + j[0]))
pts = sorted(pts, reverse=True)[:900]; N, DX, DY = 10, 140, 28
found = []
for _, x, y in pts:
    if not (N + DY < y < H - N - DY - 1 and N + DX < x < W - N - 1): continue
    p = L[y - N:y + N + 1, x - N:x + N + 1]; p = p - p.mean(); e = np.sqrt((p * p).sum())
    area = R[y - DY - N:y + DY + N + 1, x - DX - N:x + 10 + N + 1] if x + 10 + N < W else None
    if area is None: continue
    w = np.lib.stride_tricks.sliding_window_view(area, p.shape); m = w.mean((2, 3), keepdims=True)
    c = np.einsum("ijkl,kl->ij", w, p) / (e * np.sqrt(((w - m) ** 2).sum((2, 3))) + 1e-9)
    i, j = np.unravel_index(c.argmax(), c.shape); top = c[i, j]
    if not (0 < i < c.shape[0] - 1 and 0 < j < c.shape[1] - 1): continue
    c[max(0, i - 4):i + 5, max(0, j - 4):j + 5] = -1
    if top < 0.9 or c.max() > top - 0.03: continue
    found.append((x, y, x - DX + j, y - DY + i))
q = np.array(found, float); print(len(q), "matched points")


def ray(x, y, f=F, cx=CX, cy=CY):
    X, Y = (x - cx) / f, (y - cy) / f; u, v = X, Y
    for _ in range(10):
        r = u * u + v * v; s = 1 + K1 * r + K2 * r * r; u, v = X / s, Y / s
    return u, v


def rows(p):                                                           # vertical mismatch in pixels after correcting by p
    ul, vl = ray(q[:, 0], q[:, 1]); ur, vr = ray(q[:, 2], q[:, 3], F * (1 + p[2]), CX, CY + p[3])
    a, c = p[0], p[1]                                                  # tilt and roll of the right camera
    y = vr - a - c * ur - a * vr * vr; return (y - vl) * F


p, keep = np.zeros(4), np.ones(len(q), bool)
for _ in range(25):
    e = rows(p); s = max(1.5, 2.5 * np.median(abs(e[keep]))); keep = abs(e - np.median(e)) < 4 * s if _ < 3 else abs(e) < s
    J = np.stack([(rows(p + d) - e) / 1e-4 for d in np.eye(4) * 1e-4], 1)
    A = J[keep]; prior = np.diag([0, 0, 1e4, 1e-2]); p = p - np.linalg.solve(A.T @ A + prior, A.T @ e[keep] + prior @ p)
e = rows(p); print("rows off by", round(float(np.median(abs(rows(np.zeros(4))))), 2), "px before,", round(float(np.median(abs(e[keep]))), 2), "px after, using", int(keep.sum()), "points;", p)
cam = lambda f, cy: dict(fx=f, fy=f, cx=CX, cy=cy, k1=K1, k2=K2, p1=0, p2=0, k3=0)
ul = ray(q[keep, 0], q[keep, 1])[0] - ray(q[keep, 2], q[keep, 3])[0]; print("disparity", np.percentile(ul * F, [1, 25, 50, 75, 99]).round(1))
json.dump(dict(source="estimated from a picture, distances approximate", left=cam(F, CY), right=cam(F * (1 + p[2]), CY + p[3]), r=[float(p[0]), 0, float(-p[1])], t=[120, 0, 0]), open(sys.argv[2], "w"), indent=1)

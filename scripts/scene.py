"""Make a stereo test pair with exactly known disparities: a room with boxes and balls, seen by two imperfect cameras.

The raw pictures have lens distortion and small mounting errors, like a real camera. The lens map undoes both.
Usage: python scripts/scene.py <width> <height> <output dir> [noise]     SPDX-License-Identifier: Apache-2.0
"""
import pathlib
import sys
import numpy as np

W, H = int(sys.argv[1]), int(sys.argv[2])
out = pathlib.Path(sys.argv[3]); out.mkdir(parents=True, exist_ok=True)
noise = float(sys.argv[4]) if len(sys.argv) > 4 else 2.0
rng = np.random.default_rng(7)
F, B = 700.0 * W / 1280, 0.12                      # like a first-generation ZED: focal length in pixels, 12 cm baseline
CX, CY = (W - 1) / 2, (H - 1) / 2
K1, K2 = -0.17, 0.026


def rot(rx, ry, rz):
    a, b, c = np.radians([rx, ry, rz])
    X = np.array([[1, 0, 0], [0, np.cos(a), -np.sin(a)], [0, np.sin(a), np.cos(a)]])
    Y = np.array([[np.cos(b), 0, np.sin(b)], [0, 1, 0], [-np.sin(b), 0, np.cos(b)]])
    Z = np.array([[np.cos(c), -np.sin(c), 0], [np.sin(c), np.cos(c), 0], [0, 0, 1]])
    return Z @ Y @ X


CAMS = [(rot(0.2, -0.3, 0.15), 0.0, F * 1.002, CX + 6, CY - 4), (rot(-0.25, 0.35, -0.2), B, F * 0.997, CX - 5, CY + 7)]


def texture(p, seed):                              # smooth random pattern with detail at several sizes
    v = np.zeros(p.shape[:-1])
    for k, scale in enumerate((3.0, 9.0, 27.0, 70.0)):
        q = p * scale + seed * 17.3 + k * 5.1
        i = np.floor(q).astype(np.int64); f = q - i; f = f * f * (3 - 2 * f)
        for c in range(8):
            o = np.array([c & 1, c >> 1 & 1, c >> 2])
            j = i + o
            h = (j[..., 0] * 73856093 ^ j[..., 1] * 19349663 ^ j[..., 2] * 83492791 ^ (seed * 2654435761)) & 0xFFFFFFFF
            h = (h * 1103515245 + 12345) & 0xFFFFFFFF; h ^= h >> 15; h = (h * 2246822519) & 0xFFFFFFFF; h ^= h >> 13
            w = np.prod(np.where(o, f, 1 - f), axis=-1)
            v += w * (h & 0xFFFF) / 65535 * (0.35, 0.3, 0.2, 0.15)[k]
    return v


BALLS = [((-0.55, 0.1, 1.5), 0.28), ((0.75, -0.25, 2.2), 0.35), ((0.1, 0.45, 1.15), 0.14), ((-1.4, -0.5, 3.4), 0.5)]
BOXES = [((0.2, -0.1, 1.9), (0.55, 0.9, 2.3)), ((-1.9, 0.2, 2.4), (-1.1, 1.1, 3.0)), ((-0.35, -0.75, 2.6), (0.35, -0.3, 2.9))]


def trace(o, d):                                   # returns distance along z=1 rays, and brightness
    best = np.full(d.shape[:-1], 1e9); tone = np.zeros_like(best)

    def take(t, hit, seed, shade=1.0):
        nonlocal best, tone
        ok = hit & (t > 0.05) & (t < best)
        p = o + d * np.where(ok, t, 0)[..., None]
        tone = np.where(ok, texture(p, seed) * shade, tone); best = np.where(ok, t, best)
    with np.errstate(divide="ignore", invalid="ignore"):
        for axis, at, seed in ((2, 5.0, 1), (1, 1.1, 2), (1, -1.5, 3), (0, -2.6, 4), (0, 2.6, 5)):
            t = (at - o[axis]) / d[..., axis]; take(t, np.isfinite(t), seed)
        for k, (c, r) in enumerate(BALLS):
            oc = o - np.array(c); a = (d * d).sum(-1); b = (d * oc).sum(-1); q = b * b - a * (oc @ oc - r * r)
            take((-b - np.sqrt(np.maximum(q, 0))) / a, q > 0, 10 + k, 1.1)
        for k, (lo, hi) in enumerate(BOXES):
            t0, t1 = (np.array(lo) - o) / d, (np.array(hi) - o) / d
            near, far = np.minimum(t0, t1).max(-1), np.maximum(t0, t1).min(-1)
            take(near, (near < far), 20 + k, 0.9)
    return best, tone


def raw(cam):
    R, tx, f, cx, cy = cam
    img = np.zeros((H, W)); sub = ((-0.25, -0.25), (0.25, -0.25), (-0.25, 0.25), (0.25, 0.25))
    for ox, oy in sub:                             # four rays per pixel
        x, y = np.meshgrid((np.arange(W) + ox - cx) / f, (np.arange(H) + oy - cy) / f)
        u, v = x.copy(), y.copy()
        for _ in range(12):                        # invert the distortion
            r2 = u * u + v * v; s = 1 + K1 * r2 + K2 * r2 * r2; u, v = x / s, y / s
        d = np.stack([u, v, np.ones_like(u)], -1) @ R      # back into the ideal camera's axes: d = R^T ray
        img += trace(np.array([tx, 0.0, 0.0]), d)[1] / len(sub)
    return np.clip(img * 215 + 20 + rng.normal(0, noise, img.shape), 0, 255).astype(np.uint8)


def lens_map(cam):
    R, _, f, cx, cy = cam
    gx, gy = np.meshgrid(np.arange(W // 16 + 1) * 16.0, np.arange((H + 15) // 16 + 1) * 16.0)
    r = np.stack([(gx - CX) / F, (gy - CY) / F, np.ones_like(gx)], -1) @ R.T
    u, v = r[..., 0] / r[..., 2], r[..., 1] / r[..., 2]
    r2 = u * u + v * v; s = 1 + K1 * r2 + K2 * r2 * r2
    return np.stack([u * s * f + cx - gx, v * s * f + cy - gy], -1)


np.concatenate([raw(CAMS[0]), raw(CAMS[1])], 1).tofile(out / "raw.bin")
m = np.concatenate([lens_map(CAMS[0]), lens_map(CAMS[1])], -1)
if m.shape[1] % 2: m = np.concatenate([m, m[:, -1:]], 1)
assert abs(m).max() < 511
np.round(m * 64).astype("<i2").tofile(out / "map.bin")
x, y = np.meshgrid((np.arange(W) - CX) / F, (np.arange(H) - CY) / F)
z, tone = trace(np.zeros(3), np.stack([x, y, np.ones_like(x)], -1))
truth = F * B / z
xr = np.arange(W) - truth                          # hidden from the right camera?
zr, _ = trace(np.array([B, 0, 0]), np.stack([(xr - CX) / F, y, np.ones_like(x)], -1))
seen = (abs(zr - z) < 0.02 * z) & (xr >= 0)
truth.astype("<f4").tofile(out / "truth.bin"); seen.astype(np.uint8).tofile(out / "seen.bin")
(tone * 215 + 20).clip(0, 255).astype(np.uint8).tofile(out / "ideal.bin")
print(f"{W} x {H}: disparity {truth.min():.1f} to {truth.max():.1f}, {seen.mean():.1%} visible to both, map up to {abs(m).max():.1f} px")

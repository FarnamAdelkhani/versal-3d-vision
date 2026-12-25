"""Draws the README's pictures from made-up scenes. No camera is involved.

Step 1: python scripts/pictures.py scene    a room in color, seen by two imperfect cameras -> build/doc
Step 2: node scripts/pictures.js            depth from the board, and the viewer in a browser
Step 3: python scripts/pictures.py          the remaining pictures -> docs/images
Needs OpenCV 4.                                              SPDX-License-Identifier: Apache-2.0
"""
import pathlib
import runpy
import sys
from concurrent.futures import ProcessPoolExecutor
import cv2
import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[1]; DOC, OUT = ROOT / "build/doc", ROOT / "docs/images"; W, H = 1280, 720
TINT = {1: (0.80, 0.86, 1.00), 2: (0.95, 0.74, 0.52), 3: (0.92, 0.93, 0.95), 4: (0.55, 0.85, 0.80), 5: (0.98, 0.80, 0.55),    # walls, floor, ceiling
        10: (1.00, 0.42, 0.30), 11: (0.36, 0.62, 1.00), 12: (1.00, 0.84, 0.25), 13: (0.62, 0.48, 0.95), 20: (0.35, 0.85, 0.50), 21: (0.90, 0.50, 0.75), 22: (0.98, 0.65, 0.25)}


def channel(job):                                  # one color of one camera's raw picture
    cam, c = job; sys.argv = ["scene.py", "320", "96", str(DOC / f"tmp{cam}{c}")]; ns = runpy.run_path(str(ROOT / "scripts/scene.py")); g = ns["raw"].__globals__
    f = 700.0; plain = g["texture"]; g.update(W=W, H=H, F=f, CX=(W - 1) / 2, CY=(H - 1) / 2, texture=lambda p, seed: plain(p, seed) * TINT[seed][c], rng=np.random.default_rng(50 + cam * 3 + c))
    g["CAMS"] = [(g["rot"](0.2, -0.3, 0.15), 0.0, f * 1.002, g["CX"] + 6, g["CY"] - 4), (g["rot"](-0.25, 0.35, -0.2), g["B"], f * 0.997, g["CX"] - 5, g["CY"] + 7)]
    return g["raw"](g["CAMS"][cam]), np.round(g["lens_map"](g["CAMS"][cam]) * 64).astype("<i2")


def scene():
    DOC.mkdir(parents=True, exist_ok=True)
    with ProcessPoolExecutor(6) as ex: got = list(ex.map(channel, [(cam, c) for cam in (0, 1) for c in (0, 1, 2)]))
    rgb = np.concatenate([np.stack([got[3 * cam + c][0] for c in (0, 1, 2)], -1) for cam in (0, 1)], 1).astype(float)
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]; y = 0.299 * r + 0.587 * g + 0.114 * b; u, v = (b - y) / 1.772 + 128, (r - y) / 1.402 + 128
    cam = np.empty((H, 2 * W, 2)); cam[..., 0] = y; cam[:, 0::2, 1] = (u[:, 0::2] + u[:, 1::2]) / 2; cam[:, 1::2, 1] = (v[:, 0::2] + v[:, 1::2]) / 2
    cam = cam.round().clip(0, 255).astype(np.uint8); cam.tofile(DOC / "yuyv.bin"); cam[..., 0].tofile(DOC / "raw.bin")
    m = np.concatenate([got[0][1], got[3][1]], -1); m = np.concatenate([m, m[:, -1:]], 1); m.tofile(DOC / "map.bin"); np.zeros_like(m).tofile(DOC / "nomap.bin")
    print("scene drawn")


def color(d):
    t = np.clip(d / 100, 0, 1)[..., None]; s = np.array([[38, 28, 92], [40, 96, 210], [38, 185, 165], [244, 205, 70], [236, 66, 44]], float); i = np.clip((t[..., 0] * 4).astype(int), 0, 3); f = t * 4 - i[..., None]
    return np.where(d[..., None] > 0, s[i] * (1 - f) + s[i + 1] * f, 0).astype(np.uint8)


def result(name): r = np.fromfile(DOC / name, np.uint8).reshape(H, 3 * W); return r[:, :2 * W].copy().view("<u2") / 16.0, r[:, 2 * W:]


def straighten(gray, m, c):                        # the FPGA's correction, for a picture that needs both views
    g = m[:, :, 2 * c:2 * c + 2].astype(np.float32) / 64; big = cv2.warpAffine(g, np.array([[16, 0, 0], [0, 16, 0]], np.float32), (W, H), flags=cv2.INTER_LINEAR)
    x, y = np.meshgrid(np.arange(W, dtype=np.float32), np.arange(H, dtype=np.float32)); return cv2.remap(gray, x + big[..., 0], y + big[..., 1], cv2.INTER_LINEAR)


def save(name, rgb, width=None):
    if width: rgb = cv2.resize(rgb, (width, round(rgb.shape[0] * width / rgb.shape[1])), interpolation=cv2.INTER_AREA)
    OUT.mkdir(parents=True, exist_ok=True); cv2.imwrite(str(OUT / name), rgb[..., ::-1], [cv2.IMWRITE_JPEG_QUALITY, 88]); print(name, rgb.shape[1], "x", rgb.shape[0], (OUT / name).stat().st_size // 1024, "KB")


def board_view(k):
    sys.path[:0] = [str(ROOT / "tests"), str(ROOT / "scripts")]; import calibrate_test as t
    r = np.random.default_rng(900 + k); turn = [(0.45, 0.0, 0.05), (-0.4, 0.35, -0.1), (0.0, -0.5, 0.0), (0.3, 0.4, 0.2), (-0.35, -0.3, -0.15), (0.0, 0.0, 0.0)][k]; x, y, z = [(-0.08, -0.03, 0.40), (0.10, 0.03, 0.44), (0.03, 0.0, 0.42), (-0.07, 0.03, 0.42), (0.10, -0.02, 0.42), (0.0, 0.0, 0.40)][k]
    Rb = cv2.Rodrigues(np.array(turn))[0]; p = t.picture(0, Rb, np.array([x, y, z]) - Rb @ np.array([4 * t.S, 2.5 * t.S, 0])); c = t.c.find(p); rgb = np.repeat(p[..., None], 3, -1).copy()
    if c is not None: cv2.drawChessboardCorners(rgb, (t.c.COLS, t.c.ROWS), c.reshape(-1, 1, 2), True)
    return cv2.copyMakeBorder(rgb[..., ::-1], 8, 8, 8, 8, cv2.BORDER_CONSTANT, value=(13, 17, 23)), c is not None


def main():
    raw = cv2.cvtColor(np.fromfile(DOC / "yuyv.bin", np.uint8).reshape(H, 2 * W, 2), cv2.COLOR_YUV2RGB_YUY2); m = np.fromfile(DOC / "map.bin", "<i2").reshape(-1, 82, 4); (d, _), (d0, _) = result("depth.bin"), result("depth_nomap.bin")
    save("depth-map.jpg", color(d), 960)
    save("uncalibrated.jpg", color(d0), 800); save("calibrated.jpg", color(d), 800); print(f"pixels with depth: {(d0 > 0).mean():.1%} without correction, {(d > 0).mean():.1%} with")
    for name, pair in (("rows-before.jpg", raw), ("rows-after.jpg", np.concatenate([straighten(raw[:, :W].copy(), m, 0), straighten(raw[:, W:].copy(), m, 1)], 1))):
        # the same patch of both views, cut out and put side by side, with level lines across
        a, b = pair[380:720, 560:900], pair[380:720, W + 480:W + 820]; p = np.concatenate([a, np.full((340, 6, 3), 17, np.uint8), b], 1); p = cv2.resize(p, None, fx=2, fy=2, interpolation=cv2.INTER_CUBIC)
        for y in range(40, p.shape[0], 80): cv2.line(p, (0, y), (p.shape[1], y), (255, 255, 255), 2)
        save(name, p, 800)
    with ProcessPoolExecutor(6) as ex: views = list(ex.map(board_view, range(6)))
    print("boards found:", sum(v[1] for v in views), "of 6"); save("calibration-views.jpg", np.concatenate([np.concatenate([v[0] for v in views[k:k + 3]], 1) for k in (0, 3)], 0), 1200)


if __name__ == "__main__": scene() if sys.argv[1:] == ["scene"] else main()

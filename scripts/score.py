"""Compare a depth result with the truth. Usage: python scripts/score.py <width> <height> <scene dir> <result> [picture.png]
SPDX-License-Identifier: Apache-2.0"""
import json
import pathlib
import struct
import sys
import zlib
import numpy as np

W, H = int(sys.argv[1]), int(sys.argv[2]); d = pathlib.Path(sys.argv[3])
r = np.fromfile(sys.argv[4], np.uint8).reshape(H, 3 * W)
disp = r[:, :2 * W].copy().view("<u2") / 16.0; gray = r[:, 2 * W:]
truth = np.fromfile(d / "truth.bin", "<f4").reshape(H, W); seen = np.fromfile(d / "seen.bin", np.uint8).reshape(H, W).astype(bool)
ideal = np.fromfile(d / "ideal.bin", np.uint8).reshape(H, W).astype(float)
have = disp > 0; test = seen & (truth < 126) & (truth >= 1); e = abs(disp - truth)
ok = have & test
print(json.dumps({"density": round(float(ok.sum() / test.sum()), 4), "bad_over_1px": round(float((e[ok] > 1).mean()), 4), "bad_over_2px": round(float((e[ok] > 2).mean()), 4),
                  "median_error_px": round(float(np.median(e[ok])), 4), "wrong_where_hidden": round(float((have & ~seen & (e > 2)).sum() / max(1, (~seen).sum())), 4),
                  "rectified_error_gray": round(float(np.median(abs(gray - ideal)[20:-20, 20:-20])), 2)}))


def png(path, rgb):
    h, w, _ = rgb.shape; raw = b"".join(b"\0" + rgb[y].tobytes() for y in range(h))
    chunk = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    pathlib.Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def color(v):
    t = np.clip(v / 100, 0, 1)[..., None]; stops = np.array([[30, 20, 70], [40, 90, 200], [30, 180, 160], [240, 200, 60], [230, 60, 40]], float)
    i = np.clip((t[..., 0] * 4).astype(int), 0, 3); f = t * 4 - i[..., None]
    return np.where(v[..., None] > 0, stops[i] * (1 - f) + stops[i + 1] * f, 0).astype(np.uint8)


if len(sys.argv) > 5:
    g = np.repeat(gray[..., None], 3, -1); bad = np.where((ok & (e > 1))[..., None], [255, 0, 0], g // 2).astype(np.uint8)
    png(sys.argv[5], np.concatenate([np.concatenate([g, color(disp)], 1), np.concatenate([bad, color(truth)], 1)], 0))

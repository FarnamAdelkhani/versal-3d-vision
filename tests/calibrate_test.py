"""Draws checkerboard pictures through two known, imperfect cameras and checks that calibration finds those cameras again."""
import pathlib
import sys
from concurrent.futures import ProcessPoolExecutor     # OpenCV's detector must not run on several threads of one process
import cv2
import numpy as np

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "scripts"))
import calibrate as c

rng = np.random.default_rng(3)
K = [np.array([[702.0, 0, 652], [0, 701, 348], [0, 0, 1]]), np.array([[697.0, 0, 633], [0, 698, 371], [0, 0, 1]])]
D = [np.array([-0.172, 0.027, 0.0004, -0.0003, 0]), np.array([-0.168, 0.025, -0.0003, 0.0005, 0])]
R, T = cv2.Rodrigues(np.array([0.009, 0.006, -0.004]))[0], np.array([-0.12, 0.0004, -0.0006])     # right = R left + T
gx, gy = np.meshgrid(np.arange(c.W * 2) / 2 - 0.25, np.arange(c.H * 2) / 2 - 0.25)
rays = [np.concatenate([cv2.undistortPointsIter(np.stack([gx, gy], -1).reshape(-1, 1, 2), K[i], D[i], None, None, (3, 50, 1e-10)).reshape(-1, 2), np.ones((gx.size, 1))], 1) for i in (0, 1)]
S = 0.04


def picture(i, Rb, tb):
    if i: Rb, tb = R @ Rb, R @ tb + T
    o, d = -Rb.T @ tb, rays[i] @ Rb; p = o[:2] + d[:, :2] * (-o[2] / d[:, 2])[:, None]; q = np.floor(p / S + 1)
    inside = (q >= 0).all(1) & (q[:, 0] < c.COLS + 1) & (q[:, 1] < c.ROWS + 1); v = np.where(inside & (q.sum(1) % 2 == 0), 25.0, 215.0).reshape(gx.shape)
    v = cv2.GaussianBlur(cv2.resize(v, (c.W, c.H), interpolation=cv2.INTER_AREA), (0, 0), 0.7)
    return np.clip(v + rng.normal(0, 2.5, v.shape), 0, 255).astype(np.uint8)


def one(k):
    r = np.random.default_rng(k); Rb = cv2.Rodrigues(r.uniform([-0.5, -0.5, -0.25], [0.5, 0.5, 0.25]))[0]; z = r.uniform(0.5, 1.0)
    tb = np.array([r.uniform(-0.45, 0.5) * z, r.uniform(-0.3, 0.3) * z, z]) - Rb @ np.array([4 * S, 2.5 * S, 0])
    return c.find(picture(0, Rb, tb)), c.find(picture(1, Rb, tb))


if __name__ == "__main__":
    with ProcessPoolExecutor(6) as ex: got = [g for g in ex.map(one, range(44)) if g[0] is not None and g[1] is not None]
    cal, q = c.solve([a.astype(np.float32) for a, _ in got], [b.astype(np.float32) for _, b in got])
    Rt = cv2.Rodrigues(np.array(cal["r"]))[0]; angle = np.degrees(np.linalg.norm(cv2.Rodrigues(Rt @ R)[0]))
    f = [abs(cal[s][k] - v) for s, i in (("left", 0), ("right", 1)) for k, v in (("fx", K[i][0, 0]), ("cx", K[i][0, 2]), ("cy", K[i][1, 2]))]
    print(len(got), "pictures", q, "focal/center off by at most", round(max(f), 2), "px, angle off by", round(angle, 4), "deg, t", np.round(cal["t"], 2))
    assert len(got) >= 15 and q["error"] < 0.5 and max(f) < 1.5 and angle < 0.05 and cal["t"][0] > 119
    print("PASS")

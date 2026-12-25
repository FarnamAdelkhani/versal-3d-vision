"""Calibrate the stereo camera from a checkerboard shown on a flat screen. Started by the calibration page.

Watches the live pictures, keeps the ones where the board is found, still, and in a new position, then solves for both lenses
and how the cameras sit relative to each other. Distances are scaled by the ZED's 120 mm between the lenses, so the size of
the squares does not matter. Prints one JSON line per step.
Usage: python scripts/calibrate.py <server url> <calibration.json out> [pictures]        SPDX-License-Identifier: Apache-2.0
"""
import json
import sys
import urllib.request
import cv2
import numpy as np

COLS, ROWS, W, H = 9, 6, 1280, 720                 # inner corners, and one camera's picture
GRID = np.zeros((COLS * ROWS, 3), np.float32); GRID[:, :2] = np.mgrid[0:COLS, 0:ROWS].T.reshape(-1, 2)


def say(**kw): print(json.dumps(kw), flush=True)


def find(gray):
    small = cv2.resize(gray, None, fx=0.5, fy=0.5, interpolation=cv2.INTER_AREA)
    if not cv2.checkChessboard(small, (COLS, ROWS)) and not cv2.findChessboardCornersSB(small, (COLS, ROWS))[0]: return None
    ok, c = cv2.findChessboardCornersSB(gray, (COLS, ROWS), flags=cv2.CALIB_CB_ACCURACY | cv2.CALIB_CB_NORMALIZE_IMAGE)
    if not ok: return None
    c = c.reshape(-1, 2)
    return c[::-1] if c[-1, 1] < c[0, 1] else c    # always start at the top, so both cameras number the corners alike


def pose(c):                                       # where, how large, how tilted
    q = c.reshape(ROWS, COLS, 2); side = lambda a, b: np.linalg.norm(a - b)
    top, bottom, left, right = side(q[0, 0], q[0, -1]), side(q[-1, 0], q[-1, -1]), side(q[0, 0], q[-1, 0]), side(q[0, -1], q[-1, -1])
    size = np.sqrt((top + bottom) * (left + right)) / 2
    return np.array([*(c.mean(0) / 130), 6 * np.log(size), 7 * np.log(top / bottom), 7 * np.log(left / right), 3 * np.log((top + bottom) / (left + right))])


def solve(left, right):
    crit = (cv2.TERM_CRITERIA_EPS + cv2.TERM_CRITERIA_COUNT, 100, 1e-7); guess = lambda: np.array([[700.0, 0, 640], [0, 700, 360], [0, 0, 1]])
    keep = list(range(len(left)))
    for _ in range(3):
        obj = [GRID] * len(keep); L, R = [left[k] for k in keep], [right[k] for k in keep]; fl = cv2.CALIB_USE_INTRINSIC_GUESS | cv2.CALIB_FIX_K3
        a, b = (cv2.calibrateCameraExtended(obj, p, (W, H), guess(), np.zeros(5), flags=fl, criteria=crit) for p in (L, R))
        e = np.maximum(a[7].ravel(), b[7].ravel()); good = [k for k, v in zip(keep, e) if v < max(0.35, 2.5 * np.median(e))]
        if len(good) == len(keep) or len(good) < 10: break
        keep = good
    err, K1, D1, K2, D2, Rm, T, _, _ = cv2.stereoCalibrate(obj, L, R, a[1], a[2], b[1], b[2], (W, H), flags=fl, criteria=crit)
    # Rows must line up after straightening, and lines on the board must stay parallel to it: check on the corners themselves.
    R1, R2, P1, P2, *_ = cv2.stereoRectify(K1, D1, K2, D2, (W, H), Rm, T)
    ul, ur = (np.concatenate([cv2.undistortPoints(p.reshape(-1, 1, 2), K, D, R=Q, P=P).reshape(-1, 2) for p in S]) for S, K, D, Q, P in ((L, K1, D1, R1, P1), (R, K2, D2, R2, P2)))
    rows = float(np.median(abs(ul[:, 1] - ur[:, 1]))); flat = []
    f, base = P1[0, 0], np.linalg.norm(T)
    for k in range(len(keep)):                     # is the flat screen flat, and evenly spaced, in 3D?
        s = slice(k * len(GRID), (k + 1) * len(GRID)); z = f * base / (ul[s, 0] - ur[s, 0] - (P1[0, 2] - P2[0, 2]))
        X = np.stack([(ul[s, 0] - P1[0, 2]) * z / f, (ul[s, 1] - P1[1, 2]) * z / f, z], 1).reshape(ROWS, COLS, 3)
        flat += [np.linalg.norm(X[:, -1] - X[:, 0], axis=1) / (COLS - 1), np.linalg.norm(X[-1] - X[0], axis=1) / (ROWS - 1)]
    cam = lambda K, D: dict(fx=K[0, 0], fy=K[1, 1], cx=K[0, 2], cy=K[1, 2], **dict(zip(("k1", "k2", "p1", "p2", "k3"), map(float, D.ravel()[:5]))))
    back = Rm.T; t = (-back @ T).ravel(); r = cv2.Rodrigues(back)[0].ravel()     # ours: a point at Xr is at back Xr + t for the left camera
    cal = dict(source=f"checkerboard, {len(keep)} pictures", left=cam(K1, D1), right=cam(K2, D2), r=[float(v) for v in r], t=[float(v) for v in t * 120 / np.linalg.norm(t)])
    return cal, dict(pictures=len(keep), error=round(float(err), 3), rows=round(rows, 3), size_error=round(100 * float(np.median(abs(np.concatenate(flat) - 1))), 2))


def main():
    url, out, want = sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 20
    after, last, poses, left, right, cells = 0, None, [], [], [], set()
    say(state="looking", have=0, want=want, tip="Point the camera at the checkerboard.")
    while len(left) < want or len(cells) < 7:
        with urllib.request.urlopen(f"{url}/board/raw?after={after}", timeout=15) as r: after = int(r.headers["x-frame"]); raw = np.frombuffer(r.read(), np.uint8)
        if raw.size != 2 * W * H: say(state="looking", have=len(left), want=want, tip="No camera picture yet."); continue
        raw = raw.reshape(H, 2 * W); a = find(raw[:, :W]); b = find(raw[:, W:]) if a is not None else None
        if b is None:
            last = None; say(state="looking", have=len(left), want=want, tip="Both lenses must see the whole checkerboard." if a is None else "The right lens does not see all of it. Move the camera a little to its right."); continue
        moved = 99 if last is None else float(np.linalg.norm(a - last, axis=1).max()); last = a
        p = pose(a)
        if poses and min(np.linalg.norm(p - q) for q in poses) < 1:
            gap = [n for k, n in enumerate(("top left", "top", "top right", "left", "middle", "right", "bottom left", "bottom", "bottom right")) if k not in cells]
            say(state="move", have=len(left), want=want, tip=f"Got it. Now move so the checkerboard is in the {gap[0]} of the camera's view." if gap and len(left) % 2 else "Got it. Now tilt the camera, or move closer or farther."); continue
        if moved > 1.5: say(state="hold", have=len(left), want=want, tip="Good position. Hold still."); continue
        poses.append(p); left.append(a.astype(np.float32)); right.append(b.astype(np.float32))
        for x, y in a: cells.add(int(y * 3 // H) * 3 + int(x * 3 // W))
        say(state="took", have=len(left), want=want, tip="Taken. Move to a new angle.")
        if len(left) >= 2 * want: break
    say(state="solving", have=len(left), want=want, tip="Calculating.")
    cal, q = solve(left, right)
    if q["error"] > 1.0 or q["rows"] > 0.6: say(state="failed", have=len(left), want=want, tip=f"The result is not good enough (error {q['error']} px). Try again, holding still, with a flat screen.", **q); return
    cal["quality"] = q
    open(out, "w").write(json.dumps(cal, indent=1)); say(state="done", have=len(left), want=want, tip="Done.", **q)


if __name__ == "__main__":
    try: main()
    except Exception as e: say(state="failed", have=0, want=0, tip=f"Stopped: {e}"); sys.exit(1)

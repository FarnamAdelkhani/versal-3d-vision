// Lens calibration to the FPGA's correction map. SPDX-License-Identifier: Apache-2.0
// A camera is { fx, fy, cx, cy, k1, k2, p1, p2, k3 } and the right one is turned by the vector r (radians) and moved by t (mm).
import { readFileSync } from 'node:fs';

// A Stereolabs calibration file, SN<number>.conf, for the 1280 x 720 mode.
export function fromStereolabs(path) {
  const sec = {}; let cur; for (const line of readFileSync(path, 'utf8').split(/\r?\n/)) { const h = line.match(/^\s*\[(.+)\]/), v = line.match(/^\s*(\w+)\s*=\s*([-+.\deE]+)/); if (h) cur = sec[h[1].toUpperCase()] = {}; else if (v && cur) cur[v[1].toLowerCase()] = +v[2]; }
  const cam = n => { const s = sec[n]; if (!s) throw new Error(`${path} has no [${n}]`); return { fx: s.fx, fy: s.fy, cx: s.cx, cy: s.cy, k1: s.k1 ?? 0, k2: s.k2 ?? 0, p1: s.p1 ?? 0, p2: s.p2 ?? 0, k3: s.k3 ?? 0 }; };
  const s = sec.STEREO; if (!s) throw new Error(`${path} has no [STEREO]`);
  return { source: 'Stereolabs factory file', left: cam('LEFT_CAM_HD'), right: cam('RIGHT_CAM_HD'), r: [s.rx_hd ?? 0, s.cv_hd ?? 0, s.rz_hd ?? 0], t: [s.baseline, s.ty ?? 0, s.tz ?? 0] };
}
const mul = (a, b) => [0, 1, 2].map(i => [0, 1, 2].map(j => a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j]));
const apply = (a, v) => a.map(r => r[0] * v[0] + r[1] * v[1] + r[2] * v[2]);
const turn = r => { const a = Math.hypot(...r); if (a < 1e-12) return [[1, 0, 0], [0, 1, 0], [0, 0, 1]]; const [x, y, z] = r.map(v => v / a), c = Math.cos(a), s = Math.sin(a), d = 1 - c; return [[c + x * x * d, x * y * d - z * s, x * z * d + y * s], [y * x * d + z * s, c + y * y * d, y * z * d - x * s], [z * x * d - y * s, z * y * d + x * s, c + z * z * d]]; };
const flip = a => a[0].map((_, j) => a.map(r => r[j]));

// Turns both cameras so that they look the same way and their rows line up, half the turn each.
export function rectification(cal, w = 1280, h = 720) {
  const half = turn(cal.r.map(v => v / 2)), base = apply(flip(half), cal.t), n = Math.hypot(...base), ex = base.map(v => v / n);
  const l = Math.hypot(ex[0], ex[1]), ey = [-ex[1] / l, ex[0] / l, 0], ez = [ex[1] * ey[2] - ex[2] * ey[1], ex[2] * ey[0] - ex[0] * ey[2], ex[0] * ey[1] - ex[1] * ey[0]], common = [ex, ey, ez];
  // A point seen by the right camera at Xr is at Xl = R Xr + t. `half` turns each camera's axes to the middle.
  const left = mul(common, flip(half)), right = mul(common, half), f = (cal.left.fy + cal.right.fy) / 2;
  return { f, cx: (w - 1) / 2, cy: (h - 1) / 2, baseline: n / 1000, w, h, back: [flip(left), flip(right)], cams: [cal.left, cal.right] };
}
export function lensMap(rec) {
  const nx = Math.floor(rec.w / 16) + 1, ny = Math.ceil(rec.h / 16) + 1, per = Math.ceil(nx / 2) * 2, map = new Int16Array(per * ny * 4);
  for (let j = 0; j < ny; j++) for (let i = 0; i < per; i++) for (let c = 0; c < 2; c++) {
    const gx = Math.min(i, nx - 1) * 16, gy = j * 16, [X, Y, Z] = apply(rec.back[c], [(gx - rec.cx) / rec.f, (gy - rec.cy) / rec.f, 1]), k = rec.cams[c];
    const x = X / Z, y = Y / Z, r2 = x * x + y * y, s = 1 + r2 * (k.k1 + r2 * (k.k2 + r2 * k.k3)), u = x * s + 2 * k.p1 * x * y + k.p2 * (r2 + 2 * x * x), v = y * s + k.p1 * (r2 + 2 * y * y) + 2 * k.p2 * x * y;
    const q = (4 * (j * per + i)) + 2 * c, put = d => Math.max(-32768, Math.min(32767, Math.round(d * 64)));
    map[q] = put(k.fx * u + k.cx - gx); map[q + 1] = put(k.fy * v + k.cy - gy);
  }
  return map;
}
// Typical values for a first-generation ZED at 720p. Good enough to look at, not to measure with.
export const typical = { source: 'typical ZED values, not this camera', left: { fx: 700, fy: 700, cx: 640, cy: 360, k1: -0.17, k2: 0.026, p1: 0, p2: 0, k3: 0 }, right: { fx: 700, fy: 700, cx: 640, cy: 360, k1: -0.17, k2: 0.026, p1: 0, p2: 0, k3: 0 }, r: [0, 0, 0], t: [120, 0, 0] };

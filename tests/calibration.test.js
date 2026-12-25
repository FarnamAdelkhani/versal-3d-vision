// A known point seen by two imperfect cameras must land on the same row after correction, at the shift that gives its distance.
import test from 'node:test'; import assert from 'node:assert/strict'; import { lensMap, rectification } from '../scripts/calibration.js';
const cal = { left: { fx: 702, fy: 701, cx: 652, cy: 348, k1: -0.172, k2: 0.027, p1: 4e-4, p2: -3e-4, k3: 0 }, right: { fx: 697, fy: 698, cx: 633, cy: 371, k1: -0.168, k2: 0.025, p1: -3e-4, p2: 5e-4, k3: 0 }, r: [-0.009, -0.006, 0.004], t: [120, 0.4, -0.6] };
const see = (c, [X, Y, Z]) => { const x = X / Z, y = Y / Z, r2 = x * x + y * y, s = 1 + r2 * (c.k1 + r2 * c.k2); return [c.fx * (x * s + 2 * c.p1 * x * y + c.p2 * (r2 + 2 * x * x)) + c.cx, c.fy * (y * s + c.p1 * (r2 + 2 * y * y) + 2 * c.p2 * x * y) + c.cy]; };
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
const spin = (r, v) => { const a = Math.hypot(...r), k = r.map(q => q / a), c = cross(k, v), d = k[0] * v[0] + k[1] * v[1] + k[2] * v[2]; return v.map((q, i) => q * Math.cos(a) + c[i] * Math.sin(a) + k[i] * d * (1 - Math.cos(a))); };
test('correction lines up both cameras and gives the distance', () => {
  const rec = rectification(cal), map = lensMap(rec), per = 82;
  const at = (x, y, c) => { const i = x >> 4, j = y >> 4, u = x / 16 - i, v = y / 16 - j, g = (a, b) => map[4 * ((j + b) * per + i + a) + c]; return ((g(0, 0) * (1 - u) + g(1, 0) * u) * (1 - v) + (g(0, 1) * (1 - u) + g(1, 1) * u) * v) / 64; };
  const straight = ([px, py], c) => { let x = px, y = py; for (let k = 0; k < 40; k++) { x = px - at(x, y, 2 * c); y = py - at(x, y, 2 * c + 1); } return [x, y]; };
  for (const P of [[0, 0, 2000], [700, 300, 1500], [-500, -350, 1200], [900, -600, 3000], [-100, 200, 800]]) {
    const inRight = spin(cal.r.map(v => -v), P.map((v, i) => v - cal.t[i])), l = straight(see(cal.left, P), 0), r = straight(see(cal.right, inRight), 1), z = rec.f * rec.baseline * 1000 / (l[0] - r[0]);
    assert.ok(Math.abs(l[1] - r[1]) < 0.06, `rows differ by ${l[1] - r[1]}`); assert.ok(Math.abs(z / P[2] - 1) < 0.01, `distance ${z} for ${P[2]}`);
  }
});

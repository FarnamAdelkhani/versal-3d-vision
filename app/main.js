// Live viewer: 3D points, depth picture and camera picture from the board. SPDX-License-Identifier: Apache-2.0
const $ = id => document.getElementById(id), cloud = $('cloud'), gl = cloud.getContext('webgl2', { antialias: true });
const lens = await (await fetch('/board/lens')).json(), map = new Int16Array(Uint8Array.from(atob(lens.map), c => c.charCodeAt(0)).buffer);
const STOPS = [[38, 28, 92], [40, 96, 210], [38, 185, 165], [244, 205, 70], [236, 66, 44]];
const RAMP = Uint8Array.from({ length: 2049 * 3 }, (_, i) => { const t = Math.min(1, (i / 3 | 0) / 1600) * 4, k = Math.min(3, t | 0); return STOPS[k][i % 3] * (1 - t + k) + STOPS[k + 1][i % 3] * (t - k); });

// ---- 3D points ----
const shader = (type, text) => { const s = gl.createShader(type); gl.shaderSource(s, text); gl.compileShader(s); if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(s)); return s; };
const prog = gl.createProgram();
gl.attachShader(prog, shader(gl.VERTEX_SHADER, `#version 300 es
uniform highp usampler2D depth; uniform sampler2D color; uniform mat4 view; uniform vec4 lens; uniform float size, gain; uniform ivec2 dim; out vec3 c;
void main(){ ivec2 p=ivec2(gl_VertexID%dim.x,gl_VertexID/dim.x); float d=float(texelFetch(depth,p,0).r)/16.; c=pow(min(texelFetch(color,p,0).rgb*gain,1.),vec3(1./(1.+.1*(gain-1.))));
 if(d<4.){gl_Position=vec4(2,2,2,1);gl_PointSize=0.;return;} float z=lens.x*lens.w/d; vec3 q=vec3((float(p.x)-lens.y)*z/lens.x,-(float(p.y)-lens.z)*z/lens.x,-z); gl_Position=view*vec4(q,1); gl_PointSize=clamp(size*2.2/gl_Position.w,1.,14.); }`));
gl.attachShader(prog, shader(gl.FRAGMENT_SHADER, `#version 300 es
precision mediump float; in vec3 c; out vec4 o; void main(){o=vec4(c,1);}`));
gl.linkProgram(prog); gl.useProgram(prog); const U = n => gl.getUniformLocation(prog, n);
const texture = unit => { const t = gl.createTexture(); gl.activeTexture(gl.TEXTURE0 + unit); gl.bindTexture(gl.TEXTURE_2D, t); for (const f of [gl.TEXTURE_MIN_FILTER, gl.TEXTURE_MAG_FILTER]) gl.texParameteri(gl.TEXTURE_2D, f, gl.NEAREST); return t; };
texture(0); texture(1); gl.uniform1i(U('depth'), 0); gl.uniform1i(U('color'), 1); gl.enable(gl.DEPTH_TEST); gl.clearColor(0.043, 0.059, 0.075, 1); gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
const eye = { yaw: 0.25, pitch: 0.12, dist: 2.2, x: 0, y: 0, z: -1.8 }; let points = 0, dirty = true;
function draw() {
  requestAnimationFrame(draw);
  const w = Math.round(cloud.clientWidth * devicePixelRatio), h = Math.round(cloud.clientHeight * devicePixelRatio); if (cloud.width !== w || cloud.height !== h) { cloud.width = w; cloud.height = h; dirty = true; }
  if (!dirty) return; dirty = false;
  const cy = Math.cos(eye.yaw), sy = Math.sin(eye.yaw), cp = Math.cos(eye.pitch), sp = Math.sin(eye.pitch), f = 1.5, a = w / h, n = 0.05, far = 60;
  const R = [[cy, 0, -sy], [-sp * sy, cp, -sp * cy], [cp * sy, sp, cp * cy]], T = R.map((r, i) => -(r[0] * eye.x + r[1] * eye.y + r[2] * eye.z) - (i === 2 ? eye.dist : 0)), M = [];
  for (let c = 0; c < 4; c++) { const [x, y, z] = c < 3 ? R.map(r => r[c]) : T; M.push(f / a * x, f * y, (far + n) / (n - far) * z + (c === 3 ? 2 * far * n / (n - far) : 0), -z); }
  gl.viewport(0, 0, w, h); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT); gl.uniformMatrix4fv(U('view'), false, M); gl.uniform1f(U('size'), $('size').value * devicePixelRatio); gl.uniform1f(U('gain'), $('gain').value); if (points) gl.drawArrays(gl.POINTS, 0, points);
}
cloud.onpointerdown = e => { cloud.setPointerCapture(e.pointerId); }; cloud.onpointermove = e => { if (!e.buttons) return; if (e.buttons & 2 || e.shiftKey) { eye.x -= e.movementX * eye.dist / 900; eye.y += e.movementY * eye.dist / 900; } else { eye.yaw -= e.movementX / 250; eye.pitch = Math.max(-1.5, Math.min(1.5, eye.pitch + e.movementY / 250)); } dirty = true; };
cloud.oncontextmenu = e => e.preventDefault(); cloud.addEventListener('wheel', e => { e.preventDefault(); eye.dist = Math.max(0.2, Math.min(15, eye.dist * Math.exp(e.deltaY / 900))); dirty = true; }, { passive: false });

// ---- pictures ----
let remap;                                               // camera pixel for every straightened pixel, for color only
function colorIndex(w, h) {
  const per = Math.ceil((Math.floor(w / 16) + 1) / 2) * 2, t = new Int32Array(w * h).fill(-1);
  for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) { const i = x >> 4, j = y >> 4, fx = (x & 15) / 16, fy = (y & 15) / 16, g = c => { const v = (a, b) => map[4 * ((j + b) * per + i + a) + c]; return ((v(0, 0) * (1 - fx) + v(1, 0) * fx) * (1 - fy) + (v(0, 1) * (1 - fx) + v(1, 1) * fx) * fy) / 64; }, sx = Math.round(x + g(0)), sy = Math.round(y + g(1)); if (sx >= 0 && sx < w && sy >= 0 && sy < h) t[y * w + x] = sy * 2 * w + sx; }
  return t;
}
const paint = (id, rgba, w, h) => { const c = $(id); if (c.width !== w || c.height !== h) { c.width = w; c.height = h; } c.getContext('2d').putImageData(new ImageData(rgba, w, h), 0, 0); };
function show(s, out, cam) {
  const { w, h } = s, n = w * h, disp = new Uint16Array(n), gray = new Uint8Array(n), D = new Uint8ClampedArray(4 * n), G = new Uint8ClampedArray(4 * n), C = new Uint8Array(3 * n);
  for (let y = 0; y < h; y++) { const at = out.byteOffset + 3 * w * y; disp.set(new Uint16Array(out.buffer, at, w), y * w); gray.set(new Uint8Array(out.buffer, at + 2 * w, w), y * w); }
  if (cam?.length && remap?.length !== n) remap = colorIndex(w, h);
  for (let i = 0; i < n; i++) {
    const d = disp[i], q = 3 * Math.min(d, 2048), j = 4 * i; if (d) { D[j] = RAMP[q]; D[j + 1] = RAMP[q + 1]; D[j + 2] = RAMP[q + 2]; } D[j + 3] = G[j + 3] = 255;
    let r = gray[i], g = r, b = r; const m = cam?.length ? remap[i] : -1;
    if (m >= 0) { const y = cam[2 * m], u = cam[4 * (m >> 1) + 1] - 128, v = cam[4 * (m >> 1) + 3] - 128; r = y + 1.402 * v; g = y - 0.344 * u - 0.714 * v; b = y + 1.772 * u; }
    G[j] = r; G[j + 1] = g; G[j + 2] = b; C[3 * i] = G[j]; C[3 * i + 1] = G[j + 1]; C[3 * i + 2] = G[j + 2];
  }
  paint('depth', D, w, h); paint('gray', G, w, h);
  if (s.nearest) { const c = $('depth').getContext('2d'); c.strokeStyle = '#fff'; c.lineWidth = 4; c.strokeRect(s.nearestAt[0] - 32, s.nearestAt[1] - 32, 64, 64); }
  gl.activeTexture(gl.TEXTURE0); gl.texImage2D(gl.TEXTURE_2D, 0, gl.R16UI, w, h, 0, gl.RED_INTEGER, gl.UNSIGNED_SHORT, disp); gl.activeTexture(gl.TEXTURE1); gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGB8, w, h, 0, gl.RGB, gl.UNSIGNED_BYTE, C);
  gl.uniform4f(U('lens'), lens.f * w / 1280, (w - 1) / 2, (h - 1) / 2, lens.baseline); gl.uniform2i(U('dim'), w, h); points = n; dirty = true;
}
const facts = s => { const c = s.camera, rows = [['Camera', c.state], ['Picture', s.w ? `${s.w} × ${s.h}` : '–'], ['Pixels with depth', `${(100 * s.valid).toFixed(0)}%`], ['Last camera packet to depth', s.latencyMs ? `${s.latencyMs.toFixed(1)} ms` : '–'], ['Chip temperature', s.celsius ? `${s.celsius.toFixed(0)} °C` : '–'], ['Lens calibration', lens.source], ['Camera errors', c.errors + c.short], ...s.cores.map(k => [k.name, k.fault ? 'fault' : k.alive ? 'running' : 'silent'])]; $('facts').replaceChildren(...rows.map(r => { const tr = document.createElement('tr'); for (const v of r) tr.insertCell().textContent = v; return tr; })); };

for (const id of ['p2', 'unique', 'gain', 'size']) $(id).oninput = () => { $(`${id}v`).textContent = $(id).value; $('gray').style.filter = `brightness(${$('gain').value})`; dirty = true; };
for (const id of ['p2', 'unique']) $(id).onchange = () => fetch(`/board/settings?${id}=${$(id).value}`, { method: 'POST' });
draw();
for (let after = 0, times = []; ;) {
  try {
    const r = await fetch(`/board/picture?after=${after}`); if (!r.ok) throw new Error((await r.json()).error);
    const b = await r.arrayBuffer(), n = new Uint32Array(b, 0, 1)[0], s = JSON.parse(new TextDecoder().decode(new Uint8Array(b, 4, n))), size = 3 * s.w * s.h; facts(s);
    if (b.byteLength >= 4 + n + size && size) {
      // rows of depth start on even offsets because the header is padded to 4 bytes
      show(s, new Uint8Array(b, 4 + n, size), new Uint8Array(b, 4 + n + size)); after = s.frame; times.push(performance.now()); times = times.slice(-12);
      $('fps').textContent = times.length > 1 ? ((times.length - 1) * 1000 / (times.at(-1) - times[0])).toFixed(1) : '–'; $('ms').textContent = s.kernelMs ? s.kernelMs.toFixed(1) : '–'; $('near').textContent = s.nearest ? `${(lens.f * s.w / 1280 * lens.baseline / s.nearest).toFixed(2)} m` : '–'; $('say').textContent = s.note ? s.note : s.fromCamera ? 'Live from the camera. Drag to turn, scroll to zoom.' : 'Test picture. Drag to turn, scroll to zoom.';
    } else if (!after) $('say').textContent = `No picture yet. Camera: ${s.camera.state}`;
  } catch (e) { $('say').textContent = e.message; await new Promise(r => setTimeout(r, 1500)); }
}

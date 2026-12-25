// Makes the README's pictures of the viewer and the calibration page, with the drawn scene from scripts/pictures.py.
// The depth comes from the board. The board's lens map is put back afterwards. Needs ffmpeg with WebP for the moving picture.
// Usage: node scripts/pictures.js      SPDX-License-Identifier: Apache-2.0
import { execFileSync } from 'node:child_process';
import { existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { Board } from './board.js';
import { open } from './browser.js';
import { lensMap, rectification } from './calibration.js';
import { calibration, serve } from './serve.js';

const at = p => new URL(`../${p}`, import.meta.url), W = 1280, H = 720, read = n => readFileSync(at(`build/doc/${n}`)), FFMPEG = process.env.FFMPEG ?? 'ffmpeg';
mkdirSync(at('docs/images'), { recursive: true });
let state;
if (!process.argv.includes('--saved')) {
  const b = await Board.open(), raw = new Uint8Array(read('raw.bin'));
  try {
    await b.configure({ camera: 0 });
    for (const [map, name] of [['nomap.bin', 'depth_nomap.bin'], ['map.bin', 'depth.bin']]) {
      await b.setMap(new Uint8Array(read(map))); const s = await b.depth(raw, W, H), p = await b.picture({ after: s.frame - 1 });
      for (let k = 0; k < 20 && p.state.seenFrame !== p.state.frame; k++) { Object.assign(p.state, await b.state()); await new Promise(r => setTimeout(r, 20)); }
      writeFileSync(at(`build/doc/${name}`), p.out); state = p.state; console.log(name, 'from the board', state.kernelMs.toFixed(2), 'ms');
    }
    writeFileSync(at('build/doc/state.json'), JSON.stringify(state));
  } finally { await b.setMap(lensMap(rectification(await calibration()))); await b.configure({ camera: 1 }); await b.close(); }
} else state = JSON.parse(read('state.json'));

// A stand-in that repeats the board's answer. The drawn cameras are ideal ones with a focal length of 700 pixels.
const map = read('map.bin'), out = read('depth.bin'), cam = read('yuyv.bin'), s = { ...state, fromCamera: false, camera: { ...state.camera, state: 'off, drawn test scene' }, note: 'Drawn test scene. Drag to turn, scroll to zoom.' };
const fake = { closed: false, setMap: async () => {}, configure: async () => s, state: async () => s, picture: async ({ after }) => { if (after === s.frame) { await new Promise(r => setTimeout(r, 1000)); return { state: s }; } return { state: s, out, cam }; } };
const lens = JSON.stringify({ source: 'drawn cameras, exact', f: 700, cx: (W - 1) / 2, cy: (H - 1) / 2, baseline: 0.12, map: map.toString('base64') });
const start = async () => { const v = await serve(0, async () => fake), inner = v.listeners('request')[0]; v.removeAllListeners('request'); v.on('request', (q, r) => { if (q.url === '/board/lens') { r.writeHead(200, { 'content-type': 'application/json' }); r.end(lens); } else inner(q, r); }); return v; };
const move = (dx, dy) => `document.getElementById('cloud').onpointermove({buttons:1,shiftKey:false,movementX:${dx},movementY:${dy}})`, zoom = d => `document.getElementById('cloud').dispatchEvent(new WheelEvent('wheel',{deltaY:${d},cancelable:true}))`, settle = ms => new Promise(r => setTimeout(r, ms));

const page = await open(start, '/', { width: 1600, height: 900 });
try {
  await page.until("document.getElementById('say').textContent.startsWith('Drawn')"); await page.eval(`{const z=document.getElementById('size');z.value=3;z.oninput()}`); await page.eval(zoom(-160)); await settle(400);
  writeFileSync(at('docs/images/viewer.jpg'), await page.shot('jpeg', 88));
  // Only the 3D view, turning from side to side.
  await page.eval(`{const s=document.createElement('style');s.textContent='header,aside,#say{display:none!important}body{display:block!important}main{height:100vh}';document.head.append(s);const z=document.getElementById('size');z.value=2;z.oninput()}`); await page.send('Emulation.setDeviceMetricsOverride', { width: 960, height: 540, deviceScaleFactor: 1, mobile: false }); await settle(300);
  const dir = at('build/doc/frames/'); rmSync(dir, { recursive: true, force: true }); mkdirSync(dir); const N = 72, yaw = k => 95 * Math.sin(2 * Math.PI * k / N), pitch = k => 28 * Math.cos(2 * Math.PI * k / N); await page.eval(move(0, pitch(0))); await page.eval(move(60, 0)); await page.eval(zoom(230));
  for (let k = 0; k < N; k++) { await page.eval(`new Promise(r=>requestAnimationFrame(()=>requestAnimationFrame(r)))`); writeFileSync(new URL(`${String(k).padStart(3, '0')}.png`, dir), await page.shot()); await page.eval(move(yaw(k + 1) - yaw(k), pitch(k + 1) - pitch(k))); }
  if (page.logs.length) console.log(page.logs);
} finally { await page.close(); }
execFileSync(FFMPEG, ['-y', '-loglevel', 'error', '-framerate', '15', '-i', 'build/doc/frames/%03d.png', '-c:v', 'libwebp_anim', '-lossless', '0', '-q:v', '62', '-loop', '0', 'docs/images/scene.webp'], { cwd: at('.') });

const cal = await open(start, '/calibrate.html', { width: 1280, height: 720 });
try { await cal.eval(`document.getElementById('intro').style.display='none';document.getElementById('tip').textContent='Taken. Move to a new angle.';document.getElementById('count').textContent='8 of 20'`); writeFileSync(at('docs/images/calibration-page.png'), await cal.shot()); } finally { await cal.close(); }
if (existsSync(at('docs/images/scene.webp'))) console.log('pictures written');
process.exit(0);

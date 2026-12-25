// Local server for the viewer, this PC only. Usage: node scripts/serve.js [port]     SPDX-License-Identifier: Apache-2.0
import { createServer } from 'node:http';
import { spawn } from 'node:child_process';
import { existsSync, readdirSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { extname, resolve, sep } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { fromStereolabs, lensMap, rectification, typical } from './calibration.js';

const root = resolve(fileURLToPath(new URL('..', import.meta.url)));
const CALIBRATION = process.env.DEPTH_CALIBRATION ?? `${root}/build/calibration.json`;
const TYPES = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css' };
// A calibration belongs to one camera, so it lives in build/, which git ignores: SN<number>.conf, or calibration.json.
export async function calibration() {
  const dir = `${root}/build`, conf = existsSync(dir) && readdirSync(dir).find(f => /^SN\d+\.conf$/i.test(f));
  return existsSync(CALIBRATION) ? JSON.parse(await readFile(CALIBRATION, 'utf8')) : conf ? fromStereolabs(`${dir}/${conf}`) : typical;
}
export async function serve(port, open) {
  let cal, rec, map, board, opening, job, progress = { state: 'idle' };
  const reload = async () => { cal = await calibration(); rec = rectification(cal); map = lensMap(rec); }; await reload();
  // scripts/calibrate.py watches the pictures through this server and reports one JSON line per step.
  const calibrate = () => {
    const local = `${root}/build/venv/${process.platform === 'win32' ? 'Scripts/python.exe' : 'bin/python'}`; let rest = '', trouble = ''; job?.kill();
    const p = job = spawn(existsSync(local) ? local : 'python', [`${root}/scripts/calibrate.py`, `http://127.0.0.1:${server.address().port}`, CALIBRATION]); progress = { state: 'looking', have: 0, want: 20, tip: 'Starting.' };
    p.on('error', e => { progress = { state: 'failed', tip: e.message }; }); p.stderr.on('data', d => { trouble = String(d).trim().split('\n').at(-1); });
    p.stdout.on('data', async d => { rest += d; const lines = rest.split('\n'); rest = lines.pop(); for (const l of lines) { const s = JSON.parse(l); if (s.state === 'done') { try { await reload(); await (await connect()).setMap(map); } catch (e) { s.state = 'failed'; s.tip = e.message; } } if (job === p) progress = s; } });
    p.on('exit', code => { if (job === p) { job = null; if (code && progress.state !== 'failed') progress = { state: 'failed', tip: trouble || `stopped (${code})` }; } });
  };
  const connect = async () => { if (board && !board.closed) return board; opening ??= (async () => { const b = await open(); await b.setMap(map); return b; })().finally(() => { opening = null; }); return board = await opening; };
  const server = createServer(async (req, res) => {
    const host = req.headers.host ?? '', url = new URL(req.url, 'http://x'), send = (code, body, type = 'application/json') => { res.writeHead(code, { 'content-type': type, 'cache-control': 'no-store' }); res.end(body); };
    if (!/^(localhost|127\.0\.0\.1)(:\d+)?$/.test(host) || (req.headers.origin && req.headers.origin !== `http://${host}`)) return send(403, '{}');
    try {
      if (url.pathname === '/board/lens') return send(200, JSON.stringify({ source: cal.source, f: rec.f, cx: rec.cx, cy: rec.cy, baseline: rec.baseline, map: Buffer.from(map.buffer).toString('base64') }));
      if (url.pathname === '/board/raw') {               // both views as gray, as they come from the camera
        const b = await connect(), after = +url.searchParams.get('after') || 0, end = Date.now() + 5000; let s;
        do { s = await b.state(); if (s.frame !== after && s.frame && s.fromCamera) break; await new Promise(r => setTimeout(r, 10)); } while (Date.now() < end);
        const fresh = s.frame !== after && s.frame && s.fromCamera; res.setHeader('x-frame', s.frame); return send(200, fresh ? await b.source(s) : Buffer.alloc(0), 'application/octet-stream');
      }
      if (url.pathname === '/board/calibration') { if (req.method === 'POST') { if (url.searchParams.has('stop')) { job?.kill(); job = null; progress = { state: 'idle' }; } else calibrate(); } return send(200, JSON.stringify(progress)); }
      if (url.pathname === '/board/picture') {           // reply: JSON length, JSON padded to 4 bytes, depth and gray rows, camera picture
        const p = await (await connect()).picture({ after: +url.searchParams.get('after') || 0, color: true });
        let j = JSON.stringify(p.state); j += ' '.repeat((4 - Buffer.byteLength(j) % 4) % 4); const n = Buffer.alloc(4); n.writeUInt32LE(Buffer.byteLength(j));
        return send(200, Buffer.concat([n, Buffer.from(j), p.out ?? Buffer.alloc(0), p.cam ?? Buffer.alloc(0)]), 'application/octet-stream');
      }
      if (url.pathname === '/board/settings' && req.method === 'POST') { const c = {}; for (const k of ['p1', 'p2', 'unique', 'camera']) if (url.searchParams.has(k)) c[k] = Number(url.searchParams.get(k)) >>> 0; return send(200, JSON.stringify(await (await connect()).configure(c))); }
      if (url.pathname.startsWith('/board/')) return send(404, '{}');
      const file = resolve(root, 'app', '.' + (url.pathname === '/' ? '/index.html' : decodeURIComponent(url.pathname)));
      if (!file.startsWith(resolve(root, 'app') + sep)) return send(404, '');
      return send(200, await readFile(file), TYPES[extname(file)] ?? 'text/plain');
    } catch (e) { send(e.code === 'ENOENT' ? 404 : 502, JSON.stringify({ error: e.message })); }
  });
  await new Promise((ok, no) => server.once('error', no).listen(port, '127.0.0.1', ok)); server.calibration = cal.source; server.on('close', () => job?.kill()); return server;
}
if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const { Board } = await import('./board.js');
  const s = await serve(Number(process.argv[2]) || 8190, () => Board.open());
  console.log(`3D vision is running at http://localhost:${s.address().port}/ (lens calibration: ${s.calibration})`);
}

// Checks the depth engine on a real board. Usage: node hardware/board/validate.js     SPDX-License-Identifier: Apache-2.0
// First draw the test scene and run the C++ model on it, with any C++17 compiler and the headers that come with Vitis:
//   python scripts/scene.py 1280 720 build/s720
//   g++ -O3 -std=c++17 -I<Vitis>/include hardware/hls/depth.cpp hardware/testbench/tb_depth.cpp -o build/tb
//   build/tb build/s720 1280 720 1 - 8 40 6      then rename build/s720/out.bin to expected1.bin (1 is the number of kernels)
import { readFileSync, writeFileSync } from 'node:fs';
import { Board } from '../../scripts/board.js';

const dir = new URL('../../build/s720/', import.meta.url), file = n => readFileSync(new URL(n, dir)), results = []; let bad = 0;
const check = (name, pass, detail) => { results.push({ name, pass, detail }); if (!pass) bad++; console.log(`${pass ? 'PASS' : 'FAIL'}  ${name}: ${detail}`); };
const b = await Board.open(), first = await b.state(), W = 1280, H = 720;
check('processors', first.cores.every(c => c.alive && !c.fault), first.cores.map(c => c.name).join(', '));
await b.configure({ p1: 8, p2: 40, unique: 6, camera: 0 });
const map = file('map.bin'); await b.setMap(new Uint8Array(map));
const run = async () => { const s = await b.depth(new Uint8Array(file('raw.bin')), W, H), p = await b.picture({ after: s.frame - 1 }); return { s, p }; };
const { s, p } = await run(), want = file(`expected${s.kernels}.bin`); let differ = 0; for (let i = 0; i < want.length; i++) differ += want[i] !== p.out[i];
check('depth equals the C++ model', !differ, `${differ} of ${want.length} bytes differ`);
const times = []; for (let k = 0; k < 20; k++) times.push((await b.command(2, W, H)).kernelMs); times.sort((a, c) => a - c);
check('kernel time', times[10] < 16.7, `median ${times[10].toFixed(3)} ms, slowest ${times[19].toFixed(3)} ms, ${(1000 / times[10]).toFixed(0)} pictures a second possible, ${(W * H * 128 / times[10] / 1e6).toFixed(1)} G matches/s`);
for (const [w, h, name] of [[W + 1, H, 'odd width'], [W, H + 8, 'too tall']]) { let e = null; await b.command(2, w, h).catch(x => { e = x.message; }); check(`refuses ${name}`, !!e, e ?? 'accepted'); }
b.drop = () => Math.random() < 0.1; const lossy = await run(); b.drop = null;
check('a tenth of packets lost', Buffer.compare(lossy.p.out, p.out) === 0, `${b.resent} requests repeated, result identical`);
await b.configure({ camera: 1 }); let c; for (let k = 0; k < 100; k++) { c = await b.state(); if (c.camera.frames > first.camera.frames + 3 && c.camera.state === 'streaming') break; await new Promise(r => setTimeout(r, 250)); }
check('camera', c.camera.state === 'streaming', `${c.camera.id} ${c.camera.state}, step ${c.camera.step}, ${c.camera.frames} pictures, ${(1000 / c.camera.periodMs).toFixed(2)} a second, ${c.camera.errors} errors`);
const end = await b.state(); check('processors after the tests', end.cores.every(x => x.alive && !x.fault) && !end.trips, `${end.celsius.toFixed(1)} C, ${end.trips} watchdog trips, supervisor's longest run ${end.longestMs.toFixed(2)} ms`);
writeFileSync(new URL('../results.json', dir), JSON.stringify({ results, state: end }, null, 1)); await b.close();
console.log(bad ? `${bad} FAILED` : `ALL ${results.length} PASSED`); process.exit(bad ? 1 : 0);

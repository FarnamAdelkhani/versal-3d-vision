// Talk to the depth engine on a VMK180 over a direct Ethernet cable. Board side: hardware/board/sw/net.h and shared.h.
// UDP can lose packets, so every request is repeated until it is answered, and the board never runs a repeat twice.
// SPDX-License-Identifier: Apache-2.0
import { createSocket } from 'node:dgram';
import { networkInterfaces } from 'node:os';
import { randomInt } from 'node:crypto';

const PORT = 47778, MAGIC = 0x54454e44, ALIVE = 0x48545044, CHUNK = 1440, OP = { state: 1, write: 2, read: 3, run: 4 };
const ADDRESS = process.env.DEPTH_BOARD ?? '169.254.77.180';
const MAP = 0x44000000, SRC = 0x46000000, SOURCE = 0x48000000, CAM = 0x49000000, OUT = 0x4b000000, BANK = 0x800000, BANKS = 3;
export const STATUS = ['ok', 'bad input', 'the FPGA rejected the request', 'stopped by the watchdog', '', 'unknown command'];
const USB = ['off', 'waiting for a camera', 'starting', 'streaming', 'failed, retrying'];
const CORES = ['Cortex-A72 #0', 'Cortex-A72 #1', 'Cortex-R5F #0', 'Cortex-R5F #1'];

export function parse(b) {
  const u = o => b.readUInt32LE(o), f = o => b.readFloatLE(o), hz = u(0x50) || 1e8, ms = o => u(o) / hz * 1000, hex = v => v.toString(16).padStart(4, '0');
  return {
    done: u(0x40), status: u(0x44), kernelCode: u(0x48), kernelCalls: u(0x4c), mhz: u(0x54), kernels: u(0x58),
    kernelMs: ms(0x60), copyMs: ms(0x64), w: u(0x68), h: u(0x6c), frame: u(0x70), front: u(0x74), fromCamera: !!u(0x78), latencyMs: ms(0x7c),
    camera: { state: USB[u(0x80)] ?? '?', step: u(0x8c), id: `${hex(u(0x88) >>> 16)}:${hex(u(0x88) & 0xffff)}`, frames: u(0x90), short: u(0x94), errors: u(0x98), restarts: u(0x9c), periodMs: ms(0xac) },
    trips: u(0xc4), longestMs: u(0xc8) / 6e5, seenFrame: u(0xd0), valid: u(0xd4) / 1000, nearest: u(0xd8) / 16, nearestAt: [u(0xdc) & 0xffff, u(0xdc) >>> 16], scanMs: u(0xe0) / 6e5,
    net: { mbps: u(0x100), port: u(0x104), rx: u(0x108), tx: u(0x10c), errors: u(0x110) }, celsius: f(0x114), hottest: f(0x118),
    cores: CORES.map((name, k) => { const o = 0x140 + 32 * k; return { name, alive: u(o) === ALIVE, beat: u(o + 8), fault: u(o + 12), faultPc: `0x${b.readBigUInt64LE(o + 16).toString(16)}` }; }),
  };
}

export class Board {
  // Looks for the board from each address of this PC on the board's network.
  static async open(wait = 1000) {
    const locals = Object.values(networkInterfaces()).flat().filter(i => i.family === 'IPv4' && i.address.split('.', 2).join() === ADDRESS.split('.', 2).join()).map(i => i.address);
    const tries = await Promise.all(locals.map(async address => { const b = new Board(); try { await b.#bind(address); await b.state(wait); return b; } catch { b.close(); return null; } }));
    const [first, ...rest] = tries.filter(Boolean); for (const b of rest) b.close();
    if (!first) throw new Error(`The depth engine does not answer at ${ADDRESS}. Load it first: hardware/board/load.tcl`);
    return first;
  }
  resent = 0; pending = new Map(); id = randomInt(1, 2 ** 30); queue = Promise.resolve(); drop = null;      // tests set drop to lose packets
  async #bind(address) {
    const s = this.sock = createSocket('udp4');
    s.on('message', m => { if (this.drop?.() || m.length < 16 || m.readUInt32LE(0) !== MAGIC) return; this.pending.get(m.readUInt32LE(8))?.(m.readUInt32LE(4) & 0x7f, m.readUInt32LE(12), m.subarray(16)); });
    await new Promise((ok, no) => { s.once('error', no); s.bind({ address, port: 0 }, ok); });
    s.on('error', () => {}); s.setRecvBufferSize(16 << 20); s.setSendBufferSize(4 << 20);
    await new Promise((ok, no) => s.connect(PORT, ADDRESS, e => e ? no(e) : ok()));
  }
  #request(op, addr, body, take, { quiet = 40, timeout = 3000, again } = {}) {
    if (this.closed) return Promise.reject(new Error('Ethernet link closed'));
    const id = this.id = (this.id + 1) >>> 0;
    const send = (a, d) => { const h = Buffer.alloc(16); h.writeUInt32LE(MAGIC, 0); h.writeUInt32LE(op, 4); h.writeUInt32LE(id, 8); h.writeUInt32LE(a, 12); if (!this.drop?.()) this.sock.send(d ? [h, d] : h, () => {}); };
    return new Promise((ok, no) => {
      let last = performance.now(); const start = last, end = (f, v) => { clearInterval(timer); this.pending.delete(id); f(v); };
      const timer = setInterval(() => {
        const t = performance.now(); if (t - last < quiet) return;
        if (t - start > timeout) { end(no, new Error('no answer from the board')); return this.close(); }
        last = t; this.resent++; if (again) again(send); else send(addr, body);
      }, 10);
      this.pending.set(id, (o, a, d) => { last = performance.now(); const r = take(o, a, d); if (r) end(ok, r); });
      send(addr, body);
    });
  }
  state(timeout = 3000) { return this.#request(OP.state, 0, null, (o, a, d) => o === OP.state && parse(d), { timeout }); }
  async read(addr, bytes) {
    const data = Buffer.allocUnsafe(bytes), have = new Uint8Array(Math.ceil(bytes / CHUNK)), size = n => { const b = Buffer.alloc(4); b.writeUInt32LE(n); return b; }; let left = have.length;
    const again = send => { let sent = 0; for (let k = 0; k < have.length && sent < 8; k++) if (!have[k]) { let e = k; while (e < have.length && !have[e]) e++; send(addr + k * CHUNK, size(Math.min(e * CHUNK, bytes) - k * CHUNK)); sent++; k = e; } };
    await this.#request(OP.read, addr, size(bytes), (o, a, d) => { const at = a - addr, k = at / CHUNK; if (o === OP.read && Number.isInteger(k) && k >= 0 && k < have.length && !have[k] && d.length === Math.min(CHUNK, bytes - at)) { have[k] = 1; left--; d.copy(data, at); } return !left; }, { quiet: 20, again });
    return data;
  }
  async write(addr, view) {
    const all = Buffer.from(view.buffer, view.byteOffset, view.byteLength); let at = 0;
    const lane = async () => { while (at < all.length) { const o = at; at += CHUNK; await this.#request(OP.write, addr + o, all.subarray(o, o + CHUNK), op => op === OP.write); } };
    await Promise.all(Array.from({ length: 32 }, lane));
  }
  settings = { p1: 12, p2: 64, unique: 6, camera: 1 };
  command(cmd, w = 0, h = 0, before) {
    const run = async () => {
      await before?.();
      const { p1, p2, unique, camera } = this.settings, body = Buffer.alloc(28); [cmd, w, h, p1, p2, unique, camera].forEach((v, k) => body.writeUInt32LE(v, 4 * k));
      const s = await this.#request(OP.run, 0, body, (o, a, d) => o === OP.run && parse(d), { quiet: 100, timeout: 8000 });
      if (s.status) throw new Error(STATUS[s.status]);
      return s;
    };
    const p = this.queue.then(run); this.queue = p.catch(() => {}); return p;
  }
  configure(change = {}) { Object.assign(this.settings, change); return this.command(1); }
  setMap(map) { return this.command(1, 0, 0, () => this.write(MAP, map)); }              // takes effect from the next picture
  depth(gray, w, h) { return this.command(2, w, h, () => this.write(SRC, gray)); }
  // The newest picture after `after`: depth and gray, and optionally the camera's own picture. The board keeps three.
  async picture({ after = 0, color = false, timeout = 2000 } = {}) {
    const end = performance.now() + timeout;
    for (;;) {
      const s = await this.state();
      if (s.frame !== after && s.frame) {
        const [out, cam] = await Promise.all([this.read(OUT + BANK * s.front, 3 * s.w * s.h), color && s.fromCamera ? this.read(CAM + BANK * s.front, 4 * s.w * s.h) : null]);
        const now = await this.state();
        if (now.frame - s.frame < BANKS - 1) return { state: { ...now, frame: s.frame, w: s.w, h: s.h, fromCamera: s.fromCamera }, out, cam };
      } else if (performance.now() > end) return { state: s };
      else await new Promise(r => setTimeout(r, 8));
    }
  }
  source(s) { return this.read(SOURCE + 0x200000 * s.front, 2 * s.w * s.h); }                // the camera's gray stereo picture
  async close() { this.closed = true; try { this.sock?.close(); } catch { /* already closed */ } }
}

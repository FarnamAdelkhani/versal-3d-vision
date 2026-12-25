// Drive an installed Chrome or Edge over the DevTools protocol, without npm packages.
// SPDX-License-Identifier: Apache-2.0
import { spawn } from 'node:child_process';
import { existsSync, mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';


const PATHS = [process.env.CHROME, 'C:/Program Files/Google/Chrome/Application/chrome.exe', 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', '/usr/bin/google-chrome', '/usr/bin/chromium', '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'];
export async function open(start, path, { width = 1920, height = 1080, args = [] } = {}) {
  const exe = PATHS.find(p => p && existsSync(p));
  if (!exe) throw new Error('Chrome or Edge not found. Set CHROME to its path.');
  const server = await start(), dir = mkdtempSync(join(tmpdir(), 'depth-'));
  const proc = spawn(exe, ['--headless=new', '--remote-debugging-port=0', `--user-data-dir=${dir}`, '--no-first-run', '--enable-unsafe-webgpu', '--use-angle=default', '--hide-scrollbars', `--window-size=${width},${height}`, ...args, 'about:blank'], { stdio: ['ignore', 'ignore', 'pipe'] });
  const url = await new Promise((ok, no) => { let s = ''; const t = setTimeout(() => no(new Error('browser did not start')), 20000); proc.stderr.on('data', d => { s += d; const m = s.match(/ws:\/\/\S+/); if (m) { clearTimeout(t); ok(m[0]); } }); });
  const targets = await (await fetch(`http://${new URL(url).host}/json`)).json();
  const ws = new WebSocket(targets.find(t => t.type === 'page').webSocketDebuggerUrl); await new Promise((ok, no) => { ws.onopen = ok; ws.onerror = no; });
  let id = 0; const wait = new Map(), logs = [];
  ws.onmessage = ({ data }) => {
    const m = JSON.parse(data);
    if (m.id) { const [ok, no] = wait.get(m.id); wait.delete(m.id); m.error ? no(new Error(m.error.message)) : ok(m.result); }
    if (m.method === 'Runtime.consoleAPICalled') logs.push(m.params.args.map(a => a.value ?? a.description).join(' '));
    if (m.method === 'Runtime.exceptionThrown') logs.push(m.params.exceptionDetails.exception?.description ?? m.params.exceptionDetails.text);
  };
  const send = (method, params = {}) => new Promise((ok, no) => { wait.set(++id, [ok, no]); ws.send(JSON.stringify({ id, method, params })); });
  await send('Runtime.enable'); await send('Page.enable');
  await send('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: 1, mobile: false });
  const page = {
    logs, send,
    async eval(expression, userGesture = false) { const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true, userGesture }); if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description ?? r.exceptionDetails.text); return r.result.value; },
    async until(expr, ms = 30000) { const end = Date.now() + ms; while (!(await page.eval(expr))) { if (Date.now() > end) throw new Error(`timed out: ${expr}\n${logs.join('\n')}`); await new Promise(r => setTimeout(r, 50)); } },
    async goto(p) { await send('Page.navigate', { url: `http://127.0.0.1:${server.address().port}${p}` }); await page.until('document.readyState === "complete"'); },
    async shot(format = 'png', quality) { return Buffer.from((await send('Page.captureScreenshot', { format, quality })).data, 'base64'); },
    async close() { await send('Browser.close').catch(() => {}); server.close(); ws.close(); await new Promise(r => { proc.exitCode !== null ? r() : proc.once('exit', r); }); await new Promise(r => setTimeout(r, 300)); try { rmSync(dir, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 }); } catch { /* browser may still hold a lock */ } },
  };
  await page.goto(path);
  return page;
}

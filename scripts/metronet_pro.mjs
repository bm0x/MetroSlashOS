#!/usr/bin/env node
// ============================================================================
// METRONET PRO — ZERO-DEPENDENCY CHROMIUM/EDGE REMOTE RENDERING BRIDGE
// ============================================================================
// Renders full modern HTML5 + CSS3 + JS websites in real headless Chrome/Edge
// at 800x388 (mobile-friendly touch scale!) and streams raw 16-bit RGB565
// frames directly to MetroSlashOS over local Wi-Fi in ~100-250 ms.
//
// Usage: node scripts/metronet_pro.mjs [port=8787]
// Requires: Node.js 22+ and Chrome or Microsoft Edge (zero npm packages!)
// ============================================================================

import http from 'node:http';
import zlib from 'node:zlib';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawn } from 'node:child_process';

const PORT = parseInt(process.argv[2] || '8787', 10);
const CDP_PORT = 9223;
const VIEW_W = 800;
const VIEW_H = 388;

function findBrowser() {
  const candidates = [
    process.env.CHROME_PATH,
    'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe',
    'C:\\Program Files (x86)\\Google\\Chrome\\Application\\chrome.exe',
    'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe',
    'C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe',
    '/usr/bin/chromium',
    '/usr/bin/google-chrome'
  ].filter(Boolean);
  for (const p of candidates) {
    if (fs.existsSync(p)) return p;
  }
  throw new Error('No Chrome/Edge executable found. Set CHROME_PATH env var.');
}

// Fast pure-JS PNG -> RGB565 little-endian decoder (supports RGB & RGBA, 8-bit, all 5 filters)
function pngToRgb565(pngBuf, targetW, targetH) {
  let pos = 8;
  let w = 0, h = 0, bitDepth = 0, colorType = 0;
  const idatChunks = [];
  while (pos + 8 <= pngBuf.length) {
    const len = pngBuf.readUInt32BE(pos);
    const type = pngBuf.toString('ascii', pos + 4, pos + 8);
    const data = pngBuf.subarray(pos + 8, pos + 8 + len);
    pos += 12 + len;
    if (type === 'IHDR') {
      w = data.readUInt32BE(0);
      h = data.readUInt32BE(4);
      bitDepth = data[8];
      colorType = data[9];
    } else if (type === 'IDAT') {
      idatChunks.push(data);
    } else if (type === 'IEND') {
      break;
    }
  }
  if (bitDepth !== 8 || (colorType !== 2 && colorType !== 6)) {
    throw new Error(`Unsupported PNG format: bitDepth=${bitDepth} colorType=${colorType}`);
  }
  const bpp = colorType === 6 ? 4 : 3;
  const stride = w * bpp;
  const raw = zlib.inflateSync(Buffer.concat(idatChunks));
  const recon = Buffer.allocUnsafe(h * stride);

  const paeth = (a, b, c) => {
    const p = a + b - c;
    const pa = Math.abs(p - a), pb = Math.abs(p - b), pc = Math.abs(p - c);
    return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
  };

  let inOff = 0;
  for (let y = 0; y < h; y++) {
    const filter = raw[inOff++];
    const rowOff = y * stride;
    const prevOff = (y - 1) * stride;
    for (let x = 0; x < stride; x++) {
      const byte = raw[inOff++];
      const a = x >= bpp ? recon[rowOff + x - bpp] : 0;
      const b = y > 0 ? recon[prevOff + x] : 0;
      const c = (x >= bpp && y > 0) ? recon[prevOff + x - bpp] : 0;
      let val = byte;
      if (filter === 1) val = (byte + a) & 0xFF;
      else if (filter === 2) val = (byte + b) & 0xFF;
      else if (filter === 3) val = (byte + ((a + b) >> 1)) & 0xFF;
      else if (filter === 4) val = (byte + paeth(a, b, c)) & 0xFF;
      recon[rowOff + x] = val;
    }
  }

  const out = Buffer.alloc(targetW * targetH * 2);
  const copyW = Math.min(w, targetW);
  const copyH = Math.min(h, targetH);
  for (let y = 0; y < copyH; y++) {
    let src = y * stride;
    let dst = y * targetW * 2;
    for (let x = 0; x < copyW; x++) {
      const r = recon[src];
      const g = recon[src + 1];
      const b = recon[src + 2];
      src += bpp;
      const rgb565 = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
      out[dst++] = rgb565 & 0xFF;
      out[dst++] = (rgb565 >> 8) & 0xFF;
    }
  }
  return out;
}

class CdpClient {
  constructor() {
    this.ws = null;
    this.nextId = 1;
    this.pending = new Map();
    this.proc = null;
  }

  async start() {
    const exe = findBrowser();
    const profileDir = path.join(os.tmpdir(), 'metronet_pro_profile');
    fs.mkdirSync(profileDir, { recursive: true });
    console.log(`[MetroNet PRO] Launching headless browser: ${exe}`);
    this.proc = spawn(exe, [
      '--headless=new',
      `--remote-debugging-port=${CDP_PORT}`,
      `--user-data-dir=${profileDir}`,
      '--disable-gpu',
      '--no-first-run',
      '--no-default-browser-check',
      `--window-size=${VIEW_W},${VIEW_H}`,
      'about:blank'
    ], { stdio: 'ignore' });

    let wsUrl = null;
    for (let i = 0; i < 40; i++) {
      try {
        const res = await fetch(`http://127.0.0.1:${CDP_PORT}/json/list`);
        const pages = await res.json();
        const page = pages.find(p => p.type === 'page' && p.webSocketDebuggerUrl);
        if (page) { wsUrl = page.webSocketDebuggerUrl; break; }
      } catch {}
      await new Promise(r => setTimeout(r, 250));
    }
    if (!wsUrl) throw new Error('Timed out waiting for Chromium CDP endpoint');

    this.ws = new WebSocket(wsUrl);
    await new Promise((resolve, reject) => {
      this.ws.addEventListener('open', resolve, { once: true });
      this.ws.addEventListener('error', reject, { once: true });
    });
    this.ws.addEventListener('message', (ev) => {
      const msg = JSON.parse(ev.data.toString());
      if (msg.id && this.pending.has(msg.id)) {
        const { resolve, reject } = this.pending.get(msg.id);
        this.pending.delete(msg.id);
        if (msg.error) reject(new Error(msg.error.message));
        else resolve(msg.result);
      }
    });

    await this.send('Page.enable');
    // Touch-friendly 800x388 mobile viewport so links & buttons are easy to tap on 7" LCD!
    await this.send('Emulation.setDeviceMetricsOverride', {
      width: VIEW_W,
      height: VIEW_H,
      deviceScaleFactor: 1,
      mobile: true
    });
    await this.send('Emulation.setUserAgentOverride', {
      userAgent: 'Mozilla/5.0 (Linux; Android 14; MetroSlashOS) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/128.0.0.0 Mobile Safari/537.36'
    });
    await this.navigate('https://es.m.wikipedia.org/wiki/ESP32');
    console.log('[MetroNet PRO] Chromium CDP connected and ready!');
  }

  send(method, params = {}) {
    const id = this.nextId++;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject });
      this.ws.send(JSON.stringify({ id, method, params }));
    });
  }

  async navigate(url) {
    await this.send('Page.navigate', { url });
    await new Promise(r => setTimeout(r, 1500));
  }

  async captureRgb565() {
    const { data } = await this.send('Page.captureScreenshot', { format: 'png' });
    const pngBuf = Buffer.from(data, 'base64');
    return pngToRgb565(pngBuf, VIEW_W, VIEW_H);
  }

  async click(x, y) {
    await this.send('Input.dispatchMouseEvent', { type: 'mousePressed', x, y, button: 'left', clickCount: 1 });
    await this.send('Input.dispatchMouseEvent', { type: 'mouseReleased', x, y, button: 'left', clickCount: 1 });
    await new Promise(r => setTimeout(r, 450));
  }

  async scroll(dy) {
    await this.send('Input.dispatchMouseEvent', { type: 'mouseWheel', x: VIEW_W / 2, y: VIEW_H / 2, deltaX: 0, deltaY: dy });
    await new Promise(r => setTimeout(r, 220));
  }

  async typeText(text) {
    await this.send('Input.insertText', { text });
    await this.send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Enter', code: 'Enter', windowsVirtualKeyCode: 13 });
    await this.send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Enter', code: 'Enter', windowsVirtualKeyCode: 13 });
    await new Promise(r => setTimeout(r, 900));
  }

  async back() {
    await this.send('Runtime.evaluate', { expression: 'history.back()' });
    await new Promise(r => setTimeout(r, 500));
  }

  stop() {
    try { this.ws?.close(); } catch {}
    try { this.proc?.kill(); } catch {}
  }
}

const cdp = new CdpClient();
let busy = Promise.resolve();

function enqueue(fn) {
  const next = busy.then(fn, fn);
  busy = next.catch(() => {});
  return next;
}

await cdp.start();

const server = http.createServer(async (req, res) => {
  try {
    const u = new URL(req.url, `http://127.0.0.1:${PORT}`);
    if (u.pathname === '/health') {
      res.writeHead(200, { 'Content-Type': 'application/json' });
      res.end(JSON.stringify({ ok: true, w: VIEW_W, h: VIEW_H }));
      return;
    }

    const buf = await enqueue(async () => {
      if (u.pathname === '/frame') {
        const target = u.searchParams.get('url');
        if (target) {
          console.log(`[PRO] Navigate -> ${target}`);
          await cdp.navigate(target);
        }
        return await cdp.captureRgb565();
      }
      if (u.pathname === '/input') {
        const type = u.searchParams.get('type');
        if (type === 'click') {
          const x = parseInt(u.searchParams.get('x') || '400', 10);
          const y = parseInt(u.searchParams.get('y') || '190', 10);
          console.log(`[PRO] Click (${x}, ${y})`);
          await cdp.click(x, y);
        } else if (type === 'scroll') {
          const dy = parseInt(u.searchParams.get('dy') || '220', 10);
          console.log(`[PRO] Scroll dy=${dy}`);
          await cdp.scroll(dy);
        } else if (type === 'text') {
          const q = u.searchParams.get('q') || '';
          console.log(`[PRO] Type "${q}"`);
          await cdp.typeText(q);
        } else if (type === 'back') {
          console.log('[PRO] Back');
          await cdp.back();
        }
        return await cdp.captureRgb565();
      }
      return null;
    });

    if (!buf) {
      res.writeHead(404); res.end('Not found'); return;
    }
    res.writeHead(200, {
      'Content-Type': 'application/octet-stream',
      'Content-Length': buf.length,
      'Cache-Control': 'no-store'
    });
    res.end(buf);
  } catch (err) {
    console.error('[PRO] Error:', err.message);
    res.writeHead(500, { 'Content-Type': 'text/plain' });
    res.end(err.message);
  }
});

server.listen(PORT, '0.0.0.0', () => {
  const ips = Object.values(os.networkInterfaces()).flat()
    .filter(n => n && n.family === 'IPv4' && !n.internal)
    .map(n => n.address);
  console.log(`\n=== METRONET PRO BRIDGE READY ===`);
  for (const ip of ips) console.log(`  http://${ip}:${PORT}`);
  console.log(`Set this URL in MetroSlashOS Browser -> PRO\n`);
});

process.on('SIGINT', () => { cdp.stop(); process.exit(0); });
process.on('SIGTERM', () => { cdp.stop(); process.exit(0); });

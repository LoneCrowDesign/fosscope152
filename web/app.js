import { Parser, decodeFrame, frameSeries, decodeSlot, toVolts, SCREENS, MODES, PLOT_W, PLOT_H, DIV, RANGES } from './proto.js';
import { measure, spectrum, si, MEAS_KEYS, MEAS_NAMES, MEAS_SHORT, MEAS_UNITS } from './dsp.js';

const $ = (id) => document.getElementById(id);
const enc = new TextEncoder();
const DEMO = new URLSearchParams(location.search).has('demo');
const MID = PLOT_H / 2;
const NOISE_DIV = 0.1;     // smallest swing, in divisions, that counts as an edge
const TIMEBASES = ['50us', '100us', '200us', '500us', '1ms', '2ms', '5ms', '10ms', '20ms', '50ms',
  '100ms', '200ms', '500ms', '1s', '2s', '5s', '10s'];

/* ---------- Connection ---------- */

let port = null, writer = null, connected = false;
let pending = [];          // commands sent and not yet answered, oldest first
let screen = 0;            // the scope's screen, SCREENS index
let latest = null;         // newest decoded frame
let lastSeq = -1;

const parser = new Parser(onLine, onBinary);

function setConn(text) { $('conn').textContent = text; }

const SCOPE_USB = { usbVendorId: 0x1209, usbProductId: 0x0001 };
const HELD_KEY = 'fosscope.disconnected';   // set while the user's own Disconnect holds
let opening = false;

async function connect() {
  if (connected) {
    try { sessionStorage.setItem(HELD_KEY, '1'); } catch { }
    await disconnect();
    return;
  }
  try { sessionStorage.removeItem(HELD_KEY); } catch { }
  let p;
  try {
    p = await navigator.serial.requestPort({ filters: [SCOPE_USB] });
  } catch (e) {
    setConn(e.name === 'NotFoundError' ? 'No port chosen' : 'Could not choose a port, ' + e.message);
    return;
  }
  await openPort(p);
}

async function openPort(p) {
  if (opening || connected) return;
  opening = true;
  try {
    await p.open({ baudRate: 115200, bufferSize: 1 << 16 });
    await p.setSignals({ dataTerminalReady: true });
  } catch (e) {
    try { await p.close(); } catch { }
    setConn('Could not open the port, which another program may hold. ' + e.message);
    opening = false;
    return;
  }
  opening = false;
  port = p;
  writer = port.writable.getWriter();
  connected = true;
  pending = [];
  ctlState();
  $('connect').textContent = 'Disconnect';
  readLoop();
  try {
    const v = await send('ver');
    setConn(v.lines.find((l) => /^fosscope /.test(l)) || 'Connected');   // a stream still running can put frame bytes first
    await send('stream 1');
  } catch (e) {
    setConn('No reply, is fosscope running? ' + e.message);
  }
}

async function disconnect() {
  try { await send('stream 0', 500); } catch { /* the port may be gone */ }
  connected = false;
  try { writer.releaseLock(); await port.readable.cancel(); } catch { }
  try { await port.close(); } catch { }
  port = writer = null;
  $('connect').textContent = 'Connect';
  setConn('Not connected');
  ctlState();
}

async function readLoop() {
  while (connected && port && port.readable) {
    const reader = port.readable.getReader();
    try {
      for (;;) {
        const { value, done } = await reader.read();
        if (done) break;
        parser.feed(value);
      }
    } catch (e) {
      setConn('Connection lost, ' + e.message);
    } finally {
      reader.releaseLock();
    }
    if (!connected) break;
    connected = false;
    try { writer.releaseLock(); } catch { }
    try { await port.close(); } catch { }
    port = writer = null;
    $('connect').textContent = 'Connect';
    ctlState();
  }
}

function onLine(line) {
  if (/^screen \d+$/.test(line)) { setScreen(+line.slice(7)); return; }
  const p = pending[0];
  if (!p) return;
  if (line === 'ok' || line.startsWith('err')) {
    pending.shift();
    clearTimeout(p.timer);
    if (p.dead) return;
    if (line === 'ok') p.resolve(p);
    else p.reject(new Error(line.slice(4)));
  } else {
    p.lines.push(line);
  }
}

function onBinary(h, bytes) {
  if (h.kind === 'frame') {
    try { onFrame(decodeFrame(bytes), bytes); } catch (e) { setConn(e.message); }
  } else if (pending[0]) {
    pending[0].bin = { ...h, bytes };
  }
}

// Sends one command line. The scope answers in order, so a command can go
// out before earlier ones finish. A command that times out keeps its place
// in the queue, where its late reply lands and drops.
function send(cmd, timeout = 4000) {
  if (!connected) return Promise.reject(new Error('not connected'));
  return new Promise((resolve, reject) => {
    const p = { cmd, lines: [], resolve, reject };
    p.timer = setTimeout(() => { p.dead = true; reject(new Error('no reply to ' + cmd)); }, timeout);
    pending.push(p);
    // A command that never went out gets no reply, so it leaves the queue.
    writer.write(enc.encode(cmd + '\n')).catch((e) => {
      const i = pending.indexOf(p);
      if (i >= 0) pending.splice(i, 1);
      clearTimeout(p.timer);
      if (!p.dead) reject(e);
    });
  });
}

/* ---------- Buttons ---------- */

// A press holds the button down on the scope for 300 ms and renews that
// while held. Release ends it, but never before 80 ms, so the scope's main
// loop sees even a quick tap.
const held = {};
function keyDown(name) {
  if (held[name] || !connected) return;
  held[name] = { t0: performance.now(), timer: setInterval(() => send(`key ${name} 300`).catch(() => {}), 150) };
  send(`key ${name} 300`).catch(() => {});
  document.querySelectorAll(`[data-key="${name}"]`).forEach((b) => b.classList.add('on'));
}
function keyUp(name) {
  const h = held[name];
  if (!h) return;
  clearInterval(h.timer);
  delete held[name];
  const ms = performance.now() - h.t0;
  send(`key ${name} ${ms < 80 ? Math.round(80 - ms) : 1}`).catch(() => {});
  document.querySelectorAll(`[data-key="${name}"]`).forEach((b) => b.classList.remove('on'));
  if (screen !== 0) setTimeout(() => { shotWanted = true; }, 120);
}
document.querySelectorAll('[data-key]').forEach((b) => {
  b.addEventListener('pointerdown', (e) => { b.setPointerCapture(e.pointerId); keyDown(b.dataset.key); });
  b.addEventListener('pointerup', () => keyUp(b.dataset.key));
  b.addEventListener('pointercancel', () => keyUp(b.dataset.key));
});
const KEYMAP = { ArrowUp: 'up', ArrowDown: 'down', ArrowLeft: 'left', ArrowRight: 'right', Enter: 'ok', m: 'mode', a: 'auto', ' ': 'run' };
window.addEventListener('keydown', (e) => {
  const k = KEYMAP[e.key.length === 1 ? e.key.toLowerCase() : e.key];
  if (!k || tab !== 'live' || e.target.tagName === 'SELECT') return;
  e.preventDefault();
  if (!e.repeat) keyDown(k);
});
window.addEventListener('keyup', (e) => {
  const k = KEYMAP[e.key.length === 1 ? e.key.toLowerCase() : e.key];
  if (k) keyUp(k);
});
window.addEventListener('blur', () => Object.keys(held).forEach(keyUp));

/* ---------- Tabs ---------- */

let tab = 'lab';
document.querySelectorAll('[data-tab]').forEach((b) => b.addEventListener('click', () => {
  tab = b.dataset.tab;
  document.querySelectorAll('[data-tab]').forEach((x) => x.classList.toggle('active', x === b));
  $('live').classList.toggle('hidden', tab !== 'live');
  $('lab').classList.toggle('hidden', tab !== 'lab');
  sizeCanvases();
  labDirty = true;
}));

/* ---------- Live ---------- */

const live = $('liveCanvas'), lc = live.getContext('2d');
const LX = 20, LY = 12, LS = 2.4;            // plot origin and scale on the live canvas
let liveDirty = false, shotWanted = false, shotBusy = false, shotImage = null;

function setScreen(n) {
  screen = n;
  ctlState();
  shotImage = null;
  shotWanted = n !== 0;
  liveDirty = true;
}

const meas250 = { sum: null, n: 0, at: 0, text: '' };

function onFrame(f, raw) {
  const fresh = f.seq !== lastSeq;
  lastSeq = f.seq;
  if (f.run && latest && !latest.run) halted = false;
  latest = f;
  if (screen !== 0) setScreen(0);
  liveDirty = true;
  syncControls(f);
  if (f.gen && !genBusy) { gen = f.gen; showGen(); }
  if (fresh && f.valid) {
    const s = frameSeries(f);
    newLiveSeries(s, f, raw);
    const m = measure(s.v, s.dt, NOISE_DIV * s.vdiv);
    if (m) {
      if (!meas250.sum) meas250.sum = MEAS_KEYS.map(() => [0, 0]);
      MEAS_KEYS.forEach((k, i) => { if (m[k] !== null) { meas250.sum[i][0] += m[k]; meas250.sum[i][1]++; } });
      meas250.n++;
    }
  }
  if (performance.now() - meas250.at >= 250 && meas250.sum) {
    meas250.text = f.meas.map((id) => {
      const [sum, n] = meas250.sum[id] || [0, 0];
      return MEAS_SHORT[id] + ' ' + (n ? si(sum / n, MEAS_UNITS[id]) : '--');
    }).join('   ');
    meas250.sum = null;
    meas250.at = performance.now();
  }
}

function span(text, cls, color) {
  return `<span class="${cls || ''}" style="${color ? 'color:' + color : ''}">${text}</span>`;
}

function drawStatus(f) {
  const fc = (i) => (f.focus === i ? 'f' : '');
  const armed = f.run && f.mode === 2;
  const slope = f.pulse ? (f.slope === 1 ? 'P-' : 'P+') : ['/', '\\', '/\\'][f.slope];
  let slot = '';
  if (f.focus === 6) slot = span('Pos', 'f');
  else if (f.focus >= 7) slot = `<span style="background:${f.editing ? '#fff' : f.focus === 7 ? 'var(--c1)' : 'var(--c2)'};color:${f.editing ? '#000' : '#fff'}">C${f.focus - 6}</span>`;
  $('status').innerHTML = [
    span(!f.run ? 'STOP' : armed ? 'ARM' : 'RUN', '', !f.run ? 'var(--red)' : armed ? 'var(--trace)' : 'var(--green)'),
    span(f.vdivText, fc(0), f.probe10 ? 'var(--orange)' : ''),
    span(f.tdivText, fc(1)),
    span(f.dc ? 'DC' : 'AC', fc(2)),
    span(slope, fc(3), 'var(--cyan)'),
    span(f.levelText, fc(4), 'var(--cyan)'),
    span(MODES[f.mode], fc(5), 'var(--cyan)'),
    span(f.state, '', 'var(--scr-dim)'),
    span(f.clipped ? 'CLIP' : '', '', 'var(--red)'),
    slot,
  ].join('');
}

function cursorText(f) {
  const nom = f.nominal * (f.probe10 ? 10 : 1) / 1e6;
  const v1 = f.curV[0] * nom / 10, v2 = f.curV[1] * nom / 10;
  const dt = (f.curT[1] - f.curT[0]) * 1e3 / f.rateMhz;
  return `<span style="color:var(--c1)">1: ${si(v1, 'V')}</span>  <span style="color:var(--c2)">2: ${si(v2, 'V')}</span>  dV ${si(v2 - v1, 'V')}  dT ${si(dt, 's')}` +
    (dt ? `  ${si(1 / Math.abs(dt), 'Hz')}` : '');
}

function drawLive() {
  const W = live.width, H = live.height;
  lc.fillStyle = '#000';
  lc.fillRect(0, 0, W, H);
  if (screen !== 0) {
    $('status').innerHTML = span(SCREENS[screen] || '', '', 'var(--scr-dim)');
    $('measLine').textContent = '';
    if (shotImage) {
      const s = Math.min(W / 320, H / 240);
      lc.imageSmoothingEnabled = false;
      lc.drawImage(shotImage, (W - 320 * s) / 2, (H - 240 * s) / 2, 320 * s, 240 * s);
    }
    return;
  }
  const f = latest;
  if (!f) return;
  drawStatus(f);
  $('measLine').innerHTML = f.focus >= 7 ? cursorText(f) : meas250.text;

  const X = (col) => LX + col * LS, Y = (row) => LY + row * LS;
  lc.fillStyle = '#484848';
  for (let c = 0; c <= PLOT_W; c += DIV) for (let r = 0; r <= PLOT_H; r += 5) lc.fillRect(X(c) - 1, Y(r) - 1, 2, 2);
  for (let r = 0; r <= PLOT_H; r += DIV) for (let c = 0; c <= PLOT_W; c += 5) lc.fillRect(X(c) - 1, Y(r) - 1, 2, 2);

  if (f.valid) {
    const w = f.wave, g = DIV * f.uv100 / (100 * f.frameNominal);
    lc.strokeStyle = '#ffe14d';
    lc.lineWidth = 2;
    lc.beginPath();
    for (let k = w.from; k < PLOT_W; k++) {
      const row = Math.max(0, Math.min(PLOT_H - 1, MID - w.vpos - (f.samples[k] - w.zero) * g));
      k === w.from ? lc.moveTo(X(k), Y(row)) : lc.lineTo(X(k), Y(row));
    }
    lc.stroke();
  }
  const tri = (x, y, dir, color) => {
    lc.fillStyle = color;
    lc.beginPath();
    lc.moveTo(x, y);
    lc.lineTo(x - dir * 10, y - 6);
    lc.lineTo(x - dir * 10, y + 6);
    lc.fill();
  };
  const zeroRow = Math.max(0, Math.min(PLOT_H, MID - f.vpos));
  tri(LX - 2, Y(zeroRow), 1, '#ffe14d');
  const trigRow = Math.max(0, Math.min(PLOT_H, MID - f.vpos - f.trig * DIV / 10));
  tri(X(PLOT_W) + 2, Y(trigRow), -1, '#33e0ff');
  lc.fillStyle = '#33e0ff';
  lc.fillRect(X(PLOT_W / 2) - 1, LY - 10, 3, 8);

  if (f.axisLabels) drawLiveAxes(f, X, Y);

  if (f.focus >= 7) {
    lc.setLineDash([6, 4]);
    lc.lineWidth = 1.5;
    for (let i = 0; i < 2; i++) {
      const on = f.focus - 7 === i;
      lc.strokeStyle = i ? (on ? '#50ff50' : '#289628') : (on ? '#ff60ff' : '#aa46aa');
      const row = MID - f.vpos - f.curV[i] * DIV / 10;
      lc.beginPath();
      lc.moveTo(X(0), Y(row)); lc.lineTo(X(PLOT_W), Y(row));
      lc.moveTo(X(f.curT[i]), Y(0)); lc.lineTo(X(f.curT[i]), Y(PLOT_H));
      lc.stroke();
    }
    lc.setLineDash([]);
  }
}

// si() without trailing zeros or the space, as 1.5V or -800µs.
const siShort = (x, u) => si(x, u).replace(/(\.\d*?)0+(?= )/, '$1').replace(/\.(?= )/, '').replace(' ', '');

// The scope's axis labels, as axis_build in src/scope.c places them.
function drawLiveAxes(f, X, Y) {
  const vdiv = f.nominal * (f.probe10 ? 10 : 1) / 1e6;
  const roll = f.timebase >= 10 && (f.mode !== 2 || f.run), colS = 1e3 / f.rateMhz;
  lc.fillStyle = lc.strokeStyle = '#828282';
  lc.font = `${10 * LS * 0.75}px ui-monospace, Menlo, monospace`;
  lc.textBaseline = 'bottom';
  lc.textAlign = 'left';
  lc.lineWidth = 2;
  for (let k = PLOT_H / DIV; k >= -PLOT_H / DIV; k--) {
    const level = MID - f.vpos - k * DIV;
    if (level < 11 || level > PLOT_H - 14) continue;
    lc.beginPath(); lc.moveTo(X(0), Y(level)); lc.lineTo(X(6), Y(level)); lc.stroke();
    lc.fillText(k ? siShort(k * vdiv, 'V') : '0', X(1), Y(level - 1));
  }
  lc.textAlign = 'center';
  for (let col = 2 * DIV; col < PLOT_W; col += 2 * DIV) {
    const t = (col - (roll ? PLOT_W : PLOT_W / 2)) * colS;
    lc.fillText(t ? siShort(t, 's') : '0', X(col), Y(PLOT_H - 1));
  }
}

async function takeShot() {
  shotBusy = true;
  shotWanted = false;
  try {
    const r = await send('shot', 6000);
    if (r.bin && screen !== 0) {
      const { w, h, bytes } = r.bin, img = new ImageData(w, h);
      for (let i = 0; i < w * h; i++) {
        const c = bytes[2 * i] | bytes[2 * i + 1] << 8;
        img.data[4 * i] = (c >> 11) << 3;
        img.data[4 * i + 1] = ((c >> 5) & 63) << 2;
        img.data[4 * i + 2] = (c & 31) << 3;
        img.data[4 * i + 3] = 255;
      }
      shotImage = await createImageBitmap(img);
      liveDirty = true;
    }
  } catch { /* the next tick asks again */ }
  shotBusy = false;
}

// Off the trace screen the scope sends no frames, so the live view shows
// screenshots, about two a second while the Live tab is open.
setInterval(() => {
  if (connected && screen !== 0 && tab === 'live' && !shotBusy && (shotWanted || !shotImage || Date.now() % 1000 < 250))
    takeShot();
}, 250);

/* ---------- Lab ---------- */

const main = $('mainPlot'), fftC = $('fftPlot'), trendC = $('trendPlot'), barC = $('histBar');
let labDirty = true;
let source = 'live';
let deep = null, slot = null; // { t, v, dt }
let view = null, follow = true;
const cur = { tA: null, tB: null, vA: null, vB: null };
let persist = false;
const stats = MEAS_KEYS.map(() => ({ min: Infinity, max: -Infinity, sum: 0, n: 0, now: null }));
const T0 = performance.now();

/* Frame history. Every new frame from the stream lands here once, with
   its own measurements, and the live trace view, averaging, persistence,
   the trend and the export all read it. Frame numbers count from the
   page's first frame, so one survives older frames leaving the window.
   viewN is the frame shown, or null to follow the newest. */
const hist = { frames: [], base: 0, viewN: null, flagged: null };

function histEnd() { return hist.base + hist.frames.length - 1; }
function histGet(n) { return hist.frames[n - hist.base]; }
function shownN() { return hist.viewN ?? histEnd(); }

// raw is the frame as the scope sent it, which a session file keeps.
function makeEntry(f, raw, t, wall, s = frameSeries(f)) {
  const key = `${f.wave.range}/${f.wave.timebase}/${f.wave.probe10}/${f.wave.from}/${f.wave.zero}`;
  return { f, raw, m: measure(s.v, s.dt, NOISE_DIV * s.vdiv), key, t, wall };
}

function newLiveSeries(s, f, raw) {
  if (loaded) clearHistory();
  const e = makeEntry(f, raw, (performance.now() - T0) / 1000, Date.now(), s), m = e.m;
  hist.frames.push(e);
  unsaved = true;
  const failed = maskOn() && maskFails(e, s);
  const flag = hist.flagged || $('flagStop').checked ? isFlagged(e) : false;
  if (hist.flagged) hist.flagged.push(flag);
  const keep = +$('histWindow').value, drop = hist.frames.findIndex((x) => x.t >= e.t - keep);
  if (drop > 0) {
    hist.frames.splice(0, drop);
    if (hist.flagged) hist.flagged.splice(0, drop);
    hist.base += drop;
    if (hist.viewN !== null && hist.viewN < hist.base) hist.viewN = hist.base;
  }
  if (source === 'live' && hist.viewN === null && m) addStats(gated() ? measureOf(s) || {} : m);
  if (follow && source === 'live' && hist.viewN === null) matchView();
  if ((failed && $('maskStop').checked) || (flag && $('flagStop').checked)) haltOnFail(histEnd());
  labDirty = true;
}

// Frame n as volts, averaged with up to Average - 1 frames before it that
// share its settings.
function seriesAt(n, avg = +$('average').value) {
  const e = histGet(n);
  if (!e) return null;
  const s = frameSeries(e.f);
  let k = 1;
  for (let j = n - 1; k < avg && j >= hist.base; j--) {
    const p = histGet(j);
    if (p.key !== e.key) break;
    const v = frameSeries(p.f).v;
    for (let i = 0; i < s.v.length; i++) s.v[i] += v[i];
    k++;
  }
  if (k > 1) s.v = s.v.map((x) => x / k);
  return { ...s, frame: e.f, entry: e, n };
}

/* Flags mark frames worth finding again, those with CLIP and those where
   the chosen measurement passes the threshold. */
const SI_PREFIX = { n: 1e-9, u: 1e-6, 'µ': 1e-6, m: 1e-3, k: 1e3, M: 1e6 };
function parseSi(text) {
  const m = /^\s*(-?[\d.]+)\s*([nuµmkM]?)/.exec(text);
  return m ? +m[1] * (SI_PREFIX[m[2]] || 1) : NaN;
}
function isFlagged(e) {
  if ($('flagClip').checked && e.f.clipped) return true;
  if (maskOn() && maskFails(e)) return true;
  const lim = parseSi($('flagValue').value), x = e.m && e.m[MEAS_KEYS[+$('flagMeas').value]];
  if (!isFinite(lim) || x === null || x === undefined) return false;
  const pct = MEAS_UNITS[+$('flagMeas').value] === '%' ? 100 : 1;
  return $('flagOp').value === '>' ? x * pct > lim : x * pct < lim;
}
function reflag() {
  hist.flagged = hist.frames.map(isFlagged);
  labDirty = true;
}
function nextFlag(dir) {
  if (!hist.flagged) reflag();
  for (let i = shownN() - hist.base + dir; i >= 0 && i < hist.frames.length; i += dir)
    if (hist.flagged[i]) { showFrame(hist.base + i); return; }
}

function showFrame(n) {
  if (!hist.frames.length) return;
  n = Math.max(hist.base, Math.min(histEnd(), n));
  hist.viewN = n === histEnd() && hist.viewN === null ? null : n;
  if (source !== 'live') { source = 'live'; $('source').value = 'live'; }
  const e = histGet(n);
  if (e.m) addStats(e.m, true);
  if (follow) matchView();
  labDirty = true;
}
function goLive() {
  hist.viewN = null;
  halted = false;
  labDirty = true;
}

function addStats(m, nowOnly) {
  MEAS_KEYS.forEach((k, i) => {
    const x = m[k], st = stats[i];
    st.now = x;
    if (x === null || x === undefined || nowOnly) return;
    st.min = Math.min(st.min, x); st.max = Math.max(st.max, x); st.sum += x; st.n++;
  });
}
function resetStats() { stats.forEach((s) => Object.assign(s, { min: Infinity, max: -Infinity, sum: 0, n: 0, now: null })); }

/* With "between cursors" on, the table and spectrum take only the samples
   from t1 to t2. The trend, flags and history export keep whole frames. */
function gated() { return $('gate').checked && cur.tA !== null; }
function gate(d) {
  if (!d || !gated()) return d;
  const a = Math.min(cur.tA, cur.tB), b = Math.max(cur.tA, cur.tB);
  const i0 = Math.max(0, Math.ceil((a - d.t[0]) / d.dt - 1e-9));
  const i1 = Math.min(d.v.length - 1, Math.floor((b - d.t[0]) / d.dt + 1e-9));
  return { ...d, t: d.t.slice(i0, i1 + 1), v: d.v.slice(i0, i1 + 1) };
}
function measureOf(d) { const g = gate(d); return g && g.v.length >= 2 ? measure(g.v, g.dt, NOISE_DIV * (d.vdiv || 0)) : null; }

// Statistics restart when the gate changes, so they never mix two spans.
function regate() {
  resetStats();
  const d = current();
  if (d && source !== 'live') addStats(measureOf(d) || {});
  labDirty = true;
}

/* While the view follows the live stream, the measurement table and cursor
   readout show the mean over the last 250 ms of frames, as the scope's
   bottom line does, and refresh four times a second. On a history frame, a
   deep capture or a saved waveform they show that trace alone. */
const SMOOTH_S = 0.25;
function smoothing() { return source === 'live' && hist.viewN === null && hist.frames.length > 1; }
function recentEntries() {
  const fr = hist.frames, end = fr[fr.length - 1], out = [];
  for (let i = fr.length - 1; i >= 0 && fr[i].t > end.t - SMOOTH_S && out.length < 64; i--)
    if (fr[i].key === end.key) out.push(fr[i]);
  return out;
}
// Mean of each measurement over the entries, or null where fewer than half
// of them have one, as with a frequency most frames find no period for.
function meanMeasures(list) {
  const out = {};
  MEAS_KEYS.forEach((k) => {
    let sum = 0, n = 0;
    for (const m of list) if (m && m[k] !== null && m[k] !== undefined) { sum += m[k]; n++; }
    out[k] = n && n * 2 >= list.length ? sum / n : null;
  });
  return out;
}
function nowMeasures() {
  if (!smoothing()) { const d = current(); return d ? measureOf(d) : null; }
  return meanMeasures(recentEntries().map((e) => (gated() ? measureOf(frameSeries(e.f)) : e.m)));
}

function current() {
  if (source === 'live') return hist.frames.length ? seriesAt(shownN()) : null;
  return source === 'deep' ? deep : slot;
}

// The scope's own window, 8 divisions of its V/div around its zero line.
function matchView() {
  const d = current();
  if (!d) return;
  let nominal, vpos, probe;
  if (source === 'slot') { nominal = slot.nominal; vpos = slot.wave.vpos; probe = slot.wave.probe10; }
  else if (d.frame) { nominal = d.frame.nominal; vpos = d.frame.vpos; probe = d.frame.probe10; }
  else return;
  const vdiv = nominal * (probe ? 10 : 1) / 1e6;
  const t0 = source === 'deep' ? 0 : -PLOT_W / 2 * d.dt;
  const t1 = source === 'deep' ? d.t[d.t.length - 1] : PLOT_W / 2 * d.dt;
  const vTop = (MID - vpos) / DIV * vdiv;   // row 0
  setView(t0, t1, vTop - PLOT_H / DIV * vdiv, vTop);
}

function fitView() {
  const d = current();
  if (!d || !d.v.length) return;
  let lo = Math.min(...d.v), hi = Math.max(...d.v);
  if (hi - lo < 1e-6) { lo -= 0.5; hi += 0.5; }
  const pad = (hi - lo) * 0.08;
  setView(d.t[0], d.t[d.t.length - 1], lo - pad, hi + pad);
}

function setView(t0, t1, v0, v1) {
  const fresh = !view;
  view = { t0, t1, v0, v1 };
  const inT = (x) => x !== null && x >= t0 && x <= t1, inV = (x) => x !== null && x >= v0 && x <= v1;
  if (fresh || !inT(cur.tA) || !inT(cur.tB)) {
    cur.tA = t0 + (t1 - t0) * 0.3; cur.tB = t0 + (t1 - t0) * 0.7;
    if ($('gate').checked) regate();
  }
  if (fresh || !inV(cur.vA) || !inV(cur.vB)) { cur.vA = v0 + (v1 - v0) * 0.3; cur.vB = v0 + (v1 - v0) * 0.7; }
  labDirty = true;
}

const PAD = { l: 64, r: 12, t: 10, b: 26 };
function plotBox(c) {
  const dpr = devicePixelRatio || 1;
  const t = c === barC ? 4 : PAD.t, b = c === barC ? 4 : PAD.b;   // the bar shares only the side margins
  return { x0: PAD.l * dpr, y0: t * dpr, x1: c.width - PAD.r * dpr, y1: c.height - b * dpr, dpr };
}

function niceTicks(a, b, n) {
  const span = b - a;
  if (!(span > 0)) return [];
  const raw = span / n, mag = 10 ** Math.floor(Math.log10(raw));
  const step = [1, 2, 2.5, 5, 10].map((m) => m * mag).find((s) => s >= raw);
  const out = [];
  for (let x = Math.ceil(a / step) * step; x <= b + step * 1e-9; x += step) out.push(Math.abs(x) < step * 1e-9 ? 0 : x);
  return out;
}

// Grid lines a whole number of divisions apart, or a half, fifth or tenth
// of one when zoomed in, counted from zero. The step is the smallest that
// keeps at most max lines in view.
function divTicks(a, b, div, max) {
  let step = div / 10;
  for (let k = 0; (b - a) / step > max; k++) step = div / 10 * [1, 2, 5][k % 3] * 10 ** Math.floor(k / 3);
  const out = [];
  for (let i = Math.ceil(a / step - 1e-9); i * step <= b + step * 1e-9; i++) out.push({ x: i * step, i, step });
  return out;
}

// xdiv and ydiv are the trace's own division sizes, which set the grid when
// given. Without them it falls on round numbers.
function axes(ctx, box, xr, yr, xu, yu, xdiv = 0, ydiv = 0) {
  const { x0, y0, x1, y1, dpr } = box;
  const plain = (a, b, n) => niceTicks(a, b, n).map((x, i, all) => ({ x, i, step: all[1] - all[0] || 1 }));
  const xs = xdiv ? divTicks(xr[0], xr[1], xdiv, 16) : plain(xr[0], xr[1], 8);
  const ys = ydiv ? divTicks(yr[0], yr[1], ydiv, 12) : plain(yr[0], yr[1], 6);
  const X = (x) => x0 + (x - xr[0]) / (xr[1] - xr[0]) * (x1 - x0), Y = (y) => y1 - (y - yr[0]) / (yr[1] - yr[0]) * (y1 - y0);
  ctx.font = `${11 * dpr}px ui-monospace, Menlo, monospace`;
  ctx.lineWidth = 1;
  ctx.fillStyle = '#8a929c';
  ctx.strokeStyle = '#2a2f37';
  for (const { x } of xs) { ctx.beginPath(); ctx.moveTo(X(x), y0); ctx.lineTo(X(x), y1); ctx.stroke(); }
  for (const { x: y } of ys) { ctx.beginPath(); ctx.moveTo(x0, Y(y)); ctx.lineTo(x1, Y(y)); ctx.stroke(); }

  // Ticks at fifths of each grid step along the bottom and left edges, as
  // on the scope's axes, while they stay 5 px apart.
  ctx.strokeStyle = '#6f7782';
  const minor = (ticks, n, along) => {
    if (ticks.length < 2) return;
    const step = ticks[0].step / 5;
    if (Math.abs(n(step) - n(0)) < 5 * dpr) return;
    for (let i = Math.ceil(ticks[0].x / step) - 5; i * step <= ticks[ticks.length - 1].x + 5 * step; i++) if (i % 5) along(i * step);
  };
  minor(xs, X, (x) => { if (x < xr[0] || x > xr[1]) return; ctx.beginPath(); ctx.moveTo(X(x), y1); ctx.lineTo(X(x), y1 - 5 * dpr); ctx.stroke(); });
  minor(ys, Y, (y) => { if (y < yr[0] || y > yr[1]) return; ctx.beginPath(); ctx.moveTo(x0, Y(y)); ctx.lineTo(x0 + 5 * dpr, Y(y)); ctx.stroke(); });

  // Labels skip lines where they would crowd, keeping the one at zero, and
  // any that would run off the canvas or into the time labels.
  const xLabel = (x) => si(x, xu), yLabel = (y) => (yu === 'dBV' ? y.toFixed(0) + ' dBV' : yu === '#' ? (Number.isInteger(y) ? String(y) : '') : si(y, yu));
  const every = (ticks, gap, need) => (ticks.length < 2 ? 1 : Math.max(1, Math.ceil(need / gap)));
  const xGap = xs.length > 1 ? Math.abs(X(xs[1].x) - X(xs[0].x)) : 1, yGap = ys.length > 1 ? Math.abs(Y(ys[1].x) - Y(ys[0].x)) : 1;
  const xEvery = every(xs, xGap, Math.max(...xs.map(({ x }) => ctx.measureText(xLabel(x)).width)) + 10 * dpr);
  const yEvery = every(ys, yGap, 16 * dpr);
  ctx.fillStyle = '#8a929c';
  ctx.textAlign = 'center';
  ctx.textBaseline = 'top';
  for (const { x, i } of xs) {
    const w = ctx.measureText(xLabel(x)).width / 2;
    if (i % xEvery === 0 && X(x) - w >= 0 && X(x) + w <= ctx.canvas.width) ctx.fillText(xLabel(x), X(x), y1 + 5 * dpr);
  }
  ctx.textAlign = 'right';
  ctx.textBaseline = 'middle';
  for (const { x: y, i } of ys) if (i % yEvery === 0 && Y(y) <= y1 - 6 * dpr) ctx.fillText(yLabel(y), x0 - 6 * dpr, Y(y));
}

function drawMain() {
  const ctx = main.getContext('2d'), box = plotBox(main), { x0, y0, x1, y1, dpr } = box;
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, main.width, main.height);
  const d = current();
  if (!d || !view) {
    ctx.fillStyle = '#8a929c';
    ctx.font = `${13 * dpr}px system-ui`;
    ctx.textAlign = 'center';
    ctx.fillText(source === 'live' ? 'Waiting for frames from the trace screen' : source === 'deep' ? 'No deep capture yet' : 'Choose a saved waveform', main.width / 2, main.height / 2);
    return;
  }
  axes(ctx, box, [view.t0, view.t1], [view.v0, view.v1], 's', 'V', source === 'deep' ? 0 : DIV * d.dt, d.vdiv || 0);
  const px = (t) => x0 + (t - view.t0) / (view.t1 - view.t0) * (x1 - x0);
  const py = (v) => y1 - (v - view.v0) / (view.v1 - view.v0) * (y1 - y0);
  ctx.save();
  ctx.beginPath(); ctx.rect(x0, y0, x1 - x0, y1 - y0); ctx.clip();
  const line = (s, color, width) => {
    ctx.strokeStyle = color; ctx.lineWidth = width * dpr;
    ctx.beginPath();
    s.t.forEach((t, i) => (i ? ctx.lineTo(px(t), py(s.v[i])) : ctx.moveTo(px(t), py(s.v[i]))));
    ctx.stroke();
  };
  if (ref) {
    const rt = (i) => ref.t0 + i * ref.dt;
    if (maskOn()) {
      ctx.fillStyle = 'rgba(90,150,255,.16)';
      ctx.beginPath();
      ref.hi.forEach((v, i) => (i ? ctx.lineTo(px(rt(i)), py(v)) : ctx.moveTo(px(rt(i)), py(v))));
      for (let i = ref.lo.length - 1; i >= 0; i--) ctx.lineTo(px(rt(i)), py(ref.lo[i]));
      ctx.fill();
    }
    ctx.strokeStyle = 'rgba(220,230,255,.45)'; ctx.lineWidth = dpr;
    ctx.beginPath();
    ref.v.forEach((v, i) => (i ? ctx.lineTo(px(rt(i)), py(v)) : ctx.moveTo(px(rt(i)), py(v))));
    ctx.stroke();
  }
  if (persist && source === 'live') {
    for (let j = Math.max(hist.base, d.n - 31); j < d.n; j++) {
      const p = histGet(j);
      if (p.key === d.entry.key) line(frameSeries(p.f), `rgba(255,225,77,${0.04 + 0.2 * (j - d.n + 32) / 32})`, 1);
    }
  }
  line(d, '#ffe14d', 1.5);
  const bad = maskOn() ? maskTest(d) : null;
  if (bad) {
    ctx.fillStyle = '#ff5050';
    for (const j of bad) ctx.fillRect(px(d.t[j]) - 2 * dpr, py(d.v[j]) - 2 * dpr, 4 * dpr, 4 * dpr);
  }
  if (source === 'live') {
    const f = d.frame, vdiv = f.nominal * (f.probe10 ? 10 : 1) / 1e6;
    const lvl = f.trig / 10 * vdiv;
    ctx.strokeStyle = 'rgba(51,224,255,.5)'; ctx.lineWidth = dpr;
    ctx.beginPath(); ctx.moveTo(x0, py(lvl)); ctx.lineTo(x1, py(lvl)); ctx.stroke();
  }
  if (gated()) {
    const a = px(Math.min(cur.tA, cur.tB)), b = px(Math.max(cur.tA, cur.tB));
    ctx.fillStyle = 'rgba(0,0,0,.6)';
    ctx.fillRect(x0, y0, a - x0, y1 - y0);
    ctx.fillRect(b, y0, x1 - b, y1 - y0);
  }
  ctx.setLineDash([6 * dpr, 4 * dpr]);
  ctx.lineWidth = 1.5 * dpr;
  [['tA', '#ff60ff'], ['tB', '#50ff50']].forEach(([k, c]) => { ctx.strokeStyle = c; ctx.beginPath(); ctx.moveTo(px(cur[k]), y0); ctx.lineTo(px(cur[k]), y1); ctx.stroke(); });
  [['vA', '#ff60ff'], ['vB', '#50ff50']].forEach(([k, c]) => { ctx.strokeStyle = c; ctx.beginPath(); ctx.moveTo(x0, py(cur[k])); ctx.lineTo(x1, py(cur[k])); ctx.stroke(); });
  ctx.restore();
}

function valueAt(d, t) {
  if (!d || !d.t.length || t < d.t[0] || t > d.t[d.t.length - 1]) return null;
  const x = (t - d.t[0]) / d.dt, i = Math.min(Math.floor(x), d.v.length - 2), f = x - i;
  return d.v[i] * (1 - f) + d.v[i + 1] * f;
}

function smoothValueAt(t) {
  if (!smoothing()) return valueAt(current(), t);
  let sum = 0, n = 0;
  for (const e of recentEntries()) { const x = valueAt(frameSeries(e.f), t); if (x !== null) { sum += x; n++; } }
  return n ? sum / n : null;
}
function drawReadout() {
  const dt = cur.tB - cur.tA, a = smoothValueAt(cur.tA), b = smoothValueAt(cur.tB);
  const rows = [
    ['t1', si(cur.tA, 's'), 'c1'], ['t2', si(cur.tB, 's'), 'c2'], ['Δt', si(dt, 's')], ['1/Δt', dt ? si(1 / Math.abs(dt), 'Hz') : '--'],
    ['trace at t1', si(a, 'V'), 'c1'], ['trace at t2', si(b, 'V'), 'c2'], ['Δ trace', a !== null && b !== null ? si(b - a, 'V') : '--'],
    ['v1', si(cur.vA, 'V'), 'c1'], ['v2', si(cur.vB, 'V'), 'c2'], ['Δv', si(cur.vB - cur.vA, 'V')],
  ];
  $('readout').innerHTML = view ? rows.map(([k, v, c]) => `<dt${c ? ` class="${c}"` : ''}>${k}</dt><dd>${v}</dd>`).join('') : '';
}

function drawTable() {
  const now = nowMeasures();
  $('nowNote').textContent = smoothing() ? 'Now is the mean of the last 250 ms.' : 'Now is the trace shown.';
  $('measTable').innerHTML = MEAS_KEYS.map((k, i) => {
    const s = stats[i], u = MEAS_UNITS[i];
    return `<tr><td title="${MEAS_NAMES[i]}">${MEAS_SHORT[i]}</td><td>${si(now && now[k], u)}</td><td>${s.n ? si(s.min, u) : '--'}</td><td>${s.n ? si(s.max, u) : '--'}</td><td>${s.n ? si(s.sum / s.n, u) : '--'}</td></tr>`;
  }).join('');
}

/* While following live, the spectrum averages power over its own count of
   frames, independent of the trace's averaging, and draws persistence and
   a max hold. A history frame shows its own spectrum alone, against the
   max hold as it stood. Frames share
   a spectrum only with frames of the same settings and gate. A small cache
   keeps each recent frame's spectrum, since the persistence and averaging
   reuse them on every draw. */
const specCache = new Map();   // entry -> { gk, db }, newest last
const fftState = { persist: false, hold: null, holdOn: false, holdKey: '', top: null };
const gateKey = () => (gated() ? `${cur.tA},${cur.tB}` : 'all');

function specOf(e) {
  const gk = gateKey(), c = specCache.get(e);
  if (c && c.gk === gk) return c.sp;
  const g = gate(frameSeries(e.f));
  const sp = g.v.length >= 16 ? spectrum(g.v, g.dt) : null;
  specCache.delete(e);
  specCache.set(e, { gk, sp });
  if (specCache.size > 160) specCache.delete(specCache.keys().next().value);
  return sp;
}

// Up to n spectra of frames ending at frame `at` that share its settings.
function specRun(at, n) {
  const e = histGet(at), out = [];
  for (let j = at; j >= hist.base && out.length < n; j--) {
    const p = histGet(j);
    if (p.key !== e.key) break;
    const sp = specOf(p);
    if (sp && (!out.length || sp.db.length === out[0].db.length)) out.push(sp);
  }
  return out;
}

function powerMean(list) {
  const n = list[0].db.length, db = new Float64Array(n);
  for (let k = 0; k < n; k++) {
    let p = 0;
    for (const s of list) p += 10 ** (s.db[k] / 10);
    db[k] = 10 * Math.log10(p / list.length);
  }
  return { f: list[0].f, db };
}

function drawFft() {
  const ctx = fftC.getContext('2d'), box = plotBox(fftC), { x0, y0, x1, y1, dpr } = box;
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, fftC.width, fftC.height);
  const d = current(), live = smoothing() && d && d.entry;
  let sp = null, ghosts = [], count = 1;
  if (live) {
    const run = specRun(d.n, Math.max(+$('fftAvg').value, fftState.persist ? 24 : 1));
    if (run.length) {
      const avg = run.slice(0, +$('fftAvg').value);
      sp = avg.length > 1 ? powerMean(avg) : avg[0];
      count = avg.length;
      if (fftState.persist) ghosts = run.slice(1);
    }
  } else if (d && d.entry) {
    sp = specOf(d.entry);
  } else {
    const g = gate(d);
    if (g && g.v.length >= 16) sp = spectrum(g.v, g.dt);
  }
  if (!sp) {
    $('fftInfo').textContent = d && gated() ? 'Widen the cursors to 16 samples or more for a spectrum' : '';
    return;
  }
  const { f, db } = sp;
  const holdKey = `${d.entry ? d.entry.key : source}/${gateKey()}/${db.length}`;
  if (fftState.holdOn && (live || !d.entry)) {
    if (!fftState.hold || fftState.holdKey !== holdKey) { fftState.hold = Float64Array.from(db); fftState.holdKey = holdKey; }
    else for (let k = 0; k < db.length; k++) fftState.hold[k] = Math.max(fftState.hold[k], db[k]);
  }
  const hold = fftState.holdOn && fftState.hold && fftState.hold.length === db.length ? fftState.hold : null;
  let top = -200;
  for (let k = 1; k < db.length; k++) top = Math.max(top, db[k], hold ? hold[k] : -200);
  // The scale moves in 10 dB steps, and only once the peak leaves the top
  // 20 dB of it, so it holds still while the signal does.
  const want = Math.ceil(top / 10) * 10 + 10;
  if (fftState.top === null || want > fftState.top || want < fftState.top - 20) fftState.top = want;
  const yr = [fftState.top - 90, fftState.top], xr = [0, f[f.length - 1]];
  axes(ctx, box, xr, yr, 'Hz', 'dBV');
  const px = (x) => x0 + (x - xr[0]) / (xr[1] - xr[0]) * (x1 - x0);
  const py = (y) => y1 - (Math.min(Math.max(y, yr[0]), yr[1]) - yr[0]) / (yr[1] - yr[0]) * (y1 - y0);
  const curve = (arr, color, width) => {
    ctx.strokeStyle = color; ctx.lineWidth = width * dpr;
    ctx.beginPath();
    for (let k = 0; k < f.length; k++) (k ? ctx.lineTo(px(f[k]), py(arr[k])) : ctx.moveTo(px(f[k]), py(arr[k])));
    ctx.stroke();
  };
  ghosts.forEach((g, i) => curve(g.db, `rgba(51,224,255,${0.04 + 0.16 * (1 - i / ghosts.length)})`, 1));
  if (hold) curve(hold, 'rgba(255,150,0,.8)', 1);
  curve(db, '#33e0ff', 1.2);
  let p = 1;
  for (let k = 2; k < db.length - 1; k++) if (db[k] > db[p]) p = k;
  // Parabolic interpolation between the peak bin and its neighbours.
  const a = db[p - 1], b = db[p], c = db[p + 1], off = (a - 2 * b + c) ? 0.5 * (a - c) / (a - 2 * b + c) : 0;
  const pf = (p + off) * (f[1] - f[0]), pdb = b - 0.25 * (a - c) * off;
  const n = gate(d).v.length;
  $('fftInfo').textContent = `Peak ${si(pf, 'Hz')} at ${pdb.toFixed(1)} dBV, ${n} samples${gated() ? ' between cursors' : ''}`
    + `${count > 1 ? `, power mean of ${count} frames` : ''}, bins ${si(f[1] - f[0], 'Hz')}`;
}
$('fftAvg').addEventListener('change', () => { labDirty = true; });
$('fftPersist').addEventListener('click', (e) => { fftState.persist = !fftState.persist; e.target.classList.toggle('on', fftState.persist); labDirty = true; });
$('fftHold').addEventListener('click', (e) => {
  fftState.holdOn = !fftState.holdOn;
  fftState.hold = null;
  e.target.classList.toggle('on', fftState.holdOn);
  labDirty = true;
});

// The trend's zoom, in history seconds and its measurement's units, with
// null fitting every kept frame. The histogram counts the trend's span. A
// span the kept frames have all left falls back to fitting them.
const trendView = { t: null, v: null, shownV: null };
function histRange(c) {
  const fr = hist.frames, all = [fr[0].t, fr[fr.length - 1].t];
  if (c !== trendC || !trendView.t) return all;
  if (trendView.t[1] < all[0] || trendView.t[0] > all[1]) { trendView.t = null; return all; }
  return trendView.t;
}
// Pixel x of history time t, on the shared time axis of the trend and the
// history bar.
function histX(box, t, r) {
  return box.x0 + (t - r[0]) / (r[1] - r[0] || 1) * (box.x1 - box.x0);
}
function histAtX(c, clientX) {
  const fr = hist.frames;
  if (!fr.length) return null;
  const r = c.getBoundingClientRect(), box = plotBox(c), x = (clientX - r.left) * box.dpr, [t0, t1] = histRange(c);
  const t = t0 + (x - box.x0) / (box.x1 - box.x0) * (t1 - t0);
  let lo = 0, hi = fr.length - 1;
  while (lo < hi) { const mid = (lo + hi) >> 1; if (fr[mid].t < t) lo = mid + 1; else hi = mid; }
  if (lo > 0 && t - fr[lo - 1].t < fr[lo].t - t) lo--;
  return hist.base + lo;
}

// Flag ticks and the shown frame, along the top of a history-time plot.
function drawHistMarks(ctx, box, r) {
  const { x0, x1, y0, y1, dpr } = box, inside = (x) => x >= x0 - dpr && x <= x1 + dpr;
  if (!hist.flagged) reflag();
  ctx.fillStyle = '#ff5050';
  let last = -1;
  hist.frames.forEach((e, i) => {
    if (!hist.flagged[i]) return;
    const x = Math.round(histX(box, e.t, r));
    if (x !== last && inside(x)) ctx.fillRect(x - dpr / 2, y0, dpr, 6 * dpr);
    last = x;
  });
  if (hist.viewN !== null) {
    const x = histX(box, histGet(hist.viewN).t, r);
    ctx.fillStyle = '#fff';
    if (inside(x)) ctx.fillRect(x - dpr, y0, 2 * dpr, y1 - y0);
  }
}

// Each point is the mean of one interval's frames, anchored to whole
// intervals so points stay put as frames arrive, and the band spans their
// lowest and highest. An interval narrower than a pixel widens to one.
function drawTrend() {
  const ctx = trendC.getContext('2d'), box = plotBox(trendC);
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, trendC.width, trendC.height);
  const i = +$('trendMeas').value, key = MEAS_KEYS[i], unit = MEAS_UNITS[i], fr = hist.frames;
  if (fr.length < 2) { $('trendInfo').textContent = ''; return; }
  const { x0, x1, y0, y1, dpr } = box, [t0, t1] = histRange(trendC);
  const binW = Math.max(+$('trendBin').value, (t1 - t0) / ((x1 - x0) / dpr));
  const vals = [];
  for (const e of fr) {
    const x = e.m && e.m[key];
    if (x !== null && x !== undefined && e.t >= t0 - binW && e.t <= t1 + binW) vals.push([e.t, x]);
  }
  if (vals.length < 2) { $('trendInfo').textContent = `No ${MEAS_NAMES[i].toLowerCase()} in view.`; return; }
  const bins = [];
  let b = null, n = 0, sum = 0, sq = 0, mn = Infinity, mx = -Infinity;
  for (const [t, x] of vals) {
    if (t >= t0 && t <= t1) { n++; sum += x; sq += x * x; mn = Math.min(mn, x); mx = Math.max(mx, x); }
    const k = Math.floor(t / binW);
    if (!b || b.k !== k) bins.push(b = { k, t: 0, sum: 0, n: 0, mn: x, mx: x });
    b.t += t; b.sum += x; b.n++; b.mn = Math.min(b.mn, x); b.mx = Math.max(b.mx, x);
  }
  for (const q of bins) { q.t /= q.n; q.mean = q.sum / q.n; }

  const band = $('trendRange').checked;
  let lo = Infinity, hi = -Infinity;
  for (const q of bins) { lo = Math.min(lo, band ? q.mn : q.mean); hi = Math.max(hi, band ? q.mx : q.mean); }
  if (hi - lo < Math.abs(hi) * 1e-6 + 1e-12) { lo -= Math.abs(lo) * 0.01 + 1e-9; hi += Math.abs(hi) * 0.01 + 1e-9; }
  const pad = (hi - lo) * 0.1, yr = trendView.v || [lo - pad, hi + pad];
  trendView.shownV = yr;
  axes(ctx, box, [t0, t1], yr, 's', unit);
  const py = (y) => y1 - (y - yr[0]) / (yr[1] - yr[0]) * (y1 - y0), px = (t) => histX(box, t, [t0, t1]);
  ctx.save();
  ctx.beginPath(); ctx.rect(x0, y0, x1 - x0, y1 - y0); ctx.clip();

  // A gap of three intervals, or a second, splits the line, as when the
  // scope was stopped.
  const runs = [[]], gap = Math.max(3 * binW, 1);
  bins.forEach((q, j) => { if (j && q.t - bins[j - 1].t > gap) runs.push([]); runs[runs.length - 1].push(q); });
  for (const run of runs) {
    if (band) {
      ctx.fillStyle = 'rgba(255,225,77,.25)';
      ctx.beginPath();
      run.forEach((q, j) => (j ? ctx.lineTo(px(q.t), py(q.mx)) : ctx.moveTo(px(q.t), py(q.mx))));
      for (let j = run.length - 1; j >= 0; j--) ctx.lineTo(px(run[j].t), py(run[j].mn));
      ctx.closePath();
      ctx.fill();
      if (run.length === 1) { ctx.fillRect(px(run[0].t) - dpr, py(run[0].mx), 2 * dpr, py(run[0].mn) - py(run[0].mx)); }
    }
    ctx.strokeStyle = ctx.fillStyle = '#ffe14d'; ctx.lineWidth = 2 * dpr;
    if (run.length === 1) { ctx.beginPath(); ctx.arc(px(run[0].t), py(run[0].mean), 2 * dpr, 0, 7); ctx.fill(); continue; }
    ctx.beginPath();
    run.forEach((q, j) => (j ? ctx.lineTo(px(q.t), py(q.mean)) : ctx.moveTo(px(q.t), py(q.mean))));
    ctx.stroke();
  }
  ctx.restore();
  drawHistMarks(ctx, box, [t0, t1]);

  const mean = sum / n, sd = Math.sqrt(Math.max(0, sq / n - mean * mean));
  const fmt = (x) => si(x, unit);
  $('trendInfo').textContent = (n ? `${n} frames${trendView.t ? ' in view' : ''}, mean ${fmt(mean)}, σ ${fmt(sd)}, from ${fmt(mn)} to ${fmt(mx)}. ` : 'No frames in view. ')
    + `The line is the mean over ${si(binW, 's')}${band ? ', the band its range' : ''}.`;
}

function drawHistBar() {
  const ctx = barC.getContext('2d'), box = plotBox(barC);
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, barC.width, barC.height);
  const fr = hist.frames, { x0, x1, y0, y1, dpr } = box;
  ctx.fillStyle = '#1d2228';
  ctx.fillRect(x0, y0, x1 - x0, y1 - y0);
  if (fr.length < 2) { $('histInfo').textContent = fr.length ? '1 frame' : 'No frames yet'; return; }
  drawHistMarks(ctx, box, histRange(barC));
  const n = shownN(), e = histGet(n), age = fr[fr.length - 1].t - e.t;
  const clock = new Date(e.wall).toTimeString().slice(0, 8) + '.' + String(e.wall % 1000).padStart(3, '0');
  const flags = hist.flagged ? hist.flagged.filter(Boolean).length : 0;
  $('histInfo').textContent = (hist.viewN === null ? 'Live' : `Frame ${n - hist.base + 1} of ${fr.length}, ${si(age, 's')} before newest`) +
    `, ${clock}, ${fr.length} frames over ${si(fr[fr.length - 1].t - fr[0].t, 's')}, ${flags} flagged`;
  $('histLive').classList.toggle('on', hist.viewN === null);
}

$('trendMeas').innerHTML = MEAS_NAMES.map((n, i) => `<option value="${i}"${i === 2 ? ' selected' : ''}>${n}</option>`).join('');

/* Dragging on the plot moves a cursor or pans, and the wheel zooms. */
let drag = null;
function mainCoords(e) {
  const r = main.getBoundingClientRect(), dpr = devicePixelRatio || 1;
  return { x: (e.clientX - r.left) * dpr, y: (e.clientY - r.top) * dpr };
}
main.addEventListener('pointerdown', (e) => {
  if (!view) return;
  main.setPointerCapture(e.pointerId);
  const { x, y } = mainCoords(e), box = plotBox(main);
  const px = (t) => box.x0 + (t - view.t0) / (view.t1 - view.t0) * (box.x1 - box.x0);
  const py = (v) => box.y1 - (v - view.v0) / (view.v1 - view.v0) * (box.y1 - box.y0);
  const near = [['tA', Math.abs(px(cur.tA) - x)], ['tB', Math.abs(px(cur.tB) - x)], ['vA', Math.abs(py(cur.vA) - y)], ['vB', Math.abs(py(cur.vB) - y)]]
    .sort((a, b) => a[1] - b[1])[0];
  drag = near[1] < 8 * box.dpr ? { cursor: near[0] } : { pan: { x, y, view: { ...view } } };
});
main.addEventListener('pointermove', (e) => {
  if (!drag || !view) return;
  const { x, y } = mainCoords(e), box = plotBox(main);
  const tAt = (px) => view.t0 + (px - box.x0) / (box.x1 - box.x0) * (view.t1 - view.t0);
  const vAt = (py) => view.v0 + (box.y1 - py) / (box.y1 - box.y0) * (view.v1 - view.v0);
  if (drag.cursor) {
    cur[drag.cursor] = drag.cursor[0] === 't' ? tAt(x) : vAt(y);
  } else {
    const p = drag.pan, v = p.view;
    const dt = (x - p.x) / (box.x1 - box.x0) * (v.t1 - v.t0), dv = (y - p.y) / (box.y1 - box.y0) * (v.v1 - v.v0);
    view = { t0: v.t0 - dt, t1: v.t1 - dt, v0: v.v0 + dv, v1: v.v1 + dv };
    follow = false;
  }
  labDirty = true;
});
main.addEventListener('pointerup', () => {
  if (drag && drag.cursor && drag.cursor[0] === 't' && gated()) regate();
  drag = null;
});
$('gate').addEventListener('change', regate);
main.addEventListener('wheel', (e) => {
  if (!view) return;
  e.preventDefault();
  // The vertical wheel zooms volts. A horizontal scroll, or Shift with the
  // wheel, zooms time.
  const across = Math.abs(e.deltaX) > Math.abs(e.deltaY);
  const { x, y } = mainCoords(e), box = plotBox(main), k = Math.exp((across ? e.deltaX : e.deltaY) * 0.0015);
  if (!across && !e.shiftKey) {
    const v = view.v0 + (box.y1 - y) / (box.y1 - box.y0) * (view.v1 - view.v0);
    view = { ...view, v0: v - (v - view.v0) * k, v1: v + (view.v1 - v) * k };
  } else {
    const t = view.t0 + (x - box.x0) / (box.x1 - box.x0) * (view.t1 - view.t0);
    view = { ...view, t0: t - (t - view.t0) * k, t1: t + (view.t1 - t) * k };
  }
  follow = false;
  labDirty = true;
}, { passive: false });

$('source').addEventListener('change', (e) => { source = e.target.value; resetStats(); follow = true; const d = current(); if (d) { if (source !== 'live') addStats(measureOf(d) || {}); matchView(); } labDirty = true; });
$('average').addEventListener('change', () => { labDirty = true; });
$('persist').addEventListener('click', (e) => { persist = !persist; e.target.classList.toggle('on', persist); labDirty = true; });
$('fit').addEventListener('click', () => { follow = false; fitView(); });
$('match').addEventListener('click', () => { follow = true; matchView(); });
$('statsReset').addEventListener('click', () => { resetStats(); labDirty = true; });
for (const id of ['trendMeas', 'trendBin', 'trendRange']) $(id).addEventListener('change', () => { trendView.v = null; labDirty = true; });
$('trendFit').addEventListener('click', () => { trendView.t = trendView.v = null; labDirty = true; });

// The same wheel as the trace, the vertical wheel zooming values and a
// sideways scroll or Shift and the wheel zooming time, about the pointer.
trendC.addEventListener('wheel', (e) => {
  if (hist.frames.length < 2 || !trendView.shownV) return;
  e.preventDefault();
  const across = Math.abs(e.deltaX) > Math.abs(e.deltaY), k = Math.exp((across ? e.deltaX : e.deltaY) * 0.0015);
  const r = trendC.getBoundingClientRect(), box = plotBox(trendC);
  const x = (e.clientX - r.left) * box.dpr, y = (e.clientY - r.top) * box.dpr;
  if (!across && !e.shiftKey) {
    const [v0, v1] = trendView.shownV, v = v0 + (box.y1 - y) / (box.y1 - box.y0) * (v1 - v0);
    trendView.v = [v - (v - v0) * k, v + (v1 - v) * k];
  } else {
    const fr = hist.frames, all = [fr[0].t, fr[fr.length - 1].t], [t0, t1] = histRange(trendC);
    const t = t0 + (x - box.x0) / (box.x1 - box.x0) * (t1 - t0), a = t - (t - t0) * k, b = t + (t1 - t) * k;
    trendView.t = a <= all[0] && b >= all[1] ? null : [Math.max(a, all[0]), Math.min(b, all[1])];
  }
  labDirty = true;
}, { passive: false });

/* ---------- Histogram ---------- */

// How one measurement spreads over the frames in the trend's span.
const distC = $('distPlot');
const dist = { bars: null, hover: null, pick: { bar: -1, k: 0 }, note: '' };
$('distMeas').innerHTML = MEAS_NAMES.map((n, i) => `<option value="${i}"${i === 2 ? ' selected' : ''}>${n}</option>`).join('');

function drawDist() {
  const ctx = distC.getContext('2d'), box = plotBox(distC), { x0, x1, y0, y1, dpr } = box;
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, distC.width, distC.height);
  dist.bars = null;
  const i = +$('distMeas').value, key = MEAS_KEYS[i], unit = MEAS_UNITS[i], fr = hist.frames;
  if (fr.length < 2) { $('distInfo').textContent = ''; return; }
  const [t0, t1] = histRange(trendC), list = [];
  fr.forEach((e, j) => {
    const x = e.m && e.m[key];
    if (x !== null && x !== undefined && e.t >= t0 && e.t <= t1) list.push({ x, n: hist.base + j });
  });
  if (list.length < 2) { $('distInfo').textContent = `No ${MEAS_NAMES[i].toLowerCase()} in the trend's span.`; return; }
  const xs = list.map((p) => p.x).sort((a, b) => a - b), N = xs.length, lo = xs[0], hi = xs[N - 1];

  // Auto picks about the square root of the count in bars. Values that sit
  // on a few levels, as voltages on ADC counts do, get bars a whole number
  // of levels wide centred on the levels, so no bar falls between two levels.
  const fixed = +$('distBins').value;
  let w = (hi - lo) / (fixed || Math.max(10, Math.min(60, Math.round(Math.sqrt(N))))), start = lo;
  if (!(w > 0)) { w = Math.abs(lo) * 1e-3 || 1e-9; start = lo - w / 2; }
  else if (!fixed) {
    const levels = [];
    for (const x of xs) if (!levels.length || x - levels[levels.length - 1] > Math.abs(x) * 1e-9) levels.push(x);
    if (levels.length > 1 && levels.length <= N / 4) {
      let q = Infinity;
      for (let k = 1; k < levels.length; k++) q = Math.min(q, levels[k] - levels[k - 1]);
      w = q * Math.max(1, Math.round(w / q));
      start = lo - q / 2;
    }
  }
  const nb = Math.max(1, Math.floor((hi - start) / w) + 1), bars = Array.from({ length: nb }, () => []);
  for (const p of list) bars[Math.min(nb - 1, Math.floor((p.x - start) / w))].push(p.n);
  const top = Math.max(...bars.map((b) => b.length)), xr = [start, start + nb * w], yr = [0, top * 1.12];
  axes(ctx, box, xr, yr, unit, '#');
  const X = (x) => x0 + (x - xr[0]) / (xr[1] - xr[0]) * (x1 - x0), Y = (c) => y1 - c / yr[1] * (y1 - y0);
  const bw = (x1 - x0) / nb, gap = bw > 6 * dpr ? 2 * dpr : 0;
  bars.forEach((b, k) => {
    if (!b.length) return;
    ctx.fillStyle = k === dist.hover ? '#fff3a0' : '#ffe14d';
    ctx.fillRect(x0 + k * bw + gap / 2, Y(b.length), Math.max(dpr, bw - gap), y1 - Y(b.length));
  });
  dist.bars = { bars, x0, bw };

  const mean = xs.reduce((a, b) => a + b, 0) / N, sd = Math.sqrt(xs.reduce((a, b) => a + (b - mean) ** 2, 0) / N);
  const pc = (q) => xs[Math.round(q * (N - 1))];
  ctx.strokeStyle = 'rgba(51,224,255,.8)'; ctx.lineWidth = dpr; ctx.setLineDash([4 * dpr, 3 * dpr]);
  ctx.beginPath(); ctx.moveTo(X(mean), y0); ctx.lineTo(X(mean), y1); ctx.stroke(); ctx.setLineDash([]);
  const shown = histGet(shownN()), sx = shown && shown.m && shown.m[key];
  if (sx !== null && sx !== undefined && shown.t >= t0 && shown.t <= t1) {
    ctx.fillStyle = '#fff';
    ctx.fillRect(X(sx) - dpr, y0, 2 * dpr, y1 - y0);
  }

  const fmt = (x) => si(x, unit), b = dist.hover !== null && bars[dist.hover];
  $('distInfo').textContent = dist.note || (b
    ? `${fmt(start + dist.hover * w)} to ${fmt(start + (dist.hover + 1) * w)}, ${b.length} frames, ${(b.length / N * 100).toFixed(1)} %. Click to step through them.`
    : `${N} frames${trendView.t ? ' in the trend’s span' : ''}, mean ${fmt(mean)}, σ ${fmt(sd)}, median ${fmt(pc(0.5))}, 90 % within ${fmt(pc(0.05))} to ${fmt(pc(0.95))}.`);
}

function distBarAt(e) {
  const d = dist.bars;
  if (!d) return null;
  const k = Math.floor(((e.clientX - distC.getBoundingClientRect().left) * (devicePixelRatio || 1) - d.x0) / d.bw);
  return k >= 0 && k < d.bars.length && d.bars[k].length ? k : null;
}
distC.addEventListener('pointermove', (e) => {
  const k = distBarAt(e);
  if (k !== dist.hover) { dist.hover = k; dist.note = ''; labDirty = true; }
});
distC.addEventListener('pointerleave', () => { dist.hover = null; dist.note = ''; labDirty = true; });
// Each click on a bar shows its next frame.
distC.addEventListener('click', (e) => {
  const k = distBarAt(e);
  if (k === null) return;
  const frames = dist.bars.bars[k];
  dist.pick = { bar: k, k: dist.pick.bar === k ? (dist.pick.k + 1) % frames.length : 0 };
  showFrame(frames[dist.pick.k]);
  dist.note = `Frame ${dist.pick.k + 1} of the ${frames.length} in this bar. Click again for the next.`;
  labDirty = true;
});
for (const id of ['distMeas', 'distBins']) $(id).addEventListener('change', () => { dist.pick.bar = -1; labDirty = true; });

/* History controls. Clicking or dragging the trend or the history bar shows
   the frame at that time. */
for (const c of [trendC, barC]) {
  let down = false;
  c.addEventListener('pointerdown', (e) => { down = true; c.setPointerCapture(e.pointerId); const n = histAtX(c, e.clientX); if (n !== null) showFrame(n); });
  c.addEventListener('pointermove', (e) => { if (!down) return; const n = histAtX(c, e.clientX); if (n !== null) showFrame(n); });
  c.addEventListener('pointerup', () => { down = false; });
}
$('histPrev').addEventListener('click', () => showFrame(shownN() - 1));
$('histNext').addEventListener('click', () => showFrame(shownN() + 1));
$('flagPrev').addEventListener('click', () => nextFlag(-1));
$('flagNext').addEventListener('click', () => nextFlag(1));
$('histLive').addEventListener('click', goLive);
$('flagMeas').innerHTML = MEAS_NAMES.map((n, i) => `<option value="${i}">${n}</option>`).join('');
for (const id of ['flagMeas', 'flagOp', 'flagValue', 'flagClip']) $(id).addEventListener('input', reflag);
function clearHistory() {
  hist.base += hist.frames.length;
  hist.frames = [];
  hist.flagged = null;
  hist.viewN = null;
  trendView.t = trendView.v = null;
  loaded = null;
  resetStats();
  labDirty = true;
}
$('histClear').addEventListener('click', clearHistory);
window.addEventListener('keydown', (e) => {
  if (tab !== 'lab' || /INPUT|SELECT/.test(e.target.tagName)) return;
  const step = e.shiftKey ? 10 : 1;
  if (e.key === 'ArrowLeft') showFrame(shownN() - step);
  else if (e.key === 'ArrowRight') showFrame(shownN() + step);
  else if (e.key === 'End' || e.key === 'Escape') goLive();
  else if (e.key === 'Home') showFrame(hist.base);
  else return;
  e.preventDefault();
});

function download(name, text, type = 'text/csv') {
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([text], { type }));
  a.download = name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
}
const stamp = () => new Date().toISOString().replace(/[:.]/g, '-').slice(0, 19);

$('savePng').addEventListener('click', () => {
  main.toBlob((b) => { const a = document.createElement('a'); a.href = URL.createObjectURL(b); a.download = `fosscope-${stamp()}.png`; a.click(); });
});
$('saveCsv').addEventListener('click', () => {
  const d = current();
  if (!d) return;
  download(`fosscope-${source}-${stamp()}.csv`, 'time_s,volts\n' + d.t.map((t, i) => `${t.toExponential(6)},${d.v[i].toFixed(5)}`).join('\n') + '\n');
});
const measCells = (m) => MEAS_KEYS.map((k) => (!m || m[k] === null ? '' : m[k].toPrecision(6)));
$('trendCsv').addEventListener('click', () => {
  download(`fosscope-trend-${stamp()}.csv`, 'time_iso,time_s,' + MEAS_KEYS.join(',') + '\n' +
    hist.frames.map((e) => [new Date(e.wall).toISOString(), e.t.toFixed(3), ...measCells(e.m)].join(',')).join('\n') + '\n');
});
$('histCsv').addEventListener('click', () => {
  if (!hist.flagged) reflag();
  const head = ['time_iso', 'scope_ms', 'seq', 'time_div', 'volts_div', 'coupling', 'probe', 'flagged', ...MEAS_KEYS, 'dt_s', 't0_s',
    ...Array.from({ length: PLOT_W }, (_, i) => 'v' + i)];
  const rows = hist.frames.map((e, i) => {
    const f = e.f, s = frameSeries(f);
    return [new Date(e.wall).toISOString(), f.ms, f.seq, TIMEBASES[f.wave.timebase], f.vdivText, f.dc ? 'DC' : 'AC', f.probe10 ? 10 : 1,
      hist.flagged[i] ? 1 : 0, ...measCells(e.m), s.dt, s.t[0], ...s.v.map((x) => x.toFixed(5))].join(',');
  });
  download(`fosscope-history-${stamp()}.csv`, head.join(',') + '\n' + rows.join('\n') + '\n');
});

/* ---------- Session ---------- */

// A session file holds the kept frames as the scope sent them, the deep
// capture and the waveform memory. loaded names the file the history came
// from, and the next streamed frame clears it.
let unsaved = false, loaded = null;
const DEEP_HINT = $('deepInfo').textContent;
const hasData = () => hist.frames.length > 0 || !!deep || !!slotMem;

function toB64(u8) {
  let s = '';
  for (let i = 0; i < u8.length; i += 0x8000) s += String.fromCharCode.apply(null, u8.subarray(i, i + 0x8000));
  return btoa(s);
}
function fromB64(text) {
  const s = atob(text), u8 = new Uint8Array(s.length);
  for (let i = 0; i < s.length; i++) u8[i] = s.charCodeAt(i);
  return u8;
}

$('sessionSave').addEventListener('click', () => {
  const lens = hist.frames.map((e) => e.raw.length), all = new Uint8Array(lens.reduce((a, b) => a + b, 0));
  let at = 0;
  for (const e of hist.frames) { all.set(e.raw, at); at += e.raw.length; }
  download(`fosscope-session-${stamp()}.json`, JSON.stringify({
    format: 'fosscope-session', version: 1, saved: new Date().toISOString(),
    frames: { lens, t: hist.frames.map((e) => +e.t.toFixed(3)), wall: hist.frames.map((e) => e.wall), raw: toB64(all) },
    deep: deep && { dt: deep.dt, vdiv: deep.vdiv, info: $('deepInfo').textContent, v: deep.v.map((x) => +x.toFixed(5)) },
    slots: slotMem && toB64(slotMem),
  }), 'application/json');
  unsaved = false;
});
$('sessionLoad').addEventListener('click', () => $('sessionFile').click());
$('sessionFile').addEventListener('change', async (ev) => {
  const file = ev.target.files[0];
  ev.target.value = '';
  if (!file) return;
  if (unsaved && hasData() && !confirm('Loading replaces the frames, deep capture and waveform memory on this page, and disconnects the scope. Load anyway?')) return;
  try {
    const j = JSON.parse(await file.text());
    if (j.format !== 'fosscope-session' || !j.frames) throw new Error('not a fosscope session file');
    const all = fromB64(j.frames.raw), list = [];
    let at = 0;
    j.frames.lens.forEach((n, i) => {
      const raw = all.slice(at, at + n);
      at += n;
      list.push(makeEntry(decodeFrame(raw), raw, j.frames.t[i], j.frames.wall[i]));
    });
    if (connected) await disconnect();
    clearHistory();
    hist.frames = list;
    loaded = file.name;
    if (j.deep) {
      const { v, dt, vdiv } = j.deep;
      deep = { t: v.map((_, i) => i * dt), v, dt, vdiv };
    } else deep = null;
    $('deepInfo').textContent = j.deep ? j.deep.info : DEEP_HINT;
    if (j.slots) renderSlots(fromB64(j.slots), `From ${file.name}.`);
    else { slotMem = null; $('slots').innerHTML = ''; $('slotsSave').disabled = true; $('slotsFrom').textContent = ''; }
    slot = null;
    source = 'live';
    $('source').value = 'live';
    specCache.clear();
    fftState.hold = null;
    reflag();
    follow = true;
    view = null;
    unsaved = false;
    if (list.length) { hist.viewN = histEnd(); showFrame(histEnd()); } else if (deep) $('source').dispatchEvent(new Event('change'));
    setConn(`Showing ${file.name}, ${list.length} frames from ${new Date(j.saved).toLocaleString()}`);
  } catch (err) {
    setConn('Could not load ' + file.name + ', ' + err.message);
  }
});
window.addEventListener('beforeunload', (e) => {
  if (unsaved && hasData()) { e.preventDefault(); e.returnValue = ''; }
});

// n raw samples at about rate, in volts at the scope's current range.
async function capture(rate, n) {
  const r = await send(`cap ${Math.round(rate)} ${n}`, 6000 + n / rate * 1000);
  const kv = {}, raw = [];
  for (const l of r.lines) {
    const p = l.split(' ');
    if (/^[a-z_]+$/.test(p[0])) kv[p[0]] = +p[1];
    else raw.push(...p.map(Number));
  }
  const range = latest.range, zero = latest.wave.range === range ? latest.wave.zero : 2082;
  const dt = kv.ticks / kv.timer_hz;
  return {
    raw, dt, t: raw.map((_, i) => i * dt), v: raw.map((c) => toVolts(c, zero, RANGES[range][0], latest.probe10)),
    vdiv: RANGES[range][1] * (latest.probe10 ? 10 : 1) / 1e6,
  };
}

$('deepGo').addEventListener('click', async () => {
  if (!latest) { $('deepInfo').textContent = 'Connect first, and show the trace screen once, so the page knows the V/div.'; return; }
  const rate = +$('deepRate').value, n = 2048;
  $('deepGo').disabled = true;
  $('deepInfo').textContent = 'Capturing...';
  try {
    const { raw, dt, t, v, vdiv } = await capture(rate, n);
    deep = { t, v, dt, vdiv };
    $('deepInfo').textContent = `${raw.length} samples at ${si(1 / dt, 'S/s')}, ${si(raw.length * dt, 's')} long, ${latest.vdivText}/div ${latest.dc ? 'DC' : 'AC'}.`;
    unsaved = true;
    source = 'deep';
    $('source').value = 'deep';
    resetStats();
    addStats(measureOf(deep) || {});
    follow = true;
    view = null;
    matchView();
  } catch (e) {
    $('deepInfo').textContent = 'Capture failed, ' + e.message;
  }
  $('deepGo').disabled = false;
  labDirty = true;
});

const WAVES_LO = 0x0800E400, WAVES_BYTES = 4096;
let slotMem = null;   // the 4096 bytes of waveform memory last read or opened

function slotSeries(s) {
  const dt = s.wave.ticks / s.wave.timerHz, t = [], v = [];
  for (let i = s.wave.from; i < PLOT_W; i++) { t.push((i - PLOT_W / 2) * dt); v.push(toVolts(s.samples[i], s.wave.zero, s.uv100, s.wave.probe10)); }
  return { t, v, dt, vdiv: slotVdiv(s) };
}
const slotVdiv = (s) => RANGES[s.wave.range][1] * (s.wave.probe10 ? 10 : 1) / 1e6;

function renderSlots(mem, from) {
  slotMem = mem;
  $('slotsSave').disabled = false;
  $('slotsFrom').textContent = from;
  $('slots').innerHTML = '';
  for (let k = 0; k < 8; k++) {
    const s = decodeSlot(mem.subarray(k * 512, k * 512 + 512));
    const b = document.createElement('button');
    b.className = 'mono';
    if (!s) { b.textContent = `${k + 1}  empty`; b.disabled = true; } else {
      b.textContent = `${k + 1}  ${siShort(slotVdiv(s), 'V')} ${TIMEBASES[s.wave.timebase]} ${s.wave.dc ? 'DC' : 'AC'}${s.wave.probe10 ? ' x10' : ''}`;
      b.addEventListener('click', () => {
        slot = { ...slotSeries(s), wave: s.wave, nominal: s.nominal };
        source = 'slot';
        $('source').value = 'slot';
        resetStats();
        addStats(measureOf(slot) || {});
        follow = true;
        view = null;
        matchView();
      });
    }
    $('slots').appendChild(b);
  }
}

$('slotsRead').addEventListener('click', async () => {
  $('slotsRead').disabled = true;
  $('slots').innerHTML = '<span class="hint">Reading...</span>';
  try {
    const mem = new Uint8Array(WAVES_BYTES), dv = new DataView(mem.buffer);
    for (let a = 0; a < WAVES_BYTES; a += 256) {
      const r = await send(`peek 0x${(WAVES_LO + a).toString(16)} 64`);
      for (const l of r.lines) {
        const w = l.split(' ').map((x) => parseInt(x, 16));
        for (let j = 1; j < w.length; j++) dv.setUint32(w[0] - WAVES_LO + 4 * (j - 1), w[j] >>> 0, true);
      }
    }
    renderSlots(mem, 'Read from the scope at ' + new Date().toLocaleTimeString() + '.');
    unsaved = true;
  } catch (e) {
    $('slots').innerHTML = `<span class="hint">Read failed, ${e.message}</span>`;
  }
  $('slotsRead').disabled = false;
});

// The file keeps the raw slots, which Open reads back, and each slot in
// volts for other tools.
$('slotsSave').addEventListener('click', () => {
  if (!slotMem) return;
  const slots = [];
  for (let k = 0; k < 8; k++) {
    const s = decodeSlot(slotMem.subarray(k * 512, k * 512 + 512));
    if (!s) { slots.push(null); continue; }
    const d = slotSeries(s);
    slots.push({
      slot: k + 1, volts_div: slotVdiv(s), time_div: TIMEBASES[s.wave.timebase], coupling: s.wave.dc ? 'DC' : 'AC',
      probe: s.wave.probe10 ? 10 : 1, dt_s: d.dt, t0_s: d.t[0], volts: d.v.map((x) => +x.toFixed(5)),
    });
  }
  let bin = '';
  slotMem.forEach((x) => { bin += String.fromCharCode(x); });
  download(`fosscope-waveforms-${stamp()}.json`, JSON.stringify({
    format: 'fosscope-waveforms', version: 1, saved: new Date().toISOString(), raw: btoa(bin), slots,
  }, null, 1), 'application/json');
});
$('slotsOpen').addEventListener('click', () => $('slotsFile').click());
$('slotsFile').addEventListener('change', async (e) => {
  const file = e.target.files[0];
  e.target.value = '';
  if (!file) return;
  try {
    const j = JSON.parse(await file.text());
    if (j.format !== 'fosscope-waveforms' || typeof j.raw !== 'string') throw new Error('not a fosscope waveform file');
    const mem = Uint8Array.from(atob(j.raw), (c) => c.charCodeAt(0));
    if (mem.length !== WAVES_BYTES) throw new Error(`${mem.length} bytes, expected ${WAVES_BYTES}`);
    renderSlots(mem, `${file.name}, saved ${new Date(j.saved).toLocaleString()}.`);
  } catch (err) {
    $('slotsFrom').textContent = 'Could not open ' + file.name + ', ' + err.message;
  }
});

/* ---------- Reference and mask ---------- */

// The reference is a trace in volts on an even time grid. The mask around
// it reaches tolV above the highest and below the lowest reference value
// within tolT of each point, so an edge may move by tolT without failing.
// Every series compares by time from the trigger, so a frame at another
// time base or V/div tests against the same physical shape.
let ref = null;            // { t0, dt, v, label, hi, lo }
let maskVer = 0, halted = false;
const maskCount = { n: 0, fail: 0 };
const REF_KEY = 'fosscope.reference';

function maskOn() { return !!ref && $('maskOn').checked; }

// Indices of the samples of s outside the mask, or null where s does not
// overlap the reference.
function maskTest(s) {
  const n = ref.v.length, bad = [];
  let tested = 0;
  for (let j = 0; j < s.v.length; j++) {
    const x = (s.t[j] - ref.t0) / ref.dt;
    if (x < 0 || x > n - 1) continue;
    const a = Math.floor(x), b = Math.min(n - 1, a + 1);
    tested++;
    if (s.v[j] > Math.max(ref.hi[a], ref.hi[b]) || s.v[j] < Math.min(ref.lo[a], ref.lo[b])) bad.push(j);
  }
  return tested ? bad : null;
}

// Whether history entry e fails, kept on the entry until the mask changes.
// A frame arriving now also counts toward the totals.
function maskFails(e, s) {
  if (e.mv !== maskVer) {
    const bad = maskTest(s || frameSeries(e.f));
    e.mv = maskVer;
    e.mf = !!(bad && bad.length);
    if (s && bad) { maskCount.n++; if (e.mf) maskCount.fail++; }
  }
  return e.mf;
}

function buildMask() {
  if (!ref) return;
  const tv = Math.abs(parseSi($('maskV').value)), tt = Math.abs(parseSi($('maskT').value));
  const k = isFinite(tt) ? Math.round(tt / ref.dt) : 0, dv = isFinite(tv) ? tv : 0, n = ref.v.length;
  ref.hi = new Float64Array(n);
  ref.lo = new Float64Array(n);
  for (let i = 0; i < n; i++) {
    let lo = Infinity, hi = -Infinity;
    for (let j = Math.max(0, i - k); j <= Math.min(n - 1, i + k); j++) { lo = Math.min(lo, ref.v[j]); hi = Math.max(hi, ref.v[j]); }
    ref.hi[i] = hi + dv;
    ref.lo[i] = lo - dv;
  }
  maskVer++;
  maskCount.n = maskCount.fail = 0;
  halted = false;
  reflag();
}

function refState() {
  $('refClear').disabled = $('refSave').disabled = !ref;
  $('maskCtl').classList.toggle('off', !ref);
  $('refInfo').textContent = ref
    ? `${ref.label}, ${ref.v.length} samples, ${si(ref.dt * (ref.v.length - 1), 's')} long.`
    : 'Show a frame, a deep capture or a saved waveform, then Set from shown.';
  labDirty = true;
}

function refJson() {
  return {
    format: 'fosscope-reference', version: 1, saved: new Date().toISOString(), label: ref.label,
    dt_s: ref.dt, t0_s: ref.t0, tol_v: $('maskV').value, tol_t: $('maskT').value,
    volts: Array.from(ref.v, (x) => +x.toFixed(5)),
  };
}
function keepRef() {
  try { localStorage.setItem(REF_KEY, ref ? JSON.stringify({ ...refJson(), on: $('maskOn').checked }) : ''); } catch { }
}

function setRef(j) {
  if (j.format !== 'fosscope-reference' || !Array.isArray(j.volts) || j.volts.length < 2 || !(j.dt_s > 0))
    throw new Error('not a fosscope reference file');
  ref = { t0: +j.t0_s, dt: +j.dt_s, v: Float64Array.from(j.volts), label: j.label || 'Reference' };
  $('maskV').value = j.tol_v ?? '';
  $('maskT').value = j.tol_t ?? '';
  buildMask();
  refState();
}

$('refSet').addEventListener('click', () => {
  const d = current();
  if (!d || d.v.length < 2) return;
  let label = source === 'deep' ? 'Deep capture' : source === 'slot' ? 'Saved waveform' : 'Frame';
  if (d.entry) label += ' at ' + new Date(d.entry.wall).toLocaleTimeString();
  let lo = Infinity, hi = -Infinity;
  for (const x of d.v) { lo = Math.min(lo, x); hi = Math.max(hi, x); }
  ref = { t0: d.t[0], dt: d.dt, v: Float64Array.from(d.v), label };
  if (!$('maskV').value) $('maskV').value = siShort(+Math.max((hi - lo) * 0.1, 0.01).toPrecision(2), 'V');
  if (!$('maskT').value) $('maskT').value = siShort(4 * d.dt, 's');
  buildMask();
  refState();
  keepRef();
});
$('refClear').addEventListener('click', () => {
  ref = null;
  maskVer++;
  reflag();
  refState();
  keepRef();
});
$('refSave').addEventListener('click', () => {
  if (ref) download(`fosscope-reference-${stamp()}.json`, JSON.stringify(refJson(), null, 1), 'application/json');
});
$('refOpen').addEventListener('click', () => $('refFile').click());
$('refFile').addEventListener('change', async (e) => {
  const file = e.target.files[0];
  e.target.value = '';
  if (!file) return;
  try {
    setRef(JSON.parse(await file.text()));
    keepRef();
  } catch (err) {
    $('refInfo').textContent = 'Could not open ' + file.name + ', ' + err.message;
  }
});
for (const id of ['maskV', 'maskT']) $(id).addEventListener('change', () => { buildMask(); keepRef(); });
$('maskOn').addEventListener('change', () => { buildMask(); keepRef(); });
$('maskReset').addEventListener('click', () => { maskCount.n = maskCount.fail = 0; halted = false; labDirty = true; });

// Stops the scope at the first failure and shows that frame. Later failures
// wait until the scope runs again or the view returns to live.
function haltOnFail(n) {
  if (halted) return;
  halted = true;
  if (connected && latest && latest.run) setScope('run', 0);
  showFrame(n);
  hist.viewN = n;
}

function drawMaskInfo() {
  if (!maskOn()) { $('maskInfo').textContent = ''; return; }
  const d = current(), bad = d ? maskTest(d) : null;
  const shown = !bad ? 'shown trace outside the reference span' : bad.length ? `shown trace fails at ${bad.length} samples` : 'shown trace passes';
  const pct = maskCount.n ? ` (${(100 * maskCount.fail / maskCount.n).toFixed(maskCount.fail ? 2 : 0)} %)` : '';
  $('maskInfo').textContent = `${maskCount.fail} of ${maskCount.n} frames failed${pct}, ${shown}`;
}

try {
  const j = JSON.parse(localStorage.getItem(REF_KEY) || 'null');
  if (j) { $('maskOn').checked = !!j.on; setRef(j); }
} catch { }
refState();

/* ---------- Scope settings ---------- */

// Controls send "set <name> <value>", and every frame reports the values
// back. The scope sends the frame with a new value before its "ok", so a
// control waiting on a reply keeps its own value, as does a text field the
// user is typing in.
const TRIG_S = [2e-6, 5e-6, 1e-5, 2e-5, 5e-5, 1e-4, 2e-4, 5e-4, 1e-3, 2e-3, 5e-3, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1];
const ctlHeld = {}, ctlSent = {};
const opts = (el, labels, values = labels.map((_, i) => i)) => {
  el.innerHTML = labels.map((l, i) => `<option value="${values[i]}">${l}</option>`).join('');
};
opts($('cTb'), TIMEBASES.map((t) => t.replace('us', ' µs').replace(/(\d)(m?s)$/, '$1 $2')));
opts($('cWidth'), TRIG_S.map((t) => siShort(t, 's')));
opts($('cHoldoff'), ['off', ...TRIG_S.map((t) => siShort(t, 's'))]);
['cMeas1', 'cMeas2', 'cMeas3'].forEach((id) => opts($(id), MEAS_SHORT));
let ctlProbe = -1, ctlPulse = -1;

function vdivOf(f) { return f.nominal * (f.probe10 ? 10 : 1) / 1e6; }

function ctlState() {
  const ok = connected && screen === 0;
  $('scopeCard').classList.toggle('off', !ok);
  ['runBtn', 'singleBtn', 'autoBtn'].forEach((id) => { $(id).disabled = !ok; });
  if (!connected) $('cMsg').textContent = 'Connect, and show the trace screen on the scope.';
  else if (screen !== 0) $('cMsg').textContent = `The scope shows ${SCREENS[screen] || 'another screen'}. These work on the trace screen.`;
  else if (/^(Connect|The scope shows)/.test($('cMsg').textContent)) $('cMsg').textContent = '';
  genState();
}

function syncControls(f) {
  if (f.probe10 !== ctlProbe) {
    ctlProbe = f.probe10;
    opts($('cRange'), RANGES.map(([, n]) => siShort(n * (f.probe10 ? 10 : 1) / 1e6, 'V')));
  }
  if (f.pulse !== ctlPulse) {
    ctlPulse = f.pulse;
    opts($('cSlope'), f.pulse ? ['Positive', 'Negative'] : ['Rising', 'Falling', 'Either']);
    document.querySelectorAll('.pulseRow').forEach((el) => el.classList.toggle('hidden', !f.pulse));
  }
  const put = (id, value) => {
    const el = $(id);
    if (document.activeElement === el && el.tagName === 'INPUT') return;
    if (ctlHeld[el.dataset.set]) return;
    if (el.value !== String(value)) el.value = value;
  };
  put('cRange', f.range); put('cTb', f.timebase); put('cDc', f.dc);
  put('cTrig', f.pulse); put('cSlope', f.slope); put('cMode', f.mode);
  put('cPulse', f.pulseLonger); put('cWidth', f.pulseWidth); put('cHoldoff', f.holdoff); put('cNoise', f.noise);
  put('cProbe', f.probe10); put('cAxes', f.axisLabels);
  f.meas.forEach((m, i) => put('cMeas' + (i + 1), m));
  put('cLevel', siShort(f.trig / 10 * vdivOf(f), 'V'));
  put('cPos', `${+(f.vpos / DIV).toFixed(2)} div`);
  ['cRange', 'cTb', 'cDc'].forEach((id) => { $(id).disabled = !f.run; $(id).title = f.run ? '' : 'The scope is stopped, which holds these'; });
  const rb = $('runBtn');
  rb.textContent = f.run ? 'Stop' : 'Run';
  rb.classList.toggle('stop', !!f.run);
  rb.classList.toggle('run', !f.run);
}

async function setScope(name, value) {
  ctlHeld[name] = (ctlHeld[name] || 0) + 1;
  ctlSent[name] = value;
  try {
    await send(`set ${name} ${value}`);
    $('cMsg').textContent = '';
  } catch (e) {
    $('cMsg').textContent = e.message;
  }
  ctlHeld[name]--;
  if (latest) syncControls(latest);
}

document.querySelectorAll('#scopeCard select[data-set]').forEach((el) => {
  el.addEventListener('change', () => setScope(el.dataset.set, +el.value));
});
$('cLevel').addEventListener('change', () => {
  const volts = parseSi($('cLevel').value);
  if (!latest || !isFinite(volts)) { $('cMsg').textContent = 'Level takes volts, such as 1.5 or 800m'; return; }
  setScope('level', Math.max(-160, Math.min(160, Math.round(volts / vdivOf(latest) * 10))));
  $('cLevel').blur();
});
$('cPos').addEventListener('change', () => {
  const div = parseFloat($('cPos').value);
  if (!isFinite(div)) { $('cMsg').textContent = 'Position takes divisions, such as -2 or 1.5'; return; }
  setScope('pos', Math.max(-400, Math.min(400, Math.round(div * DIV))));
  $('cPos').blur();
});
document.querySelectorAll('[data-nudge]').forEach((b) => b.addEventListener('click', () => {
  if (!latest) return;
  const [name, step] = b.dataset.nudge.split(':');
  const lim = name === 'pos' ? 400 : 160;
  const now = ctlHeld[name] ? ctlSent[name] : name === 'pos' ? latest.vpos : latest.trig;
  setScope(name, Math.max(-lim, Math.min(lim, now + +step)));
}));

$('runBtn').addEventListener('click', () => { if (latest) setScope('run', latest.run ? 0 : 1); });
$('singleBtn').addEventListener('click', async () => { await setScope('mode', 2); await setScope('run', 1); });
$('autoBtn').addEventListener('click', () => send('key auto 80').catch((e) => { $('cMsg').textContent = e.message; }));

/* ---------- Generator ---------- */

// The square wave on CAL runs on the trace and generator screens. Frames
// carry its setting, and each "set freq|duty|out" reply prints all of it,
// which covers the generator screen, where no frames come.
let gen = null, genBusy = 0;
const genMsg = { text: '' };

function genState() {
  const ok = connected && (screen === 0 || screen === 1);
  $('genCard').classList.toggle('off', !ok);
  showGen();
}

function showGen() {
  const ok = connected && (screen === 0 || screen === 1);
  if (gen) {
    if (document.activeElement !== $('gFreq')) $('gFreq').value = siShort(gen.hz, 'Hz');
    if (document.activeElement !== $('gDuty')) $('gDuty').value = gen.duty;
    $('gOut').textContent = gen.on ? 'On' : 'Off';
    $('gOut').classList.toggle('run', !!gen.on);
  }
  $('gMsg').textContent = genMsg.text || (!connected ? 'Connect to set the CAL square wave.'
    : !ok ? `The scope shows ${SCREENS[screen] || 'another screen'}. The generator runs on the trace and generator screens.`
    : !gen ? '' : gen.on ? `The timer makes ${si(gen.actualMhz / 1000, 'Hz')} at ${gen.duty} %.` : 'Output off, CAL held low.');
}

function step125(hz, up) {
  const vals = [];
  for (let d = 1; d <= 1e6; d *= 10) for (const m of [1, 2, 5]) if (d * m <= 1e6) vals.push(d * m);
  return up ? vals.find((v) => v > hz) ?? 1e6 : [...vals].reverse().find((v) => v < hz) ?? 1;
}

async function setGen(name, value) {
  genBusy++;
  try {
    const r = await send(`set ${name} ${value}`);
    const kv = Object.fromEntries(r.lines.map((l) => l.split(' ')).map(([k, v]) => [k, +v]));
    gen = { hz: kv.freq, duty: kv.duty, on: kv.out, actualMhz: kv.actual_mhz };
    genMsg.text = '';
  } catch (e) {
    genMsg.text = e.message;
  }
  genBusy--;
  showGen();
}

$('gFreq').addEventListener('change', () => {
  const hz = Math.round(parseSi($('gFreq').value));
  $('gFreq').blur();
  if (!(hz >= 1 && hz <= 1e6)) { genMsg.text = 'Frequency is 1 Hz to 1 MHz, such as 2.5k'; showGen(); return; }
  setGen('freq', hz);
});
$('gDuty').addEventListener('change', () => {
  const d = Math.round(parseFloat($('gDuty').value));
  $('gDuty').blur();
  if (!(d >= 1 && d <= 99)) { genMsg.text = 'Duty is 1 to 99 %'; showGen(); return; }
  setGen('duty', d);
});
document.querySelectorAll('[data-gstep]').forEach((b) => b.addEventListener('click', () => {
  if (!gen) return;
  const [name, dir] = b.dataset.gstep.split(':');
  if (name === 'freq') setGen('freq', step125(gen.hz, +dir > 0));
  else setGen('duty', Math.max(1, Math.min(99, gen.duty + +dir)));
}));
$('gOut').addEventListener('click', () => { if (gen) setGen('out', gen.on ? 0 : 1); });
ctlState();

/* ---------- Frequency response ---------- */

// Steps the generator across a range and reads the fundamental's amplitude
// from a capture at each step. A reference sweep taken with the probe on CAL
// itself divides out the generator's level and the scope's own front end.
const sweepC = $('sweepPlot');
const SWEEP_REF_KEY = 'fosscope.sweepRef';
const sweep = { points: [], ref: null, run: false, busy: false, hover: null, note: '' };
try { sweep.ref = JSON.parse(localStorage.getItem(SWEEP_REF_KEY)) || null; } catch { }
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// Peak volts of the component at f, from a Hann-windowed DFT at exactly f.
function fundamental(v, dt, f) {
  const N = v.length, mean = v.reduce((a, b) => a + b, 0) / N;
  let re = 0, im = 0, ws = 0;
  for (let n = 0; n < N; n++) {
    const w = 0.5 - 0.5 * Math.cos(2 * Math.PI * n / (N - 1)), ph = 2 * Math.PI * f * n * dt, x = w * (v[n] - mean);
    re += x * Math.cos(ph); im -= x * Math.sin(ph); ws += w;
  }
  return 2 * Math.hypot(re, im) / ws;
}

// A capture rate near 256 samples a cycle, at most 857 kS/s, nudged so no
// harmonic up to the 15th aliases to within 4 bins of f, where it would add
// to the reading. Rates are whole timer ticks of clk.
function sweepRate(f, clk, n) {
  const t0 = Math.max(84, Math.round(clk / Math.min(857000, 256 * f)));
  for (let ticks = t0; ticks < t0 + 200; ticks++) {
    const rate = clk / ticks, bin = rate / n;
    let ok = true;
    for (let k = 2; k <= 15 && ok; k++) {
      let a = (k * f) % rate;
      a = Math.min(a, rate - a);
      if (Math.abs(a - f) < 4 * bin) ok = false;
    }
    if (ok) return rate;
  }
  return clk / t0;
}

function sweepFreqs() {
  const a = Math.round(parseSi($('swFrom').value)), b = Math.round(parseSi($('swTo').value)), per = +$('swPer').value;
  if (!(a >= 1 && b <= 400000 && b > a)) return null;
  const out = [];
  for (let k = 0; ; k++) {
    const f = Math.round(a * 10 ** (k / per));
    if (f > b) break;
    if (f !== out[out.length - 1]) out.push(f);
  }
  if (out[out.length - 1] !== b) out.push(b);
  return out;
}

// The reference's amplitude at f, interpolated in log frequency.
function refAt(f) {
  const r = sweep.ref;
  if (!r || f < r[0].f * 0.999 || f > r[r.length - 1].f * 1.001) return null;
  const j = r.findIndex((p) => p.f >= f);
  if (j < 0) return r[r.length - 1].a;
  if (j === 0) return r[0].a;
  const p = r[j - 1], q = r[j], u = Math.log(f / p.f) / Math.log(q.f / p.f);
  return Math.exp(Math.log(p.a) * (1 - u) + Math.log(q.a) * u);
}
const relative = () => !!sweep.ref && $('swRel').checked;
// The plotted level, dB against the reference or dBV RMS.
function sweepDb(p) {
  if (!relative()) return 20 * Math.log10(p.a / Math.SQRT2);
  const r = refAt(p.f);
  return r ? 20 * Math.log10(p.a / r) : null;
}

// The first frequency where the level falls 3 dB below the first point's.
function corner() {
  const pts = sweep.points.map((p) => ({ f: p.f, db: sweepDb(p) })).filter((p) => p.db !== null);
  if (pts.length < 2) return null;
  const level = pts[0].db - 3;
  for (let j = 1; j < pts.length; j++) {
    const p = pts[j - 1], q = pts[j];
    if (p.db >= level && q.db < level) {
      const u = (p.db - level) / (p.db - q.db);
      return p.f * (q.f / p.f) ** u;
    }
  }
  return null;
}

function sweepText() {
  if (sweep.note) return sweep.note;
  const n = sweep.points.length;
  if (!n) return sweep.ref ? `Reference set, ${sweep.ref.length} points from ${si(sweep.ref[0].f, 'Hz')} to ${si(sweep.ref[sweep.ref.length - 1].f, 'Hz')}.` : '';
  const c = corner(), clip = sweep.points.filter((p) => p.clipped).length;
  return `${n} points${c ? `, 3 dB below the first point at ${si(c, 'Hz')}` : ''}${clip ? `, ${clip} clipped, so raise V/div` : ''}.`;
}

function drawSweep() {
  const ctx = sweepC.getContext('2d'), box = plotBox(sweepC), { x0, y0, x1, y1, dpr } = box;
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, sweepC.width, sweepC.height);
  const fs = sweepFreqs(), pts = sweep.points.map((p) => ({ ...p, db: sweepDb(p) })).filter((p) => p.db !== null);
  const fa = pts.length ? Math.min(pts[0].f, fs ? fs[0] : Infinity) : fs ? fs[0] : 100;
  const fb = pts.length ? Math.max(pts[pts.length - 1].f, fs ? fs[fs.length - 1] : 0) : fs ? fs[fs.length - 1] : 1e5;
  const lx = [Math.log10(fa), Math.log10(fb)];
  const px = (f) => x0 + (Math.log10(f) - lx[0]) / (lx[1] - lx[0] || 1) * (x1 - x0);
  let lo = Math.min(...pts.map((p) => p.db)), hi = Math.max(...pts.map((p) => p.db));
  if (!pts.length) { lo = -40; hi = 10; }
  if (hi - lo < 6) { const mid = (hi + lo) / 2; lo = mid - 3; hi = mid + 3; }
  const dbStep = [1, 2, 5, 10, 20].find((s) => (hi - lo + 2) / s <= 8) || 20;
  lo = Math.floor((lo - 1) / dbStep) * dbStep; hi = Math.ceil((hi + 1) / dbStep) * dbStep;
  const py = (db) => y1 - (db - lo) / (hi - lo) * (y1 - y0);

  // Decades carry labels, and 2 to 9 of each get fainter lines.
  ctx.font = `${11 * dpr}px ui-monospace, Menlo, monospace`;
  ctx.lineWidth = 1;
  ctx.textAlign = 'center'; ctx.textBaseline = 'top';
  for (let d = Math.floor(lx[0]); d <= Math.ceil(lx[1]); d++) {
    for (let m = 1; m < 10; m++) {
      const f = m * 10 ** d;
      if (f < fa * 0.999 || f > fb * 1.001) continue;
      ctx.strokeStyle = m === 1 ? '#2a2f37' : '#191c21';
      ctx.beginPath(); ctx.moveTo(px(f), y0); ctx.lineTo(px(f), y1); ctx.stroke();
      if (m === 1 || (lx[1] - lx[0] < 1.2 && (m === 2 || m === 5))) {
        const text = siShort(f, 'Hz'), w = ctx.measureText(text).width / 2;
        ctx.fillStyle = '#8a929c';
        ctx.fillText(text, Math.min(sweepC.width - w, Math.max(w, px(f))), y1 + 5 * dpr);
      }
    }
  }
  ctx.textAlign = 'right'; ctx.textBaseline = 'middle';
  for (let db = lo; db <= hi; db += dbStep) {
    ctx.strokeStyle = '#2a2f37';
    ctx.beginPath(); ctx.moveTo(x0, py(db)); ctx.lineTo(x1, py(db)); ctx.stroke();
    ctx.fillStyle = '#8a929c'; ctx.fillText(`${db} ${relative() ? 'dB' : 'dBV'}`, x0 - 6 * dpr, py(db));
  }

  ctx.save();
  ctx.beginPath(); ctx.rect(x0, y0, x1 - x0, y1 - y0); ctx.clip();
  if (!relative() && sweep.ref) {
    ctx.strokeStyle = 'rgba(220,230,255,.45)'; ctx.lineWidth = 2 * dpr;
    ctx.beginPath();
    sweep.ref.forEach((p, j) => { const y = py(20 * Math.log10(p.a / Math.SQRT2)); j ? ctx.lineTo(px(p.f), y) : ctx.moveTo(px(p.f), y); });
    ctx.stroke();
  }
  ctx.strokeStyle = '#ffe14d'; ctx.lineWidth = 2 * dpr;
  ctx.beginPath();
  pts.forEach((p, j) => (j ? ctx.lineTo(px(p.f), py(p.db)) : ctx.moveTo(px(p.f), py(p.db))));
  ctx.stroke();
  for (const p of pts) {
    ctx.fillStyle = p.clipped ? '#ff5050' : '#ffe14d';
    ctx.beginPath(); ctx.arc(px(p.f), py(p.db), 3 * dpr, 0, 7); ctx.fill();
  }
  const c = corner();
  if (c) {
    ctx.strokeStyle = 'rgba(51,224,255,.7)'; ctx.lineWidth = dpr; ctx.setLineDash([4 * dpr, 3 * dpr]);
    ctx.beginPath(); ctx.moveTo(px(c), y0); ctx.lineTo(px(c), y1); ctx.stroke(); ctx.setLineDash([]);
  }
  const h = sweep.hover !== null && pts.length ? pts.reduce((b, p) => (Math.abs(px(p.f) - sweep.hover) < Math.abs(px(b.f) - sweep.hover) ? p : b)) : null;
  if (h) {
    ctx.strokeStyle = 'rgba(255,255,255,.35)'; ctx.lineWidth = dpr;
    ctx.beginPath(); ctx.moveTo(px(h.f), y0); ctx.lineTo(px(h.f), y1); ctx.stroke();
    ctx.strokeStyle = '#000'; ctx.lineWidth = 2 * dpr; ctx.fillStyle = '#fff';
    ctx.beginPath(); ctx.arc(px(h.f), py(h.db), 4.5 * dpr, 0, 7); ctx.fill(); ctx.stroke();
  }
  ctx.restore();
  $('swInfo').textContent = h ? `${si(h.f, 'Hz')}, ${h.db.toFixed(2)} ${relative() ? 'dB' : 'dBV'}, ${si(h.a * 2, 'V')} peak to peak fundamental${h.clipped ? ', clipped' : ''}` : sweepText();
}

// Stop ends the sweep after the step in progress, which can take seconds,
// so the button stays off until the sweep restores the generator.
async function runSweep() {
  if (sweep.busy) { sweep.run = false; $('swGo').disabled = true; $('swGo').textContent = 'Stopping'; return; }
  const fs = sweepFreqs();
  if (!fs) { sweep.note = 'From and To run 1 Hz to 400 kHz, such as 100 and 100k, with To above From.'; labDirty = true; return; }
  if (!connected || !latest || screen !== 0 || !gen) { sweep.note = 'Connect and show the trace screen, which runs the generator.'; labDirty = true; return; }
  const keep = { hz: gen.hz, on: gen.on };
  sweep.busy = sweep.run = true; sweep.points = []; sweep.note = '';
  $('swGo').textContent = 'Stop';
  try {
    if (!gen.on) await setGen('out', 1);
    const clk = latest.wave.timerHz || 72e6, n = 2048;
    for (const f of fs) {
      if (!sweep.run) break;
      await setGen('freq', f);
      if (!gen || gen.hz !== f) throw new Error(genMsg.text || 'the generator did not take ' + si(f, 'Hz'));
      const fa = gen.actualMhz / 1000;
      await sleep(Math.min(3000, Math.max(30, 5000 / fa)));
      const c = await capture(sweepRate(fa, clk, n), n);
      sweep.points.push({ f: fa, a: fundamental(c.v, c.dt, fa), rate: 1 / c.dt, clipped: c.raw.some((x) => x >= 3800 || x <= 5) });
      sweep.note = `Measuring ${si(fa, 'Hz')}, ${sweep.points.length} of ${fs.length}`;
      labDirty = true;
    }
  } catch (e) {
    sweep.note = 'Sweep stopped, ' + e.message;
  }
  if (sweep.note.startsWith('Measuring')) sweep.note = '';
  try {
    await setGen('freq', keep.hz);
    if (!keep.on) await setGen('out', 0);
  } catch { }
  sweep.busy = sweep.run = false;
  $('swGo').textContent = 'Run';
  $('swGo').disabled = false;
  $('swRef').disabled = !sweep.points.length;
  labDirty = true;
}

$('swGo').addEventListener('click', runSweep);
$('swRef').addEventListener('click', () => {
  if (!sweep.points.length) return;
  sweep.ref = sweep.points.map(({ f, a }) => ({ f, a }));
  try { localStorage.setItem(SWEEP_REF_KEY, JSON.stringify(sweep.ref)); } catch { }
  $('swRel').checked = true;
  sweep.note = '';
  labDirty = true;
});
$('swRefClear').addEventListener('click', () => {
  sweep.ref = null;
  try { localStorage.removeItem(SWEEP_REF_KEY); } catch { }
  labDirty = true;
});
$('swCsv').addEventListener('click', () => {
  if (!sweep.points.length) return;
  download(`fosscope-sweep-${stamp()}.csv`, 'freq_hz,fundamental_v_peak,dbv_rms,ref_v_peak,gain_db,sample_rate,clipped\n' + sweep.points.map((p) => {
    const r = refAt(p.f);
    return [p.f.toFixed(3), p.a.toExponential(5), (20 * Math.log10(p.a / Math.SQRT2)).toFixed(3), r ? r.toExponential(5) : '', r ? (20 * Math.log10(p.a / r)).toFixed(3) : '', p.rate.toFixed(1), p.clipped ? 1 : 0].join(',');
  }).join('\n') + '\n');
});
for (const id of ['swRel', 'swFrom', 'swTo', 'swPer']) $(id).addEventListener('change', () => { sweep.note = ''; labDirty = true; });
sweepC.addEventListener('pointermove', (e) => { sweep.hover = (e.clientX - sweepC.getBoundingClientRect().left) * (devicePixelRatio || 1); labDirty = true; });
sweepC.addEventListener('pointerleave', () => { sweep.hover = null; labDirty = true; });

/* ---------- Drawing loop ---------- */

function sizeCanvases() {
  const dpr = devicePixelRatio || 1;
  for (const c of [main, fftC, trendC, barC, sweepC, distC]) {
    const w = Math.round(c.clientWidth * dpr), h = Math.round(c.clientHeight * dpr);
    if (w && (c.width !== w || c.height !== h)) { c.width = w; c.height = h; }
  }
  labDirty = true;
}
window.addEventListener('resize', sizeCanvases);

let lastLab = 0, lastText = 0;
function frame(now) {
  if (tab === 'live' && liveDirty) { liveDirty = false; drawLive(); }
  // The lab redraws at most 20 times a second, since the spectrum and trend
  // cost more than a frame.
  if (tab === 'lab' && labDirty && now - lastLab > 50) {
    labDirty = false;
    lastLab = now;
    drawMain(); drawHistBar(); drawMaskInfo();
    if (!smoothing() || drag || now - lastText >= 250) { lastText = now; drawReadout(); drawTable(); }
    if (fftC.offsetParent) drawFft();
    if (trendC.offsetParent) drawTrend();
    if (distC.offsetParent) drawDist();
    if (sweepC.offsetParent) drawSweep();
  }
  requestAnimationFrame(frame);
}

// Every Lab card with a title folds from it, except the trace. Cards start
// folded and the page remembers which are open.
const OPEN_KEY = 'fosscope.unfolded';
let unfolded = [];
try { unfolded = JSON.parse(localStorage.getItem(OPEN_KEY)) || []; } catch { }
document.querySelectorAll('#lab .card').forEach((card) => {
  const h2 = card.querySelector('h2');
  if (!h2) return;
  const head = h2.parentElement === card ? h2 : h2.parentElement;
  const name = h2.textContent;
  head.classList.add('fold');
  head.title = 'Fold or unfold';
  card.classList.toggle('folded', !unfolded.includes(name));
  head.addEventListener('click', (e) => {
    if (e.target.closest('button, select, input, label, .grip')) return;
    const on = card.classList.toggle('folded');
    unfolded = unfolded.filter((n) => n !== name);
    if (!on) unfolded.push(name);
    try { localStorage.setItem(OPEN_KEY, JSON.stringify(unfolded)); } catch { }
    sizeCanvases();
  });
});

/* Cards move within their column by the grip in their title, and the page
   remembers each column's order by title. The trace card has no title and
   stays first. */
const ORDER_KEY = 'fosscope.order';
const columns = [...document.querySelectorAll('#lab .left, #lab .right')];
const cardName = (c) => { const h = c.querySelector('h2'); return h ? h.textContent.trim() : null; };
const movable = (col) => [...col.children].filter((c) => c.classList.contains('card') && cardName(c));
const defaultOrder = columns.map((col) => movable(col).map(cardName));

function placeCards(order) {
  columns.forEach((col, i) => {
    const cards = movable(col), byName = new Map(cards.map((c) => [cardName(c), c]));
    const names = [...(order[i] || []).filter((n) => byName.has(n)), ...defaultOrder[i].filter((n) => !(order[i] || []).includes(n))];
    let anchor = cards[0].previousElementSibling;
    for (const n of names) {
      const c = byName.get(n);
      if (anchor) anchor.after(c); else col.prepend(c);
      anchor = c;
    }
  });
}
function saveOrder() {
  try { localStorage.setItem(ORDER_KEY, JSON.stringify(columns.map((col) => movable(col).map(cardName)))); } catch { }
}
try { placeCards(JSON.parse(localStorage.getItem(ORDER_KEY)) || []); } catch { }

columns.forEach((col) => movable(col).forEach((card) => {
  const head = card.querySelector('.fold'), grip = document.createElement('span');
  grip.className = 'grip';
  grip.title = 'Drag to reorder';
  head.appendChild(grip);
  grip.addEventListener('pointerdown', (e) => {
    // Moving the card drops pointer capture, so the window follows the drag.
    e.preventDefault();
    card.classList.add('dragging');
    // The column scrolls by itself on a wide screen, otherwise the page does.
    const scroller = col.scrollHeight > col.clientHeight + 1 ? col : null;
    const onMove = (ev) => {
      const others = movable(col).filter((c) => c !== card);
      const before = others.find((c) => { const r = c.getBoundingClientRect(); return ev.clientY < r.top + r.height / 2; });
      if (before) { if (card.nextElementSibling !== before) before.before(card); }
      else if (others.length && others[others.length - 1].nextElementSibling !== card) others[others.length - 1].after(card);
      const r = scroller ? scroller.getBoundingClientRect() : { top: 0, bottom: innerHeight };
      const dy = ev.clientY < r.top + 50 ? -16 : ev.clientY > r.bottom - 50 ? 16 : 0;
      if (dy) (scroller || window).scrollBy(0, dy);
    };
    const onUp = () => {
      removeEventListener('pointermove', onMove);
      removeEventListener('pointerup', onUp);
      removeEventListener('pointercancel', onUp);
      card.classList.remove('dragging');
      saveOrder();
      sizeCanvases();
    };
    addEventListener('pointermove', onMove);
    addEventListener('pointerup', onUp);
    addEventListener('pointercancel', onUp);
  });
}));
$('cardsReset').addEventListener('click', () => {
  placeCards(defaultOrder);
  try { localStorage.removeItem(ORDER_KEY); } catch { }
  sizeCanvases();
});

if (!('serial' in navigator)) {
  $('nosupport').classList.remove('hidden');
  $('connect').disabled = true;
}
$('connect').addEventListener('click', connect);

// Opens the scope without asking when the browser already allows this page
// its port, at load and whenever it comes back on USB, as after a flash. A
// Disconnect holds until Connect, for the rest of the tab's life, and a loaded
// session holds it too, since the first streamed frame would replace it.
async function autoConnect() {
  let held = false;
  try { held = !!sessionStorage.getItem(HELD_KEY); } catch { }
  if (connected || opening || loaded || held || DEMO || !('serial' in navigator)) return;
  const ports = (await navigator.serial.getPorts()).filter((p) => {
    const i = p.getInfo ? p.getInfo() : {};
    return i.usbVendorId === SCOPE_USB.usbVendorId && i.usbProductId === SCOPE_USB.usbProductId;
  });
  if (ports.length) await openPort(ports[0]);
}
if ('serial' in navigator) {
  navigator.serial.addEventListener('connect', () => { autoConnect(); });
  autoConnect();
}
sizeCanvases();
requestAnimationFrame(frame);

// ?demo in the URL replays a made-up 1 kHz square, with a 1.3 kHz frame
// now and then to find in the history, for trying the page without a scope.
if (DEMO) {
  let seq = 0;
  setInterval(() => {
    const b = new Uint8Array(112 + 2 * PLOT_W), v = new DataView(b.buffer);
    b.set([1, 6, 2, 1, 1, (seq >> 5) % 9, 0, 0, 0, 0, 0, 0, 0, 1, 2, 1]);
    v.setInt16(16, -50, true); v.setInt16(18, 16, true);
    v.setInt16(20, 10, true); v.setInt16(22, 0, true); v.setInt16(24, 100, true); v.setInt16(26, 200, true);
    "Trig'd".split('').forEach((c, i) => { b[28 + i] = c.charCodeAt(0); });
    v.setUint32(36, seq * 50, true); v.setUint32(40, seq, true);
    v.setUint32(44, 998000, true); v.setUint32(48, 1000000, true); v.setUint32(52, 1000000, true); v.setUint32(56, 125000000, true);
    ['1V', '200us', '1.60V'].forEach((s, k) => s.split('').forEach((c, i) => { b[[60, 68, 76][k] + i] = c.charCodeAt(0); }));
    b[86] = 1;
    b.set([6, 2, 1, 0, 0, 0], 88);
    v.setUint16(96, 2082, true); v.setInt16(98, -50, true); v.setInt16(100, 16, true);
    v.setUint32(104, 576, true); v.setUint32(108, 72000000, true);
    const ph = Math.random() * 0.02, glitch = seq % 97 === 60 ? 1.3 : 1;
    for (let k = 0; k < PLOT_W; k++) {
      const t = (k - 150) * 8e-6 * 1000 * glitch + ph, hi = ((t % 1) + 1) % 1 < 0.5;
      v.setUint16(112 + 2 * k, 2082 + (hi ? 331 : 0) + Math.round((Math.random() - 0.5) * 6), true);
    }
    seq++;
    onFrame(decodeFrame(b), b);
  }, 50);
  setConn('Demo, no scope');
}

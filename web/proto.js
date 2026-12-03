// The scope's USB serial protocol. Replies are text lines, and "frame <n>"
// and "shot <w> <h> <n>" lines carry n bytes of binary after them. The
// frame layout matches stream_frame in src/scope.c.

export const SCREENS = ['Trace', 'Generator', 'About', '', 'Settings', 'Range bench', 'Waveform memory'];
export const FOCUS = ['V/div', 'Time', 'Coupling', 'Slope', 'Level', 'Mode', 'Pos', 'C1', 'C2'];
export const MODES = ['Auto', 'Norm', 'Sngl'];
export const MEAS = ['Vpp', 'Avg', 'f', 'Max', 'Min', 'RMS', 'Per', 'Duty'];
export const PLOT_W = 300, PLOT_H = 200, DIV = 25;

// Microvolts per 100 ADC counts and nominal V/div in microvolts, by range,
// copied from the ranges table in src/scope.c. Only saved waveforms need it,
// since a frame carries its own.
export const RANGES = [
  [11500, 10000], [23000, 20000], [57000, 50000], [114000, 100000], [226000, 200000],
  [500000, 500000], [998000, 1000000], [2470000, 2000000], [4940000, 5000000],
  [9820000, 10000000], [19600000, 20000000],
];

// Feeds raw bytes and calls onLine(text) or onBinary(header, bytes).
export class Parser {
  constructor(onLine, onBinary) {
    this.onLine = onLine;
    this.onBinary = onBinary;
    this.buf = new Uint8Array(0);
    this.want = 0;
    this.header = null;
  }

  feed(chunk) {
    const b = new Uint8Array(this.buf.length + chunk.length);
    b.set(this.buf);
    b.set(chunk, this.buf.length);
    let at = 0;
    for (;;) {
      if (this.want) {
        if (b.length - at < this.want) break;
        const body = b.slice(at, at + this.want);
        at += this.want;
        this.want = 0;
        this.onBinary(this.header, body);
        continue;
      }
      const nl = b.indexOf(10, at);
      if (nl < 0) break;
      const line = new TextDecoder().decode(b.subarray(at, nl)).replace(/\r$/, '');
      at = nl + 1;
      const m = /^(frame) (\d+)$/.exec(line) || /^(shot) (\d+) (\d+) (\d+)$/.exec(line);
      if (m) {
        this.header = m[1] === 'frame' ? { kind: 'frame' }
          : { kind: 'shot', w: +m[2], h: +m[3] };
        this.want = +m[m.length - 1];
      } else {
        this.onLine(line);
      }
    }
    this.buf = b.slice(at);
  }
}

function text(b, at, n) {
  let s = '';
  for (let i = at; i < at + n && b[i]; i++) s += String.fromCharCode(b[i]);
  return s;
}

export function decodeFrame(bytes) {
  const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const u8 = (o) => v.getUint8(o), i16 = (o) => v.getInt16(o, true);
  const u16 = (o) => v.getUint16(o, true), u32 = (o) => v.getUint32(o, true);
  if (u8(0) !== 1) throw new Error(`frame version ${u8(0)}, this page reads 1`);
  const f = {
    range: u8(1), timebase: u8(2), dc: u8(3), run: u8(4), focus: u8(5),
    slope: u8(6), mode: u8(7), editing: u8(8), probe10: u8(9), pulse: u8(10),
    clipped: u8(11), meas: [u8(12), u8(13), u8(14)], valid: u8(15),
    vpos: i16(16), trig: i16(18), curV: [i16(20), i16(22)], curT: [i16(24), i16(26)],
    state: text(bytes, 28, 8), ms: u32(36), seq: u32(40),
    uv100: u32(44), frameNominal: u32(48), nominal: u32(52), rateMhz: u32(56),
    vdivText: text(bytes, 60, 8), tdivText: text(bytes, 68, 8), levelText: text(bytes, 76, 10),
    axisLabels: u8(86), pulseLonger: u8(87), pulseWidth: u8(93), holdoff: u8(102), noise: u8(103),
  };
  f.wave = {
    range: u8(88), timebase: u8(89), dc: u8(90), slope: u8(91), probe10: u8(92),
    from: u16(94), zero: u16(96), vpos: i16(98), trig: i16(100),
    ticks: u32(104), timerHz: u32(108),
  };
  f.samples = new Uint16Array(PLOT_W);
  for (let k = 0; k < PLOT_W; k++) f.samples[k] = u16(112 + 2 * k);
  if (bytes.length >= 724) f.gen = { hz: u32(712), actualMhz: u32(716), duty: u8(720), on: u8(721) };
  return f;
}

// Volts at the probe tip for ADC counts c, given the counts at 0 V.
export function toVolts(c, zero, uv100, probe10) {
  return (c - zero) * uv100 / 100 / 1e6 * (probe10 ? 10 : 1);
}

// The frame as { t, v } arrays, seconds from the trigger column and volts,
// with the V/div it was captured at.
export function frameSeries(f) {
  const w = f.wave, dt = w.ticks / w.timerHz;
  const t = [], v = [];
  for (let k = w.from; k < PLOT_W; k++) {
    t.push((k - PLOT_W / 2) * dt);
    v.push(toVolts(f.samples[k], w.zero, f.uv100, w.probe10));
  }
  return { t, v, dt, vdiv: f.frameNominal * (w.probe10 ? 10 : 1) / 1e6 };
}

// CRC-16/CCITT-FALSE, as crc16 in src/flash.c.
export function crc16(b, n) {
  let c = 0xffff;
  for (let i = 0; i < n; i++) {
    c ^= b[i] << 8;
    for (let k = 0; k < 8; k++) c = c & 0x8000 ? ((c << 1) ^ 0x1021) & 0xffff : (c << 1) & 0xffff;
  }
  return c;
}

// One 512-byte waveform memory slot, laid out as struct rec in src/wave.c,
// or null when empty or damaged.
export function decodeSlot(b) {
  const v = new DataView(b.buffer, b.byteOffset, b.byteLength);
  if (v.getUint16(0, true) !== 0x5657) return null;
  if (v.getUint16(478, true) !== crc16(b, 478)) return null;
  const w = {
    range: b[4], timebase: b[5], dc: b[6], slope: b[7], probe10: b[8],
    from: v.getUint16(10, true), zero: v.getUint16(12, true),
    vpos: v.getInt16(14, true), trig: v.getInt16(16, true),
    ticks: v.getUint32(20, true), timerHz: v.getUint32(24, true),
  };
  if (w.range >= RANGES.length) return null;
  const s = new Uint16Array(PLOT_W);
  for (let k = 0; k < PLOT_W; k += 2) {
    const p = 28 + (k / 2) * 3;
    s[k] = b[p] | (b[p + 1] & 0xf) << 8;
    s[k + 1] = b[p + 1] >> 4 | b[p + 2] << 4;
  }
  return { wave: w, samples: s, uv100: RANGES[w.range][0], nominal: RANGES[w.range][1] };
}

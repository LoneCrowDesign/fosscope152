// Measurements and spectrum on a series of volts at a fixed sample period.

// All eight measurements, in MEAS order. Average, RMS and duty cover whole
// cycles between the first and last rising edge once there are two, as on
// the scope. Cycle values are null without two edges. An edge needs the
// signal to swing hyst volts or more below the midpoint first, so noise on
// a flat signal finds no cycles.
export function measure(v, dt, hyst = 0) {
  const n = v.length;
  if (n < 2) return null;
  let lo = Infinity, hi = -Infinity;
  for (const x of v) { if (x < lo) lo = x; if (x > hi) hi = x; }
  const mid = (lo + hi) / 2;
  hyst = Math.max(hyst, (hi - lo) * 0.1);
  const rising = [];
  let armed = false;
  for (let i = 0; i < n; i++) {
    if (v[i] < mid - hyst) armed = true;
    else if (armed && v[i] >= mid) { rising.push(i); armed = false; }
  }
  const cycles = rising.length >= 2 && hi - lo > 0;
  const a = cycles ? rising[0] : 0, b = cycles ? rising[rising.length - 1] : n;
  let sum = 0, sq = 0, above = 0;
  for (let i = a; i < b; i++) { sum += v[i]; sq += v[i] * v[i]; if (v[i] >= mid) above++; }
  const m = b - a;
  const freq = cycles ? (rising.length - 1) / ((b - a) * dt) : null;
  return {
    vpp: hi - lo, avg: sum / m, freq, max: hi, min: lo, rms: Math.sqrt(sq / m),
    period: freq ? 1 / freq : null, duty: cycles ? above / m : null,
  };
}

export const MEAS_KEYS = ['vpp', 'avg', 'freq', 'max', 'min', 'rms', 'period', 'duty'];
export const MEAS_NAMES = ['Peak to peak', 'Average', 'Frequency', 'Maximum', 'Minimum', 'RMS', 'Period', 'Duty cycle'];
export const MEAS_SHORT = ['Vpp', 'Avg', 'Freq', 'Max', 'Min', 'RMS', 'Period', 'Duty'];
export const MEAS_UNITS = ['V', 'V', 'Hz', 'V', 'V', 'V', 's', '%'];

// Value with an SI prefix and unit, 4 significant digits.
export function si(x, unit) {
  if (x === null || x === undefined || !isFinite(x)) return '--';
  if (unit === '%') return (x * 100).toFixed(1) + ' %';
  const ax = Math.abs(x);
  if (ax === 0) return '0 ' + unit;
  const pre = [[1e6, 'M'], [1e3, 'k'], [1, ''], [1e-3, 'm'], [1e-6, 'µ'], [1e-9, 'n']];
  for (const [s, p] of pre) {
    if (ax >= s * 0.9995 || s === 1e-9) {
      const y = x / s;
      const d = Math.abs(y) >= 100 ? 1 : Math.abs(y) >= 10 ? 2 : 3;
      return y.toFixed(d) + ' ' + p + unit;
    }
  }
  return '0 ' + unit;
}

// Magnitude spectrum with a Hann window, zero-padded to a power of two.
// Returns { f, db } with db in dBV RMS, bin 0 at DC.
export function spectrum(v, dt) {
  const n0 = v.length;
  let n = 1;
  while (n < n0) n <<= 1;
  const re = new Float64Array(n), im = new Float64Array(n);
  let mean = 0;
  for (const x of v) mean += x;
  mean /= n0;
  let wsum = 0;
  for (let i = 0; i < n0; i++) {
    const w = 0.5 - 0.5 * Math.cos(2 * Math.PI * i / (n0 - 1));
    re[i] = (v[i] - mean) * w;
    wsum += w;
  }
  fft(re, im);
  const half = n / 2, f = new Float64Array(half), db = new Float64Array(half);
  for (let k = 0; k < half; k++) {
    const amp = Math.hypot(re[k], im[k]) * (k ? 2 : 1) / wsum;
    f[k] = k / (n * dt);
    db[k] = 20 * Math.log10(amp / Math.SQRT2 + 1e-12);
  }
  return { f, db };
}

function fft(re, im) {
  const n = re.length;
  for (let i = 1, j = 0; i < n; i++) {
    let bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) { [re[i], re[j]] = [re[j], re[i]]; [im[i], im[j]] = [im[j], im[i]]; }
  }
  for (let len = 2; len <= n; len <<= 1) {
    const ang = -2 * Math.PI / len, wr = Math.cos(ang), wi = Math.sin(ang);
    for (let i = 0; i < n; i += len) {
      let cr = 1, ci = 0;
      for (let k = 0; k < len / 2; k++) {
        const a = i + k, b = a + len / 2;
        const tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
        re[b] = re[a] - tr; im[b] = im[a] - ti;
        re[a] += tr; im[a] += ti;
        [cr, ci] = [cr * wr - ci * wi, cr * wi + ci * wr];
      }
    }
  }
}

"""Measures the built plug-in (VST3 or AU) through TestHost and checks it against expected values.
usage: python tests/check.py <TestHost executable> <Futaba.vst3 | Futaba.component> <work dir> [section ...]
Sections: null split eq dyn gdyn pan tracking masking listen state text robust cpu
Everything is written to the work dir only."""
import os, re, shutil, subprocess, sys
import numpy as np
import soundfile as sf
from scipy.signal import butter, hilbert, lfilter, sosfilt

HOST, VST, WORK = (os.path.abspath(a) for a in sys.argv[1:4])
ONLY = sys.argv[4:]
os.makedirs(WORK, exist_ok=True)
rows, fails = [], 0
rng = np.random.default_rng(7)
_n = 0
SR = 48000


def want(section):
    return not ONLY or section in ONLY


def check(name, value, limit, ok, unit='dB'):
    global fails
    rows.append((name, value, limit, unit, ok))
    if not ok:
        fails += 1
    print(('  ok   ' if ok else '  FAIL ') + f'{name}: {value:.3f} {unit} (limit {limit})', flush=True)


def host(insts, extra=(), sr=SR):
    """insts: list of (input array, [params], sidechain array or None). Returns ([outputs], log)."""
    global _n
    cmd = [HOST, VST]
    outs = []
    for x, params, sc in insts:
        _n += 1
        fi, fo = os.path.join(WORK, f'i{_n}.wav'), os.path.join(WORK, f'o{_n}.wav')
        sf.write(fi, x, sr, subtype='FLOAT')
        cmd += ['--inst', fi, fo] + list(params)
        if sc is not None:
            fs = os.path.join(WORK, f's{_n}.wav')
            sf.write(fs, sc, sr, subtype='FLOAT')
            cmd += ['--sc', fs]
        outs.append((fi, fo))
    r = subprocess.run(cmd + list(extra), capture_output=True, encoding='utf-8', errors='replace')
    if r.returncode != 0:
        print(r.stdout, r.stderr)
        raise RuntimeError('host failed: %d' % r.returncode)
    if 'UNKNOWN PARAMETER' in r.stdout:
        print(r.stdout)
        raise RuntimeError('unknown parameter')
    res = [sf.read(fo, dtype='float64', always_2d=True)[0] for _, fo in outs]
    for fi, fo in outs:
        os.remove(fi)
        os.remove(fo)
    return res, r.stdout


def run(x, params=(), sc=None, extra=(), sr=SR):
    o, log = host([(x, params, sc)], extra, sr)
    return o[0], log


def latency(log, inst=1):
    for line in log.splitlines():
        if line.startswith(f'instance {inst} latency:'):
            return int(line.split()[3])
    raise RuntimeError('no latency line')


def db(v):
    return 20.0 * np.log10(max(float(v), 1e-300))


def rms(a):
    return float(np.sqrt(np.mean(np.square(a))))


def st(sig):
    return np.stack([sig, sig], 1)


def tone(f, dbfs, secs, sr=SR):
    t = np.arange(int(secs * sr)) / sr
    return 10 ** (dbfs / 20) * np.sin(2 * np.pi * f * t)


def tone_level(y, f, sr=SR):
    """Amplitude (dBFS peak) of the component at f in y."""
    n = len(y)
    w = np.hanning(n)
    t = np.arange(n) / sr
    c = np.sum(y * w * np.exp(-2j * np.pi * f * t)) / np.sum(w) * 2
    return db(abs(c))


def null_depth(x, y, lat):
    d = y[lat:] - x[:len(x) - lat]
    return db(np.abs(d).max())


# ---------------------------------------------------------------- analytic EQ (written independently of the C++)
def rbj(kind, f, g, q, sr):
    w0 = 2 * np.pi * f / sr
    cs, al = np.cos(w0), np.sin(w0) / (2 * q)
    A = 10 ** (g / 40)
    if kind == 'peak':
        b = [1 + al * A, -2 * cs, 1 - al * A]; a = [1 + al / A, -2 * cs, 1 - al / A]
    elif kind == 'notch':
        b = [1, -2 * cs, 1]; a = [1 + al, -2 * cs, 1 - al]
    elif kind == 'bp':
        b = [al, 0, -al]; a = [1 + al, -2 * cs, 1 - al]
    elif kind == 'lp':
        b = [(1 - cs) / 2, 1 - cs, (1 - cs) / 2]; a = [1 + al, -2 * cs, 1 - al]
    elif kind == 'hp':
        b = [(1 + cs) / 2, -(1 + cs), (1 + cs) / 2]; a = [1 + al, -2 * cs, 1 - al]
    elif kind == 'ls':
        t = 2 * np.sqrt(A) * al
        b = [A * ((A + 1) - (A - 1) * cs + t), 2 * A * ((A - 1) - (A + 1) * cs), A * ((A + 1) - (A - 1) * cs - t)]
        a = [(A + 1) + (A - 1) * cs + t, -2 * ((A - 1) + (A + 1) * cs), (A + 1) + (A - 1) * cs - t]
    elif kind == 'hs':
        t = 2 * np.sqrt(A) * al
        b = [A * ((A + 1) + (A - 1) * cs + t), -2 * A * ((A - 1) + (A + 1) * cs), A * ((A + 1) + (A - 1) * cs - t)]
        a = [(A + 1) - (A - 1) * cs + t, 2 * ((A - 1) - (A + 1) * cs), (A + 1) - (A - 1) * cs - t]
    return np.array(b) / a[0], np.array(a) / a[0]


def first(kind, f, g, sr):
    K = np.tan(np.pi * f / sr)
    v = 10 ** (g / 40)
    if kind == 'ls': b = [1 + v * K, v * K - 1, 0]; a = [1 + K / v, K / v - 1, 0]
    elif kind == 'hs': b = [v + K, K - v, 0]; a = [1 / v + K, K - 1 / v, 0]
    elif kind == 'lp': b = [K, K, 0]; a = [1 + K, K - 1, 0]
    elif kind == 'hp': b = [1, -1, 0]; a = [1 + K, K - 1, 0]
    return np.array(b) / a[0], np.array(a) / a[0]


def bq(k, n):
    return 1 / (2 * np.cos(np.pi * (2 * k + 1) / (4 * n)))


def analytic(typ, slope, f, g, q, sr, freqs):
    """typ: Low Shelf / Peak / Notch / High Shelf / Tilt Shelf / Bandpass / HP / LP; slope in dB/oct."""
    idx = [6, 12, 24, 36, 48].index(slope)
    n = 1 if idx <= 1 else idx
    secs, scalar = [], 1.0
    if typ == 'Peak': secs = [rbj('peak', f, g / n, q, sr)] * n
    elif typ == 'Notch': secs = [rbj('notch', f, 0, q, sr)] * n
    elif typ == 'Bandpass': secs = [rbj('bp', f, 0, q, sr)] * n
    elif typ == 'Low Shelf':
        secs = [first('ls', f, g, sr)] if idx == 0 else [rbj('ls', f, g / n, bq(k, n) * q, sr) for k in range(n)]
    elif typ in ('High Shelf', 'Tilt Shelf'):
        secs = [first('hs', f, g, sr)] if idx == 0 else [rbj('hs', f, g / n, bq(k, n) * q, sr) for k in range(n)]
        if typ == 'Tilt Shelf': scalar = 10 ** (-g / 40)
    elif typ in ('HP', 'LP'):
        k0 = 'hp' if typ == 'HP' else 'lp'
        secs = [first(k0, f, 0, sr)] if idx == 0 else [rbj(k0, f, 0, bq(k, n) * (q if k == n - 1 else 1.0), sr) for k in range(n)]
    z = np.exp(-2j * np.pi * freqs / sr)
    h = np.full(len(freqs), scalar, dtype=complex)
    for b, a in secs:
        h *= (b[0] + b[1] * z + b[2] * z * z) / (1 + a[1] * z + a[2] * z * z)
    return h


def impulse_response(params, sr=SR, n=1 << 16):
    x = np.zeros(n); x[100] = 0.5
    y, log = run(st(x), params, sr=sr)
    lat = latency(log)
    h = np.zeros(n); m = n - lat - 100
    h[:m] = y[lat + 100:, 0] / 0.5
    return np.fft.rfft(h), np.fft.rfftfreq(n, 1 / sr)


def resp_error(H, A, fr, lo=20, hi=20000):
    m = (fr >= lo) & (fr <= hi) & (np.abs(A) > 1e-3)
    return np.abs(20 * np.log10(np.abs(H[m]) + 1e-12) - 20 * np.log10(np.abs(A[m]))).max()


# ================================================================ null
if want('null'):
    print('[null] flat settings -> output = input delayed by the reported latency')
    for sr in (44100, 48000, 96000, 192000):
        x = 0.3 * rng.standard_normal((sr * 2, 2))
        y, log = run(x, sr=sr)
        lat = latency(log)
        v = null_depth(x, y, lat)
        check(f'null {sr} Hz stereo (latency {lat})', v, '<= -120', v <= -120)
    x = 0.3 * rng.standard_normal((SR * 2, 2))
    y, log = run(x, extra=['--random', '--block', '700'])
    v = null_depth(x, y, latency(log)); check('null random block sizes', v, '<= -120', v <= -120)
    y, log = run(x[:, :1])
    v = null_depth(x[:, :1], y, latency(log)); check('null mono', v, '<= -120', v <= -120)
    y, log = run(x, sc=0.5 * rng.standard_normal((SR * 2, 2)))
    v = null_depth(x, y, latency(log)); check('null with sidechain connected', v, '<= -120', v <= -120)
    y, log = run(x, extra=['--double'])
    if 'double precision' in log.split('latency:')[1]:
        v = null_depth(x, y, latency(log)); check('null double-precision path', v, '<= -120', v <= -120)
    else:
        print('  (double precision not offered by this plug-in format: skipped)')
    p = []
    for b in range(1, 7):
        p += [f'B{b} Active=@1']
    y, log = run(x, p)
    v = null_depth(x, y, latency(log)); check('null six bands on at 0 dB', v, '<= -120', v <= -120)
    y, log = run(x, ['B3 Active=@1', 'B3 Gain T=12', 'B3 Gain Tn=12', 'Bypass=@1'])
    v = null_depth(x, y, latency(log)); check('null Plug-in Bypass with a band boosted', v, '<= -120', v <= -120)
    y, log = run(x, ['B3 Active=@1', 'B3 Gain T=12', 'B3 Gain Tn=12', 'EQ Bypass=@1'])
    v = null_depth(x, y, latency(log)); check('null EQ Bypass with a band boosted', v, '<= -120', v <= -120)
    lat48 = latency(log)
    band = ['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain T=9', 'B3 Gain Tn=-6']
    ya, _ = run(x, band)
    yb, _ = run(x, band, extra=['--block', '100'])
    v = np.abs(ya - yb).max()
    check('a static band at block 100 and at block 512: largest difference', v, '= 0', v == 0, '')
    check('latency 48 kHz', lat48, '<= 4096', lat48 <= 4096, 'samples')

# ================================================================ split
if want('split'):
    print('[split] Transient + Tonal = input; what goes where')
    n = SR * 4
    t = np.arange(n) / SR
    clicks = np.zeros(n); clicks[::9600] = 0.9
    pad = sum(0.12 * np.sin(2 * np.pi * f * t + i) for i, f in enumerate((220, 277.2, 329.6, 440, 554.4))) * (0.8 + 0.2 * np.sin(2 * np.pi * 0.3 * t))
    env = np.exp(-(t % 0.25) / 0.012)
    hits = 0.5 * rng.standard_normal(n) * env * ((t % 0.25) < 0.08)
    sigs = {'sine 1 kHz': tone(1000, -6, 4), 'sine 100 Hz': tone(100, -6, 4), 'sine 50 Hz': tone(50, -6, 4),
            'pad (5 partials)': pad, 'clicks': clicks, 'noise bursts (drum-like)': hits}
    for name, s in sigs.items():
        yt, log = run(st(s), ['Solo=Transient'])
        yn, _ = run(st(s), ['Solo=Tonal'])
        lat = latency(log)
        seg = slice(SR, None)
        rec = db(np.abs(yt + yn - np.roll(st(s), lat, 0))[lat:].max())
        check(f'{name}: Transient + Tonal - input', rec, '<= -120', rec <= -120)
        total = db(rms(yt[seg] + yn[seg]))
        if name.startswith('sine') or name.startswith('pad'):
            share = db(rms(yt[seg])) - total
            lim = -20 if '50 Hz' in name else -30
            check(f'{name}: Transient share', share, f'<= {lim}', share <= lim)
        else:
            share = db(rms(yn[seg])) - total
            check(f'{name}: Tonal share', share, '<= -10', share <= -10)

    mix = pad + hits

    def t_level(params):
        y, _ = run(st(mix), ['Solo=Transient'] + params)
        return db(rms(y[SR:]))
    vals = [t_level([f'Transient Separation={v}']) for v in (0, 25, 50, 75, 100)]
    print('   Transient level vs Separation 0/25/50/75/100 %:', ' '.join(f'{v:.2f}' for v in vals))
    check('Separation 0 -> 100 %: Transient level falls monotonically, by', vals[0] - vals[-1], '> 0, monotonic', bool(np.all(np.diff(vals) < 0)))
    vals = [t_level([f'Transient Decay={v}']) for v in (0, 25, 50, 75, 100)]
    print('   Transient level vs Decay 0/25/50/75/100 %:', ' '.join(f'{v:.2f}' for v in vals))
    check('Decay 0 -> 100 %: Transient level rises monotonically, by', vals[-1] - vals[0], '> 0, monotonic', bool(np.all(np.diff(vals) > 0)))

    def onset(params):
        y, log = run(st(mix), ['Solo=Transient'] + params)
        lat = latency(log)
        e = 0.0
        for k in range(4, 14):
            a = lat + k * 12000
            e += np.sum(y[a:a + 240, 0] ** 2)       # first 5 ms of each hit
        return 10 * np.log10(e + 1e-300)
    vals = [onset([f'Smoothing={v}']) for v in (0, 5, 15, 30, 50)]
    print('   first 5 ms of the hits in Transient vs Smoothing 0/5/15/30/50 ms:', ' '.join(f'{v:.2f}' for v in vals))
    check('Smoothing 0 -> 50 ms: attack of the Transient regions falls monotonically, by', vals[0] - vals[-1], '> 0, monotonic', bool(np.all(np.diff(vals) < 0)))
    y0, _ = run(st(mix), ['Solo=Transient'])
    y1, _ = run(st(mix * 0.01), ['Solo=Transient'])
    dev = db(rms(y1[SR:] * 100 - y0[SR:]) / rms(y0[SR:]))
    check('same split 40 dB lower (difference re Transient)', dev, '<= -60', dev <= -60)
    y, _ = run(np.stack([mix, np.zeros(n)], 1), ['Solo=Transient'])
    leak = db(np.abs(y[:, 1]).max())
    check('left-only input: right channel of Transient', leak, '<= -120', leak <= -120)

# ================================================================ eq
if want('eq'):
    print('[eq] magnitude response vs analytic formula (impulse response, T = Tn)')
    worst = {}
    for typ in ('Low Shelf', 'Peak', 'Notch', 'High Shelf', 'Tilt Shelf', 'Bandpass'):
        for slope in (6, 12, 24, 36, 48):
            for (f, g, q) in ((1000, 9, 1.0), (150, -12, 2.5), (6000, 6, 0.6)):
                p = ['B3 Active=@1', f'B3 Type={typ}', f'B3 Slope={slope} dB/oct', f'B3 Freq={f}', f'B3 Gain T={g}', f'B3 Gain Tn={g}',
                     f'B3 Q T={q}', f'B3 Q Tn={q}']
                H, fr = impulse_response(p)
                worst[typ] = max(worst.get(typ, 0), resp_error(H, analytic(typ, slope, f, g, q, SR, fr), fr))
    for typ, e in worst.items():
        check(f'{typ}: worst error over 5 slopes x 3 settings', e, '<= 0.05', e <= 0.05)
    for typ in ('HP', 'LP'):
        e = 0
        for slope in (6, 12, 24, 36, 48):
            for (f, q) in ((120, 1.0), (3000, 2.0)):
                p = [f'{typ} Active=@1', f'{typ} Slope={slope} dB/oct', f'{typ} Freq T={f}', f'{typ} Freq Tn={f}', f'{typ} Q T={q}', f'{typ} Q Tn={q}']
                H, fr = impulse_response(p)
                e = max(e, resp_error(H, analytic(typ, slope, f, 0, q, SR, fr), fr))
        check(f'{typ}: worst error over 5 slopes x 2 settings', e, '<= 0.05', e <= 0.05)
    H, fr = impulse_response(['B3 Active=@1', 'B3 Freq=2000', 'B3 Gain T=8', 'B3 Gain Tn=8'], sr=96000)
    e = resp_error(H, analytic('Peak', 12, 2000, 8, 1.0, 96000, fr), fr)
    check('Peak at 96 kHz', e, '<= 0.05', e <= 0.05)
    H, fr = impulse_response(['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain T=12', 'B3 Gain Tn=12', 'EQ Scale T=50', 'EQ Scale Tn=50'])
    e = resp_error(H, analytic('Peak', 12, 1000, 6, 1.0, SR, fr), fr)
    check('EQ Scale 50 %: a +12 dB band acts as +6 dB', e, '<= 0.05', e <= 0.05)
    x = 0.2 * rng.standard_normal(SR * 3)
    y, log = run(st(x), ['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain T=9', 'B3 Gain Tn=9', 'B5 Active=@1', 'B5 Type=High Shelf', 'B5 Gain T=-6', 'B5 Gain Tn=-6'])
    lat = latency(log)
    ref = x.copy()
    for b, a in [rbj('peak', 1000, 9, 1.0, SR), rbj('hs', 5000, -6, bq(0, 1), SR)]:
        ref = lfilter(b, a, ref)
    e = db(np.abs(y[lat:, 0] - ref[:len(ref) - lat]).max() / np.abs(ref).max())
    check('T = Tn on noise vs one ordinary EQ (difference re signal)', e, '<= -100', e <= -100)
    s = tone(1000, -20, 4)
    y0, log = run(st(s))
    yT, _ = run(st(s), ['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain T=12'])
    yN, _ = run(st(s), ['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain Tn=12'])
    seg = slice(SR, 3 * SR)
    dT = tone_level(yT[seg, 0], 1000) - tone_level(y0[seg, 0], 1000)
    dN = tone_level(yN[seg, 0], 1000) - tone_level(y0[seg, 0], 1000)
    check('steady tone, +12 dB on Transient only: level change', dT, '|x| <= 0.5', abs(dT) <= 0.5)
    check('steady tone, +12 dB on Tonal only: level change', dN, '12 +- 0.5', abs(dN - 12) <= 0.5)
    c = np.zeros(SR); c[2000] = 0.5
    y0, log = run(st(c))
    yN, _ = run(st(c), ['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain Tn=12'])
    e = db(np.abs(yN - y0).max() / 0.5)
    check('click, +12 dB on Tonal only: change re click', e, '<= -40', e <= -40)
    H, fr = impulse_response(['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain T=12'])
    e = resp_error(H, analytic('Peak', 12, 1000, 12, 1.0, SR, fr), fr)
    check('click, +12 dB on Transient only: response error', e, '<= 0.1', e <= 0.1)
    H, fr = impulse_response(['HP Active=@1', 'HP Freq T=500', 'HP Freq Tn=50'])
    e = resp_error(H, analytic('HP', 12, 500, 0, 1.0, SR, fr), fr, lo=40)
    check('HP with T 500 Hz / Tn 50 Hz: a click follows the T cutoff', e, '<= 0.1', e <= 0.1)
    yNo, _ = run(st(c), ['B3 Active=@1', 'B3 Type=Notch', 'B3 Notch Source=Tonal', 'B3 Freq=1000'])
    e = db(np.abs(yNo - y0).max() / 0.5)
    check('Notch source Tonal: click unchanged', e, '<= -40', e <= -40)


def dyn_expect(level, thresh, ratio, rng_, knee=0.0):
    x = level - thresh
    if knee > 0 and 2 * abs(x) <= knee: over = (x + knee / 2) ** 2 / (2 * knee)
    else: over = max(x, 0.0)
    return -min(-rng_, over * (1 - 1 / ratio)) if rng_ < 0 else min(rng_, over * (ratio - 1))


# ================================================================ band dynamics
if want('dyn'):
    print('[dyn] band dynamics: static curve, range limit, timing, key sources')
    base = ['B3 Active=@1', 'B3 Freq=1000', 'B3 Dynamics=Both']
    seg = slice(2 * SR, 3 * SR)
    worst = 0
    for lvl in (-50, -36, -30, -24, -18, -12, -6):
        s = tone(1000, lvl, 3)
        y, _ = run(st(s), base + ['B3 Range T=-12', 'B3 Range Tn=-12', 'B3 Thresh T=-30', 'B3 Thresh Tn=-30', 'B3 Ratio T=4', 'B3 Ratio Tn=4'])
        got = tone_level(y[seg, 0], 1000) - lvl
        worst = max(worst, abs(got - dyn_expect(lvl, -30, 4, -12)))
    check('compression 4:1, range -12, thresh -30: worst error over 7 levels', worst, '<= 0.3', worst <= 0.3)
    worst = 0
    for lvl in (-50, -30, -26, -22, -12):
        s = tone(1000, lvl, 3)
        y, _ = run(st(s), base + ['B3 Range T=9', 'B3 Range Tn=9', 'B3 Thresh T=-30', 'B3 Thresh Tn=-30', 'B3 Ratio T=2', 'B3 Ratio Tn=2'])
        got = tone_level(y[seg, 0], 1000) - lvl
        worst = max(worst, abs(got - dyn_expect(lvl, -30, 2, 9)))
    check('expansion 2:1, range +9: worst error over 5 levels', worst, '<= 0.3', worst <= 0.3)
    s = tone(1000, -10, 3)
    com = ['B3 Active=@1', 'B3 Freq=1000', 'B3 Range T=-12', 'B3 Range Tn=-12', 'B3 Ratio T=20', 'B3 Ratio Tn=20']
    yN, _ = run(st(s), com + ['B3 Dynamics=Tonal'])
    yT, _ = run(st(s), com + ['B3 Dynamics=Transient'])
    gN, gT = tone_level(yN[seg, 0], 1000) + 10, tone_level(yT[seg, 0], 1000) + 10
    check('Dynamics = Tonal on a steady tone', gN, '-12 +- 0.3', abs(gN + 12) <= 0.3)
    check('Dynamics = Transient on a steady tone', gT, '|x| <= 0.3', abs(gT) <= 0.3)

    main = tone(1000, -20, 4)
    key = tone(1000, -60, 4); key[SR:2 * SR] = tone(1000, -6, 1)

    def gain_curve(params):
        y, log = run(st(main), params, sc=st(key))
        return 20 * np.log10(np.abs(hilbert(y[:, 0])) / 0.1 + 1e-9), latency(log)
    ext = base + ['B3 Key Source=External', 'B3 Key Width=Full Spectrum', 'B3 Range T=-12', 'B3 Range Tn=-12', 'B3 Ratio T=20', 'B3 Ratio Tn=20']
    for att, rel in ((20, 200), (100, 50)):
        g, lat = gain_curve(ext + [f'B3 Attack T={att} ms', f'B3 Attack Tn={att} ms', f'B3 Release T={rel} ms', f'B3 Release Tn={rel} ms'])
        i = np.argmax(g[lat + SR:] <= -12 * (1 - np.exp(-1))) / SR * 1000
        j = np.argmax(g[lat + 2 * SR:] >= -12 * np.exp(-1)) / SR * 1000
        check(f'attack {att} ms: time to 63 % of the gain change', i, f'{att} +- 15 %', abs(i - att) <= 0.15 * att + 1.5, 'ms')
        check(f'release {rel} ms: time back to 37 %', j, f'{rel} +- 15 % (+11 ms key envelope)', abs(j - rel - 11) <= 0.15 * rel + 3, 'ms')
    g, lat = gain_curve(ext)
    i = np.argmax(g[lat + SR:] <= -12 * (1 - np.exp(-1))) / SR * 1000
    j = np.argmax(g[lat + 2 * SR:] >= -12 * np.exp(-1)) / SR * 1000
    check('Auto attack at 1 kHz (Tonal), documented 8 ms', i, '8 +- 2', abs(i - 8) <= 2, 'ms')
    check('Auto release at 1 kHz (Tonal), documented 80 ms', j, '91 +- 12', abs(j - 91) <= 12, 'ms')

    quiet = tone(1000, -40, 3)
    com = base + ['B3 Range T=-12', 'B3 Range Tn=-12', 'B3 Ratio T=20', 'B3 Ratio Tn=20', 'B3 Thresh T=-20', 'B3 Thresh Tn=-20']

    def gain_of(params, sc=None, sig=quiet):
        y, _ = run(st(sig), com + params, sc=sc)
        return tone_level(y[seg, 0], 1000) + 40
    loud = st(tone(1000, -3, 3))
    g = gain_of(['B3 Key Source=External'], sc=loud)
    check('External key, loud key: reduction', g, '-12 +- 0.3', abs(g + 12) <= 0.3)
    g = gain_of(['B3 Key Source=External'])
    check('External key, nothing connected: reduction', g, '|x| <= 0.1', abs(g) <= 0.1)
    g = gain_of(['B3 Key Source=Split'], sc=loud)
    check('Split key ignores the sidechain', g, '|x| <= 0.1', abs(g) <= 0.1)
    two = quiet + tone(100, -6, 3)
    g = gain_of(['B3 Key Source=All', 'B3 Key Width=Band'], sig=two)
    check('All key, width Band: loud 100 Hz outside the band', g, '|x| <= 0.3', abs(g) <= 0.3)
    g = gain_of(['B3 Key Source=All', 'B3 Key Width=Full Spectrum'], sig=two)
    check('All key, width Full Spectrum: loud 100 Hz', g, '-12 +- 0.3', abs(g + 12) <= 0.3)
    g = gain_of(['B3 Key Source=Split', 'B3 Key Width=Full Spectrum'], sig=two)
    check('Split key, width Full Spectrum: loud 100 Hz (Tonal)', g, '-12 +- 0.3', abs(g + 12) <= 0.3)
    g = gain_of(['B3 Key Source=Split', 'B3 Key Width=Band'], sig=two)
    check('Split key, width Band: loud 100 Hz outside the band', g, '|x| <= 0.3', abs(g) <= 0.3)
    g = gain_of(['B3 Key Source=External', 'B3 Key Width=Band'], sc=st(tone(100, -3, 3)))
    check('External key, width Band: key at 100 Hz', g, '|x| <= 0.3', abs(g) <= 0.3)
    for side in (0, 1):
        sc = np.zeros((3 * SR, 2)); sc[:, side] = tone(1000, -3, 3)
        y, _ = run(quiet[:, None], com + ['B3 Key Source=External'], sc=sc)
        g = tone_level(y[seg, 0], 1000) + 40
        check(f'mono track, stereo sidechain, key only on the {("left", "right")[side]}: reduction', g, '-12 +- 0.3', abs(g + 12) <= 0.3)

# ================================================================ global dynamics
if want('gdyn'):
    print('[gdyn] global dynamics')
    seg = slice(2 * SR, 3 * SR)
    gd = ['Global Dyn=Both', 'Global Dyn Knee T=0', 'Global Dyn Knee Tn=0']
    for knee in (0, 12):
        worst = 0
        for lvl in (-50, -38, -33, -30, -27, -22, -12, -3):
            y, _ = run(st(tone(1000, lvl, 3)), ['Global Dyn=Both', 'Global Dyn Range T=-20', 'Global Dyn Range Tn=-20', 'Global Dyn Ratio T=4',
                                                'Global Dyn Ratio Tn=4', f'Global Dyn Knee T={knee}', f'Global Dyn Knee Tn={knee}'])
            got = tone_level(y[seg, 0], 1000) - lvl
            worst = max(worst, abs(got - dyn_expect(lvl, -30, 4, -20, knee)))
        check(f'compression 4:1, knee {knee} dB: worst error over 8 levels', worst, '<= 0.3', worst <= 0.3)
    s = tone(1000, -3, 3)
    y, _ = run(st(s), gd + ['Global Dyn Range T=-6', 'Global Dyn Range Tn=-6', 'Global Dyn Ratio T=20', 'Global Dyn Ratio Tn=20'])
    g = tone_level(y[seg, 0], 1000) + 3
    check('range limit -6 dB', g, '-6 +- 0.2', abs(g + 6) <= 0.2)
    y, _ = run(st(tone(1000, -24, 3)), gd + ['Global Dyn Range T=10', 'Global Dyn Range Tn=10', 'Global Dyn Ratio T=2', 'Global Dyn Ratio Tn=2'])
    g = tone_level(y[seg, 0], 1000) + 24
    check('expansion 2:1, 6 dB over the threshold', g, '6 +- 0.3', abs(g - 6) <= 0.3)
    y, _ = run(st(s), ['Global Dyn=Transient', 'Global Dyn Range T=-20', 'Global Dyn Range Tn=-20', 'Global Dyn Ratio T=20', 'Global Dyn Ratio Tn=20'])
    g = tone_level(y[seg, 0], 1000) + 3
    check('Global Dyn = Transient leaves a steady tone', g, '|x| <= 0.2', abs(g) <= 0.2)
    s = tone(1000, -36, 3)
    com = gd + ['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain T=12', 'B3 Gain Tn=12', 'Global Dyn Range T=-20', 'Global Dyn Range Tn=-20',
                'Global Dyn Ratio T=4', 'Global Dyn Ratio Tn=4']
    y, _ = run(st(s), com + ['Global Dyn Routing=Pre'])
    g = tone_level(y[seg, 0], 1000) + 36
    check('Pre: a -36 dB tone is below the threshold, only the +12 dB band acts', g, '12 +- 0.3', abs(g - 12) <= 0.3)
    y, _ = run(st(s), com + ['Global Dyn Routing=Post'])
    g = tone_level(y[seg, 0], 1000) + 36
    check('Post: the boosted tone (-24 dB) is compressed by 4.5 dB', g, '7.5 +- 0.3', abs(g - 7.5) <= 0.3)
    y, _ = run(st(s), gd + ['Global Dyn Key=External', 'Global Dyn Range T=-20', 'Global Dyn Range Tn=-20', 'Global Dyn Ratio T=20', 'Global Dyn Ratio Tn=20'],
               sc=st(tone(300, -10, 3)))
    g = tone_level(y[seg, 0], 1000) + 36
    check('External key at -10 dB: reduction', g, '-19 +- 0.3', abs(g + 19) <= 0.3)
    y, _ = run(st(s + tone(100, -10, 3)), gd + ['Global Dyn Key=All', 'Global Dyn Range T=-20', 'Global Dyn Range Tn=-20', 'Global Dyn Ratio T=20', 'Global Dyn Ratio Tn=20'])
    g = tone_level(y[seg, 0], 1000) + 36
    check('All key: -10 dB tone elsewhere in the signal', g, '-19 +- 0.5', abs(g + 19) <= 0.5)
    main = tone(1000, -20, 4)
    key = tone(1000, -60, 4); key[SR:2 * SR] = tone(1000, -6, 1)
    y, log = run(st(main), gd + ['Global Dyn Key=External', 'Global Dyn Range T=-12', 'Global Dyn Range Tn=-12', 'Global Dyn Ratio T=20', 'Global Dyn Ratio Tn=20',
                                 'Global Dyn Attack T=30 ms', 'Global Dyn Attack Tn=30 ms', 'Global Dyn Release T=300 ms', 'Global Dyn Release Tn=300 ms'], sc=st(key))
    lat = latency(log)
    g = 20 * np.log10(np.abs(hilbert(y[:, 0])) / 0.1 + 1e-9)
    i = np.argmax(g[lat + SR:] <= -12 * (1 - np.exp(-1))) / SR * 1000
    j = np.argmax(g[lat + 2 * SR:] >= -12 * np.exp(-1)) / SR * 1000
    check('attack 30 ms', i, '30 +- 20 %', abs(i - 30) <= 6, 'ms')
    check('release 300 ms', j, '311 +- 15 %', abs(j - 311) <= 48, 'ms')
    for side in (0, 1):
        sc = np.zeros((3 * SR, 2)); sc[:, side] = tone(300, -10, 3)
        y, _ = run(tone(1000, -36, 3)[:, None], gd + ['Global Dyn Key=External', 'Global Dyn Range T=-20', 'Global Dyn Range Tn=-20', 'Global Dyn Ratio T=20',
                                                      'Global Dyn Ratio Tn=20'], sc=sc)
        g = tone_level(y[seg, 0], 1000) + 36
        check(f'mono track, stereo sidechain, key only on the {("left", "right")[side]}: reduction', g, '-19 +- 0.3', abs(g + 19) <= 0.3)
    # Routing changed while it plays: the band filters must not let go of what they remember at the old level
    loud = gd + [f'Global Dyn {n} {s_}={v}' for s_ in ('T', 'Tn') for n, v in (('Range', '-12'), ('Thresh', '-50'), ('Ratio', '20'))]
    s = tone(200, -12, 3)
    hp = butter(8, 5000, 'highpass', fs=SR, output='sos')
    for gain in (6, 12):
        for a, b in (('Pre', 'Post'), ('Post', 'Pre')):
            y, _ = run(st(s), loud + [f'Global Dyn Routing={a}', 'B2 Active=@1', 'B2 Type=Peak', 'B2 Freq=200', f'B2 Gain T={gain}', f'B2 Gain Tn={gain}'],
                       extra=['--change', '2', f'Global Dyn Routing={b}'])
            h = db(np.abs(sosfilt(hp, y[:, 0])[int(1.99 * SR):int(2.3 * SR)]).max())
            check(f'Routing {a} -> {b} during a 200 Hz tone, band +{gain} dB: peak above 5 kHz', h, '<= -100', h <= -100)
    # switched off while it holds the level down: it lets go as fast as a band does, whatever Release says
    s = tone(1000, -12, 5)
    for name, change in (('Global Dyn off', ['Global Dyn=Off']), ('Range back to 0', ['Global Dyn Range T=0', 'Global Dyn Range Tn=0'])):
        extra = []
        for c_ in change:
            extra += ['--change', '2', c_]
        y, log = run(st(s), loud + ['Global Dyn Release T=5 s', 'Global Dyn Release Tn=5 s'], extra=extra)
        g = 20 * np.log10(np.abs(hilbert(y[:, 0])) / 10 ** (-12 / 20) + 1e-9)[SR:-SR // 10]
        t = (np.flatnonzero(g < -0.5)[-1] / SR - 1.0) * 1000
        check(f'{name}, Release 5 s: within 0.5 dB after', t, '<= 250', t <= 250, 'ms')

# ================================================================ panning
if want('pan'):
    print('[pan] band assignment and continuous pan / width')
    x = 0.2 * rng.standard_normal((SR * 2, 2))
    y0, log = run(x); lat = latency(log)
    b = ['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain T=12', 'B3 Gain Tn=12', 'B3 Dynamics=Both', 'B3 Range T=-6', 'B3 Range Tn=-6', 'B3 Thresh T=-60', 'B3 Thresh Tn=-60']

    def diff(a, b_):
        return db(np.abs(a - b_).max())
    y, _ = run(x, b + ['B3 Pan Mode=Left'])
    v = diff(y[:, 1], y0[:, 1]); check('Left: right channel vs flat', v, '<= -120', v <= -120)
    v = diff(y[:, 0], y0[:, 0]); check('Left: left channel changed', v, '> -30', v > -30)
    y, _ = run(x, b + ['B3 Pan Mode=Right'])
    v = diff(y[:, 0], y0[:, 0]); check('Right: left channel vs flat', v, '<= -120', v <= -120)
    y, _ = run(x, b + ['B3 Pan Mode=Mid'])
    v = diff(y[:, 0] - y[:, 1], y0[:, 0] - y0[:, 1]); check('Mid: side (L-R) vs flat', v, '<= -120', v <= -120)
    v = diff(y[:, 0] + y[:, 1], y0[:, 0] + y0[:, 1]); check('Mid: mid (L+R) changed', v, '> -30', v > -30)
    y, _ = run(x, b + ['B3 Pan Mode=Side'])
    v = diff(y[:, 0] + y[:, 1], y0[:, 0] + y0[:, 1]); check('Side: mid (L+R) vs flat', v, '<= -120', v <= -120)
    c = np.zeros(SR); c[2000] = 0.5
    nfft = 1 << 15

    def gain_at_1k(sig, params, ch):
        y, log = run(sig, ['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain T=12', 'B3 Gain Tn=12'] + params)
        l = latency(log)
        H = np.fft.rfft(y[l + 2000:l + 2000 + nfft, ch] / 0.5)
        return 20 * np.log10(abs(H[int(round(1000 * nfft / SR))]))
    for pan, wl, wr in (('L50', 1.0, 0.5), ('R25', 0.75, 1.0), ('L100', 1.0, 0.0), ('C', 1.0, 1.0)):
        pp = [f'B3 Pan T={pan}', f'B3 Pan Tn={pan}']
        gl, gr = gain_at_1k(st(c), pp, 0), gain_at_1k(st(c), pp, 1)
        e = max(abs(gl - 12 * wl), abs(gr - 12 * wr))
        check(f'Pan {pan}: gain L {gl:.2f} / R {gr:.2f} dB, error', e, '<= 0.1', e <= 0.1)
    pp = ['B3 Pan Mode=Width (M/S)', 'B3 Pan T=R50', 'B3 Pan Tn=R50']
    gm, gs = gain_at_1k(st(c), pp, 0), gain_at_1k(np.stack([c, -c], 1), pp, 0)
    e = max(abs(gm - 6), abs(gs - 12))
    check(f'Width +50: gain mid {gm:.2f} / side {gs:.2f} dB, error', e, '<= 0.1', e <= 0.1)
    y, _ = run(x, ['Master Pan T=L100', 'Master Pan Tn=L100'])
    v = db(np.abs(y[lat:, 1]).max()); check('Master Pan L100: right channel', v, '<= -120', v <= -120)
    v = diff(y[:, 0], y0[:, 0]); check('Master Pan L100: left channel vs flat', v, '<= -120', v <= -120)
    y, _ = run(x, ['Master Pan Mode=M/S', 'Master Pan T=L100', 'Master Pan Tn=L100'])
    v = db(np.abs(y[:, 0] - y[:, 1]).max()); check('Master M/S -100 (mid only): L - R', v, '<= -120', v <= -120)
    y, _ = run(x, ['Output T=-6', 'Output Tn=-6', 'Phase Invert=@1'])
    v = db(np.abs(y + y0 * 10 ** (-6 / 20)).max()); check('Output -6 dB + Phase Invert vs flat x -0.501', v, '<= -120', v <= -120)

# ================================================================ tracking bypass
if want('tracking'):
    print('[tracking] Tracking Bypass set on instance 1 only, two instances in the process')
    x1 = 0.3 * rng.standard_normal((SR, 2)); x2 = 0.3 * rng.standard_normal((SR, 2))
    (y1, y2), log = host([(x1, ['Tracking Bypass=@1', 'B3 Active=@1', 'B3 Gain T=12', 'B3 Gain Tn=12'], None),
                          (x2, ['B2 Active=@1', 'B2 Gain T=-12', 'B2 Gain Tn=-12'], None)])
    l1, l2 = latency(log, 1), latency(log, 2)
    check('instance 1 reported latency', l1, '= 0', l1 == 0, 'samples')
    check('instance 2 reported latency', l2, '= 0', l2 == 0, 'samples')
    v = db(np.abs(y1 - x1).max()); check('instance 1 output - input', v, '<= -140', v <= -140)
    v = db(np.abs(y2 - x2).max()); check('instance 2 output - input', v, '<= -140', v <= -140)
    (y1, y2), log = host([(x1, [], None), (x2, [], None)])
    l2 = latency(log, 2)
    check('without it: latency of instance 2', l2, '= 3584', l2 == 3584, 'samples')

    # switched while the audio runs, with more instances than masking detection has places for (32): every one of them
    # has to follow, in its audio and in the latency it reports. (--recreate 1 lets the message loop run on the way.)
    xs = [0.3 * rng.standard_normal((SR, 2)) for _ in range(34)]
    for what, start, change, want_lat in (('on', '@0', '@1', 0), ('off', '@1', '@0', 3584)):
        ys, log = host([(x, ([f'Tracking Bypass={start}'] if k == 0 else []), None) for k, x in enumerate(xs)],
                       ['--change', '0.2', f'Tracking Bypass={change}', '--recreate', '1'])
        now = [int(l.rsplit(' ', 1)[1]) for l in log.splitlines() if ' check: ' in l]
        bad = sum(1 for v in now if v != want_lat)
        check(f'34 instances, Tracking Bypass switched {what}: reported latency not {want_lat}', bad, '= 0', len(now) == 34 and bad == 0, 'instances')
        tail = slice(int(0.7 * SR), SR)
        wrong = 0
        for k, (x, y) in enumerate(zip(xs, ys)):
            if k == 1:
                continue          # the one that was re-created on the way
            ref = np.concatenate([np.zeros((want_lat, 2)), x[:len(x) - want_lat]]) if want_lat else x
            wrong += 0 if db(np.abs(y[tail] - ref[tail]).max()) <= -120 else 1
        check(f'  ... whose audio does not have that delay', wrong, '= 0', wrong == 0, 'instances')
    y, log = run(st(tone(200, -12, 3.5)), extra=['--change', '1.5', 'Tracking Bypass=@1', '--change', '2.2', 'Tracking Bypass=@0'])
    d2 = np.abs(np.diff(y[:, 0], 2))
    own = d2[int(1.0 * SR):int(1.3 * SR)].max()
    for what, a, b in (('on', 1.4, 1.9), ('off', 2.1, 2.25), ('off, the processed signal returning', 2.25, 2.5)):
        jump = d2[int(a * SR):int(b * SR)].max()
        check(f'Tracking Bypass switched {what} during a 200 Hz tone: second difference re steady tone', jump / own, '<= 3', jump / own <= 3, 'x')


def bandnoise(lo, hi, dbfs, secs):
    n = int(secs * SR)
    X = np.fft.rfft(rng.standard_normal(n)); f = np.fft.rfftfreq(n, 1 / SR)
    X[(f < lo) | (f > hi)] = 0
    y = np.fft.irfft(X, n)
    return y / rms(y) * 10 ** (dbfs / 20)


def read_diag(path):
    d = {}
    for line in open(path, encoding='utf-8'):
        k, _, v = line.strip().partition(' ')
        try:
            d[k] = np.array([float(t) for t in v.split()])
        except ValueError:
            d[k] = v
    return d


# ================================================================ masking
if want('masking'):
    print('[masking] instance 1 (1-2 kHz noise) looks at instance 2')
    diag = os.path.join(WORK, 'diag'); os.makedirs(diag, exist_ok=True)
    A = bandnoise(1000, 2000, -20, 4)

    def go(b, pa=(), sc=None, ref='Instance 2'):
        for f in os.listdir(diag):
            os.remove(os.path.join(diag, f))
        p = ['Masking=@1', f'Masking Reference={ref}', 'Masking Sensitivity=50'] + list(pa)
        insts = [(st(A), p, sc)] + ([(st(b), [], None)] if b is not None else [])
        host(insts, ['--diag', diag])
        return read_diag(os.path.join(diag, 'diag_0.txt'))
    d = go(bandnoise(1500, 3000, -20, 4))
    fc = d['centres']
    ov = (fc > 1550) & (fc < 1950); below = fc < 800; above = fc > 4500
    # the two are equally loud but the reference is spread over a wider band (1.8 dB less per band) and sits above:
    # it masks this track less than this track masks it (masking spreads upwards)
    for key, lim in (('this_masks_ref_pre', 0.4), ('ref_masks_this_pre', 0.15)):
        v = d[key][ov].mean()
        check(f'reference 1.5-3 kHz, {key}: mean amount in the overlap 1.5-2 kHz', v, f'>= {lim}', v >= lim, '')
        out = max(d[key][below].max(), d[key][above].max())
        check(f'reference 1.5-3 kHz, {key}: max amount below 800 Hz / above 4.5 kHz', out, '= 0', out == 0, '')
    d2 = go(bandnoise(1000, 2000, -40, 4))
    a, b = d2['this_masks_ref_pre'][ov].mean(), d2['ref_masks_this_pre'][ov].mean()
    check('this track 20 dB louder: direction "this masks reference"', a, '>= 0.9', a >= 0.9, '')
    check('this track 20 dB louder: direction "reference masks this"', b, '<= 0.05', b <= 0.05, '')
    d3 = go(bandnoise(200, 400, -20, 4))
    m = max(d3['this_masks_ref_pre'].max(), d3['ref_masks_this_pre'].max())
    check('no overlap (1-2 kHz vs 200-400 Hz): max amount anywhere', m, '<= 0.05', m <= 0.05, '')
    d4 = go(bandnoise(1500, 3000, -20, 4), ['B4 Active=@1', 'B4 Freq=1750', 'B4 Gain T=-18', 'B4 Gain Tn=-18', 'B4 Q T=1.5', 'B4 Q Tn=1.5'])
    pre, post = d4['this_masks_ref_pre'][ov].mean(), d4['this_masks_ref_post'][ov].mean()
    check('-18 dB cut at 1.75 kHz: pre-EQ amount in the overlap', pre, '>= 0.3', pre >= 0.3, '')
    check('-18 dB cut at 1.75 kHz: post-EQ amount in the overlap', post, '<= pre / 3', post <= pre / 3, '')
    lo = go(bandnoise(1500, 3000, -20, 4), ['Masking Sensitivity=1'])['this_masks_ref_pre'][ov].mean()
    hi = go(bandnoise(1500, 3000, -20, 4), ['Masking Sensitivity=100'])['this_masks_ref_pre'][ov].mean()
    check('sensitivity 100 % minus 1 %: amount', hi - lo, '> 0.3', hi - lo > 0.3, '')
    d5 = go(None, sc=st(bandnoise(1500, 3000, -20, 4)), ref='Sidechain')
    v = d5['this_masks_ref_pre'][ov].mean()
    check('sidechain input as the reference: amount in the overlap', v, '>= 0.3', v >= 0.3, '')
    _, log = host([(st(A), ['Masking=@1', 'Masking Reference=Instance 2'], None), (st(bandnoise(1500, 3000, -20, 4)), [], None)], ['--recreate', '25'])
    ok = 're-created 25 times' in log and 'non-finite samples 0' in log
    check('instance 2 deleted and re-created 25 times while instance 1 reads it: host finished', 1.0 if ok else 0.0, '= 1', ok, '')

# ================================================================ Delta and Level Match (1.1.0)
if want('listen'):
    print('[listen] Delta = output minus input; Level Match reads the loudness before and after')
    x = 0.2 * rng.standard_normal((SR * 2, 2))
    y, log = run(x, ['Delta=@1'])
    v = db(np.abs(y).max())
    check('Delta with nothing dialled in: output peak', v, '<= -120', v <= -120)
    pk = ['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain T=9', 'B3 Gain Tn=9', 'B3 Q T=2', 'B3 Q Tn=2']
    H, fr = impulse_response(pk + ['Delta=@1'])
    A = analytic('Peak', 12, 1000, 9, 2.0, SR, fr) - 1.0
    m = (fr >= 20) & (fr <= 20000)
    e = np.abs(H[m] - A[m]).max()
    check('Delta, Peak +9 dB at 1 kHz: response against (filter - 1), largest error', e, '<= 0.01', e <= 0.01, '(linear)')
    y1, log = run(x, pk)
    y2, _ = run(x, pk + ['Delta=@1'])
    lat = latency(log)
    v = db(np.abs(y1[lat:] - y2[lat:] - x[:len(x) - lat]).max())
    check('Delta: normal output - Delta output = the delayed input', v, '<= -120', v <= -120)
    y, _ = run(x, pk + ['Delta=@1', 'Bypass=@1'])
    v = null_depth(x, y, lat)
    check('Delta with Plug-in Bypass on: the input passes (bypass wins)', v, '<= -120', v <= -120)
    y, _ = run(st(tone(200, -12, 3)), pk, extra=['--change', '1.5', 'Delta=@1'])
    d2 = np.abs(np.diff(y[:, 0], 2))
    # the tone itself is the yardstick: Delta leaves something far smaller, so the click is measured against the tone before
    own = d2[int(1.0 * SR):int(1.3 * SR)].max()
    jump = d2[int(1.4 * SR):int(1.8 * SR)].max()
    check('Delta switched on during a 200 Hz tone: second difference re steady tone', jump / own, '<= 3', jump / own <= 3, 'x')

    # Delta is what the plug-in changes in what is being heard: also with the phase inverted or one stream soloed
    y, _ = run(x, ['Delta=@1', 'Phase Invert=@1'])
    v = db(np.abs(y).max())
    check('Delta with Phase Invert, nothing dialled in: output peak', v, '<= -120', v <= -120)
    y3, _ = run(x, pk + ['Delta=@1', 'Phase Invert=@1'])
    v = db(np.abs(y2 + y3).max())
    check('Delta with Phase Invert and a band = minus Delta without it', v, '<= -120', v <= -120)
    y, _ = run(x, ['Delta=@1', 'Solo=Transient'])
    v = db(np.abs(y).max())
    check('Delta with Solo Transient, nothing dialled in: output peak', v, '<= -120', v <= -120)
    pt = ['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain T=9', 'Solo=Transient']
    (a, b, c) = (run(x, pt)[0], run(x, ['Solo=Transient'])[0], run(x, pt + ['Delta=@1'])[0])
    v = db(np.abs(a - b - c).max())
    check('Delta with Solo Transient and a band = what the band changes in that stream', v, '<= -120', v <= -120)

    diag = os.path.join(WORK, 'diag_l'); os.makedirs(diag, exist_ok=True)

    def loud(sig, params=(), sr=SR):
        for f in os.listdir(diag):
            os.remove(os.path.join(diag, f))
        host([(sig, list(params), None)], ['--diag', diag], sr)
        return read_diag(os.path.join(diag, 'diag_0.txt'))['loudness']      # valid, in dB, out dB, change dB

    # (the reading covers the last 3 s or so)
    # K-weighting of ITU-R BS.1770-4, the published 48 kHz coefficients (not the plug-in's formulas)
    def kweight(a):
        a = lfilter([1.53512485958697, -2.69169618940638, 1.19839281085285], [1.0, -1.69065929318241, 0.73248077421585], a, axis=0)
        return lfilter([1.0, -2.0, 1.0], [1.0, -1.99004745483398, 0.99007225036621], a, axis=0)
    for name, sig in (('pink-ish noise', np.cumsum(rng.standard_normal((SR * 16, 2)), 0) * 0.002 + 0.05 * rng.standard_normal((SR * 16, 2))),
                      ('80 Hz tone', st(tone(80, -14, 16))), ('6 kHz tone', st(tone(6000, -14, 16)))):
        sig = sig - sig.mean(0)
        L = loud(sig)
        k = kweight(sig)[SR * 6:]
        want_db = 10 * np.log10(np.mean(k ** 2, 0).sum())
        check(f'Level Match, {name}: input loudness against BS.1770 K-weighting', L[1] - want_db, 'within 0.3', abs(L[1] - want_db) <= 0.3)
        check(f'  nothing dialled in: change', L[3], 'within 0.02', L[0] == 1 and abs(L[3]) <= 0.02)
    for sr in (44100, 96000):
        L = loud(st(tone(1000, -20, 20, sr)), sr=sr)
        check(f'Level Match at {sr} Hz: 1 kHz tone at -20 dBFS reads -20 + 0.69 dB', L[1], 'within 0.05 of -19.31', abs(L[1] + 19.309) <= 0.05)
    L = loud(0.2 * rng.standard_normal((SR * 16, 2)), ['Output T=6', 'Output Tn=6'])
    check('Level Match, Output +6 dB on both streams: change', L[3], 'within 0.05 of 6', abs(L[3] - 6.0) <= 0.05)
    n6 = 0.2 * rng.standard_normal((SR * 16, 2))
    L = loud(n6, ['B1 Active=@1', 'B1 Freq=200', 'B1 Gain T=12', 'B1 Gain Tn=12'])
    b_, a_ = rbj('ls', 200, 12, 1 / np.sqrt(2), SR)
    kx, ky = kweight(n6)[SR * 6:], kweight(lfilter(b_, a_, n6, axis=0))[SR * 6:]
    want_db = 10 * np.log10(np.mean(ky ** 2, 0).sum() / np.mean(kx ** 2, 0).sum())
    check('Level Match, Low Shelf +12 dB at 200 Hz on white noise: change against the K-weighted filter gain', L[3] - want_db, 'within 0.3',
          abs(L[3] - want_db) <= 0.3)
    L1 = loud(n6, ['B1 Active=@1', 'B1 Freq=200', 'B1 Gain T=12', 'B1 Gain Tn=12', 'Bypass=@1'])
    L2 = loud(n6, ['B1 Active=@1', 'B1 Freq=200', 'B1 Gain T=12', 'B1 Gain Tn=12', 'Delta=@1'])
    check('  the reading does not depend on Bypass or Delta', max(abs(L1[3] - L[3]), abs(L2[3] - L[3])), '<= 0.05',
          max(abs(L1[3] - L[3]), abs(L2[3] - L[3])) <= 0.05)
    L = loud(np.zeros((SR * 2, 2)))
    check('Level Match with silence in: no reading', L[0], '= 0', L[0] == 0, '')

# ================================================================ state / automation
if want('state'):
    print('[state] state round trip, parameter jumps')
    x = 0.2 * rng.standard_normal((SR, 2))
    p = ['Source=Vocal', 'Transient Separation=72', 'Transient Decay=31', 'Smoothing=12', 'HP Active=@1', 'HP Freq T=95', 'HP Freq Tn=40',
         'B2 Active=@1', 'B2 Type=Tilt Shelf', 'B2 Slope=24 dB/oct', 'B2 Gain T=4.5', 'B2 Gain Tn=-3', 'B2 Q T=2.2', 'B2 Dynamics=Tonal',
         'B2 Range Tn=-7', 'B2 Attack Tn=12 ms', 'B2 Release Tn=1.2 s', 'B2 Key Source=External', 'B2 Key Width=Full Spectrum', 'B2 Pan Mode=Side',
         'B4 Pan T=L30', 'Global Dyn=Transient', 'Global Dyn Range T=-9', 'Global Dyn Knee T=18', 'Global Dyn Routing=Post', 'Output T=-2.5',
         'Master Pan Mode=M/S', 'EQ Scale Tn=150', 'Masking=@1', 'Analyzer Source=Tonal', 'Delta=@1']
    _, log = run(x, p, extra=['--state'])
    line = [l for l in log.splitlines() if l.startswith('state round trip')][0]
    print('   ' + line)
    mism = int(line.split(',')[1].split()[0])
    check('state round trip mismatches', mism, '= 0', mism == 0, '')
    s = tone(200, -12, 3)
    for name, pre, ch in (
            ('band gain 0 -> +15 dB', ['B2 Active=@1', 'B2 Freq=250'], ['B2 Gain Tn=15', 'B2 Gain T=15']),
            ('band switched on at +15 dB', ['B2 Freq=250', 'B2 Gain T=15', 'B2 Gain Tn=15'], ['B2 Active=@1']),
            ('band frequency 250 -> 4000 Hz', ['B2 Active=@1', 'B2 Freq=250', 'B2 Gain T=15', 'B2 Gain Tn=15'], ['B2 Freq=4000']),
            ('type Peak -> High Shelf', ['B2 Active=@1', 'B2 Freq=250', 'B2 Gain T=15', 'B2 Gain Tn=15'], ['B2 Type=High Shelf']),
            ('slope 12 -> 48 dB/oct', ['B2 Active=@1', 'B2 Freq=250', 'B2 Gain T=15', 'B2 Gain Tn=15'], ['B2 Slope=48 dB/oct']),
            ('pan mode Pan -> Side', ['B2 Active=@1', 'B2 Freq=250', 'B2 Gain T=15', 'B2 Gain Tn=15'], ['B2 Pan Mode=Side']),
            ('Plug-in Bypass on', ['B2 Active=@1', 'B2 Freq=250', 'B2 Gain T=15', 'B2 Gain Tn=15'], ['Bypass=@1']),
            ('Output -30 -> 0 dB', ['Output T=-30', 'Output Tn=-30'], ['Output Tn=0', 'Output T=0']),
            ('Solo Tonal on', [], ['Solo=Tonal'])):
        extra = []
        for c_ in ch:
            extra += ['--change', '1.5', c_]
        y, log = run(st(s), pre, extra=extra)
        d2 = np.abs(np.diff(y[:, 0], 2))
        own = max(d2[int(2.5 * SR):int(2.9 * SR)].max(), d2[int(1.0 * SR):int(1.3 * SR)].max())
        jump = d2[int(1.4 * SR):int(1.8 * SR)].max()
        check(f'{name} during a 200 Hz tone: second difference re steady tone', jump / own, '<= 3', jump / own <= 3, 'x')

# ================================================================ value texts, as a host's own field converts them
if want('text'):
    print('[text] typed values and value texts through the plug-in format')
    quiet = 0.1 * rng.standard_normal((SR // 10, 2))

    def texts(params):
        _, log = run(quiet, params)
        return dict(l.strip()[4:].split(' -> ', 1) for l in log.splitlines() if l.startswith('  set ')), log

    for given, shown in (('B3 Attack T=13.6921', '14 ms'), ('B3 Release T=243.484', '243 ms'), ('B3 Release T=3', '5.0 ms'), ('B3 Release T=0', 'Auto'),
                         ('B3 Release T=auto', 'Auto'), ('B3 Release T=1.5 s', '1.50 s'), ('B3 Freq=2.5k', '2.50 kHz'), ('B3 Freq=1,000', '1.00 kHz'),
                         ('B3 Freq=2.5\u314f', '2.50 kHz'), ('B3 Gain T=-3,5', '-3.5 dB'), ('B3 Gain T=-0.03', '0.0 dB'), ('B3 Thresh T=abc', '-30.0 dB'),
                         ('B3 Pan T=L50', 'L50'), ('B3 Pan T=\u316350', 'L50'), ('Output T=', '0.0 dB'),
                         # signs, commas and more than one number: the minus sign of a printed text, thousands, "1/3"
                         ('B3 Gain T=\u22126', '-6.0 dB'), ('B3 Range T=\u201312 dB', '-12.0 dB'), ('B3 Thresh T=\u2014 40', '-40.0 dB'),
                         ('B3 Range T=\u2212', '-'), ('B3 Pan T=\u221220', 'L20'), ('B3 Gain T=\uff0d\uff13\uff0e\uff15', '-3.5 dB'), ('B3 Gain T=\uff0b6', '6.0 dB'),
                         ('B3 Freq=1,200', '1.20 kHz'), ('B3 Freq=1,200.5', '1.20 kHz'), ('B3 Freq=1 200', '1.20 kHz'), ('B3 Freq=1,200k', '1.20 kHz'),
                         ('B3 Release T=1,200', '1.20 s'), ('B3 Release T=1,200 s', '1.20 s'), ('B3 Attack T=1,200', '1.2 ms'), ('B3 Gain T=1,200', '1.2 dB'),
                         ('B3 Gain T=0,125', '0.1 dB'), ('B3 Ratio T=4:1', '4.00:1'), ('B3 Ratio T=4\uff1a1', '4.00:1'), ('B3 Ratio T=1/3', '1.00:1'),
                         ('B3 Gain T=3 dB (6)', '3.0 dB'), ('B3 Freq=80-120 Hz', '80.0 Hz')):
        got, log = texts([given])
        name = given.split('=', 1)[0]
        ok = got.get(name) == shown
        check(f'"{given.encode("ascii", "backslashreplace").decode()}" reads {shown}' + ('' if ok else f' (got {got.get(name)!r})'), 1.0 if ok else 0.0, '= 1', ok, '')
    line = next((l for l in log.splitlines() if l.startswith('units reported twice')), 'not reported')
    check(line, 1.0 if line == 'units reported twice: 0' else 0.0, '= 1', line == 'units reported twice: 0', '')

# ================================================================ robustness
if want('robust'):
    print('[robust] silence, extremes, sample-rate switch, mono, editor')
    y, log = run(np.zeros((SR, 2)), ['B3 Active=@1', 'B3 Gain T=30', 'B3 Dynamics=Both', 'B3 Range T=30', 'Global Dyn=Both', 'Global Dyn Range T=30'])
    check('silence in: output peak', db(np.abs(y).max()), '<= -200', np.abs(y).max() < 1e-10)
    ext = []
    for b in range(1, 7):
        ext += [f'B{b} Active=@1', f'B{b} Slope=48 dB/oct', f'B{b} Gain T=30', f'B{b} Gain Tn=-30', f'B{b} Q T=20', f'B{b} Q Tn=0.1', f'B{b} Dynamics=Both',
                f'B{b} Range T=30', f'B{b} Range Tn=-30', f'B{b} Thresh T=-90', f'B{b} Thresh Tn=-90', f'B{b} Ratio T=20', f'B{b} Ratio Tn=20',
                f'B{b} Attack T=0.5 ms', f'B{b} Release T=5 ms']
    ext += ['HP Active=@1', 'HP Slope=48 dB/oct', 'HP Freq T=20000', 'HP Freq Tn=20', 'LP Active=@1', 'LP Slope=48 dB/oct', 'LP Freq T=20', 'LP Freq Tn=20000',
            'B1 Freq=20', 'B6 Freq=20000', 'Transient Separation=100', 'Transient Decay=100', 'Smoothing=50', 'Global Dyn=Both', 'Global Dyn Range T=30',
            'Global Dyn Range Tn=-30', 'Output T=30', 'Output Tn=-30', 'EQ Scale T=200', 'EQ Scale Tn=0']
    for sr in (44100, 96000):
        x = 0.5 * rng.standard_normal((sr * 2, 2))
        y, log = run(x, ext, extra=['--random', '--block', '2048'], sr=sr)
        ok = 'non-finite samples 0' in log
        check(f'every control at an extreme, {sr} Hz, random blocks: finite output', 1.0 if ok else 0.0, '= 1', ok, '')
    # a NaN, an infinity and an absurdly large sample (a plug-in misbehaving before this one) must not stay
    x = 0.2 * rng.standard_normal((SR * 4, 2))
    bad = x.copy()
    bad[SR, 0] = np.nan; bad[SR + 5, 1] = np.inf; bad[SR + 9, 0] = 1e30; bad[SR + 11, 1] = -np.inf
    y, log = run(bad, ['B3 Active=@1', 'B3 Gain T=6', 'B3 Gain Tn=6', 'B3 Dynamics=Both', 'B3 Range T=-6', 'B3 Range Tn=-6'])
    nf = int(np.sum(~np.isfinite(y)))
    check('NaN / Inf / 1e30 input samples: non-finite output samples', nf, '= 0', nf == 0, '')
    y, log = run(bad)
    lat = latency(log)
    v = db(np.abs(y[lat + 2 * SR:] - x[2 * SR:len(x) - lat]).max()) if np.all(np.isfinite(y)) else 0.0
    check('  one second later the output is the input again: null', v, '<= -120', v <= -120)
    # what an EQ in front leaves of a clip dies away towards the smallest numbers there are. The next clip after that
    # used to turn the split's mask, and with it everything from there on, into NaN.
    for sep in (50, 75, 100):
        y, log = run(np.concatenate([1e-20 * rng.standard_normal((SR, 2)), 0.3 * rng.standard_normal((SR, 2))]), [f'Transient Separation={sep}'])
        nf = int(np.sum(~np.isfinite(y)))
        check(f'noise at 1e-20, then at 0.3, Separation {sep} %: non-finite output samples', nf, '= 0', nf == 0, '')
    sos = butter(2, 80, 'highpass', fs=SR, output='sos')
    clip = 0.3 * rng.standard_normal((SR // 2, 2)) * np.hanning(SR // 2)[:, None] ** 0.25
    insts = []
    for k in range(16):
        gap = np.zeros((int((0.14 + 0.0045 * k) * SR), 2))
        x = np.concatenate([clip, gap, clip])
        insts.append((sosfilt(sos, np.concatenate([x, np.zeros((SR * 2 - len(x), 2))]), axis=0).astype(np.float32), ['Transient Separation=100'], None))
    ys, log = host(insts)
    nf = sum(int(np.sum(~np.isfinite(y))) for y in ys)
    check('clips 0.14 to 0.21 s apart behind an 80 Hz high pass (16 instances): non-finite output samples', nf, '= 0', nf == 0, '')
    # paths that are not in the system code page (the folder the plug-in is handed out in has a Hangul name)
    hangul = os.path.join(WORK, '\ud55c\uae00 \ud3f4\ub354')
    os.makedirs(hangul, exist_ok=True)
    fi, fo = os.path.join(hangul, '\uc785\ub825.wav'), os.path.join(hangul, '\ucd9c\ub825.wav')
    sf.write(fi, 0.2 * np.ones((4800, 2)), SR, subtype='FLOAT')
    plug = VST
    if VST.endswith('.vst3'):
        plug = os.path.join(hangul, 'Futaba.vst3')
        if not os.path.exists(plug):
            (shutil.copytree if os.path.isdir(VST) else shutil.copyfile)(VST, plug)
    r = subprocess.run([HOST, plug, '--inst', fi, fo], capture_output=True, encoding='utf-8', errors='replace')
    ok = r.returncode == 0 and os.path.exists(fo)
    check('plug-in, input and output in a folder with a Hangul name', 1.0 if ok else 0.0, '= 1', ok, '')
    r = subprocess.run([HOST, VST, '--inst', fi, os.path.join(WORK, 'no such folder', 'out.wav')], capture_output=True, encoding='utf-8', errors='replace')
    check('an output that cannot be written is an error: exit code', r.returncode, '= 6', r.returncode == 6, '')
    x1 = 0.3 * rng.standard_normal((44100, 2)); x2 = 0.3 * rng.standard_normal((96000 * 2, 2))
    f2, o2 = os.path.join(WORK, 'then_in.wav'), os.path.join(WORK, 'then_out.wav')
    sf.write(f2, x2, 96000, subtype='FLOAT')
    _, log = run(x1, [], extra=['--then', f2, o2], sr=44100)
    y2 = sf.read(o2, dtype='float64')[0]
    l2 = int([l for l in log.splitlines() if l.startswith('then: latency')][0].split()[2])
    v = null_depth(x2, y2, l2)
    check(f'44.1 kHz then 96 kHz on one instance (latency {l2}): null', v, '<= -120', v <= -120)
    check('latency 96 kHz', l2, '= 7168', l2 == 7168, 'samples')
    c = np.zeros(1 << 16); c[100] = 0.5
    y, log = run(c[:, None], ['B3 Active=@1', 'B3 Freq=1000', 'B3 Gain T=9', 'B3 Gain Tn=9', 'B3 Pan Mode=Side'])
    lat = latency(log)
    h = np.zeros(1 << 16); h[:len(c) - lat - 100] = y[lat + 100:, 0] / 0.5
    H = np.fft.rfft(h); fr = np.fft.rfftfreq(1 << 16, 1 / SR)
    e = resp_error(H, analytic('Peak', 12, 1000, 9, 1.0, SR, fr), fr)
    check('mono: Peak response (pan settings ignored)', e, '<= 0.05', e <= 0.05)
    _, log = run(0.2 * rng.standard_normal((SR, 2)), extra=['--editor'])
    ok = 'editor: closed OK' in log
    check('editor opens and closes in a host window with audio running', 1.0 if ok else 0.0, '= 1', ok, '')

# ================================================================ cpu
if want('cpu'):
    print('[cpu] 48 kHz stereo, 20 s of noise + tone, block 512')
    x = 0.2 * rng.standard_normal((SR * 20, 2)) + st(tone(440, -12, 20))

    def speed(params, sc=None, extra=()):
        best = 0
        for _ in range(2):
            _, log = run(x, params, sc=sc, extra=extra)
            best = max(best, float(re.search(r'\(([\d.]+)x realtime', log).group(1)))
        return best
    s0 = speed([])
    check('all bands off: speed', s0, '(information)', True, 'x realtime')
    worst = []
    for b in range(1, 7):
        worst += [f'B{b} Active=@1', f'B{b} Slope=48 dB/oct', f'B{b} Gain T=6', f'B{b} Gain Tn=-6', f'B{b} Dynamics=Both', f'B{b} Range T=6', f'B{b} Range Tn=-6',
                  f'B{b} Thresh T=-50', f'B{b} Thresh Tn=-50', f'B{b} Pan Mode=Width (M/S)', f'B{b} Pan T=R40', f'B{b} Pan Tn=L40']
    worst += ['HP Active=@1', 'HP Slope=48 dB/oct', 'LP Active=@1', 'LP Slope=48 dB/oct', 'Global Dyn=Both', 'Global Dyn Range T=-6', 'Global Dyn Range Tn=6',
              'Masking=@1', 'Masking Reference=Sidechain']
    # (--diag: without an editor the plug-in analyses for Masking only when the test hook asks for it)
    diag = os.path.join(WORK, 'diag_c'); os.makedirs(diag, exist_ok=True)
    s1 = speed(worst, sc=x[:, ::-1] * 0.5, extra=['--diag', diag])
    check('8 bands at 48 dB/oct, all dynamics, M/S, global dynamics, masking: speed', s1, '>= 5', s1 >= 5, 'x realtime')

print()
print('| check | value | limit | result |')
print('|---|---|---|---|')
for name, v, lim, unit, ok in rows:
    print(f'| {name} | {v:.3f} {unit} | {lim} | {"ok" if ok else "FAIL"} |')
print()
print('ALL OK' if fails == 0 else f'{fails} FAILED')
sys.exit(0 if fails == 0 else 1)

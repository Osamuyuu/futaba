#include "Engine.h"

#include <cmath>

namespace fx
{

double autoBandAttackMs (double f, int stream) noexcept
{
    const double a = juce::jlimit (2.0, 50.0, 8000.0 / juce::jmax (1.0, f));
    return stream == kT ? juce::jmax (0.5, a * 0.25) : a;
}
double autoBandReleaseMs (double f, int stream) noexcept
{
    const double r = juce::jlimit (40.0, 400.0, 10.0 * juce::jlimit (2.0, 50.0, 8000.0 / juce::jmax (1.0, f)));
    return stream == kT ? r * 0.5 : r;
}
double autoGlobalAttackMs (int stream) noexcept { return stream == kT ? 1.0 : 10.0; }
double autoGlobalReleaseMs (int stream) noexcept { return stream == kT ? 60.0 : 150.0; }

double dynamicsGainDb (double level, double thresh, double ratio, double range, double knee) noexcept
{
    if (range == 0.0 || ratio <= 1.0)
        return 0.0;
    const double x = level - thresh;
    double over;
    if (knee > 0.0 && 2.0 * std::abs (x) <= knee)
        over = (x + knee * 0.5) * (x + knee * 0.5) / (2.0 * knee);
    else
        over = x > 0.0 ? x : 0.0;
    if (range < 0.0)
        return -juce::jmin (-range, over * (1.0 - 1.0 / ratio));
    return juce::jmin (range, over * (ratio - 1.0));
}

//==============================================================================
void AnalysisRing::push (const double* a, const double* b, int n) noexcept
{
    auto w = writePos.load (std::memory_order_relaxed);
    for (int i = 0; i < n; ++i)
        buf[(w + (juce::uint32) i) & (kSize - 1)] = (float) (b != nullptr ? 0.5 * (a[i] + b[i]) : a[i]);
    writePos.store (w + (juce::uint32) n, std::memory_order_release);
}

void AnalysisRing::read (float* dst, int n) const noexcept
{
    const auto w = writePos.load (std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
        dst[i] = buf[(w - (juce::uint32) n + (juce::uint32) i) & (kSize - 1)];
}

//==============================================================================
void Engine::prepare (double sampleRate, int numChannels)
{
    sr = sampleRate;
    nCh = juce::jlimit (1, 2, numChannels);
    split.prepare (sr, nCh);
    for (auto& r : scRing)
        r.assign ((size_t) split.getLatency(), 0.0);
    smoothA = 1.0 - std::exp (-(double) kChunk / (0.012 * sr));    // parameter smoothing, about 12 ms
    // key envelope: peak, held for 8 ms (no ripple down to 62 Hz), then released with 3 ms
    envRel = std::exp (-1.0 / (0.003 * sr));
    envHold = juce::roundToInt (0.008 * sr);
    anPre.prepare (sr);
    anPost.prepare (sr);
    anSc.prepare (sr);

    // K-weighting of ITU-R BS.1770 for any sample rate: the two analogue prototypes, bilinear-transformed
    {
        const double pi = juce::MathConstants<double>::pi;
        Biquad shelf, hp;
        {
            const double K = std::tan (pi * 1681.974450955533 / sr), Q = 0.7071752369554196;
            const double Vh = std::pow (10.0, 3.999843853973347 / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
            shelf.b1 = 2.0 * (K * K - Vh) / a0;
            shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
            shelf.a1 = 2.0 * (K * K - 1.0) / a0;
            shelf.a2 = (1.0 - K / Q + K * K) / a0;
        }
        {
            const double K = std::tan (pi * 38.13547087602444 / sr), Q = 0.5003270373238773;
            const double a0 = 1.0 + K / Q + K * K;
            hp.b0 = 1.0; hp.b1 = -2.0; hp.b2 = 1.0;
            hp.a1 = 2.0 * (K * K - 1.0) / a0;
            hp.a2 = (1.0 - K / Q + K * K) / a0;
        }
        kIn[0].c = kOut[0].c = shelf;
        kIn[1].c = kOut[1].c = hp;
        loudLen = juce::jmax (1, juce::roundToInt (0.4 * sr));
    }
    reset();
}

void Engine::reset()
{
    split.reset();
    for (auto& r : scRing)
        std::fill (r.begin(), r.end(), 0.0);
    scPos = 0;
    for (auto& b : bands)
    {
        for (auto& s : b.st)
        {
            s.active = false;
            s.fresh = true;
            s.first = true;
            s.hold = 0;
            s.env = s.dyn = s.dynUsed = 0.0;
            s.keyF.reset();
            s.mix.cur = 0.0;
        }
        b.designDirty = true;
    }
    for (int s = 0; s < 2; ++s)
    {
        gdEnv[s] = gdDyn[s] = 0.0;
        gdHold[s] = 0;
        gdLin[s] = 1.0;
        scale[s].snap();
        for (int k = 0; k < 4; ++k)
        {
            mtx[s][k].snap();
            mtxPrev[s][k] = mtx[s][k].cur;
        }
        mute[s].snap();
        mutePrev[s] = mute[s].cur;
        msAcc[s] = 0.0;
    }
    soloMix.snap();   soloPrev = soloMix.cur;
    phaseG.snap();    phasePrev = phaseG.cur;
    bypassMix.snap(); bypassPrev = bypassMix.cur;
    deltaMix.snap();  deltaPrev = deltaMix.cur;
    soloF.reset();
    for (int k = 0; k < 2; ++k)
    {
        kIn[k].reset();
        kOut[k].reset();
        loudCur[k] = 0.0;
        for (auto& v : loudRing[k])
            v = 0.0;
    }
    loudCount = loudIdx = loudFilled = 0;
    loudIn.store (0.0f, std::memory_order_relaxed);
    loudOut.store (0.0f, std::memory_order_relaxed);
    anPre.reset();
    anPost.reset();
    anSc.reset();
}

void Engine::setParams (const EngineParams& np) noexcept
{
    p = np;
    split.setParams (p.source, p.separation, p.decay, p.smoothing);

    for (int b = 0; b < kNumBands; ++b)
    {
        auto& B = bands[b];
        const auto& P = p.band[b];
        const int type = b == kBandHP ? (int) HighPass : b == kBandLP ? (int) LowPass : P.type;
        if (type != B.type || P.slope != B.slope)
        {
            B.type = type;
            B.slope = P.slope;
            B.designDirty = true;
        }
        const bool gainType = typeHasGain (type);
        for (int s = 0; s < 2; ++s)
        {
            auto& S = B.st[s];
            S.freq.tgt = std::log (juce::jlimit (10.0, 0.49 * sr, P.freq[s]));
            S.gain.tgt = gainType ? P.gain[s] : 0.0;
            S.q.tgt = std::log (juce::jlimit (0.05, 40.0, P.q[s]));
            const bool selected = type != Notch || P.notchSrc == SrcBoth || (P.notchSrc == SrcTransient) == (s == kT);
            S.mix.tgt = (P.on && ! p.eqBypass && selected) ? 1.0 : 0.0;

            double w0 = 1.0, w1 = 1.0;
            bool ms = false;
            if (nCh > 1)
            {
                const double pan = juce::jlimit (-1.0, 1.0, P.pan[s]);
                switch (P.panMode)
                {
                    case PanLR:       w0 = juce::jmin (1.0, 1.0 - pan); w1 = juce::jmin (1.0, 1.0 + pan); break;
                    case WidthMS:     w0 = juce::jmin (1.0, 1.0 - pan); w1 = juce::jmin (1.0, 1.0 + pan); ms = true; break;
                    case AssignLeft:  w1 = 0.0; break;
                    case AssignRight: w0 = 0.0; break;
                    case AssignMid:   w1 = 0.0; ms = true; break;
                    case AssignSide:  w0 = 0.0; ms = true; break;
                    default: break;
                }
            }
            S.w[0].tgt = w0;
            S.w[1].tgt = w1;
            S.msWanted = ms;

            S.dynOn = isNumbered (b) && gainType && P.range[s] != 0.0
                      && (P.dyn == TriBoth || (P.dyn == TriTransient && s == kT) || (P.dyn == TriTonal && s == kN));
            S.keyFiltered = P.keyWidth == 0 && type != Tilt;
            if (S.dynOn && S.keyFiltered)
            {
                const double f = juce::jlimit (10.0, 0.49 * sr, P.freq[s]);
                S.keyF.c = type == LowShelf ? makeLowpass (f, 0.7071, sr)
                         : type == HighShelf ? makeHighpass (f, 0.7071, sr)
                                             : makeBandpass (f, juce::jlimit (0.3, 20.0, P.q[s]), sr);
            }
        }
    }

    for (int s = 0; s < 2; ++s)
    {
        scale[s].tgt = p.scale[s];
        const double g = std::pow (10.0, p.outDb[s] / 20.0);
        const double pan = juce::jlimit (-1.0, 1.0, p.masterPan[s]);
        const double g0 = juce::jmin (1.0, 1.0 - pan), g1 = juce::jmin (1.0, 1.0 + pan);
        double m[4] = { g, 0.0, 0.0, g };
        if (nCh > 1)
        {
            if (p.masterMs) { m[0] = m[3] = g * (g0 + g1) * 0.5; m[1] = m[2] = g * (g0 - g1) * 0.5; }
            else            { m[0] = g * g0; m[3] = g * g1; }
        }
        for (int k = 0; k < 4; ++k)
            mtx[s][k].tgt = m[k];
    }
    double mu[2] = { 1.0, 1.0 };
    if (p.solo == 1) mu[kN] = 0.0;
    if (p.solo == 2) mu[kT] = 0.0;
    if (p.soloBand >= 0 && p.soloBand < kNumBands)
    {
        if (p.soloBandSrc == TriTransient) mu[kN] = 0.0;
        if (p.soloBandSrc == TriTonal)     mu[kT] = 0.0;
        const auto& P = p.band[p.soloBand];
        const int s = p.soloBandSrc == TriTonal ? kN : kT;
        const double f = juce::jlimit (10.0, 0.49 * sr, P.freq[s]);
        soloF.c = p.soloBand == kBandHP ? makeLowpass (f, 0.7071, sr)
                : p.soloBand == kBandLP ? makeHighpass (f, 0.7071, sr)
                                        : makeBandpass (f, juce::jlimit (1.0, 20.0, P.q[s]), sr);
        soloMix.tgt = 1.0;
    }
    else
    {
        soloMix.tgt = 0.0;
    }
    mute[kT].tgt = mu[kT];
    mute[kN].tgt = mu[kN];
    phaseG.tgt = p.phase ? -1.0 : 1.0;
    bypassMix.tgt = p.bypass ? 1.0 : 0.0;
    deltaMix.tgt = p.delta && p.soloBand < 0 ? 1.0 : 0.0;      // a soloed band is heard as it is
}

const double* const* Engine::keySignal (int key, int s) const noexcept
{
    if (key == KeyAll)      return delayedP;
    if (key == KeyExternal) return scP;
    return s == kT ? rawTP : rawNP;
}

//==============================================================================
void Engine::bandChunk (int b, int s, double* const* sig, int off, int len) noexcept
{
    auto& B = bands[b];
    auto& S = B.st[s];
    const auto& P = p.band[b];

    // ---- dynamics: key level -> gain change, with attack / release
    if (S.dynOn)
    {
        const double* const* key = keySignal (P.key, s);
        const int keyCh = P.key == KeyExternal ? scCh : nCh;
        double env = S.env;
        int hold = S.hold;
        for (int i = off; i < off + len; ++i)
        {
            double a = 0.0;
            for (int c = 0; c < keyCh; ++c)
            {
                const double v = S.keyFiltered ? S.keyF.tick (key[c][i], c) : key[c][i];
                a = juce::jmax (a, std::abs (v));
            }
            if (a >= env)             { env = a; hold = envHold; }
            else if (hold > 0)        --hold;
            else                      env *= envRel;
        }
        S.env = env;
        S.hold = hold;
        const double level = 20.0 * std::log10 (env + 1.0e-12);
        const double target = dynamicsGainDb (level, P.thresh[s], P.ratio[s], P.range[s], 0.0);
        const double f = P.freq[s];
        const double ms = std::abs (target) > std::abs (S.dyn)
                              ? (P.attack[s] > 0.0 ? P.attack[s] : autoBandAttackMs (f, s))
                              : (P.release[s] > 0.0 ? P.release[s] : autoBandReleaseMs (f, s));
        S.dyn += (target - S.dyn) * (1.0 - std::exp (-(double) len / (ms * 0.001 * sr)));
    }
    else if (S.dyn != 0.0)
    {
        S.dyn *= std::exp (-(double) len / (0.05 * sr));
        if (std::abs (S.dyn) < 1.0e-4)
            S.dyn = 0.0;
        S.env = 0.0;
    }
    bandDynDb[b][s].store ((float) S.dyn, std::memory_order_relaxed);

    // ---- parameters
    const bool first = S.first;      // first chunk after a reset: no fade-in, the band is simply there
    S.first = false;
    if (! S.active)
    {
        if (S.mix.tgt <= 0.0)
            return;
        S.active = true;
        S.fresh = true;
        S.freq.snap(); S.gain.snap(); S.q.snap(); S.w[0].snap(); S.w[1].snap();
        S.mix.cur = first ? S.mix.tgt : 0.0;
        S.morph = 0;
        S.ms = S.msWanted;
        S.n = 0;
        for (int c = 0; c < 2; ++c)
            for (int k = 0; k < kMaxSections; ++k)
                S.z1[c][k] = S.z2[c][k] = 0.0;
    }

    if (B.designDirty && ! S.fresh)
        S.morph = kMorphChunks;      // a different filter: glide there over about 20 ms instead of one chunk
    bool moved = S.fresh || S.morph > 0;
    moved |= S.freq.step (smoothA);
    moved |= S.gain.step (smoothA);
    moved |= S.q.step (smoothA);
    moved |= S.mix.step (smoothA);
    moved |= S.w[0].step (smoothA);
    moved |= S.w[1].step (smoothA);
    moved |= scale[s].cur != scale[s].tgt || std::abs (S.dyn - S.dynUsed) > 1.0e-5;

    if (S.ms != S.msWanted && nCh > 1)
    {
        // carry the filter memory over to the other channel pair (exact while both channels share coefficients)
        for (int k = 0; k < kMaxSections; ++k)
        {
            for (auto* z : { S.z1, S.z2 })
            {
                const double a = z[0][k], c = z[1][k];
                if (S.msWanted) { z[0][k] = 0.5 * (a + c); z[1][k] = 0.5 * (a - c); }
                else            { z[0][k] = a + c;         z[1][k] = a - c; }
            }
        }
        S.ms = S.msWanted;
    }

    const bool gainType = typeHasGain (B.type);
    int nProc = S.n;
    if (moved)
    {
        BandDesign d;
        const double inv = 1.0 / ((double) len * (double) juce::jmax (1, S.morph));
        if (S.morph > 0)
            --S.morph;
        for (int c = 0; c < nCh; ++c)
        {
            const double w = S.w[c].cur;
            if (c == 0 || w != S.w[0].cur)
                designBand (d, B.type, B.slope, std::exp (S.freq.cur), gainType ? (S.gain.cur + S.dyn) * scale[s].cur * w : 0.0,
                            std::exp (S.q.cur), sr);
            const double mixT = S.mix.cur * (gainType ? 1.0 : w);
            for (int k = 0; k < kMaxSections; ++k)
            {
                const Biquad t = k < d.n ? d.s[k] : Biquad();
                auto& cu = S.cur[c][k];
                auto& dl = S.dl[c][k];
                if (S.fresh)
                    cu = t;
                else if (k >= S.n)
                {
                    cu = Biquad();      // a section coming into use starts as a wire
                    S.z1[c][k] = S.z2[c][k] = 0.0;
                }
                dl.b0 = (t.b0 - cu.b0) * inv; dl.b1 = (t.b1 - cu.b1) * inv; dl.b2 = (t.b2 - cu.b2) * inv;
                dl.a1 = (t.a1 - cu.a1) * inv; dl.a2 = (t.a2 - cu.a2) * inv;
            }
            if (S.fresh) { S.scalar[c] = d.scalar; S.mixC[c] = first ? mixT : 0.0; }
            S.scalarD[c] = (d.scalar - S.scalar[c]) * inv;
            S.mixD[c] = (mixT - S.mixC[c]) * inv;
        }
        nProc = juce::jmax (S.n, d.n);
        S.n = S.morph > 0 ? nProc : d.n;     // sections on their way out keep running until the glide is over
        S.dynUsed = S.dyn;
        S.fresh = false;
    }

    // ---- filter
    double* x0 = sig[0] + off;
    double* x1 = nCh > 1 ? sig[1] + off : nullptr;
    if (S.ms && x1 != nullptr)
        for (int i = 0; i < len; ++i)
        {
            const double l = x0[i], r = x1[i];
            x0[i] = 0.5 * (l + r);
            x1[i] = 0.5 * (l - r);
        }

    for (int c = 0; c < nCh; ++c)
    {
        double* x = c == 0 ? x0 : x1;
        auto* cu = S.cur[c];
        auto* dl = S.dl[c];
        double* z1 = S.z1[c];
        double* z2 = S.z2[c];
        double sc = S.scalar[c], mx = S.mixC[c];
        const double scStep = moved ? S.scalarD[c] : 0.0, mxD = moved ? S.mixD[c] : 0.0;
        for (int i = 0; i < len; ++i)
        {
            const double in = x[i];
            double y = in;
            for (int k = 0; k < nProc; ++k)
            {
                auto& q = cu[k];
                if (moved)
                {
                    q.b0 += dl[k].b0; q.b1 += dl[k].b1; q.b2 += dl[k].b2; q.a1 += dl[k].a1; q.a2 += dl[k].a2;
                }
                const double o = q.b0 * y + z1[k];
                z1[k] = q.b1 * y - q.a1 * o + z2[k];
                z2[k] = q.b2 * y - q.a2 * o;
                y = o;
            }
            sc += scStep;
            mx += mxD;
            x[i] = in + mx * (y * sc - in);
        }
        S.scalar[c] = sc;
        S.mixC[c] = mx;
    }

    if (S.ms && x1 != nullptr)
        for (int i = 0; i < len; ++i)
        {
            const double m = x0[i], sd = x1[i];
            x0[i] = m + sd;
            x1[i] = m - sd;
        }

    if (S.mix.cur == 0.0 && S.mix.tgt == 0.0)
        S.active = false;
}

void Engine::globalDynChunk (int s, double* const* sig, int off, int len) noexcept
{
    const bool on = p.gdRange[s] != 0.0
                    && (p.gdOn == TriBoth || (p.gdOn == TriTransient && s == kT) || (p.gdOn == TriTonal && s == kN));
    double target = 0.0;
    if (on)
    {
        const double* const* key = p.gdKey == KeyAll ? (const double* const*) delayedP
                                 : p.gdKey == KeyExternal ? (const double* const*) scP
                                                          : (const double* const*) sig;
        const int keyCh = p.gdKey == KeyExternal ? scCh : nCh;
        double env = gdEnv[s];
        int hold = gdHold[s];
        for (int i = off; i < off + len; ++i)
        {
            double a = 0.0;
            for (int c = 0; c < keyCh; ++c)
                a = juce::jmax (a, std::abs (key[c][i]));
            if (a >= env)             { env = a; hold = envHold; }
            else if (hold > 0)        --hold;
            else                      env *= envRel;
        }
        gdEnv[s] = env;
        gdHold[s] = hold;
        target = dynamicsGainDb (20.0 * std::log10 (env + 1.0e-12), p.gdThresh[s], p.gdRatio[s], p.gdRange[s], p.gdKnee[s]);
    }
    else if (gdDyn[s] == 0.0)
    {
        gdGainDb[s].store (0.0f, std::memory_order_relaxed);
        gdEnv[s] = 0.0;
        return;
    }
    const double ms = ! on ? 50.0            // switched off: it lets go like a band's dynamics, whatever Release says
                    : std::abs (target) > std::abs (gdDyn[s])
                          ? (p.gdAttack[s] > 0.0 ? p.gdAttack[s] : autoGlobalAttackMs (s))
                          : (p.gdRelease[s] > 0.0 ? p.gdRelease[s] : autoGlobalReleaseMs (s));
    gdDyn[s] += (target - gdDyn[s]) * (1.0 - std::exp (-(double) len / (ms * 0.001 * sr)));
    if (! on && std::abs (gdDyn[s]) < 1.0e-4)
        gdDyn[s] = 0.0;
    gdGainDb[s].store ((float) gdDyn[s], std::memory_order_relaxed);

    const double g1 = std::pow (10.0, gdDyn[s] / 20.0), g0 = gdLin[s], step = (g1 - g0) / (double) len;
    for (int c = 0; c < nCh; ++c)
    {
        double g = g0;
        double* x = sig[c] + off;
        for (int i = 0; i < len; ++i)
        {
            g += step;
            x[i] *= g;
        }
    }
    gdLin[s] = g1;
}

// Routing: Global Dynamics has changed to the other side of the bands. What the band filters remember has its gain on it
// (Pre) or not (Post): fitted to the new order, they go on as if it had always been this one. Left as it is, up to 30 dB
// too much or too little would ring out of them.
void Engine::fitBandsToGlobalDynOrder() noexcept
{
    if (p.gdPost == gdWasPost)
        return;
    gdWasPost = p.gdPost;
    for (int s = 0; s < 2; ++s)
    {
        const double fit = p.gdPost ? 1.0 / gdLin[s] : gdLin[s];
        for (auto& b : bands)
            for (int c = 0; c < 2; ++c)
                for (int k = 0; k < kMaxSections; ++k)
                {
                    b.st[s].z1[c][k] *= fit;
                    b.st[s].z2[c][k] *= fit;
                }
    }
}

//==============================================================================
void Engine::processSlice (double* const* io, int n, const double* const* sc, int nSc) noexcept
{
    for (int c = 0; c < nCh; ++c)
        std::copy (io[c], io[c] + n, inBuf[c]);
    split.process (inP, nP, delayedP, n);
    for (int c = 0; c < nCh; ++c)
        for (int i = 0; i < n; ++i)
        {
            sT[c][i] = delayed[c][i] - sN[c][i];      // Transient = input - Tonal: the two always add up to the input
            rawT[c][i] = sT[c][i];
            rawN[c][i] = sN[c][i];
        }

    // external key, delayed like the streams (a mono sidechain feeds both channels)
    scCh = juce::jmax (nCh, nSc);
    {
        const int lat = (int) scRing[0].size();
        for (int i = 0; i < n; ++i)
        {
            for (int c = 0; c < 2; ++c)
            {
                scD[c][i] = scRing[c][(size_t) scPos];
                scRing[c][(size_t) scPos] = nSc > 0 ? sc[juce::jmin (c, nSc - 1)][i] : 0.0;
            }
            scPos = (scPos + 1) % lat;
        }
    }

    double sqIn = 0.0, sqOut = 0.0;      // K-weighted energy of this slice, the channels added up
    const double* second = nCh > 1 ? delayed[1] : nullptr;
    rings[RingPreAll].push (delayed[0], second, n);
    rings[RingPreT].push (sT[0], nCh > 1 ? sT[1] : nullptr, n);
    rings[RingPreN].push (sN[0], nCh > 1 ? sN[1] : nullptr, n);

    fitBandsToGlobalDynOrder();
    for (int off = 0; off < n; off += kChunk)
    {
        const int len = juce::jmin (kChunk, n - off);

        if (! p.gdPost)
        {
            globalDynChunk (kT, tP, off, len);
            globalDynChunk (kN, nP, off, len);
        }
        for (int b = 0; b < kNumBands; ++b)
        {
            bandChunk (b, kT, tP, off, len);
            bandChunk (b, kN, nP, off, len);
            bands[b].designDirty = false;
        }
        scale[0].step (smoothA);
        scale[1].step (smoothA);
        if (p.gdPost)
        {
            globalDynChunk (kT, tP, off, len);
            globalDynChunk (kN, nP, off, len);
        }

        // ---- master: output gain + pan / width per stream, solo, phase, bypass
        double m0[2][4], md[2][4], mu0[2], mud[2];
        const double inv = 1.0 / (double) len;
        for (int s = 0; s < 2; ++s)
        {
            for (int k = 0; k < 4; ++k)
            {
                mtx[s][k].step (smoothA);
                m0[s][k] = mtxPrev[s][k];
                md[s][k] = (mtx[s][k].cur - mtxPrev[s][k]) * inv;
                mtxPrev[s][k] = mtx[s][k].cur;
            }
            mute[s].step (smoothA);
            mu0[s] = mutePrev[s];
            mud[s] = (mute[s].cur - mutePrev[s]) * inv;
            mutePrev[s] = mute[s].cur;
        }
        soloMix.step (smoothA);
        phaseG.step (smoothA);
        bypassMix.step (smoothA);
        deltaMix.step (smoothA);
        double so = soloPrev, ph = phasePrev, by = bypassPrev, de = deltaPrev;
        const double sod = (soloMix.cur - soloPrev) * inv, phd = (phaseG.cur - phasePrev) * inv, byd = (bypassMix.cur - bypassPrev) * inv,
                     ded = (deltaMix.cur - deltaPrev) * inv;
        soloPrev = soloMix.cur; phasePrev = phaseG.cur; bypassPrev = bypassMix.cur; deltaPrev = deltaMix.cur;
        const bool soloing = soloMix.cur > 0.0 || so > 0.0;
        if (! soloing)
            soloF.reset();

        for (int i = off; i < off + len; ++i)
        {
            double out[2] = { 0.0, 0.0 }, untouched[2] = { 0.0, 0.0 };
            for (int s = 0; s < 2; ++s)
            {
                double* const* sg = s == kT ? tP : nP;
                double* const* raw = s == kT ? rawTP : rawNP;
                for (int k = 0; k < 4; ++k)
                    m0[s][k] += md[s][k];
                mu0[s] += mud[s];
                const double l = sg[0][i], r = nCh > 1 ? sg[1][i] : 0.0;
                const double ol = m0[s][0] * l + m0[s][1] * r;
                sg[0][i] = ol;
                out[0] += ol * mu0[s];
                untouched[0] += raw[0][i] * mu0[s];
                if (nCh > 1)
                {
                    const double orr = m0[s][2] * l + m0[s][3] * r;
                    sg[1][i] = orr;
                    out[1] += orr * mu0[s];
                    untouched[1] += raw[1][i] * mu0[s];
                }
            }
            const bool bothStreams = mu0[0] == 1.0 && mu0[1] == 1.0;
            so += sod; ph += phd; by += byd; de += ded;
            for (int c = 0; c < nCh; ++c)
            {
                double w = out[c];
                if (soloing)
                    w += so * (soloF.tick (w, c) - w);
                w *= ph;
                const double dry = delayed[c][i];
                const double ki = kIn[1].tick (kIn[0].tick (dry, c), c), ko = kOut[1].tick (kOut[0].tick (w, c), c);
                sqIn += ki * ki;
                sqOut += ko * ko;
                // Delta: what is left is the change the plug-in makes. What is taken away is the input as it would be
                // heard now: with its phase inverted like the output, and only the stream that is soloed.
                w -= de * ph * (bothStreams ? dry : untouched[c]);
                io[c][i] = w + by * (dry - w);
            }
        }
    }

    // ---- level match: K-weighted energy before and after over the last 3 s or so, kept in 0.4 s pieces so that
    // what is older (other settings, another passage) is gone completely instead of fading for a long time
    {
        const float rescale = loudOutRescale.exchange (1.0f, std::memory_order_relaxed);
        if (rescale != 1.0f)
        {
            loudCur[1] *= (double) rescale;
            for (auto& v : loudRing[1])
                v *= (double) rescale;
        }
        loudCur[0] += sqIn;
        loudCur[1] += sqOut;
        loudCount += n;
        double sum[2] = { loudCur[0], loudCur[1] };
        for (int k = 0; k < 2; ++k)
            for (auto v : loudRing[k])
                sum[k] += v;
        const double samples = (double) loudFilled * (double) loudLen + (double) loudCount;
        // (no reading from less than one piece: a few milliseconds say nothing about the loudness)
        loudIn.store (loudFilled > 0 ? (float) (sum[0] / samples) : 0.0f, std::memory_order_relaxed);
        loudOut.store (loudFilled > 0 ? (float) (sum[1] / samples) : 0.0f, std::memory_order_relaxed);
        if (loudCount >= loudLen)
        {
            // (a piece can run a slice over its nominal length: close enough for a mean)
            loudRing[0][loudIdx] = loudCur[0];
            loudRing[1][loudIdx] = loudCur[1];
            loudIdx = (loudIdx + 1) % kLoudBlocks;
            loudFilled = juce::jmin (kLoudBlocks, loudFilled + 1);
            loudCur[0] = loudCur[1] = 0.0;
            loudCount = 0;
        }
    }

    // ---- meters (post master, before solo) and analysis
    // Over: a stream that reaches full scale, or the output as it leaves here. The two streams together can reach it where
    // neither does, and in Bypass it is the input that is heard.
    double top = 0.0;
    for (int c = 0; c < nCh; ++c)
        for (int i = 0; i < n; ++i)
            top = juce::jmax (top, std::abs (io[c][i]));
    const double msCoef = 1.0 - std::exp (-(double) n / (0.3 * sr));
    for (int s = 0; s < 2; ++s)
    {
        double pk = 0.0, sq = 0.0;
        for (int c = 0; c < nCh; ++c)
        {
            const double* x = s == kT ? sT[c] : sN[c];
            double chSq = 0.0;
            for (int i = 0; i < n; ++i)
            {
                pk = juce::jmax (pk, std::abs (x[i]));
                chSq += x[i] * x[i];
            }
            sq = juce::jmax (sq, chSq / (double) n);
        }
        msAcc[s] += (sq - msAcc[s]) * msCoef;
        float cur = peak[s].load (std::memory_order_relaxed);
        const float pkf = (float) pk;
        while (pkf > cur && ! peak[s].compare_exchange_weak (cur, pkf)) {}
        rms[s].store ((float) std::sqrt (msAcc[s]), std::memory_order_relaxed);
        if (juce::jmax (pk, top) >= 1.0)
            clip[s].store (true, std::memory_order_relaxed);
    }
    rings[RingPostT].push (sT[0], nCh > 1 ? sT[1] : nullptr, n);
    rings[RingPostN].push (sN[0], nCh > 1 ? sN[1] : nullptr, n);
    rings[RingPostAll].push (io[0], nCh > 1 ? io[1] : nullptr, n);

    if (publishing && slot != nullptr)
    {
        anPre.push (delayed[0], second, n, slot->level[MaskPre], slot->average[MaskPre], slot->tonality[MaskPre], nullptr);
        anPost.push (io[0], nCh > 1 ? io[1] : nullptr, n, slot->level[MaskPost], slot->average[MaskPost], slot->tonality[MaskPost], &slot->frames);
        if (nSc > 0)
            anSc.push (sc[0], nSc > 1 ? sc[1] : nullptr, n, slot->level[MaskSidechain], slot->average[MaskSidechain], slot->tonality[MaskSidechain], nullptr);
    }
}

void Engine::process (double* const* io, int n, const double* const* sc, int nSc) noexcept
{
    for (int pos = 0; pos < n; pos += kSlice)
    {
        const int len = juce::jmin (kSlice, n - pos);
        double* ioS[2] = { io[0] + pos, nCh > 1 ? io[1] + pos : nullptr };
        const double* scS[2] = { nSc > 0 ? sc[0] + pos : nullptr, nSc > 1 ? sc[1] + pos : nullptr };
        processSlice (ioS, len, scS, nSc);
    }
}

} // namespace fx

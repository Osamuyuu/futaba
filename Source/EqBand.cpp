#include "EqBand.h"

#include <cmath>

namespace fx
{

namespace
{
    constexpr double kPi = 3.14159265358979323846;

    struct Rbj
    {
        double cs, alpha;
        Rbj (double f, double q, double sr)
        {
            const double w0 = 2.0 * kPi * f / sr;
            cs = std::cos (w0);
            alpha = std::sin (w0) / (2.0 * q);
        }
    };

    Biquad norm (double b0, double b1, double b2, double a0, double a1, double a2)
    {
        const double i = 1.0 / a0;
        return { b0 * i, b1 * i, b2 * i, a1 * i, a2 * i };
    }

    Biquad peak (double f, double gDb, double q, double sr)
    {
        const Rbj r (f, q, sr);
        const double A = std::pow (10.0, gDb / 40.0);
        return norm (1.0 + r.alpha * A, -2.0 * r.cs, 1.0 - r.alpha * A, 1.0 + r.alpha / A, -2.0 * r.cs, 1.0 - r.alpha / A);
    }

    Biquad lowShelf (double f, double gDb, double q, double sr)
    {
        const Rbj r (f, q, sr);
        const double A = std::pow (10.0, gDb / 40.0), t = 2.0 * std::sqrt (A) * r.alpha;
        return norm (A * ((A + 1.0) - (A - 1.0) * r.cs + t), 2.0 * A * ((A - 1.0) - (A + 1.0) * r.cs),
                     A * ((A + 1.0) - (A - 1.0) * r.cs - t),
                     (A + 1.0) + (A - 1.0) * r.cs + t, -2.0 * ((A - 1.0) + (A + 1.0) * r.cs), (A + 1.0) + (A - 1.0) * r.cs - t);
    }

    Biquad highShelf (double f, double gDb, double q, double sr)
    {
        const Rbj r (f, q, sr);
        const double A = std::pow (10.0, gDb / 40.0), t = 2.0 * std::sqrt (A) * r.alpha;
        return norm (A * ((A + 1.0) + (A - 1.0) * r.cs + t), -2.0 * A * ((A - 1.0) + (A + 1.0) * r.cs),
                     A * ((A + 1.0) + (A - 1.0) * r.cs - t),
                     (A + 1.0) - (A - 1.0) * r.cs + t, 2.0 * ((A - 1.0) - (A + 1.0) * r.cs), (A + 1.0) - (A - 1.0) * r.cs - t);
    }

    Biquad notch (double f, double q, double sr)
    {
        const Rbj r (f, q, sr);
        return norm (1.0, -2.0 * r.cs, 1.0, 1.0 + r.alpha, -2.0 * r.cs, 1.0 - r.alpha);
    }

    // first-order sections (bilinear, K = tan (pi f / sr))
    Biquad lowShelf1 (double f, double gDb, double sr)
    {
        const double K = std::tan (kPi * f / sr), v = std::pow (10.0, gDb / 40.0);   // sqrt of the amplitude gain
        return norm (1.0 + v * K, v * K - 1.0, 0.0, 1.0 + K / v, K / v - 1.0, 0.0);
    }
    Biquad highShelf1 (double f, double gDb, double sr)
    {
        const double K = std::tan (kPi * f / sr), v = std::pow (10.0, gDb / 40.0);
        return norm (v + K, K - v, 0.0, 1.0 / v + K, K - 1.0 / v, 0.0);
    }
    Biquad lowpass1 (double f, double sr)
    {
        const double K = std::tan (kPi * f / sr);
        return norm (K, K, 0.0, 1.0 + K, K - 1.0, 0.0);
    }
    Biquad highpass1 (double f, double sr)
    {
        const double K = std::tan (kPi * f / sr);
        return norm (1.0, -1.0, 0.0, 1.0 + K, K - 1.0, 0.0);
    }

    double butterQ (int k, int n) { return 1.0 / (2.0 * std::cos (kPi * (2.0 * k + 1.0) / (4.0 * n))); }
}

Biquad makeBandpass (double f, double q, double sr) noexcept
{
    const Rbj r (f, q, sr);
    return norm (r.alpha, 0.0, -r.alpha, 1.0 + r.alpha, -2.0 * r.cs, 1.0 - r.alpha);
}
Biquad makeLowpass (double f, double q, double sr) noexcept
{
    const Rbj r (f, q, sr);
    return norm ((1.0 - r.cs) * 0.5, 1.0 - r.cs, (1.0 - r.cs) * 0.5, 1.0 + r.alpha, -2.0 * r.cs, 1.0 - r.alpha);
}
Biquad makeHighpass (double f, double q, double sr) noexcept
{
    const Rbj r (f, q, sr);
    return norm ((1.0 + r.cs) * 0.5, -(1.0 + r.cs), (1.0 + r.cs) * 0.5, 1.0 + r.alpha, -2.0 * r.cs, 1.0 - r.alpha);
}

void designBand (BandDesign& d, int type, int slopeIdx, double f, double g, double q, double sr) noexcept
{
    f = juce::jlimit (10.0, 0.49 * sr, f);
    q = juce::jlimit (0.05, 40.0, q);
    slopeIdx = juce::jlimit (0, 4, slopeIdx);
    const int n = slopeIdx <= 1 ? 1 : slopeIdx;   // sections for 12 / 24 / 36 / 48 dB/oct
    d.scalar = 1.0;
    d.n = n;

    switch (type)
    {
        case Peak:
            for (int k = 0; k < n; ++k) d.s[k] = peak (f, g / n, q, sr);
            break;
        case Notch:
            for (int k = 0; k < n; ++k) d.s[k] = notch (f, q, sr);
            break;
        case Bandpass:
            for (int k = 0; k < n; ++k) d.s[k] = makeBandpass (f, q, sr);
            break;
        case LowShelf:
            if (slopeIdx == 0) d.s[0] = lowShelf1 (f, g, sr);
            else for (int k = 0; k < n; ++k) d.s[k] = lowShelf (f, g / n, butterQ (k, n) * q, sr);
            break;
        case HighShelf:
        case Tilt:
            if (slopeIdx == 0) d.s[0] = highShelf1 (f, g, sr);
            else for (int k = 0; k < n; ++k) d.s[k] = highShelf (f, g / n, butterQ (k, n) * q, sr);
            if (type == Tilt) d.scalar = std::pow (10.0, -g / 40.0);   // -g/2 dB: pivots around the frequency
            break;
        case HighPass:
            if (slopeIdx == 0) d.s[0] = highpass1 (f, sr);
            else for (int k = 0; k < n; ++k) d.s[k] = makeHighpass (f, butterQ (k, n) * (k == n - 1 ? q : 1.0), sr);
            break;
        case LowPass:
        default:
            if (slopeIdx == 0) d.s[0] = lowpass1 (f, sr);
            else for (int k = 0; k < n; ++k) d.s[k] = makeLowpass (f, butterQ (k, n) * (k == n - 1 ? q : 1.0), sr);
            break;
    }
}

std::complex<double> bandResponse (const BandDesign& d, double f, double sr) noexcept
{
    const double w = 2.0 * kPi * f / sr;
    const std::complex<double> z1 = std::polar (1.0, -w), z2 = std::polar (1.0, -2.0 * w);
    std::complex<double> h (d.scalar, 0.0);
    for (int k = 0; k < d.n; ++k)
    {
        const auto& s = d.s[k];
        h *= (s.b0 + s.b1 * z1 + s.b2 * z2) / (1.0 + s.a1 * z1 + s.a2 * z2);
    }
    return h;
}

} // namespace fx

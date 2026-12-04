#pragma once

#include <complex>

#include "Params.h"

namespace fx
{

/** One second-order section, a0 normalised to 1 (first-order sections have b2 = a2 = 0). */
struct Biquad
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
};

constexpr int kMaxSections = 4;

/** The filter of one band for one stream: up to four sections and a broadband factor (Tilt Shelf). */
struct BandDesign
{
    Biquad s[kMaxSections];
    int n = 0;
    double scalar = 1.0;
};

/** Designs a band. type: BandType, slopeIdx: index into kSlopeValues.
    Peak / Notch / Bandpass: 6 and 12 dB/oct = one section, 24 / 36 / 48 = 2 / 3 / 4 identical sections
    (Peak: the gain is shared between them).
    Shelves / Tilt: 6 = first order, 12 / 24 / 36 / 48 = Butterworth shelf of order 2 / 4 / 6 / 8; Q 1.0 = Butterworth.
    High / low pass: 6 = first order, others Butterworth of order 2 / 4 / 6 / 8; Q scales the resonance of the
    sharpest section (1.0 = Butterworth). */
void designBand (BandDesign& out, int type, int slopeIdx, double freq, double gainDb, double q, double sampleRate) noexcept;

std::complex<double> bandResponse (const BandDesign&, double freq, double sampleRate) noexcept;

/** Plain RBJ sections used for key filters and the band solo. */
Biquad makeBandpass (double freq, double q, double sampleRate) noexcept;
Biquad makeLowpass (double freq, double q, double sampleRate) noexcept;
Biquad makeHighpass (double freq, double q, double sampleRate) noexcept;

} // namespace fx

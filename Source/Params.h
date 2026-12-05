#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace fx
{

constexpr int kNumBands = 8;          // 0 = high-pass, 1..6 = numbered bands, 7 = low-pass
constexpr int kBandHP = 0, kBandLP = 7;
constexpr int kT = 0, kN = 1;         // stream index: Transient, Tonal

enum BandType { LowShelf = 0, Peak, Notch, HighShelf, Tilt, Bandpass, HighPass, LowPass };
enum Tri { TriOff = 0, TriTransient, TriBoth, TriTonal };          // Dyn enable / solo
enum NotchSrc { SrcTransient = 0, SrcBoth, SrcTonal };
enum KeySrc { KeySplit = 0, KeyAll, KeyExternal };
enum PanMode { PanLR = 0, WidthMS, AssignLeft, AssignRight, AssignMid, AssignSide };

extern const int kSlopeValues[5];     // 6, 12, 24, 36, 48 dB/oct
extern const juce::StringArray kTypeNames, kSlopeNames, kSourceNames, kPanModeNames;

struct BandDefault { int type; float freq; };
extern const BandDefault kBandDefaults[kNumBands];

inline bool isNumbered (int band) noexcept { return band >= 1 && band <= 6; }
inline bool typeHasGain (int type) noexcept { return type == LowShelf || type == Peak || type == HighShelf || type == Tilt; }

juce::String formatHz (float hz);
juce::String bandLabel (int band);    // "HP", "1".."6", "LP"

namespace pid
{
    juce::String band (int band, const char* what);   // "b3_gT"

    extern const juce::String source, srclock, sep, decay, smooth, solo;
    extern const juce::String gdOn, gdPre, gdKey;
    juce::String gd (const char* what, int stream);    // "gd_thT"
    extern const juce::String outT, outN, phase, mpmode, mpT, mpN, sclT, sclN, bypass, eqbyp, trkbyp, delta;
    extern const juce::String maskOn, maskType, maskSens, maskDir, maskRef;
    extern const juce::String anOn, anSrc, anRoute, anRes, anDecay, anFreeze;

    bool isGlobal (const juce::String& id);            // not touched by presets
}

constexpr int kMaxMaskRefs = 34;      // 0 none, 1 sidechain, 2.. instance slots

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

} // namespace fx

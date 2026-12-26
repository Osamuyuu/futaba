#pragma once

#include "BandRefs.h"

namespace fx
{

/** What is away from its default, has an effect right now and can only be seen in the Full view: one line each with the
    value, "Band 4: Dynamics Both, Range -6.0 dB". The Simple view shows how many there are ("Full (3)"). */
juce::StringArray hiddenSettings (FxAudioProcessor&);

/** What makes the output something else than the normal result, by name: "LISTEN: DELTA", "EQ BYPASS" ... */
juce::StringArray listeningModes (FxAudioProcessor&);
void endListening (FxAudioProcessor&);

} // namespace fx

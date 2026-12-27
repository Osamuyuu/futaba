#pragma once

#include <juce_dsp/juce_dsp.h>

#include "BandRefs.h"
#include "EqBand.h"

namespace fx
{

/** The display: analyzer, EQ curves and handles, masking detection. */
class EqPlot : public juce::Component
{
public:
    explicit EqPlot (FxAudioProcessor&);
    ~EqPlot() override;

    void tick (bool freshAudio, float dtSeconds);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    juce::String getHint() const;
    void themeChanged();
    void fitZoom();                                   // smallest range that shows every handle and curve
    void showGroupOf (int band);                      // a band was given to a channel in this window: its curves come forward

    /** The Simple view: larger handles and numbers, no analyzer scale, masking or curve groups; the range follows the
        handles by itself. */
    void setSimple (bool);
    void setRoomAbove (int px) { if (px != roomAbove) { roomAbove = px; layoutChildren(); repaint(); } }      // Simple: for the listening mark
    /** The band whose settings the Simple view shows: the one last clicked here, or picked under the graph. */
    int getChosen() const noexcept { return chosen; }
    void choose (int band);
    void chooseOneThatIsOn();                         // if the chosen one is off
    std::function<void (int)> onChosen;
    void endDrag();

    enum Part { PartNone = 0, PartBoth, PartT, PartN, PartTabT, PartTabN, PartRangeT, PartRangeN, PartArea };

    // geometry (also used by the UI test)
    float xForFreq (float hz) const;
    float freqForX (float x) const;
    float yForGain (float db) const;
    float gainForY (float y) const;
    float rangeDb() const;
    juce::Rectangle<float> getGraphArea() const { return graph; }
    juce::Point<float> handlePos (int band, int stream) const;
    juce::Point<float> tabPos (int band, int stream) const;
    juce::Point<float> rangeHandlePos (int band, int stream) const;
    bool isSplit (int band) const { return refs[band].isSplit(); }
    Part hitTest (juce::Point<float>, int& band) const;

    juce::PopupMenu createBandMenu (int band) const;
    void bandMenuChosen (int band, int result);
    juce::PopupMenu createReferenceMenu() const;
    void referenceMenuChosen (int result);

    // UI test
    float testMaskRealtime (int post, int band) const { return maskRt[post][band]; }
    float testMaskHistogram (int post, int band) const { return maskHist[post][band]; }
    float testTrace (int ring, float hz) const;
    float testCurveDb (int stream, float hz) const;
    int testFftOrder() const noexcept { return juce::jmax (fftOrder, maskFftOrder); }
    const juce::Image& testMaskImage() const noexcept { return maskImage; }      // one pixel row, a column per graph pixel
    const std::vector<float>& testMaskColumns (int post) const noexcept { return post != 0 ? colPost : colPre; }
    static juce::Colour maskColour (float amount, bool light) noexcept;
    const std::vector<float>& testRefCurve() const noexcept { return refCurve; }   // dB per curve point (2 px apart)
    float testAnalyzerY (float dbfs) const { return analyzerY (dbfs); }
    juce::Component& getMaskStrip() { return maskStrip; }
    juce::Component& getGroupBar() { return groupBar; }
    ChoiceButton& getMaskTypeButton() { return maskType; }
    ValueField& getMaskSensField() { return maskSens; }
    juce::Button& getMaskDirButton() { return maskDir; }
    juce::Button& getMaskRefButton() { return maskRef; }
    juce::Component& getMaskFullLabel() { return maskFull; }
    juce::Button& getGroupButton (int i) { return groupButtons[i]; }

private:
    struct Drag
    {
        Part part = PartNone;
        int band = -1;
        juce::Point<float> start, last;           // where the drag began (or a modifier last changed), and the last event
        float f0[2] {}, g0[2] {}, q0[2] {}, r0[2] {};   // the band's values at start
        bool soloing = false, fine = false, shift = false;
        int soloBefore = -1, soloSrcBefore = 0;         // the band that was soloed before, to go back to
    };
    struct BandCurve
    {
        std::vector<float> db;
        int type = -1, slope = -1;
        float f = 0, g = 0, q = 0;
        double sr = 0;
    };

    void layoutChildren();
    void updateCurves();
    const std::vector<float>& bandCurve (BandCurve& cache, int type, int slope, float f, float g, float q);
    void rebuildAxis();
    void updateAnalyzer (bool fresh, float dt);
    void updateMasking (bool fresh, float dt);
    void drawGrid (juce::Graphics&);
    void drawAnalyzer (juce::Graphics&);
    void drawMasking (juce::Graphics&);
    void updateMaskDetail (bool fresh, float dt);
    void buildMaskImage();
    void buildRefCurve();
    static float bandValueAt (const float* bands, float hz) noexcept;
    void drawCurves (juce::Graphics&);
    void drawHandles (juce::Graphics&);
    void drawNote (juce::Graphics&, const juce::String&, float y, float size);
    void strokeCurve (juce::Graphics&, const std::vector<float>& db, juce::Colour, float thickness, const std::vector<float>* onlyWhereDiffers,
                      bool wantSame, bool dashed = false);
    void beginDrag (Part, int band, juce::Point<float> at, const juce::ModifierKeys&);
    void readDragStart();
    void dragSet (juce::RangedAudioParameter*, float plainValue);
    void setBandOn (int band, bool on);
    int groupOf (int band) const;
    bool anyAssigned() const;
    juce::String refName() const;
    float scaleFor (int s) const;
    bool maskShown() const { return ! simple && pMaskOn->getValue() > 0.5f; }
    float neededRange();                              // dB, to show every handle and every curve
    static bool isFineOn (Part, const juce::ModifierKeys&) noexcept;
    static bool isQDrag (Part, const juce::ModifierKeys&) noexcept;
    float handleR() const noexcept   { return simple ? 14.0f : 11.5f; }
    float rangeR() const noexcept    { return simple ? 8.5f : 7.0f; }
    float tabOffset() const noexcept { return simple ? 25.0f : 18.0f; }
    float analyzerY (float dbfs) const;

    FxAudioProcessor& proc;
    BandRefs refs[kNumBands];
    juce::RangedAudioParameter* pScale[2] {};
    juce::RangedAudioParameter* pMaskOn = nullptr;
    juce::RangedAudioParameter* pMaskType = nullptr;
    juce::RangedAudioParameter* pMaskSens = nullptr;
    juce::RangedAudioParameter* pMaskDir = nullptr;
    juce::RangedAudioParameter* pMaskRef = nullptr;
    juce::RangedAudioParameter* pAn[6] {};

    bool simple = false;
    int roomAbove = 0;
    int chosen = 2;                                   // (a Peak)
    float simpleRange = 12.0f;                        // +- dB of the Simple view's graph

    juce::Rectangle<float> graph;
    int nPts = 0;
    std::vector<float> ptFreq;
    std::vector<double> sinSq;
    double axisSr = 0.0;

    BandCurve cache[kNumBands][2], dynCache[kNumBands][2], reachCache[kNumBands][2];      // as set, now, with its whole Range
    std::vector<float> total[5][2], dynTotal[2];      // groups: Main, Mid, Side, Left, Right
    bool groupUsed[5] {}, dynShown = false;

    // analyzer
    std::unique_ptr<juce::dsp::FFT> fft;
    int fftOrder = 0;
    std::vector<float> fftWindow, fftWork;
    std::vector<float> trace[kNumRings];
    bool traceOn[kNumRings] {};

    // masking
    float maskRt[2][kMaskBands] {}, maskHist[2][kMaskBands] {}, refDb[kMaskBands] {};
    bool maskValid = false;
    juce::String maskNote;                            // what is missing for masking detection to show something
    juce::Image maskImage;
    std::vector<float> refCurve, refWork;             // the reference spectrum, dB on the analyzer scale per curve point
    std::vector<float> colPost, colPre;               // masking amount per pixel column, before the fine structure
    std::unique_ptr<juce::dsp::FFT> maskFft;
    int maskFftOrder = 0;
    std::vector<float> maskWindow, maskWork, maskFine, maskDetail;
    juce::uint32 lastOwnFrames = 0, lastRefFrames = 0;
    double lastOwnMs = 0.0, lastRefMs = 0.0;

    // interaction
    Drag drag;
    std::vector<juce::RangedAudioParameter*> dragOpen;   // the parameters this drag has changed: their gestures are open
    int hoverBand = -1;
    int wheelBand = -1;                               // the band the wheel is turned over
    WheelRun wheel;
    Part hoverPart = PartNone;
    juce::Point<float> lastMouse;

    // masking controls (shown above the graph while masking detection is on)
    juce::Component maskStrip, groupBar;
    TextLabel maskTitle, sensLabel, refLabel, nameLabel, maskFull;
    ChoiceButton maskType;
    ValueField maskSens;
    PlainButton maskRef, maskDir;
    juce::Label nameEdit;
    PlainButton groupButtons[6];

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EqPlot)
};

} // namespace fx

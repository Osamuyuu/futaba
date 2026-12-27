#include "EqPlot.h"

#include <algorithm>

namespace fx
{

namespace
{
    constexpr float kMinHz = 20.0f, kMaxHz = 20000.0f;
    constexpr float kAnTop = 0.0f, kAnBottom = -96.0f;      // analyzer scale, dBFS
    const float kZoomRanges[4] = { 6.0f, 12.0f, 18.0f, 30.0f };
    const char* const kGroupNames[6] = { "Main", "Mid", "Side", "Left", "Right", "View All" };
}

EqPlot::EqPlot (FxAudioProcessor& p)
    : proc (p),
      maskTitle ("MASKING", kTextEm, true),
      sensLabel ("Sensitivity", kTextEm, false, juce::Justification::centredRight),
      refLabel ("Reference", kTextEm, false, juce::Justification::centredRight),
      nameLabel (ko (u8"이 트랙 이름"), kTextEm, false, juce::Justification::centredRight),
      maskType (p.apvts, pid::maskType),
      maskSens (p.apvts, pid::maskSens)
{
    for (int b = 0; b < kNumBands; ++b)
        refs[b].init (proc.apvts, b);
    pScale[0] = proc.apvts.getParameter (pid::sclT);
    pScale[1] = proc.apvts.getParameter (pid::sclN);
    pMaskOn = proc.apvts.getParameter (pid::maskOn);
    pMaskType = proc.apvts.getParameter (pid::maskType);
    pMaskSens = proc.apvts.getParameter (pid::maskSens);
    pMaskDir = proc.apvts.getParameter (pid::maskDir);
    pMaskRef = proc.apvts.getParameter (pid::maskRef);
    const juce::String* an[6] = { &pid::anOn, &pid::anSrc, &pid::anRoute, &pid::anRes, &pid::anDecay, &pid::anFreeze };
    for (int i = 0; i < 6; ++i)
        pAn[i] = proc.apvts.getParameter (*an[i]);

    for (auto& row : maskRt)   for (auto& v : row) v = 0.0f;
    for (auto& row : maskHist) for (auto& v : row) v = 0.0f;
    for (auto& v : refDb) v = -200.0f;

    // masking controls
    maskTitle.colour = [] { return pal().maskLine; };
    maskStrip.addAndMakeVisible (maskTitle);
    maskStrip.addAndMakeVisible (maskType);
    maskStrip.addAndMakeVisible (sensLabel);
    maskStrip.addAndMakeVisible (maskSens);
    maskStrip.addAndMakeVisible (refLabel);
    maskStrip.addAndMakeVisible (maskRef);
    maskStrip.addAndMakeVisible (maskDir);
    maskStrip.addAndMakeVisible (nameLabel);
    maskStrip.addAndMakeVisible (nameEdit);
    maskFull.setText (ko (u8"이 프로젝트에 Futaba가 ") + juce::String (kMaxInstances) + ko (u8"개를 넘어서 이 인스턴스에서는 Masking을 쓸 수 없습니다"));
    maskStrip.addChildComponent (maskFull);
    addChildComponent (maskStrip);

    maskRef.onClick = [this]
    {
        juce::Component::SafePointer<EqPlot> safe (this);
        showMenu (createReferenceMenu(), maskRef, [safe] (int r) { if (safe != nullptr) safe->referenceMenuChosen (r); });
    };
    maskDir.onClick = [this] { setPlainGesture (pMaskDir, pMaskDir->getValue() > 0.5f ? 0.0f : 1.0f); };
    nameEdit.setEditable (true, true, false);
    nameEdit.setFont (uiFont (kTextEm));
    nameEdit.setJustificationType (juce::Justification::centredLeft);
    nameEdit.setMinimumHorizontalScale (1.0f);
    nameEdit.onTextChange = [this] { proc.setInstanceName (nameEdit.getText()); };

    setHint (maskType, ko (u8"Analysis Type — Realtime: 지금   Histogram: 최근 몇 초 평균   Both: 둘 다.  붉을수록 심함, 회보라 = EQ로 없앤 부분"));
    setHint (maskSens, ko (u8"Sensitivity — 낮추면 심하게 가려지는 곳만, 높이면 약한 마스킹까지 표시"));
    setHint (maskDir, ko (u8"방향 — 이 트랙이 Reference를 가리는 곳 ↔ Reference가 이 트랙을 가리는 곳"));
    setHint (nameEdit, ko (u8"다른 트랙의 Reference 목록에 보일 이 트랙의 이름 (클릭해서 변경). DAW가 트랙 이름을 알려주면 그대로 씁니다"));

    setHint (maskTitle, ko (u8"Masking — 다른 트랙과 서로 가리는 대역을 색으로 표시합니다. 소리는 바뀌지 않습니다"));
    copyHint (sensLabel, maskSens);
    setHint (refLabel, ko (u8"Reference — 비교할 트랙. 그 트랙에도 이 플러그인을 꽂으면 목록에 나옵니다"));
    copyHint (nameLabel, nameEdit);
    setHint (maskFull, ko (u8"Futaba를 덜 쓰는 트랙에서 빼고 이 창을 다시 열면 됩니다"));

    // curve group selector
    for (int i = 0; i < 6; ++i)
    {
        groupButtons[i].setButtonText (kGroupNames[i]);
        groupButtons[i].onClick = [this, i] { proc.uiCurveGroup = i; repaint(); };
        setHint (groupButtons[i], ko (u8"Curve Group — 고른 채널 그룹의 곡선만 진하게 (View All: 전부). 소리는 바뀌지 않습니다"));
        groupBar.addAndMakeVisible (groupButtons[i]);
    }
    addChildComponent (groupBar);

    themeChanged();
    setWantsKeyboardFocus (false);
}

// the editor can be closed in the middle of a drag: end the gestures and the momentary solo with it
EqPlot::~EqPlot() { endDrag(); }

void EqPlot::themeChanged()
{
    const auto& p = pal();
    nameEdit.setColour (juce::Label::backgroundColourId, p.field);
    nameEdit.setColour (juce::Label::outlineColourId, p.line);
    nameEdit.setColour (juce::Label::textColourId, p.text);
    nameEdit.setColour (juce::TextEditor::outlineColourId, p.line);
    repaint();
}

//==============================================================================
float EqPlot::rangeDb() const { return simple ? simpleRange : kZoomRanges[juce::jlimit (0, 3, proc.uiZoom)]; }
float EqPlot::xForFreq (float hz) const
{
    return graph.getX() + graph.getWidth() * std::log (juce::jlimit (kMinHz, kMaxHz, hz) / kMinHz) / std::log (kMaxHz / kMinHz);
}
float EqPlot::freqForX (float x) const
{
    return kMinHz * std::pow (kMaxHz / kMinHz, juce::jlimit (0.0f, 1.0f, (x - graph.getX()) / juce::jmax (1.0f, graph.getWidth())));
}
float EqPlot::yForGain (float db) const { return graph.getCentreY() - db / rangeDb() * graph.getHeight() * 0.5f; }
float EqPlot::gainForY (float y) const { return (graph.getCentreY() - y) / (graph.getHeight() * 0.5f) * rangeDb(); }
float EqPlot::analyzerY (float dbfs) const
{
    return graph.getY() + graph.getHeight() * juce::jlimit (0.0f, 1.0f, (kAnTop - dbfs) / (kAnTop - kAnBottom));
}
float EqPlot::scaleFor (int s) const { return plainValue (pScale[s]) * 0.01f; }

// The handles stand at the gains; the curves can go further: Scale, bands on top of each other, the peak of a steep low cut.
// Downwards only what has a gain counts: a cut or a notch goes to nothing, whatever the range.
float EqPlot::neededRange()
{
    float need = 3.0f;
    std::vector<float> up ((size_t) nPts), down ((size_t) nPts);
    for (int s = 0; s < 2; ++s)
        for (int grp = 0; grp < 5; ++grp)
        {
            if (! groupUsed[grp])
                continue;
            std::fill (up.begin(), up.end(), 0.0f);
            std::fill (down.begin(), down.end(), 0.0f);
            for (int b = 0; b < kNumBands; ++b)
            {
                const auto& r = refs[b];
                if (! r.isOn() || (proc.isStereo() ? groupOf (b) : 0) != grp || (int) cache[b][s].db.size() != nPts)
                    continue;
                const float g = r.gain (s), range = r.dynFor (s) ? plainValue (r.r[s]) : 0.0f;
                need = juce::jmax (need, std::abs (g), std::abs (g + range));
                const auto& set = cache[b][s];
                const auto& reach = std::abs (range) > 0.05f ? bandCurve (reachCache[b][s], set.type, set.slope, set.f, (g + range) * scaleFor (s), set.q) : set.db;
                for (size_t i = 0; i < (size_t) nPts; ++i)
                {
                    up[i] += juce::jmax (set.db[i], reach[i]);
                    if (r.hasGain())
                        down[i] += juce::jmin (set.db[i], reach[i]);
                }
            }
            for (size_t i = 0; i < (size_t) nPts; ++i)
                need = juce::jmax (need, up[i], -down[i]);
        }
    return need * 1.12f;
}

void EqPlot::showGroupOf (int band)
{
    if (const int grp = groupOf (band); grp != 0 && refs[band].isOn() && proc.isStereo())
        proc.uiCurveGroup = grp;
    repaint();
}

void EqPlot::fitZoom()
{
    updateCurves();
    const float need = neededRange();
    int z = 3;
    for (int i = 0; i < 4; ++i)
        if (kZoomRanges[i] >= need) { z = i; break; }
    proc.uiZoom = z;
    repaint();
}

void EqPlot::setSimple (bool s)
{
    simple = s;
    if (simple)
        chooseOneThatIsOn();
    simpleRange = 12.0f;
    layoutChildren();
    repaint();
}

void EqPlot::choose (int band)
{
    band = juce::jlimit (0, kNumBands - 1, band);
    if (band == chosen)
        return;
    chosen = band;
    repaint();
    if (onChosen)
        onChosen (band);
}

void EqPlot::chooseOneThatIsOn()
{
    if (refs[chosen].isOn())
        return;
    for (int b : { 1, 2, 3, 4, 5, 6, kBandHP, kBandLP })
        if (refs[b].isOn())
            return choose (b);
}

int EqPlot::groupOf (int band) const
{
    switch (refs[band].panMode())
    {
        case AssignMid:   return 1;
        case AssignSide:  return 2;
        case AssignLeft:  return 3;
        case AssignRight: return 4;
        default:          return 0;
    }
}

bool EqPlot::anyAssigned() const
{
    if (! proc.isStereo())
        return false;
    for (int b = 0; b < kNumBands; ++b)
        if (refs[b].isOn() && groupOf (b) != 0)
            return true;
    return false;
}

void EqPlot::resized() { layoutChildren(); }

void EqPlot::layoutChildren()
{
    const bool mask = maskShown();
    auto r = getLocalBounds();
    if (mask)
    {
        auto strip = r.removeFromTop (34);
        maskStrip.setBounds (strip);
        auto s = maskStrip.getLocalBounds().reduced (8, 4);
        maskTitle.setBounds (s.removeFromLeft (78));
        // more instances than masking detection has places for: say so instead of showing controls that do nothing
        const bool full = proc.getSlotIndex() < 0;
        maskFull.setBounds (s);
        maskFull.setVisible (full);
        for (auto* c : std::initializer_list<juce::Component*> { &maskType, &sensLabel, &maskSens, &refLabel, &maskRef, &maskDir })
            c->setVisible (! full);
        maskType.setBounds (s.removeFromLeft (104));
        sensLabel.setBounds (s.removeFromLeft (86));
        s.removeFromLeft (5);
        maskSens.setBounds (s.removeFromLeft (56));
        refLabel.setBounds (s.removeFromLeft (80));
        s.removeFromLeft (5);
        maskRef.setBounds (s.removeFromLeft (juce::jlimit (110, 210, s.getWidth() - 440)));
        s.removeFromLeft (8);
        maskDir.setBounds (s.removeFromLeft (162));
        const int nw = full ? 0 : juce::jlimit (0, 180, s.getWidth() - 100);
        nameEdit.setBounds (s.removeFromRight (nw));
        s.removeFromRight (5);
        nameLabel.setBounds (s.removeFromRight (juce::jmin (92, s.getWidth())));
        nameLabel.setVisible (nw > 60);
        nameEdit.setVisible (nw > 60);
    }
    maskStrip.setVisible (mask);
    graph = simple ? r.toFloat().withTrimmedLeft (44.0f).withTrimmedRight (14.0f).withTrimmedTop (10.0f + (float) roomAbove).withTrimmedBottom (26.0f)
                   : r.toFloat().withTrimmedLeft (38.0f).withTrimmedRight (40.0f).withTrimmedTop (8.0f).withTrimmedBottom (22.0f);

    const bool groups = ! simple && anyAssigned();
    groupBar.setVisible (groups);
    if (groups)
    {
        const int bw = 70, gap = 3, bh = 25;
        groupBar.setBounds ((int) graph.getX() + 6, (int) graph.getBottom() - 31, 6 * bw + 5 * gap, bh);
        for (int i = 0; i < 6; ++i)
            groupButtons[i].setBounds (i * (bw + gap), 0, bw, bh);
    }
    nPts = 0;      // the curves are rebuilt for the new width
}

void EqPlot::rebuildAxis()
{
    axisSr = proc.getSampleRate() > 0.0 ? proc.getSampleRate() : 48000.0;
    nPts = juce::jmax (2, (int) (graph.getWidth() / 2.0f) + 1);
    ptFreq.resize ((size_t) nPts);
    sinSq.resize ((size_t) nPts);
    for (int i = 0; i < nPts; ++i)
    {
        const float f = freqForX (graph.getX() + (float) i * 2.0f);
        ptFreq[(size_t) i] = f;
        const double w = 2.0 * juce::MathConstants<double>::pi * juce::jmin ((double) f, 0.499 * axisSr) / axisSr;
        sinSq[(size_t) i] = std::sin (w * 0.5) * std::sin (w * 0.5);
    }
    for (auto* curves : { cache, dynCache, reachCache })
        for (int b = 0; b < kNumBands; ++b)
            for (int s = 0; s < 2; ++s)
                curves[b][s].type = -1;
    for (auto& t : trace)
        t.assign ((size_t) nPts, -200.0f);
}

const std::vector<float>& EqPlot::bandCurve (BandCurve& c, int type, int slope, float f, float g, float q)
{
    if (c.type == type && c.slope == slope && c.f == f && c.g == g && c.q == q && c.sr == axisSr && (int) c.db.size() == nPts)
        return c.db;
    c.type = type; c.slope = slope; c.f = f; c.g = g; c.q = q; c.sr = axisSr;
    c.db.resize ((size_t) nPts);
    BandDesign d;
    designBand (d, type, slope, f, g, q, axisSr);
    const float scalarDb = (float) (20.0 * std::log10 (d.scalar));
    for (int i = 0; i < nPts; ++i)
    {
        // |B(e^jw)|^2 written in phi = sin^2 (w / 2): no cancellation near w = 0, where the plain cosine form
        // loses every digit for low-frequency filters
        const double phi = sinSq[(size_t) i];
        double db = scalarDb;
        for (int k = 0; k < d.n; ++k)
        {
            const auto& s = d.s[k];
            const double bs = s.b0 + s.b1 + s.b2, as = 1.0 + s.a1 + s.a2;
            const double num = bs * bs - 4.0 * (s.b0 * s.b1 + 4.0 * s.b0 * s.b2 + s.b1 * s.b2) * phi + 16.0 * s.b0 * s.b2 * phi * phi;
            const double den = as * as - 4.0 * (s.a1 + 4.0 * s.a2 + s.a1 * s.a2) * phi + 16.0 * s.a2 * phi * phi;
            db += 10.0 * std::log10 (juce::jmax (1.0e-300, num) / juce::jmax (1.0e-300, den));
        }
        c.db[(size_t) i] = (float) juce::jlimit (-200.0, 200.0, db);
    }
    return c.db;
}

void EqPlot::updateCurves()
{
    const double sr = proc.getSampleRate() > 0.0 ? proc.getSampleRate() : 48000.0;
    if (nPts == 0 || sr != axisSr)
        rebuildAxis();

    for (int g = 0; g < 5; ++g)
    {
        groupUsed[g] = false;
        for (int s = 0; s < 2; ++s)
            total[g][s].assign ((size_t) nPts, 0.0f);
    }
    dynTotal[0].assign ((size_t) nPts, 0.0f);
    dynTotal[1].assign ((size_t) nPts, 0.0f);
    dynShown = false;
    const bool stereo = proc.isStereo();

    for (int b = 0; b < kNumBands; ++b)
    {
        const auto& r = refs[b];
        if (! r.isOn())
            continue;
        const int grp = stereo ? groupOf (b) : 0;
        groupUsed[grp] = true;
        const int type = r.typeIndex(), slope = r.slopeIndex();
        const int nsrc = r.nsrc != nullptr ? juce::roundToInt (plainValue (r.nsrc)) : (int) SrcBoth;
        for (int s = 0; s < 2; ++s)
        {
            if (type == Notch && nsrc != SrcBoth && (nsrc == SrcTransient) != (s == kT))
                continue;
            const float f = plainValue (r.freq[s]), q = plainValue (r.q[s]);
            const float g = r.gain (s) * scaleFor (s);
            const auto& db = bandCurve (cache[b][s], type, slope, f, g, q);
            auto& t = total[grp][s];
            for (int i = 0; i < nPts; ++i)
                t[(size_t) i] += db[(size_t) i];

            if (grp == 0)
            {
                const float dyn = r.dynFor (s) ? proc.getShownBandDyn (b, s) : 0.0f;
                const std::vector<float>* dd = &db;
                if (std::abs (dyn) > 0.05f)
                {
                    dd = &bandCurve (dynCache[b][s], type, slope, f, (r.gain (s) + dyn) * scaleFor (s), q);
                    dynShown = true;
                }
                auto& dt = dynTotal[s];
                for (int i = 0; i < nPts; ++i)
                    dt[(size_t) i] += (*dd)[(size_t) i];
            }
        }
    }
}

//==============================================================================
void EqPlot::updateAnalyzer (bool fresh, float dt)
{
    const bool on = pAn[0]->getValue() > 0.5f;
    const int src = juce::roundToInt (plainValue (pAn[1]));
    const int route = juce::roundToInt (plainValue (pAn[2]));     // 0 pre, 1 post, 2 pre + post
    const int res = juce::roundToInt (plainValue (pAn[3]));
    const int decayIdx = juce::roundToInt (plainValue (pAn[4]));
    const bool freeze = pAn[5]->getValue() > 0.5f;

    bool want[kNumRings] {};
    if (on)
    {
        const bool pre = route == 0 || (route == 2 && src == 0), post = route != 0;
        switch (src)
        {
            case 0:  want[RingPreAll] = pre; want[RingPostAll] = post; break;
            case 1:  want[post ? RingPostT : RingPreT] = true; want[post ? RingPostN : RingPreN] = true; break;
            case 2:  want[post ? RingPostT : RingPreT] = true; break;
            default: want[post ? RingPostN : RingPreN] = true; break;
        }
    }

    int mult = 1;
    while (axisSr > 60000.0 * mult && mult < 8) mult *= 2;
    int order = 10 + juce::jlimit (0, 3, res);
    for (int m = mult; m > 1; m /= 2) ++order;
    order = juce::jmin (order, AnalysisRing::kMaxOrder);
    if (fft == nullptr || order != fftOrder)
    {
        fftOrder = order;
        fft = std::make_unique<juce::dsp::FFT> (order);
        const int n = 1 << order;
        fftWindow.resize ((size_t) n);
        for (int i = 0; i < n; ++i)
            fftWindow[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) n);
        fftWork.assign ((size_t) (2 * n), 0.0f);
    }
    const int n = 1 << fftOrder;
    const float rates[4] = { 90.0f, 45.0f, 22.0f, 10.0f };
    const float fall = freeze ? 0.0f : rates[juce::jlimit (0, 3, decayIdx)] * dt;
    const float norm = 2.0f / ((float) n * 0.5f);     // a full-scale sine reads 0 dB (Hann: sum of the window = n / 2)

    for (int r = 0; r < kNumRings; ++r)
    {
        traceOn[r] = want[r];
        auto& tr = trace[r];
        if (! want[r])
        {
            std::fill (tr.begin(), tr.end(), -200.0f);
            continue;
        }
        if (! fresh)
        {
            for (auto& v : tr) v = juce::jmax (-200.0f, v - fall);
            continue;
        }
        proc.engine.rings[r].read (fftWork.data(), n);
        for (int i = 0; i < n; ++i)
            fftWork[(size_t) i] *= fftWindow[(size_t) i];
        std::fill (fftWork.begin() + n, fftWork.end(), 0.0f);
        fft->performFrequencyOnlyForwardTransform (fftWork.data(), true);
        const float binHz = (float) axisSr / (float) n;
        for (int i = 0; i < nPts; ++i)
        {
            const float fLo = i > 0 ? std::sqrt (ptFreq[(size_t) i] * ptFreq[(size_t) i - 1]) : ptFreq[0];
            const float fHi = i + 1 < nPts ? std::sqrt (ptFreq[(size_t) i] * ptFreq[(size_t) i + 1]) : ptFreq[(size_t) i];
            const float bLo = fLo / binHz, bHi = fHi / binHz;
            float mag;
            if (bHi - bLo < 1.0f)
            {
                // fewer than one bin per point: interpolate
                const float pos = juce::jlimit (0.0f, (float) (n / 2 - 1), ptFreq[(size_t) i] / binHz);
                const int k = (int) pos;
                const float fr = pos - (float) k;
                mag = fftWork[(size_t) k] * (1.0f - fr) + fftWork[(size_t) juce::jmin (n / 2, k + 1)] * fr;
            }
            else
            {
                mag = 0.0f;
                for (int k = juce::jmax (1, (int) std::ceil (bLo)); k <= juce::jmin (n / 2, (int) bHi); ++k)
                    mag = juce::jmax (mag, fftWork[(size_t) k]);
            }
            const float db = 20.0f * std::log10 (mag * norm + 1.0e-10f);
            tr[(size_t) i] = juce::jmax (db, tr[(size_t) i] - fall);
        }
    }
}

juce::String EqPlot::refName() const
{
    const int r = juce::roundToInt (plainValue (pMaskRef));
    if (r == 0) return ko (u8"(선택 안 함)");
    if (r == 1) return "Sidechain";
    auto& reg = Registry::get();
    if (! reg.slot (r - 2).used.load() || r - 2 == proc.getSlotIndex())
        return ko (u8"(없음)");
    return reg.getName (r - 2);
}

juce::PopupMenu EqPlot::createReferenceMenu() const
{
    juce::PopupMenu m;
    const int cur = juce::roundToInt (plainValue (pMaskRef));
    m.addItem (1, ko (u8"(선택 안 함)"), true, cur == 0);
    m.addItem (2, ko (u8"Sidechain 입력"), true, cur == 1);
    m.addSeparator();
    auto& reg = Registry::get();
    int others = 0;
    for (int i = 0; i < kMaxInstances; ++i)
    {
        if (i == proc.getSlotIndex() || ! reg.slot (i).used.load())
            continue;
        m.addItem (3 + i, reg.getName (i), true, cur == i + 2);
        ++others;
    }
    if (others == 0)
        m.addItem (1000, ko (u8"다른 트랙에 이 플러그인을 꽂으면 여기에 나옵니다"), false, false);
    return m;
}

void EqPlot::referenceMenuChosen (int r)
{
    if (r <= 0 || r >= 1000)
        return;
    proc.referencePicked();
    setPlainGesture (pMaskRef, (float) (r - 1));
}

void EqPlot::updateMasking (bool fresh, float dt)
{
    const bool on = maskShown();
    maskValid = false;
    if (! on)
        return;
    proc.resolvePendingReference();

    float pre[kMaskBands], post[kMaskBands], ref[kMaskBands];
    float tPre = 0.0f, tPost = 0.0f, tRef = 0.0f;
    if (! proc.getMaskingInputs (pre, tPre, post, tPost, ref, tRef))
    {
        for (auto& row : maskRt)   for (auto& v : row) v = 0.0f;
        for (auto& row : maskHist) for (auto& v : row) v = 0.0f;
        for (auto& v : refDb) v = -200.0f;
        return;
    }
    maskValid = true;

    // a track that has stopped publishing (transport stopped, plug-in bypassed by the host) counts as silent
    auto& reg = Registry::get();
    const double now = juce::Time::getMillisecondCounterHiRes();
    const int r = juce::roundToInt (plainValue (pMaskRef));
    const auto ownFrames = reg.slot (proc.getSlotIndex()).frames.load();
    const auto refFrames = r >= 2 ? reg.slot (r - 2).frames.load() : ownFrames;
    if (ownFrames != lastOwnFrames) { lastOwnFrames = ownFrames; lastOwnMs = now; }
    if (refFrames != lastRefFrames) { lastRefFrames = refFrames; lastRefMs = now; }
    if (now - lastOwnMs > 600.0)
        for (int b = 0; b < kMaskBands; ++b) pre[b] = post[b] = -200.0f;
    if (now - lastRefMs > 600.0)
        for (int b = 0; b < kMaskBands; ++b) ref[b] = -200.0f;

    const float sens = plainValue (pMaskSens) * 0.01f;
    const bool refMasksThis = pMaskDir->getValue() > 0.5f;
    float a[2][kMaskBands];
    if (refMasksThis)
    {
        computeMasking (ref, tRef, pre, sens, a[0]);
        computeMasking (ref, tRef, post, sens, a[1]);
    }
    else
    {
        computeMasking (pre, tPre, ref, sens, a[0]);
        computeMasking (post, tPost, ref, sens, a[1]);
    }
    const float histCoef = juce::jlimit (0.0f, 1.0f, dt / 3.0f);       // about 3 s of history
    for (int k = 0; k < 2; ++k)
        for (int b = 0; b < kMaskBands; ++b)
        {
            maskRt[k][b] += (a[k][b] - maskRt[k][b]) * (a[k][b] > maskRt[k][b] ? 0.5f : juce::jlimit (0.0f, 1.0f, dt * 6.0f));
            maskHist[k][b] += (a[k][b] - maskHist[k][b]) * histCoef;
        }
    for (int b = 0; b < kMaskBands; ++b)
        refDb[b] += (ref[b] - refDb[b]) * (ref[b] > refDb[b] ? 0.6f : juce::jlimit (0.0f, 1.0f, dt * 8.0f));

    updateMaskDetail (fresh, dt);
}

// This track's output spectrum, one value per pixel column, as its deviation (dB) from its own smoothed
// envelope: positive on a partial, negative between partials.
void EqPlot::updateMaskDetail (bool fresh, float dt)
{
    const int w = juce::jmax (1, juce::roundToInt (graph.getWidth()));
    int mult = 1;
    while (axisSr > 60000.0 * mult && mult < 8) mult *= 2;
    int order = 13;
    for (int m = mult; m > 1; m /= 2) ++order;
    order = juce::jmin (order, AnalysisRing::kMaxOrder);
    if (maskFft == nullptr || order != maskFftOrder)
    {
        maskFftOrder = order;
        maskFft = std::make_unique<juce::dsp::FFT> (order);
        const int n = 1 << order;
        maskWindow.resize ((size_t) n);
        for (int i = 0; i < n; ++i)
            maskWindow[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) n);
        maskWork.assign ((size_t) (2 * n), 0.0f);
    }
    if ((int) maskFine.size() != w)
    {
        maskFine.assign ((size_t) w, -200.0f);
        maskDetail.assign ((size_t) w, 0.0f);
    }
    if (! fresh)
    {
        if (dt > 0.0f)      // audio has stopped: the structure fades with the rest
            for (auto& v : maskDetail) v *= juce::jmax (0.0f, 1.0f - dt * 4.0f);
        return;
    }
    const int n = 1 << maskFftOrder;
    proc.engine.rings[RingPostAll].read (maskWork.data(), n);
    for (int i = 0; i < n; ++i)
        maskWork[(size_t) i] *= maskWindow[(size_t) i];
    std::fill (maskWork.begin() + n, maskWork.end(), 0.0f);
    maskFft->performFrequencyOnlyForwardTransform (maskWork.data(), true);
    const float binHz = (float) axisSr / (float) n, norm = 4.0f / (float) n;
    for (int x = 0; x < w; ++x)
    {
        const float bLo = freqForX (graph.getX() + (float) x) / binHz, bHi = freqForX (graph.getX() + (float) x + 1.0f) / binHz;
        float mag;
        if (bHi - bLo < 1.0f)
        {
            const float pos = juce::jlimit (0.0f, (float) (n / 2 - 1), 0.5f * (bLo + bHi));
            const int k = (int) pos;
            const float fr = pos - (float) k;
            mag = maskWork[(size_t) k] * (1.0f - fr) + maskWork[(size_t) (k + 1)] * fr;
        }
        else
        {
            // several bins in one column: their mean power
            double sum = 0.0;
            int cnt = 0;
            for (int k = juce::jmax (1, (int) std::ceil (bLo)); k <= juce::jmin (n / 2, (int) bHi); ++k, ++cnt)
                sum += (double) maskWork[(size_t) k] * maskWork[(size_t) k];
            mag = cnt > 0 ? (float) std::sqrt (sum / cnt) : 0.0f;
        }
        const float db = juce::jmax (-120.0f, 20.0f * std::log10 (mag * norm + 1.0e-10f));
        auto& f = maskFine[(size_t) x];
        f += (db - f) * (db > f ? 0.6f : 0.25f);
    }
    // envelope: mean over a sixth of an octave either side (a running sum over the columns)
    const int half = juce::jmax (4, juce::roundToInt (graph.getWidth() * std::log (std::pow (2.0f, 1.0f / 6.0f)) / std::log (kMaxHz / kMinHz)));
    double run = 0.0;
    int cnt = 0;
    for (int x = 0; x < juce::jmin (w, half); ++x, ++cnt)
        run += maskFine[(size_t) x];
    for (int x = 0; x < w; ++x)
    {
        if (x + half < w)        { run += maskFine[(size_t) (x + half)]; ++cnt; }
        if (x - half - 1 >= 0)   { run -= maskFine[(size_t) (x - half - 1)]; --cnt; }
        const float env = (float) (run / juce::jmax (1, cnt));
        maskDetail[(size_t) x] = maskFine[(size_t) x] > -110.0f ? juce::jlimit (-10.0f, 5.0f, maskFine[(size_t) x] - env) : 0.0f;
    }
    // soften the flanks a little (1-4-6-4-1) so a wide low partial reads as a glow, not as a bar with edges
    maskWork.resize (juce::jmax (maskWork.size(), (size_t) w));
    for (int x = 0; x < w; ++x)
    {
        auto at = [this, w] (int k) { return maskDetail[(size_t) juce::jlimit (0, w - 1, k)]; };
        maskWork[(size_t) x] = (at (x - 2) + 4.0f * at (x - 1) + 6.0f * at (x) + 4.0f * at (x + 1) + at (x + 2)) / 16.0f;
    }
    std::copy (maskWork.begin(), maskWork.begin() + w, maskDetail.begin());
}

void EqPlot::tick (bool fresh, float dt)
{
    const bool maskOn = maskShown();
    if (maskOn != maskStrip.isVisible() || (! simple && anyAssigned()) != groupBar.isVisible())
        layoutChildren();
    updateCurves();
    if (simple && drag.band < 0)            // (the scale stays as it is while something is dragged on it)
    {
        const float need = neededRange();
        const float fit = need <= 12.0f ? 12.0f : need <= 18.0f ? 18.0f : need <= 30.0f ? 30.0f : need <= 60.0f ? 60.0f : 90.0f;
        if (fit > simpleRange || need < fit * 0.95f)
            simpleRange = fit;
    }

    updateAnalyzer (fresh, dt);
    updateMasking (fresh, dt);
    buildMaskImage();
    buildRefCurve();

    if (maskOn)
    {
        const auto name = refName();
        maskRef.setButtonText (fitted (getLookAndFeel().getTextButtonFont (maskRef, maskRef.getHeight()), name, (float) maskRef.getWidth() - 10.0f));
        setHint (maskRef, ko (u8"Reference: ") + name + ko (u8" — 비교할 트랙(이 플러그인을 꽂은 트랙)이나 사이드체인. 선 = 그 트랙의 소리"));
        maskDir.setButtonText (pMaskDir->getValue() > 0.5f ? ko (u8"Reference → 이 트랙") : ko (u8"이 트랙 → Reference"));
        if (! nameEdit.isBeingEdited())
        {
            nameEdit.setText (proc.getDisplayName(), juce::dontSendNotification);
            nameEdit.setEnabled (! proc.hasTrackName());
        }
    }
    if (groupBar.isVisible())
        for (int i = 0; i < 6; ++i)
            groupButtons[i].setColour (juce::TextButton::buttonColourId, proc.uiCurveGroup == i ? pal().buttonOn : pal().field);
    repaint();
}

//==============================================================================
void EqPlot::drawGrid (juce::Graphics& g)
{
    const auto& p = pal();
    g.setColour (p.bg);
    g.fillRect (getLocalBounds());
    g.setFont (uiFont (simple ? 13.0f : 12.5f));

    const float freqs[] = { 20, 30, 40, 50, 60, 80, 100, 200, 300, 400, 500, 600, 800, 1000, 2000, 3000, 4000, 5000, 6000, 8000, 10000, 20000 };
    for (float f : freqs)
    {
        const float x = xForFreq (f);
        const bool major = f == 20 || f == 50 || f == 100 || f == 200 || f == 500 || f == 1000 || f == 2000 || f == 5000 || f == 10000 || f == 20000;
        g.setColour (p.grid.withMultipliedAlpha (major ? 1.0f : 0.5f));
        g.drawVerticalLine (juce::roundToInt (x), graph.getY(), graph.getBottom());
        if (major)
        {
            g.setColour (p.textDim);
            const juce::String t = f >= 1000 ? juce::String (juce::roundToInt (f / 1000)) + "k" : juce::String (juce::roundToInt (f));
            drawLine (g, t, juce::Rectangle<float> (x - 20.0f, graph.getBottom() + 3.0f, 40.0f, 18.0f), juce::Justification::centred);
        }
    }
    const float range = rangeDb(), step = range / 3.0f;
    for (int i = -3; i <= 3; ++i)
    {
        const float db = step * (float) i, y = yForGain (db);
        g.setColour (i == 0 ? p.textDim.withAlpha (0.55f) : p.grid);
        g.drawHorizontalLine (juce::roundToInt (y), graph.getX(), graph.getRight());
        g.setColour (p.textDim);
        drawLine (g, (db > 0 ? "+" : "") + juce::String (juce::roundToInt (db)), juce::Rectangle<float> (0.0f, y - 9.0f, graph.getX() - 6.0f, 18.0f),
                  juce::Justification::centredRight);
    }
    if (pAn[0]->getValue() > 0.5f && ! simple)
    {
        g.setColour (p.textDim);
        for (float db = -12.0f; db >= -84.0f; db -= 12.0f)
            drawLine (g, juce::String (juce::roundToInt (db)), juce::Rectangle<float> (graph.getRight() + 6.0f, analyzerY (db) - 9.0f, 34.0f, 18.0f),
                      juce::Justification::centredLeft);
    }
    g.setColour (p.line);
    g.drawRect (graph.expanded (0.5f), 1.0f);
}

void EqPlot::drawAnalyzer (juce::Graphics& g)
{
    const auto& p = pal();
    struct Style { int ring; juce::Colour fill, line; };
    // the fills are pale enough for the curves of the same colours to stand out from them
    const float fill = p.light ? 0.18f : 0.22f, line = 0.75f;
    const Style styles[] = {
        { RingPreAll,  p.spectrumTop.withMultipliedAlpha (0.6f), juce::Colours::transparentBlack },
        { RingPostAll, p.both.withAlpha (0.10f), p.both.withAlpha (0.6f) },
        { RingPreN,    p.tonal.withAlpha (fill), p.tonal.withAlpha (line) },
        { RingPostN,   p.tonal.withAlpha (fill), p.tonal.withAlpha (line) },
        { RingPreT,    p.transient.withAlpha (fill), p.transient.withAlpha (line) },
        { RingPostT,   p.transient.withAlpha (fill), p.transient.withAlpha (line) },
    };
    for (auto& st : styles)
    {
        if (! traceOn[st.ring] || (int) trace[st.ring].size() != nPts)
            continue;
        const auto& tr = trace[st.ring];
        juce::Path path;
        bool any = false;
        for (int i = 0; i < nPts; ++i)
        {
            const float x = graph.getX() + (float) i * 2.0f, y = analyzerY (tr[(size_t) i]);
            any |= tr[(size_t) i] > kAnBottom;
            if (i == 0) path.startNewSubPath (x, y);
            else        path.lineTo (x, y);
        }
        if (! any)
            continue;
        if (! st.line.isTransparent())
        {
            g.setColour (st.line);
            g.strokePath (path, juce::PathStrokeType (1.2f));
        }
        path.lineTo (graph.getRight(), graph.getBottom());
        path.lineTo (graph.getX(), graph.getBottom());
        path.closeSubPath();
        g.setColour (st.fill.withMultipliedAlpha (maskImage.isValid() ? 0.6f : 1.0f));   // the colour bands stay clean
        g.fillPath (path);
    }
}

// A line of text on top of the graph, in a box of its own so that no curve runs through it.
void EqPlot::drawNote (juce::Graphics& g, const juce::String& text, float y, float size)
{
    const auto& p = pal();
    g.setFont (uiFont (size, true));
    const auto box = graph.withHeight (size * 2.2f).withY (y).withSizeKeepingCentre (textWidth (g.getCurrentFont(), text) + size * 2.0f, size * 2.2f);
    g.setColour (p.readoutBg.withAlpha (1.0f));
    g.fillRoundedRectangle (box, 4.0f);
    g.setColour (p.line);
    g.drawRoundedRectangle (box, 4.0f, 1.0f);
    g.setColour (p.text);
    drawLine (g, text, box, juce::Justification::centred);
}

void EqPlot::drawMasking (juce::Graphics& g)
{
    maskNote = {};
    if (! maskShown())
        return;
    const auto& p = pal();
    if (! maskValid)
    {
        maskNote = juce::roundToInt (plainValue (pMaskRef)) == 1
                       ? ko (u8"사이드체인 입력이 연결되지 않았습니다 — DAW에서 이 플러그인의 Sidechain에 비교할 트랙을 보내세요")
                       : ko (u8"Reference를 고르세요 — 비교할 트랙에도 이 플러그인을 꽂으면 목록에 나옵니다");
        return;
    }

    // full-height colour bands: the colour of a column says how much masking there is at that frequency
    if (maskImage.isValid())
    {
        // one filled column per pixel (stretching the one-pixel row as an image would blur it away)
        const juce::Image::BitmapData px (maskImage, juce::Image::BitmapData::readOnly);
        const int x0 = juce::roundToInt (graph.getX()), y0 = juce::roundToInt (graph.getY()), h = juce::roundToInt (graph.getHeight());
        for (int x = 0; x < maskImage.getWidth(); ++x)
        {
            const auto c = px.getPixelColour (x, 0);
            if (c.getAlpha() == 0)
                continue;
            g.setColour (c);
            g.fillRect (x0 + x, y0, 1, h);
        }
    }

    // the reference track's spectrum (see buildRefCurve), with a halo so it reads on top of the colour bands
    if ((int) refCurve.size() == nPts)
    {
        juce::Path path;
        bool open = false;
        for (int i = 0; i < nPts; ++i)
        {
            if (refCurve[(size_t) i] < kAnBottom - 2.0f)     // below the scale: the line ends at the bottom edge
            {
                open = false;
                continue;
            }
            const float x = graph.getX() + (float) i * 2.0f, y = analyzerY (refCurve[(size_t) i]);
            if (! open) { path.startNewSubPath (x, y); open = true; }
            else        path.lineTo (x, y);
        }
        g.setColour ((p.light ? juce::Colours::white : juce::Colours::black).withAlpha (0.55f));
        g.strokePath (path, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (p.maskLine);
        g.strokePath (path, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

// The reference track's spectrum as one smooth curve on the analyzer scale: its band levels (spread over each
// band's width, so they compare with analyzer bins) read between the band centres and smoothed along frequency
// with a Gaussian a sixth of an octave wide. No plateaus, steps or vertical jumps: a band-limited signal falls
// away steeply but round.
void EqPlot::buildRefCurve()
{
    refCurve.clear();
    if (! maskShown() || ! maskValid || nPts < 2)
        return;
    const float anBin = (float) axisSr / (float) (1 << juce::jmax (10, fftOrder));
    const float floorDb = kAnBottom - 12.0f;
    float dens[kMaskBands];
    for (int b = 0; b < kMaskBands; ++b)
    {
        const float width = (float) (maskBandEdgeHz (b + 1) - maskBandEdgeHz (b));
        dens[b] = juce::jmax (floorDb, refDb[b] + 10.0f * std::log10 (juce::jmin (1.0f, anBin / width)));
    }
    refWork.resize ((size_t) nPts);
    for (int i = 0; i < nPts; ++i)
    {
        // straight lines between the band centres; the smoothing below rounds them
        const float pos = juce::jlimit (0.0f, (float) (kMaskBands - 1), ((float) hzToBark (ptFreq[(size_t) i]) + 0.2f) * 3.0f - 0.5f);
        const int k = juce::jmin (kMaskBands - 2, (int) pos);
        refWork[(size_t) i] = dens[k] + (dens[k + 1] - dens[k]) * (pos - (float) k);
    }
    const float sigma = juce::jmax (2.0f, (float) (nPts - 1) / (6.0f * std::log2 (kMaxHz / kMinHz)));   // points per sixth of an octave
    const int radius = juce::roundToInt (3.0f * sigma);
    refCurve.resize ((size_t) nPts);
    for (int i = 0; i < nPts; ++i)
    {
        float sum = 0.0f, wsum = 0.0f;
        for (int d = -radius; d <= radius; ++d)
        {
            const float w = std::exp (-0.5f * (float) (d * d) / (sigma * sigma));
            sum += w * refWork[(size_t) juce::jlimit (0, nPts - 1, i + d)];
            wsum += w;
        }
        refCurve[(size_t) i] = sum / wsum;
    }
}

// A value given per analysis band, read at any frequency: smooth between the band centres, so no band edge shows.
float EqPlot::bandValueAt (const float* bands, float hz) noexcept
{
    const float pos = juce::jlimit (0.0f, (float) (kMaskBands - 1), ((float) hzToBark (hz) + 0.2f) * 3.0f - 0.5f);
    const int i = juce::jmin (kMaskBands - 2, (int) pos);
    const float t = pos - (float) i, w = t * t * (3.0f - 2.0f * t);
    return bands[i] + (bands[i + 1] - bands[i]) * w;
}

juce::Colour EqPlot::maskColour (float v, bool light) noexcept
{
    // nothing -> indigo -> magenta -> pink / red, more opaque as it grows
    struct Stop { float at; juce::uint8 r, g, b; float alpha; };
    // kept light: even the strongest masking is about half transparent, and the hot end is toned down
    static const Stop dark[]  = { { 0.0f, 36, 16, 84, 0.0f }, { 0.15f, 62, 40, 122, 0.22f }, { 0.4f, 122, 52, 146, 0.36f },
                                  { 0.7f, 190, 82, 128, 0.46f }, { 1.0f, 232, 128, 140, 0.52f } };
    static const Stop sakura[] = { { 0.0f, 170, 146, 228, 0.0f }, { 0.15f, 170, 146, 228, 0.20f }, { 0.4f, 186, 106, 200, 0.32f },
                                   { 0.7f, 214, 92, 144, 0.42f }, { 1.0f, 226, 84, 108, 0.50f } };
    const Stop* st = light ? sakura : dark;
    v = juce::jlimit (0.0f, 1.0f, v);
    int k = 0;
    while (k < 3 && v > st[k + 1].at) ++k;
    const float t = (v - st[k].at) / (st[k + 1].at - st[k].at);
    auto mix = [t] (float a, float b) { return a + (b - a) * t; };
    return juce::Colour::fromFloatRGBA (mix (st[k].r, st[k + 1].r) / 255.0f, mix (st[k].g, st[k + 1].g) / 255.0f,
                                        mix (st[k].b, st[k + 1].b) / 255.0f, mix (st[k].alpha, st[k + 1].alpha));
}

// One pixel row, one column per pixel of the graph; painting fills each column over the graph's whole height.
//   post EQ masking          the colour ramp
//   what the EQ took away    (pre above post) a pale, grey-violet band
//   Both                     the average as the ramp, what happens right now lifted towards white
// The columns follow this track's own spectrum inside each band (peaks brighter, gaps dimmer), which is where
// the thin lines at low frequencies come from; nothing is drawn that is not in the data.
void EqPlot::buildMaskImage()
{
    const int w = juce::jmax (1, juce::roundToInt (graph.getWidth()));
    colPost.assign ((size_t) w, 0.0f);
    colPre.assign ((size_t) w, 0.0f);
    if (! maskShown() || ! maskValid)
    {
        maskImage = {};
        return;
    }
    if (maskImage.getWidth() != w)
        maskImage = juce::Image (juce::Image::ARGB, w, 1, true);
    const bool light = pal().light;
    const int type = juce::roundToInt (plainValue (pMaskType));
    const float* post = type == 0 ? maskRt[1] : maskHist[1];
    const float* pre = type == 0 ? maskRt[0] : maskHist[0];
    const bool haveFine = (int) maskDetail.size() == w;
    const auto pale = light ? juce::Colour (150, 140, 172) : juce::Colour (128, 122, 158);

    juce::Image::BitmapData px (maskImage, juce::Image::BitmapData::writeOnly);
    for (int x = 0; x < w; ++x)
    {
        const float hz = freqForX (graph.getX() + (float) x + 0.5f);
        const float vPost = bandValueAt (post, hz), vPre = bandValueAt (pre, hz);
        colPost[(size_t) x] = vPost;
        colPre[(size_t) x] = vPre;
        // peaks of the spectrum up to 1.5 x, gaps down to 0.5 x, with soft shoulders (no flat tops, no hard edges)
        const float fine = haveFine ? (1.0f + 0.5f * std::tanh (maskDetail[(size_t) x] / 6.0f)) / 1.25f : 1.0f;
        const float a = juce::jlimit (0.0f, 1.0f, vPost * fine), b = juce::jlimit (0.0f, 1.0f, vPre * fine);

        auto c = juce::Colours::transparentBlack;
        if (b > a + 0.01f)
            c = pale.withAlpha ((light ? 0.30f : 0.34f) * juce::jmin (1.0f, b * 1.4f) * juce::jmin (1.0f, (b - a) * 4.0f));
        c = c.overlaidWith (maskColour (a, light));
        if (type == 2)
        {
            const float now = juce::jlimit (0.0f, 1.0f, bandValueAt (maskRt[1], hz) * fine);
            if (now > a)
                c = c.overlaidWith (juce::Colours::white.withAlpha (juce::jmin (0.25f, (now - a) * 0.5f)));
        }
        px.setPixelColour (x, 0, c);
    }
}

void EqPlot::strokeCurve (juce::Graphics& g, const std::vector<float>& db, juce::Colour colour, float thickness,
                          const std::vector<float>* other, bool wantSame, bool dashed)
{
    if ((int) db.size() != nPts)
        return;
    juce::Path path;
    bool open = false;
    for (int i = 0; i < nPts; ++i)
    {
        bool draw = true;
        if (other != nullptr)
        {
            // a point belongs to the "same" run when it and a neighbour agree, so the runs meet without gaps
            auto same = [&] (int k) { return k >= 0 && k < nPts && std::abs (db[(size_t) k] - (*other)[(size_t) k]) < 0.05f; };
            const bool here = same (i);
            draw = wantSame ? (here || (same (i - 1) && same (i + 1))) : (! here || ! same (i - 1) || ! same (i + 1));
        }
        if (! draw)
        {
            open = false;
            continue;
        }
        const float x = graph.getX() + (float) i * 2.0f;
        const float y = juce::jlimit (graph.getY() - 40.0f, graph.getBottom() + 40.0f, yForGain (db[(size_t) i]));
        if (! open) { path.startNewSubPath (x, y); open = true; }
        else        path.lineTo (x, y);
    }
    juce::PathStrokeType stroke (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    if (! dashed)
    {
        // a thin halo of the background's kind lifts every curve off the spectrum, and off the masking colours
        g.setColour ((pal().light ? juce::Colours::white : juce::Colours::black).withMultipliedAlpha (colour.getFloatAlpha() * (thickness > 2.5f ? 0.6f : 0.4f)));
        g.strokePath (path, juce::PathStrokeType (thickness + 2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.setColour (colour);
    if (dashed)
    {
        const float dashes[] = { 6.0f, 4.0f };
        juce::Path d;
        stroke.createDashedStroke (d, path, dashes, 2);
        g.fillPath (d);
    }
    else
        g.strokePath (path, stroke);
}

void EqPlot::drawCurves (juce::Graphics& g)
{
    const auto& p = pal();
    const int sel = proc.uiCurveGroup;
    const bool selecting = groupBar.isVisible() && sel != 5;
    auto alphaFor = [&] (int grp) { return selecting && sel != grp ? 0.22f : 1.0f; };

    // the band under the mouse / being dragged: its own contribution, shaded
    const int hb = drag.band >= 0 ? drag.band : hoverBand;
    if (hb >= 0 && refs[hb].isOn())
    {
        for (int s = 0; s < 2; ++s)
        {
            const auto& db = cache[hb][s].db;
            if ((int) db.size() != nPts)
                continue;
            juce::Path area;
            const float y0 = yForGain (0.0f);
            area.startNewSubPath (graph.getX(), y0);
            for (int i = 0; i < nPts; ++i)
                area.lineTo (graph.getX() + (float) i * 2.0f, juce::jlimit (graph.getY(), graph.getBottom(), yForGain (db[(size_t) i])));
            area.lineTo (graph.getRight(), y0);
            area.closeSubPath();
            g.setColour ((s == kT ? p.transient : p.tonal).withAlpha (0.13f));
            g.fillPath (area);
        }
    }

    // assigned groups: Mid, Side, Left, Right in their own colours (Transient solid, Tonal dashed where it differs)
    const int colourIdx[5] = { -1, 2, 3, 0, 1 };
    for (int grp = 1; grp < 5; ++grp)
    {
        if (! groupUsed[grp])
            continue;
        const auto c = p.assign[colourIdx[grp]].withMultipliedAlpha (alphaFor (grp));
        strokeCurve (g, total[grp][kT], c, 2.0f, nullptr, false);
        strokeCurve (g, total[grp][kN], c, 2.0f, &total[grp][kT], false, true);
    }

    // main: one curve where Transient and Tonal agree, green and blue where they differ
    const float a = alphaFor (0);
    if (dynShown)
    {
        strokeCurve (g, dynTotal[kN], p.tonal.withMultipliedAlpha (a), 2.0f, nullptr, false);
        strokeCurve (g, dynTotal[kT], p.transient.withMultipliedAlpha (a), 2.0f, nullptr, false);
    }
    strokeCurve (g, total[0][kN], p.tonal.withMultipliedAlpha (a), 3.0f, &total[0][kT], false);
    strokeCurve (g, total[0][kT], p.transient.withMultipliedAlpha (a), 3.0f, &total[0][kN], false);
    strokeCurve (g, total[0][kT], p.both.withMultipliedAlpha (a), 3.0f, &total[0][kN], true);
}

juce::Point<float> EqPlot::handlePos (int band, int s) const
{
    const auto& r = refs[band];
    // at the edge the whole handle stays in sight, its number too
    const auto room = graph.reduced (handleR() + (simple ? 6.0f : 2.0f));
    auto pt = room.getConstrainedPoint ({ xForFreq (plainValue (r.freq[s])), yForGain (r.gain (s)) });
    if (groupBar.isVisible() && pt.x < (float) groupBar.getRight() + handleR())      // nor does it hide behind those buttons
        pt.y = juce::jmin (pt.y, (float) groupBar.getY() - handleR() - 2.0f);
    return pt;
}

juce::Point<float> EqPlot::tabPos (int band, int s) const
{
    auto pt = handlePos (band, kT);
    // near the top / bottom edge the tabs sit beside the handle instead of above / below it
    const float away = tabOffset();
    const bool sideways = pt.y - away < graph.getY() + 3.0f || pt.y + away > graph.getBottom() - 3.0f;
    if (sideways)
        return { pt.x + (s == kT ? -away : away), pt.y };
    return { pt.x, pt.y + (s == kT ? -away : away) };
}

juce::Point<float> EqPlot::rangeHandlePos (int band, int s) const
{
    const auto& r = refs[band];
    const auto h = handlePos (band, s);
    const float y = juce::jlimit (graph.getY() + 4.0f, graph.getBottom() - 4.0f, yForGain (r.gain (s) + plainValue (r.r[s])));
    const float near = juce::jmax (0.0f, 1.0f - std::abs (y - h.y) / (2.2f * handleR()));
    return { h.x + (s == kT ? -1.0f : 1.0f) * 2.0f * handleR() * near, y };     // steps aside while it would sit on the gain handle
}

void EqPlot::drawHandles (juce::Graphics& g)
{
    const auto& p = pal();
    const int sel = proc.uiCurveGroup;
    const bool selecting = groupBar.isVisible() && sel != 5;
    g.setFont (uiFont (simple ? 14.0f : 12.5f, true));
    const float handle = handleR(), k = handle / 10.0f;

    auto circle = [&] (juce::Point<float> c, float rad, juce::Colour fill, const juce::String& label, bool hot, bool ring)
    {
        if (ring)       // the band whose settings are shown under the graph
        {
            g.setColour (p.bg);
            g.fillEllipse (juce::Rectangle<float> (2.0f * rad + 12.0f, 2.0f * rad + 12.0f).withCentre (c));
            g.setColour (p.title);
            g.drawEllipse (juce::Rectangle<float> (2.0f * rad + 8.0f, 2.0f * rad + 8.0f).withCentre (c), 3.0f);
        }
        else if (hot)
        {
            g.setColour (fill.withAlpha (0.25f));
            g.fillEllipse (c.x - rad - 4.0f, c.y - rad - 4.0f, (rad + 4.0f) * 2.0f, (rad + 4.0f) * 2.0f);
        }
        g.setColour (fill);
        g.fillEllipse (c.x - rad, c.y - rad, rad * 2.0f, rad * 2.0f);
        g.setColour (p.light ? juce::Colours::white : p.bg);
        g.drawEllipse (c.x - rad, c.y - rad, rad * 2.0f, rad * 2.0f, 1.3f);
        if (label.isNotEmpty())
        {
            const auto shown = p.bg.overlaidWith (fill);
            g.setColour (fill.isOpaque() ? inkOn (shown) : faded (inkOn (shown), shown));
            drawLine (g, label, juce::Rectangle<float> (c.x - 14.0f, c.y - 9.0f, 28.0f, 18.0f), juce::Justification::centred);
        }
    };
    auto tab = [&] (juce::Point<float> c, juce::Point<float> from, juce::Colour col, bool hot)
    {
        // a small arrow head pointing away from the handle
        const auto dir = (c - from) / juce::jmax (1.0f, c.getDistanceFrom (from));
        const juce::Point<float> nrm (-dir.y, dir.x);
        juce::Path t;
        const float len = k * (hot ? 7.5f : 6.0f), w = k * (hot ? 7.0f : 5.5f);
        t.addTriangle (c + dir * len * 0.6f, c - dir * len * 0.5f + nrm * w, c - dir * len * 0.5f - nrm * w);
        g.setColour (col);
        g.fillPath (t);
        g.setColour (p.light ? juce::Colours::white : p.bg);
        g.strokePath (t, juce::PathStrokeType (1.0f));
    };
    auto rangeHandle = [&] (juce::Point<float> c, juce::Colour col, bool up, bool hot)
    {
        const float rad = hot ? rangeR() + 1.5f : rangeR();
        g.setColour (p.light ? juce::Colours::white : p.bg);
        g.fillEllipse (c.x - rad, c.y - rad, rad * 2.0f, rad * 2.0f);
        g.setColour (col);
        g.drawEllipse (c.x - rad, c.y - rad, rad * 2.0f, rad * 2.0f, 1.6f);
        juce::Path a;
        const float h = 3.2f * k;
        if (up) a.addTriangle (c.x - h, c.y + h * 0.6f, c.x + h, c.y + h * 0.6f, c.x, c.y - h);
        else    a.addTriangle (c.x - h, c.y - h * 0.6f, c.x + h, c.y - h * 0.6f, c.x, c.y + h);
        g.fillPath (a);
    };

    for (int i = 0; i < kNumBands; ++i)
    {
        const int b = simple ? (chosen + 1 + i) % kNumBands : i;      // (the chosen one last: on top)
        const auto& r = refs[b];
        if (! r.isOn())
            continue;
        const bool ring = simple && b == chosen;
        const float alpha = selecting && sel != groupOf (b) ? 0.3f : 1.0f;
        const bool hot = b == hoverBand || b == drag.band;
        const auto label = bandLabel (b);
        const auto hT = handlePos (b, kT), hN = handlePos (b, kN);
        const bool split = r.isSplit();

        // dynamics range handles (under the gain handles)
        const bool dT = r.dynFor (kT), dN = r.dynFor (kN);
        if (dT || dN)
        {
            const auto rT = rangeHandlePos (b, kT), rN = rangeHandlePos (b, kN);
            const float vT = plainValue (r.r[kT]), vN = plainValue (r.r[kN]);
            const bool together = dT && dN && ! split && std::abs (vT - vN) < 0.05f;
            if (together)
            {
                const juce::Point<float> c ((rT.x + rN.x) * 0.5f, rT.y);
                g.setColour (p.both.withAlpha (0.5f * alpha));
                g.drawLine (hT.x, hT.y, c.x, c.y, 1.0f);
                rangeHandle (c, p.both.withMultipliedAlpha (alpha), vT >= 0.0f, hot && (hoverPart == PartRangeT || hoverPart == PartRangeN));
            }
            else
            {
                if (dN)
                {
                    g.setColour (p.tonal.withAlpha (0.5f * alpha));
                    g.drawLine (hN.x, hN.y, rN.x, rN.y, 1.0f);
                    rangeHandle (rN, p.tonal.withMultipliedAlpha (alpha), vN >= 0.0f, hot && hoverPart == PartRangeN);
                }
                if (dT)
                {
                    g.setColour (p.transient.withAlpha (0.5f * alpha));
                    g.drawLine (hT.x, hT.y, rT.x, rT.y, 1.0f);
                    rangeHandle (rT, p.transient.withMultipliedAlpha (alpha), vT >= 0.0f, hot && hoverPart == PartRangeT);
                }
            }
        }

        if (split)
        {
            g.setColour (p.textDim.withAlpha (0.5f * alpha));
            g.drawLine (hT.x, hT.y, hN.x, hN.y, 1.0f);
            // (close together the one in front would cut the other one's number in half)
            const bool apart = hN.getDistanceFrom (hT) > handle + (ring ? 7.0f : 2.0f) + (isNumbered (b) ? 6.0f : 10.0f);
            circle (hN, handle, p.tonal.withMultipliedAlpha (alpha), apart ? label : juce::String(), hot && hoverPart == PartN, ring);
            circle (hT, handle, p.transient.withMultipliedAlpha (alpha), label, hot && hoverPart == PartT, ring);
        }
        else
        {
            circle (hT, handle, p.both.withMultipliedAlpha (alpha), label, hot && (hoverPart == PartBoth || hoverPart == PartArea), ring);
            if (r.hasGain() || ! isNumbered (b))
            {
                tab (tabPos (b, kT), hT, p.transient.withMultipliedAlpha (alpha), hot && hoverPart == PartTabT);
                tab (tabPos (b, kN), hT, p.tonal.withMultipliedAlpha (alpha), hot && hoverPart == PartTabN);
            }
        }
    }

    // readout for the band in hand
    const int rb = drag.band >= 0 ? drag.band : hoverBand;
    if (rb >= 0 && refs[rb].isOn())
    {
        const auto& r = refs[rb];
        juce::String t = bandLabel (rb) + "   ";
        if (isNumbered (rb))
        {
            t << formatHz (plainValue (r.freq[0]));
            if (r.hasGain())
                t << "   T " << juce::String (plainValue (r.g[0]), 1) << "   Tn " << juce::String (plainValue (r.g[1]), 1) << " dB";
        }
        else
            t << "T " << formatHz (plainValue (r.freq[0])) << "   Tn " << formatHz (plainValue (r.freq[1]));
        t << "   Q " << juce::String (plainValue (r.q[0]), 2);
        if (std::abs (plainValue (r.q[0]) - plainValue (r.q[1])) > 0.005f)
            t << " / " << juce::String (plainValue (r.q[1]), 2);
        g.setFont (uiFont (simple ? 15.0f : kTextEm, true));
        const float w = textWidth (g.getCurrentFont(), t) + 18.0f;
        juce::Rectangle<float> box (graph.getRight() - w - 6.0f, graph.getY() + 6.0f, w, simple ? 30.0f : 26.0f);
        const auto keepOff = box.expanded (2.0f * handle);
        if (keepOff.contains (handlePos (rb, kT)) || keepOff.contains (handlePos (rb, kN)))
            box.setX (graph.getX() + 6.0f);                // not over what is in hand
        g.setColour (p.readoutBg.withAlpha (1.0f));
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (p.line);
        g.drawRoundedRectangle (box, 3.0f, 1.0f);
        g.setColour (p.text);
        drawLine (g, t, box, juce::Justification::centred);
    }
}

void EqPlot::paint (juce::Graphics& g)
{
    if (nPts == 0)
        updateCurves();
    drawGrid (g);
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (graph.toNearestInt());
        drawAnalyzer (g);
        drawMasking (g);
        drawCurves (g);
        drawHandles (g);
        if (maskNote.isNotEmpty())
            drawNote (g, maskNote, graph.getY() + 6.0f, kTextEm);
        if (simple && std::none_of (std::begin (refs), std::end (refs), [] (const BandRefs& r) { return r.isOn(); }))
            drawNote (g, ko (u8"그래프를 클릭하면 그 자리에 밴드가 생깁니다"), graph.getY() + graph.getHeight() * 0.22f, 16.0f);
    }
    if (maskShown())
    {
        const auto& p = pal();
        g.setColour (p.bar);
        g.fillRect (maskStrip.getBounds());
        g.setColour (p.line);
        g.drawHorizontalLine (maskStrip.getBottom() - 1, 0.0f, (float) getWidth());
    }
}

//==============================================================================
EqPlot::Part EqPlot::hitTest (juce::Point<float> pt, int& band) const
{
    band = -1;
    // nearest first; range handles and tabs win over the gain handle they overlap
    float best = 1.0e9f;
    Part part = PartNone;
    auto consider = [&] (juce::Point<float> c, float rad, Part what, int b, float bias)
    {
        const float d = pt.getDistanceFrom (c);
        if (d <= rad && d + bias < best)
        {
            best = d + bias;
            part = what;
            band = b;
        }
    };
    for (int b = 0; b < kNumBands; ++b)
    {
        const auto& r = refs[b];
        if (! r.isOn())
            continue;
        const bool split = r.isSplit();
        if (r.dynFor (kT)) consider (rangeHandlePos (b, kT), rangeR() + 3.0f, PartRangeT, b, -4.0f);
        if (r.dynFor (kN)) consider (rangeHandlePos (b, kN), rangeR() + 3.0f, PartRangeN, b, -4.0f);
        if (split)
        {
            consider (handlePos (b, kT), handleR() + 2.0f, PartT, b, 0.0f);
            consider (handlePos (b, kN), handleR() + 2.0f, PartN, b, 0.0f);
        }
        else
        {
            if (r.hasGain() || ! isNumbered (b))
            {
                consider (tabPos (b, kT), 0.8f * handleR(), PartTabT, b, -2.0f);
                consider (tabPos (b, kN), 0.8f * handleR(), PartTabN, b, -2.0f);
            }
            consider (handlePos (b, kT), handleR() + 2.0f, PartBoth, b, 0.0f);
        }
    }
    if (part != PartNone)
        return part;

    // the shaded area between a band's own curve and the 0 dB line
    if (graph.contains (pt) && nPts > 1)
    {
        const int i = juce::jlimit (0, nPts - 1, juce::roundToInt ((pt.x - graph.getX()) / 2.0f));
        const float y0 = yForGain (0.0f);
        float bestDev = 0.0f;
        for (int b = 0; b < kNumBands; ++b)
        {
            if (! refs[b].isOn())
                continue;
            for (int s = 0; s < 2; ++s)
            {
                const auto& db = cache[b][s].db;
                if ((int) db.size() != nPts)
                    continue;
                const float y = yForGain (db[(size_t) i]);
                const float lo = juce::jmin (y, y0) - 5.0f, hi = juce::jmax (y, y0) + 5.0f;
                const float dev = std::abs (y - y0);
                if (dev > 6.0f && pt.y >= lo && pt.y <= hi && dev > bestDev)
                {
                    bestDev = dev;
                    band = b;
                }
            }
        }
        if (band >= 0)
            return PartArea;
    }
    return PartNone;
}

// Sets a parameter during a drag. Its gesture opens when the drag first changes it: a parameter the drag does not move
// must not look touched to a host that is writing automation.
void EqPlot::dragSet (juce::RangedAudioParameter* p, float v)
{
    if (p == nullptr)
        return;
    const float n = p->convertTo0to1 (v);
    if (std::find (dragOpen.begin(), dragOpen.end(), p) == dragOpen.end())
    {
        if (std::abs (n - p->getValue()) < 1.0e-5f)
            return;
        p->beginChangeGesture();
        dragOpen.push_back (p);
    }
    p->setValueNotifyingHost (n);
}

void EqPlot::setBandOn (int band, bool on)
{
    setPlainGesture (refs[band].on, on ? 1.0f : 0.0f);
}

// Shift changes the Q, except on the handle of a Range, which has none: there it goes in fine steps, as Ctrl does.
bool EqPlot::isQDrag (Part part, const juce::ModifierKeys& mods) noexcept
{
    return mods.isShiftDown() && part != PartRangeT && part != PartRangeN;
}
bool EqPlot::isFineOn (Part part, const juce::ModifierKeys& mods) noexcept
{
    return ! mods.isAltDown() && (mods.isCommandDown() || (mods.isShiftDown() && ! isQDrag (part, mods)));
}

void EqPlot::beginDrag (Part part, int band, juce::Point<float> at, const juce::ModifierKeys& mods)
{
    drag = {};
    drag.part = part;
    drag.band = band;
    drag.start = drag.last = at;
    drag.fine = isFineOn (part, mods);
    drag.shift = isQDrag (part, mods);
    choose (band);
    readDragStart();
    if (mods.isCommandDown() && mods.isAltDown())
    {
        // solo while the mouse is down
        drag.soloing = true;
        drag.soloBefore = proc.soloBand.load();
        drag.soloSrcBefore = proc.soloBandSrc.load();
        proc.soloBandSrc.store (part == PartT || part == PartTabT || part == PartRangeT ? (int) TriTransient
                                : part == PartN || part == PartTabN || part == PartRangeN ? (int) TriTonal : (int) TriBoth);
        proc.soloBand.store (band);
    }
}

void EqPlot::readDragStart()
{
    const auto& r = refs[drag.band];
    for (int s = 0; s < 2; ++s)
    {
        drag.f0[s] = plainValue (r.freq[s]);
        drag.g0[s] = r.g[s] != nullptr ? plainValue (r.g[s]) : 0.0f;
        drag.q0[s] = plainValue (r.q[s]);
        drag.r0[s] = r.r[s] != nullptr ? plainValue (r.r[s]) : 0.0f;
    }
}

void EqPlot::endDrag()
{
    if (drag.band < 0)
        return;
    for (auto* p : dragOpen)
        p->endChangeGesture();
    dragOpen.clear();
    if (drag.soloing)
    {
        proc.soloBandSrc.store (drag.soloSrcBefore);
        proc.soloBand.store (drag.soloBefore);
    }
    drag = {};
}

void EqPlot::mouseMove (const juce::MouseEvent& e)
{
    lastMouse = e.position;
    int b = -1;
    const auto part = hitTest (e.position, b);
    if (b != hoverBand || part != hoverPart)
    {
        hoverBand = b;
        hoverPart = part;
        repaint();
    }
}

void EqPlot::mouseExit (const juce::MouseEvent&)
{
    hoverBand = -1;
    hoverPart = PartNone;
    repaint();
}

void EqPlot::mouseDown (const juce::MouseEvent& e)
{
    ValueField::clickedOn (this);      // what was being typed: before this click's own step, gestures and start values
    lastMouse = e.position;
    int band = -1;
    auto part = hitTest (e.position, band);
    hoverBand = band;
    hoverPart = part;

    if (e.mods.isPopupMenu())
    {
        if (band >= 0)
        {
            choose (band);
            juce::Component::SafePointer<EqPlot> safe (this);
            showMenu (createBandMenu (band), *this, [safe, band] (int r) { if (safe != nullptr) safe->bandMenuChosen (band, r); }, true);
        }
        return;
    }
    if (otherButton (e.mods))
        return;
    proc.beginUserActionEarly();       // a click here can switch a band on or off right away
    if (band >= 0 && e.mods.isAltDown() && ! e.mods.isCommandDown())
    {
        setBandOn (band, false);
        hoverBand = -1;
        hoverPart = PartNone;
        repaint();
        return;
    }
    if (band < 0)
    {
        // empty spot: switch the next unused band on right here. In the Simple view the one that is chosen, if it is off;
        // then those that are a Peak to begin with, which move what is under the mouse and not everything beside it.
        if (! graph.contains (e.position) || e.mods.isAltDown())
            return;
        if (simple && isNumbered (chosen) && ! refs[chosen].isOn())
            band = chosen;
        for (int i = 0; i < 6 && band < 0; ++i)
        {
            const int b = 1 + (simple ? (i + 1) % 6 : i);
            if (! refs[b].isOn())
                band = b;
        }
        if (band < 0)
            return;
        const auto& r = refs[band];
        setPlainGesture (r.freq[0], freqForX (e.position.x));
        if (r.hasGain())
        {
            const float gdb = juce::jlimit (-30.0f, 30.0f, gainForY (e.position.y));
            setPlainGesture (r.g[0], gdb);
            setPlainGesture (r.g[1], gdb);
        }
        setBandOn (band, true);
        part = PartBoth;
        hoverBand = band;
        hoverPart = part;
    }
    beginDrag (part, band, e.position, e.mods);
    repaint();
}

void EqPlot::mouseDrag (const juce::MouseEvent& e)
{
    lastMouse = e.position;
    if (drag.band < 0)
        return;
    const auto& r = refs[drag.band];
    // The values go by the distance from the start of the drag. Ctrl changes how far that takes them and Shift what is
    // moved: when one of them is pressed or let go on the way, the drag starts anew from there. Otherwise the whole way
    // so far would be taken with the new meaning, and the value would jump.
    const bool fine = isFineOn (drag.part, e.mods), shift = isQDrag (drag.part, e.mods);
    if (fine != drag.fine || shift != drag.shift)
    {
        drag.fine = fine;
        drag.shift = shift;
        drag.start = drag.last;
        readDragStart();
    }
    drag.last = e.position;
    const float k = fine ? 0.2f : 1.0f;
    const float dx = (e.position.x - drag.start.x) * k, dy = (e.position.y - drag.start.y) * k;
    const float dDb = -dy / (graph.getHeight() * 0.5f) * rangeDb();
    const float ratio = std::pow (kMaxHz / kMinHz, dx / juce::jmax (1.0f, graph.getWidth()));
    const bool numbered = isNumbered (drag.band);
    const Part part = drag.part;
    const bool single = part == PartT || part == PartN || part == PartTabT || part == PartTabN;
    const int stream = part == PartN || part == PartTabN || part == PartRangeN ? kN : kT;

    if (part == PartRangeT || part == PartRangeN)
    {
        // the two range handles move together while they sit on top of each other
        const bool together = r.dynFor (kT) && r.dynFor (kN) && ! r.isSplit() && std::abs (drag.r0[0] - drag.r0[1]) < 0.05f;
        if (together)
        {
            const float d = juce::jlimit (-30.0f - juce::jmin (drag.r0[0], drag.r0[1]), 30.0f - juce::jmax (drag.r0[0], drag.r0[1]), dDb);
            dragSet (r.r[0], drag.r0[0] + d);
            dragSet (r.r[1], drag.r0[1] + d);
        }
        else
            dragSet (r.r[stream], juce::jlimit (-30.0f, 30.0f, drag.r0[stream] + dDb));
        return;
    }

    if (shift)
    {
        // Shift: up / down changes Q, the frequency stays
        const float qr = std::pow (2.0f, -dy / 50.0f);
        if (single)
            dragSet (r.q[stream], juce::jlimit (0.1f, 20.0f, drag.q0[stream] * qr));
        else
            for (int s = 0; s < 2; ++s)
                dragSet (r.q[s], juce::jlimit (0.1f, 20.0f, drag.q0[s] * qr));
        return;
    }

    if (numbered)
    {
        dragSet (r.freq[0], juce::jlimit (kMinHz, kMaxHz, drag.f0[0] * ratio));
        if (r.hasGain())
        {
            if (single)
                dragSet (r.g[stream], juce::jlimit (-30.0f, 30.0f, drag.g0[stream] + dDb));
            else
            {
                const float d = juce::jlimit (-30.0f - juce::jmin (drag.g0[0], drag.g0[1]), 30.0f - juce::jmax (drag.g0[0], drag.g0[1]), dDb);
                dragSet (r.g[0], drag.g0[0] + d);
                dragSet (r.g[1], drag.g0[1] + d);
            }
        }
    }
    else
    {
        if (single)
            dragSet (r.freq[stream], juce::jlimit (kMinHz, kMaxHz, drag.f0[stream] * ratio));
        else
        {
            const float lo = juce::jmin (drag.f0[0], drag.f0[1]), hi = juce::jmax (drag.f0[0], drag.f0[1]);
            const float rr = juce::jlimit (kMinHz / lo, kMaxHz / hi, ratio);
            dragSet (r.freq[0], drag.f0[0] * rr);
            dragSet (r.freq[1], drag.f0[1] * rr);
        }
    }
}

void EqPlot::mouseUp (const juce::MouseEvent&)
{
    endDrag();
    repaint();
}

void EqPlot::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (otherButton (e.mods))
        return;
    int band = -1;
    const auto part = hitTest (e.position, band);
    if (band < 0 || (part != PartT && part != PartN))
        return;
    // the other handle snaps to the one that was double-clicked
    const auto& r = refs[band];
    const int from = part == PartT ? kT : kN, to = 1 - from;
    if (isNumbered (band))
        setPlainGesture (r.g[to], plainValue (r.g[from]));
    else
        setPlainGesture (r.freq[to], plainValue (r.freq[from]));
    setPlainGesture (r.q[to], plainValue (r.q[from]));
    repaint();
}

void EqPlot::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    int band = -1;
    const auto part = hitTest (e.position, band);
    if (band < 0)
        return;
    if (band != wheelBand)
        wheel = {};
    wheelBand = band;
    const int notches = wheel.take (e, w);
    if (notches == 0)
        return;
    const auto& r = refs[band];
    const float f = std::pow (1.15f, (float) notches * (isFine (e.mods) ? 0.15f : 1.0f));      // 15 % a notch
    wheelEdit (proc, wheel, [&]
    {
        for (int s = 0; s < 2; ++s)
            if (! (part == PartT && s == kN) && ! (part == PartN && s == kT))
                setPlainGesture (r.q[s], juce::jlimit (0.1f, 20.0f, plainValue (r.q[s]) * f));
    });
}

juce::PopupMenu EqPlot::createBandMenu (int band) const
{
    const auto& r = refs[band];
    juce::PopupMenu m;
    m.addSectionHeader ("Band " + bandLabel (band));
    if (isNumbered (band))
    {
        m.addItem (1, "Enable Dynamics", r.hasGain(), r.dynMode() != TriOff);
        m.addItem (2, "Convert to Dynamic Gain", r.hasGain());
        juce::PopupMenu types;
        for (int i = 0; i < kTypeNames.size(); ++i)
            types.addItem (10 + i, kTypeNames[i], true, r.typeIndex() == i);
        m.addSubMenu ("Type", types);
    }
    juce::PopupMenu slopes;
    for (int i = 0; i < kSlopeNames.size(); ++i)
        slopes.addItem (20 + i, kSlopeNames[i], true, r.slopeIndex() == i);
    m.addSubMenu ("Slope", slopes);
    m.addItem (30, "Join Transient and Tonal", r.isSplit());
    m.addItem (31, "Swap Transient and Tonal");
    m.addSeparator();
    m.addItem (40, "Band Off");
    m.addItem (41, "Reset Band");
    return m;
}

void EqPlot::bandMenuChosen (int band, int result)
{
    const auto& r = refs[band];
    if (result == 1)
    {
        setPlainGesture (r.dyn, r.dynMode() != TriOff ? (float) TriOff : (float) TriBoth);
        if (r.dynMode() != TriOff)
            for (int s = 0; s < 2; ++s)
                if (std::abs (plainValue (r.r[s])) < 0.05f)
                    setPlainGesture (r.r[s], -6.0f);     // somewhere visible to start from
    }
    else if (result == 2)
    {
        // the gain becomes the dynamics range, the static gain goes to 0
        for (int s = 0; s < 2; ++s)
        {
            setPlainGesture (r.r[s], plainValue (r.g[s]));
            setPlainGesture (r.g[s], 0.0f);
        }
        setPlainGesture (r.dyn, (float) TriBoth);
    }
    else if (result >= 10 && result < 16)
        setPlainGesture (r.type, (float) (result - 10));
    else if (result >= 20 && result < 25)
        setPlainGesture (r.slope, (float) (result - 20));
    else if (result == 30)
    {
        if (isNumbered (band)) setPlainGesture (r.g[1], plainValue (r.g[0]));
        else                   setPlainGesture (r.freq[1], plainValue (r.freq[0]));
        setPlainGesture (r.q[1], plainValue (r.q[0]));
    }
    else if (result == 31)
    {
        // what was set for Transient now applies to Tonal and the other way round
        auto swap = [] (juce::RangedAudioParameter* a, juce::RangedAudioParameter* b)
        {
            if (a == nullptr || b == nullptr || a == b)
                return;
            const float va = plainValue (a), vb = plainValue (b);
            setPlainGesture (a, vb);
            setPlainGesture (b, va);
        };
        auto par = [this, band] (const char* w) { return proc.apvts.getParameter (pid::band (band, w)); };
        swap (r.freq[0], r.freq[1]);                 // HP / LP: the two cutoffs (numbered bands share one)
        for (auto* w : { "g", "q", "r", "th", "ra", "at", "rl", "p" })
            swap (par ((juce::String (w) + "T").toRawUTF8()), par ((juce::String (w) + "N").toRawUTF8()));
        const int d = r.dynMode();
        if (d == TriTransient || d == TriTonal)
            setPlainGesture (r.dyn, d == TriTransient ? (float) TriTonal : (float) TriTransient);
        if (r.nsrc != nullptr)
        {
            const int n = juce::roundToInt (plainValue (r.nsrc));
            if (n != SrcBoth)
                setPlainGesture (r.nsrc, n == SrcTransient ? (float) SrcTonal : (float) SrcTransient);
        }
    }
    else if (result == 40)
        setBandOn (band, false);
    else if (result == 41)
    {
        const auto prefix = pid::band (band, "");
        for (auto* p : proc.getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
                if (rp->getParameterID().startsWith (prefix))
                    setPlainGesture (rp, rp->convertFrom0to1 (rp->getDefaultValue()));
    }
    repaint();
}

juce::String EqPlot::getHint() const
{
    if (simple)
        switch (hoverPart)
        {
            case PartBoth: return ko (u8"밴드 — 드래그: 주파수와 크기   휠: 폭(Q)   작은 화살표: 초록·파랑 따로   Alt+클릭: 끄기   우클릭: 메뉴");
            case PartTabT: return ko (u8"초록 화살표 — 끌면 Transient(순간적인 소리)만 따로 움직입니다");
            case PartTabN: return ko (u8"파랑 화살표 — 끌면 Tonal(지속되는 소리)만 따로 움직입니다");
            case PartT:    return ko (u8"초록 = Transient(순간적인 소리)   드래그: 이것만   더블클릭: 파랑을 여기로 합치기   휠: 폭(Q)");
            case PartN:    return ko (u8"파랑 = Tonal(지속되는 소리)   드래그: 이것만   더블클릭: 초록을 여기로 합치기   휠: 폭(Q)");
            case PartArea: return ko (u8"이 밴드가 바꾸는 부분 — 드래그: 통째로 옮기기   휠: 폭(Q)   Alt+클릭: 끄기");
            case PartNone: return ko (u8"빈 곳을 클릭하면 그 자리에 밴드가 생깁니다   위로 = 크게, 아래로 = 작게   초록 = Transient, 파랑 = Tonal");
            default:       break;
        }
    switch (hoverPart)
    {
        case PartBoth:
            return ko (u8"밴드 — 드래그: 주파수·게인  휠: Q  Ctrl: 정밀  Alt+클릭: 끄기  Ctrl+Alt+드래그: 솔로  우클릭: 메뉴 (맞바꾸기 등)");
        case PartTabT:
            return ko (u8"초록 탭 — 끌면 Transient만 따로 조절(핸들이 둘로 나뉨)");
        case PartTabN:
            return ko (u8"파랑 탭 — 끌면 Tonal만 따로 조절(핸들이 둘로 나뉨)");
        case PartT:
            return ko (u8"Transient 핸들(초록) — 드래그: Transient만   더블클릭: Tonal을 여기로 합치기   휠: Q   Alt+클릭: 끄기   우클릭: 메뉴");
        case PartN:
            return ko (u8"Tonal 핸들(파랑) — 드래그: Tonal만   더블클릭: Transient를 여기로 합치기   휠: Q   Alt+클릭: 끄기   우클릭: 메뉴");
        case PartRangeT:
        case PartRangeN:
            return ko (u8"다이내믹 Range 핸들 — 위로: 확장(+)  아래로: 압축(−). 가는 곡선이 지금 실제로 움직이는 양입니다");
        case PartArea:
            return ko (u8"밴드 영역 — 드래그: Transient·Tonal을 간격 그대로 함께 이동   Shift/휠: Q   Alt+클릭: 끄기   우클릭: 메뉴");
        case PartNone:
        default:
            return ko (u8"빈 곳 클릭: 그 자리에 밴드 켜기   초록 = Transient   파랑 = Tonal   같으면 한 색   핸들 우클릭: 다이내믹스·타입");
    }
}

float EqPlot::testTrace (int ring, float hz) const
{
    if ((int) trace[ring].size() != nPts || nPts == 0)
        return -200.0f;
    return trace[ring][(size_t) juce::jlimit (0, nPts - 1, juce::roundToInt ((xForFreq (hz) - graph.getX()) / 2.0f))];
}

float EqPlot::testCurveDb (int stream, float hz) const
{
    if ((int) total[0][stream].size() != nPts || nPts == 0)
        return 0.0f;
    return total[0][stream][(size_t) juce::jlimit (0, nPts - 1, juce::roundToInt ((xForFreq (hz) - graph.getX()) / 2.0f))];
}

} // namespace fx

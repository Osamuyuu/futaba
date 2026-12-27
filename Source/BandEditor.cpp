#include "BandEditor.h"

namespace fx
{

namespace
{
    constexpr float kTableEm = 13.0f;         // the values: two of them side by side in a column
    const juce::StringArray kTypeShort { "Lo Shelf|LoSh", "Peak", "Notch", "Hi Shelf|HiSh", "Tilt", "Bandpass|BPass|BP" };
    const juce::StringArray kSlopeShort { "6 dB", "12 dB|12", "24 dB|24", "36 dB|36", "48 dB|48" };
    const juce::StringArray kPanShort { "Pan L/R", "Width M/S", "Left", "Right", "Mid", "Side" };

    juce::Colour triColour (int tri)
    {
        const auto& p = pal();
        return tri == TriTransient ? p.transient : tri == TriTonal ? p.tonal : tri == TriBoth ? p.both : p.textDim;
    }
}

BandColumn::BandColumn (FxAudioProcessor& pr, int b)
    : band (b),
      slopeButton (pr.apvts, pid::band (b, "slope"), kSlopeShort),
      panMode (pr.apvts, pid::band (b, "pmode"), kPanShort),
      q (pr.apvts, pid::band (b, "qT"), pid::band (b, "qN")),
      pan (pr.apvts, pid::band (b, "pT"), pid::band (b, "pN")),
      proc (pr)
{
    refs.init (proc.apvts, b);
    auto& s = proc.apvts;
    const bool numbered = isNumbered (b);
    auto id = [b] (const char* w) { return pid::band (b, w); };

    activeButton.setButtonText (bandLabel (b));
    activeButton.onClick = [this] { setPlainGesture (refs.on, refs.isOn() ? 0.0f : 1.0f); };
    setHint (activeButton, ko (u8"밴드 켜기/끄기. 꺼진 밴드는 그래프에 보이지 않습니다 (그래프의 빈 곳을 클릭해도 켜집니다)"));
    addAndMakeVisible (activeButton);

    soloButton.setButtonText ("S");
    soloButton.onClick = [this]
    {
        juce::Component::SafePointer<BandColumn> safe (this);
        showMenu (createSoloMenu(), soloButton, [safe] (int r) { if (safe != nullptr) safe->soloMenuChosen (r); });
    };
    setHint (soloButton, ko (u8"Solo — 이 밴드 대역만 듣기: Transient / Both / Tonal 중 선택, 다시 눌러 Off"));
    addAndMakeVisible (soloButton);

    setHint (slopeButton, ko (u8"Slope — 필터 기울기 (dB/oct). Peak·Notch·Bandpass는 24 dB부터 단을 겹쳐 가파르게"));
    addAndMakeVisible (slopeButton);

    if (numbered)
    {
        typeButton = std::make_unique<ChoiceButton> (s, id ("type"), kTypeShort);
        setHint (*typeButton, ko (u8"Type — Low Shelf / Peak / Notch / High Shelf / Tilt Shelf / Bandpass"));
        addAndMakeVisible (*typeButton);

        dynButton.setButtonText ("D");
        dynButton.onClick = [this]
        {
            juce::Component::SafePointer<BandColumn> safe (this);
            showMenu (createDynMenu(), dynButton, [safe] (int r) { if (safe != nullptr) safe->dynMenuChosen (r); });
        };
        setHint (dynButton, ko (u8"Dynamics — 이 밴드를 다이내믹 밴드로: Transient / Both / Tonal 중 선택 (Range를 움직여도 켜집니다)"));
        addAndMakeVisible (dynButton);

        popoutButton.setButtonText (juce::String::fromUTF8 (u8"»"));
        popoutButton.onClick = [this] { if (onPopout) onPopout(); };
        setHint (popoutButton, ko (u8"다이내믹스 상세(Thresh / Ratio / Attack / Release / Key / Width) 펼치기·접기"));
        addAndMakeVisible (popoutButton);

        freqField = std::make_unique<ValueField> (s, id ("freq"));
        setHint (*freqField, ko (u8"Frequency — Transient·Tonal 공용. 드래그·휠: 조절   Ctrl: 정밀   더블클릭: 입력   Alt+클릭: 기본값"));
        addAndMakeVisible (*freqField);

        gain = std::make_unique<PairField> (s, id ("gT"), id ("gN"));
        range = std::make_unique<PairField> (s, id ("rT"), id ("rN"));
        thresh = std::make_unique<PairField> (s, id ("thT"), id ("thN"));
        ratio = std::make_unique<PairField> (s, id ("raT"), id ("raN"));
        attack = std::make_unique<PairField> (s, id ("atT"), id ("atN"));
        release = std::make_unique<PairField> (s, id ("rlT"), id ("rlN"));
        // moving Range off "-" switches the dynamics on
        range->onUserChange = [this]
        {
            if (refs.dynMode() == TriOff && (std::abs (plainValue (refs.r[0])) > 0.05f || std::abs (plainValue (refs.r[1])) > 0.05f))
                setPlainGesture (refs.dyn, (float) TriBoth);
        };
        notchSource = std::make_unique<ChoiceButton> (s, id ("nsrc"));
        notchSource->colourFor = [] (int i) { return tintText (i == 0 ? Tint::Transient : i == 2 ? Tint::Tonal : Tint::Neutral); };
        setHint (*notchSource, ko (u8"Notch Source — 노치를 Transient / Both / Tonal 중 어디에 걸지"));
        keyButton = std::make_unique<ChoiceButton> (s, id ("key"));
        widthButton = std::make_unique<ChoiceButton> (s, id ("kw"), juce::StringArray { "Band", "Full" });
        setHint (*keyButton, ko (u8"Key Source — Split: 각자 자기 신호 / All: 나누기 전 신호 / External: 사이드체인 입력"));
        setHint (*widthButton, ko (u8"Key Width — Band: 이 밴드 대역만 감지 / Full Spectrum: 전 대역 감지"));
        for (auto* c : std::initializer_list<juce::Component*> { gain.get(), range.get(), thresh.get(), ratio.get(), attack.get(), release.get(),
                                                                  notchSource.get(), keyButton.get(), widthButton.get() })
            addChildComponent (*c);
        for (auto* pf : { gain.get(), range.get(), thresh.get(), ratio.get(), attack.get(), release.get() })
            pf->setCompact (true);
        gain->describe (ko (u8"Gain (−30…+30 dB)"));
        range->describe (ko (u8"Range — 다이내믹 한도 (+확장 / −압축)"));
        thresh->describe (ko (u8"Thresh — 이 위에서 작동 (−90…0 dB)"));
        ratio->describe (ko (u8"Ratio — 1:1…20:1 (2:1 = 절반 / 두 배)"));
        attack->describe (ko (u8"Attack — 0.5…500 ms (맨 아래 = Auto)"));
        release->describe (ko (u8"Release — 5 ms…5 s (맨 아래 = Auto)"));
    }
    else
    {
        freqPair = std::make_unique<PairField> (s, id ("freq"), id ("freq2"));
        freqPair->setCompact (true);
        freqPair->describe (ko (u8"Cutoff — Transient·Tonal을 따로"));
        addAndMakeVisible (*freqPair);
    }
    q.setCompact (true);
    pan.setCompact (true);
    q.describe (ko (u8"Q — 클수록 좁게 (Shelf·HP·LP: 1.0 기본)"));
    pan.describe (ko (u8"Pan / Width — L: 왼쪽·Mid  R: 오른쪽·Side"));
    addAndMakeVisible (q);
    addChildComponent (pan);
    setHint (panMode, ko (u8"Pan Mode — Pan (L/R): 효과를 좌우로 / Width (M/S): 가운데·양옆으로 / Left·Right·Mid·Side: 그 채널에만"));
    panMode.onUserChange = [this] { if (onAssigned) onAssigned(); };
    addChildComponent (panMode);
    for (auto* c : { &slopeButton, &panMode, typeButton.get(), notchSource.get(), keyButton.get(), widthButton.get() })
        if (c != nullptr) c->setValueFont (kTableEm, false);
    if (freqField != nullptr) freqField->setFontHeight (kTableEm);
    for (auto* pf : { &q, &pan, freqPair.get(), gain.get(), range.get(), thresh.get(), ratio.get(), attack.get(), release.get() })
        if (pf != nullptr) pf->setFontHeight (kTableEm);
    setHint (dynMeterHint, ko (u8"Gain Change — 다이내믹스가 지금 움직인 양: 왼쪽 막대 Transient, 오른쪽 막대 Tonal (가운데 = 0, 끝 = ±30 dB)"));
    addChildComponent (dynMeterHint);
}

juce::PopupMenu BandColumn::createSoloMenu() const
{
    const bool mine = proc.soloBand.load() == band;
    const int src = proc.soloBandSrc.load();
    juce::PopupMenu m;
    m.addItem (1, "Solo Off", true, ! mine);
    m.addItem (2, "Transient", true, mine && src == TriTransient);
    m.addItem (3, "Both", true, mine && src == TriBoth);
    m.addItem (4, "Tonal", true, mine && src == TriTonal);
    return m;
}

void BandColumn::soloMenuChosen (int r)
{
    if (r == 1) { if (proc.soloBand.load() == band) proc.soloBand.store (-1); }
    else if (r >= 2)
    {
        proc.soloBandSrc.store (r == 2 ? (int) TriTransient : r == 3 ? (int) TriBoth : (int) TriTonal);
        proc.soloBand.store (band);
    }
}

juce::PopupMenu BandColumn::createDynMenu() const
{
    const int d = refs.dynMode();
    juce::PopupMenu m;
    m.addItem (1, "Dynamics Off", true, d == TriOff);
    m.addItem (2, "Transient", true, d == TriTransient);
    m.addItem (3, "Both", true, d == TriBoth);
    m.addItem (4, "Tonal", true, d == TriTonal);
    return m;
}

void BandColumn::dynMenuChosen (int r)
{
    if (r >= 1)
        setPlainGesture (refs.dyn, (float) (r - 1));
}

void BandColumn::setLayout (bool pp, bool col, bool rows, bool open)
{
    if (pp == panPanel && col == collapsed && rows == dynRows && open == dynOpen)
        return;
    panPanel = pp; collapsed = col; dynRows = rows; dynOpen = open;
    resized();
}

void BandColumn::refresh()
{
    const auto& p = pal();
    const bool on = refs.isOn();
    const int type = refs.typeIndex();
    const bool numbered = isNumbered (band);
    const bool stereo = proc.isStereo();

    activeButton.setColour (juce::TextButton::buttonColourId, on ? p.buttonOn : p.field);
    activeButton.setColour (juce::TextButton::textColourOffId, on ? p.buttonOnText : p.textDim);
    const bool soloed = proc.soloBand.load() == band;
    soloButton.setColour (juce::TextButton::buttonColourId, soloed ? p.thresh : p.field);
    soloButton.setColour (juce::TextButton::textColourOffId, soloed ? inkOn (p.thresh) : p.textDim);

    const bool rowsVisible = ! collapsed;
    slopeButton.setVisible (rowsVisible);
    soloButton.setVisible (rowsVisible);
    q.setVisible (rowsVisible && ! panPanel);
    q.setDimmed (! on);
    panMode.setVisible (rowsVisible && panPanel);
    pan.setVisible (rowsVisible && panPanel);
    panMode.setEnabled (stereo);
    const int pm = refs.panMode();
    pan.setEnabled (stereo && (pm == PanLR || pm == WidthMS));
    pan.setDimmed (! on || ! pan.isEnabled());

    if (numbered)
    {
        const bool hasGain = typeHasGain (type);
        const int d = refs.dynMode();
        dynButton.setVisible (rowsVisible);
        dynButton.setEnabled (hasGain);
        dynButton.setColour (juce::TextButton::buttonColourId, d != TriOff && hasGain ? p.field.interpolatedWith (triColour (d), p.light ? 0.38f : 0.5f) : p.field);
        dynButton.setColour (juce::TextButton::textColourOffId, d != TriOff && hasGain ? p.text : p.textDim);
        popoutButton.setButtonText (juce::String::fromUTF8 (dynOpen ? u8"«" : u8"»"));
        freqField->setVisible (rowsVisible && ! panPanel);
        freqField->setDimmed (! on);
        gain->setVisible (rowsVisible && ! panPanel && type != Notch);
        gain->setEnabled (hasGain);
        gain->setDimmed (! on || ! hasGain);
        notchSource->setVisible (rowsVisible && ! panPanel && type == Notch);
        range->setVisible (rowsVisible && ! panPanel);
        range->setEnabled (hasGain);
        range->setDimmed (! on || ! hasGain || d == TriOff);
        const bool dv = rowsVisible && dynRows && dynOpen;
        for (auto* c : std::initializer_list<juce::Component*> { thresh.get(), ratio.get(), attack.get(), release.get(), keyButton.get(), widthButton.get() })
        {
            c->setVisible (dv);
            c->setEnabled (hasGain);
        }
        for (auto* pf : { thresh.get(), ratio.get(), attack.get(), release.get() })
            pf->setDimmed (! on || d == TriOff || ! hasGain);
    }
    else
    {
        freqPair->setVisible (rowsVisible && ! panPanel);
        freqPair->setDimmed (! on);
    }
    dynMeterHint.setVisible (rowsVisible && dynRows && dynOpen && numbered);
    if (dynRows && dynOpen)
        repaint (dynMeter);
}

void BandColumn::resized()
{
    auto r = getLocalBounds().reduced (3, 0);
    const int rowH = BandEditor::kRowH;
    auto row = [&r, rowH] { return r.removeFromTop (rowH).reduced (0, 2); };

    auto head = r.removeFromTop (BandEditor::kHeaderH).reduced (0, 3);
    activeButton.setBounds (head.removeFromLeft (isNumbered (band) ? 24 : 34));
    head.removeFromLeft (2);
    if (isNumbered (band))
    {
        // (the details belong to the EQ panel: where they cannot open, there is no button for them)
        const bool details = ! collapsed && ! panPanel;
        popoutButton.setVisible (details);
        if (details)
        {
            popoutButton.setBounds (head.removeFromRight (18));
            head.removeFromRight (2);
        }
        typeButton->setBounds (head);
    }
    if (collapsed)
        return;

    auto r2 = row();
    soloButton.setBounds (r2.removeFromLeft (24));
    r2.removeFromLeft (2);
    if (isNumbered (band))
    {
        dynButton.setBounds (r2.removeFromLeft (24));
        r2.removeFromLeft (2);
    }
    slopeButton.setBounds (r2);

    if (panPanel)
    {
        panMode.setBounds (row());
        pan.setBounds (row());
        return;
    }
    auto fr = row();
    if (freqField != nullptr) freqField->setBounds (fr);
    else                      freqPair->setBounds (fr);
    auto gr = row();
    if (gain != nullptr)
    {
        gain->setBounds (gr);
        notchSource->setBounds (gr);
    }
    auto rr = row();
    if (range != nullptr) range->setBounds (rr);
    q.setBounds (row());

    dynMeter = {};
    if (dynRows && thresh != nullptr)
    {
        r.removeFromTop (4);
        thresh->setBounds (row());
        ratio->setBounds (row());
        attack->setBounds (row());
        release->setBounds (row());
        auto kr = row();
        keyButton->setBounds (kr.removeFromLeft (kr.getWidth() * 57 / 100));
        kr.removeFromLeft (2);
        widthButton->setBounds (kr);
        dynMeter = r.removeFromTop (BandEditor::kMeterH).reduced (0, 4);
        dynMeterHint.setBounds (dynMeter);
    }
}

void BandColumn::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.setColour (p.line);
    g.drawVerticalLine (getWidth() - 1, 4.0f, (float) getHeight() - 4.0f);

    // gain-change meters of the two dynamics processors (Transient left, Tonal right; 0 dB in the middle)
    if (dynRows && dynOpen && ! dynMeter.isEmpty() && isNumbered (band))
    {
        for (int s = 0; s < 2; ++s)
        {
            auto bar = (s == kT ? dynMeter.withTrimmedRight (dynMeter.getWidth() / 2 + 1) : dynMeter.withTrimmedLeft (dynMeter.getWidth() / 2 + 1)).toFloat();
            g.setColour (p.meterWell);
            g.fillRect (bar);
            const float db = refs.dynFor (s) ? proc.getShownBandDyn (band, s) : 0.0f;
            const float half = bar.getWidth() * 0.5f, cx = bar.getCentreX();
            const float w = juce::jlimit (-half, half, db / 30.0f * half);
            g.setColour (s == kT ? p.rmsBar[0] : p.rmsBar[1]);
            g.fillRect (w < 0.0f ? juce::Rectangle<float> (cx + w, bar.getY(), -w, bar.getHeight()) : juce::Rectangle<float> (cx, bar.getY(), w, bar.getHeight()));
            g.setColour (p.textDim);
            g.drawVerticalLine (juce::roundToInt (cx), bar.getY(), bar.getBottom());
        }
    }
}

//==============================================================================
BandEditor::BandEditor (FxAudioProcessor& p) : proc (p)
{
    for (int b = 0; b < kNumBands; ++b)
    {
        columns.push_back (std::make_unique<BandColumn> (proc, b));
        addAndMakeVisible (*columns.back());
        columns.back()->onPopout = [this, b]
        {
            proc.uiDynOpen ^= (1 << b);
            layoutChanged();
        };
        columns.back()->onAssigned = [this, b] { if (onAssigned) onAssigned (b); };
    }
    eqButton.onClick = [this] { proc.uiPanel = 0; layoutChanged(); };
    panButton.onClick = [this] { proc.uiPanel = 1; layoutChanged(); };
    resetButton.onClick = [this] { resetAll(); };
    dynCloseButton.onClick = [this] { collapseDynamics(); };
    collapseButton.onClick = [this] { proc.uiCollapsed = ! proc.uiCollapsed; layoutChanged(); };
    setHint (eqButton, ko (u8"EQ 패널 — Frequency / Gain / Range / Q"));
    setHint (panButton, ko (u8"Pan 패널 — 밴드별 Pan (L/R), Width (M/S), Left·Right·Mid·Side 할당 (스테레오 트랙에서만)"));
    setHint (resetButton, ko (u8"Reset All — 모든 밴드를 기본 상태(꺼짐)로"));
    setHint (dynCloseButton, ko (u8"Collapse Dynamics — 펼쳐 둔 다이내믹스 상세를 전부 접기"));
    setHint (collapseButton, ko (u8"밴드 에디터 접기/펴기 — 접으면 그래프가 커집니다"));
    for (auto* b : { &eqButton, &panButton, &resetButton, &dynCloseButton, &collapseButton })
        addAndMakeVisible (*b);
    for (auto& a : rowHints)
        addChildComponent (a);
}

int BandEditor::getWantedHeight() const
{
    if (proc.uiCollapsed)
        return kHeaderH + 4;
    int h = kHeaderH + 5 * kRowH + 6;
    if (proc.uiPanel == 0 && (proc.uiDynOpen & 0x7e) != 0)
        h += 4 + 5 * kRowH + kMeterH;
    return h;
}

void BandEditor::layoutChanged()
{
    refresh();
    if (onLayoutChanged)
        onLayoutChanged();
}

void BandEditor::resetAll()
{
    for (auto* p : proc.getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
        {
            const auto id = rp->getParameterID();
            if (id.startsWithChar ('b') && id.substring (1, 2).containsOnly ("01234567") && id.substring (2, 3) == "_")
                setPlainGesture (rp, rp->convertFrom0to1 (rp->getDefaultValue()));
        }
    proc.soloBand.store (-1);
}

void BandEditor::collapseDynamics()
{
    proc.uiDynOpen = 0;
    layoutChanged();
}

void BandEditor::refresh()
{
    const auto& p = pal();
    const bool pan = proc.uiPanel == 1 && proc.isStereo();
    if (proc.uiPanel == 1 && ! proc.isStereo())
        proc.uiPanel = 0;
    const bool rows = ! pan && (proc.uiDynOpen & 0x7e) != 0;
    for (int b = 0; b < kNumBands; ++b)
    {
        columns[(size_t) b]->setLayout (pan, proc.uiCollapsed, rows, (proc.uiDynOpen & (1 << b)) != 0);
        columns[(size_t) b]->refresh();
    }
    eqButton.setColour (juce::TextButton::buttonColourId, ! pan ? p.buttonOn : p.field);
    panButton.setColour (juce::TextButton::buttonColourId, pan ? p.buttonOn : p.field);
    panButton.setEnabled (proc.isStereo());
    dynCloseButton.setEnabled ((proc.uiDynOpen & 0x7e) != 0);
    nameRows();
    collapseButton.setButtonText (juce::String::fromUTF8 (proc.uiCollapsed ? u8"▲" : u8"▼"));
}

// The names left of the columns, and what each of them says when the mouse is on it.
void BandEditor::nameRows()
{
    const bool pan = proc.uiPanel == 1 && proc.isStereo(), dyn = ! pan && (proc.uiDynOpen & 0x7e) != 0;
    const int layout = proc.uiCollapsed ? 0 : 1 + (pan ? 1 : 0) + (dyn ? 2 : 0);
    if (layout == rowsFor)
        return;
    rowsFor = layout;
    rowNames.clear();
    if (! proc.uiCollapsed)
    {
        int y = kHeaderH + kRowH;
        auto row = [&] (const char* name, const juce::String& hint, int height = kRowH)
        {
            auto& area = rowHints[rowNames.size()];
            area.setBounds (4, y, kMargin - 12, height);
            setHint (area, hint);
            rowNames.push_back ({ name, height != kRowH });
            y += height;
        };
        auto& c = *columns[1];
        auto hintOf = [] (const juce::Component& x) { return x.getProperties()["hint"].toString(); };
        if (pan)
        {
            row ("MODE", hintOf (c.panMode));
            row ("PAN / WIDTH", c.pan.getDescription());
        }
        else
        {
            row ("FREQ", hintOf (*c.freqField));
            row ("GAIN", c.gain->getDescription());
            row ("RANGE", c.range->getDescription());
            row ("Q", c.q.getDescription());
        }
        if (dyn)
        {
            y += 4;
            row ("THRESH", c.thresh->getDescription());
            row ("RATIO", c.ratio->getDescription());
            row ("ATTACK", c.attack->getDescription());
            row ("RELEASE", c.release->getDescription());
            row ("KEY / WIDTH", ko (u8"Key — 무엇을 듣고 움직일지(Split / All / External)   Width — 그 소리의 이 밴드 대역만(Band) 또는 전부(Full)"));
            row ("GAIN CHANGE", ko (u8"Gain Change — 다이내믹스가 지금 움직인 양: 왼쪽 막대 Transient, 오른쪽 막대 Tonal (가운데 = 0, 끝 = ±30 dB)"), kMeterH);
        }
    }
    for (size_t i = 0; i < 10; ++i)
        rowHints[i].setVisible (i < rowNames.size());
}

void BandEditor::resized()
{
    auto r = getLocalBounds();
    auto margin = r.removeFromLeft (kMargin).reduced (4, 0);
    auto head = margin.removeFromTop (kHeaderH).reduced (0, 3);
    eqButton.setBounds (head.removeFromLeft (34));
    head.removeFromLeft (2);
    panButton.setBounds (head.removeFromLeft (36));
    head.removeFromLeft (2);
    collapseButton.setBounds (head);
    const bool rowsShown = ! proc.uiCollapsed;
    resetButton.setVisible (rowsShown);
    dynCloseButton.setVisible (rowsShown);
    if (rowsShown)
    {
        auto r2 = margin.removeFromTop (kRowH).reduced (0, 2);
        resetButton.setBounds (r2.removeFromLeft (50));
        r2.removeFromLeft (2);
        dynCloseButton.setBounds (r2);
    }
    const int cw = r.getWidth() / kNumBands;
    for (int b = 0; b < kNumBands; ++b)
        columns[(size_t) b]->setBounds (r.getX() + b * cw, r.getY(), cw, r.getHeight());
}

void BandEditor::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.bar);
    g.setColour (p.line);
    g.drawHorizontalLine (0, 0.0f, (float) getWidth());
    g.drawVerticalLine (kMargin - 1, 4.0f, (float) getHeight() - 4.0f);
    g.setColour (p.textDim);
    for (size_t i = 0; i < rowNames.size(); ++i)
    {
        g.setFont (uiFont (rowNames[i].display ? 12.5f : kTextEm, true));
        drawLine (g, rowNames[i].name, rowHints[i].getBounds(), juce::Justification::centredRight);
    }
}

} // namespace fx

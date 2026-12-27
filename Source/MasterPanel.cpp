#include "MasterPanel.h"

namespace fx
{

GlobalDynPanel::GlobalDynPanel (FxAudioProcessor& p)
    : routing (p.apvts, pid::gdPre), key (p.apvts, pid::gdKey),
      thresh (p.apvts, pid::gd ("th", kT), pid::gd ("th", kN)),
      knee (p.apvts, pid::gd ("kn", kT), pid::gd ("kn", kN)),
      ratio (p.apvts, pid::gd ("ra", kT), pid::gd ("ra", kN)),
      attack (p.apvts, pid::gd ("at", kT), pid::gd ("at", kN)),
      release (p.apvts, pid::gd ("rl", kT), pid::gd ("rl", kN))
{
    setHint (routing, ko (u8"Pre / Post — 글로벌 다이내믹스를 모든 밴드 앞(Pre) 또는 뒤(Post)에 적용"));
    setHint (key, ko (u8"Key — Split: 각자 자기 신호 / All: 나누기 전 신호 / External: 사이드체인 입력"));
    for (auto* c : std::initializer_list<juce::Component*> { &routing, &key, &thresh, &knee, &ratio, &attack, &release })
        addAndMakeVisible (*c);
    for (auto* pf : { &thresh, &knee, &ratio, &attack, &release })
        pf->setCompact (true);
    thresh.describe (ko (u8"Global Thresh — 넘으면 작동 (−90…0 dB)"));
    knee.describe (ko (u8"Knee — 클수록 부드럽게 꺾임 (0 dB: 바로)"));
    ratio.describe (ko (u8"Ratio — 1:1…20:1"));
    attack.describe (ko (u8"Attack — Auto 또는 0.5…500 ms"));
    release.describe (ko (u8"Release — Auto 또는 5 ms…5 s"));
    setHint (*this, ko (u8"Global Dynamics 상세 — Thresh 위의 신호를 Range 한도까지 압축(−)·확장(+). Auto는 사용법 참고"));
    copyHint (nameHints[0], routing);
    copyHint (nameHints[1], key);
    const PairField* const pairs[] = { &thresh, &knee, &ratio, &attack, &release };
    for (int i = 0; i < 5; ++i)
        setHint (nameHints[2 + i], pairs[i]->getDescription());
    for (auto& n : nameHints)
        addAndMakeVisible (n);
}

void GlobalDynPanel::paint (juce::Graphics& g)
{
    const auto& p = pal();
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (p.popupBg);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (p.accent.withAlpha (0.7f));
    g.drawRoundedRectangle (r, 5.0f, 1.2f);
    g.setColour (p.text);
    g.setFont (uiFont (kTextEm, true));
    drawLine (g, "GLOBAL DYNAMICS", juce::Rectangle<int> (12, 6, getWidth() - 24, 22), juce::Justification::centredLeft);
    g.setColour (p.textDim);
    const char* const names[7] = { "ROUTING", "KEY", "THRESH", "KNEE", "RATIO", "ATTACK", "RELEASE" };
    for (int i = 0; i < 7; ++i)
        drawLine (g, names[i], nameHints[i].getBounds(), juce::Justification::centredLeft);
}

void GlobalDynPanel::resized()
{
    int i = 0;
    for (auto* c : std::initializer_list<juce::Component*> { &routing, &key, &thresh, &knee, &ratio, &attack, &release })
    {
        const int y = kTop + i * kRow;
        nameHints[i++].setBounds (12, y, 80, kRow);
        c->setBounds (juce::Rectangle<int> (96, y, getWidth() - 108, kRow).reduced (0, 2));
    }
}

//==============================================================================
MasterPanel::MasterPanel (FxAudioProcessor& p)
    : output (p.apvts, pid::outT, pid::outN),
      range (p.apvts, pid::gd ("r", kT), pid::gd ("r", kN)),
      pan (p.apvts, pid::mpT, pid::mpN),
      scale (p.apvts, pid::sclT, pid::sclN),
      phase (p.apvts, pid::phase, juce::String::fromUTF8 (u8"Ø Phase")),
      delta (p.apvts, pid::delta, "Delta"),
      bypass (p.apvts, pid::bypass, "Plug-in"),
      eqBypass (p.apvts, pid::eqbyp, "EQ"),
      proc (p)
{
    pSolo = proc.apvts.getParameter (pid::solo);
    pGdOn = proc.apvts.getParameter (pid::gdOn);
    pGdR[0] = proc.apvts.getParameter (pid::gd ("r", kT));
    pGdR[1] = proc.apvts.getParameter (pid::gd ("r", kN));
    pMpMode = proc.apvts.getParameter (pid::mpmode);

    soloT.onClick = [this] { setPlainGesture (pSolo, juce::roundToInt (plainValue (pSolo)) == 1 ? 0.0f : 1.0f); };
    soloN.onClick = [this] { setPlainGesture (pSolo, juce::roundToInt (plainValue (pSolo)) == 2 ? 0.0f : 2.0f); };
    gdButton.onClick = [this]
    {
        juce::Component::SafePointer<MasterPanel> safe (this);
        showMenu (createGdMenu(), gdButton, [safe] (int r) { if (safe != nullptr) safe->gdMenuChosen (r); });
    };
    gdPopout.setButtonText (juce::String::fromUTF8 (u8"«"));
    gdPopout.onClick = [this] { if (onGdPopout) onGdPopout(); };
    panModeButton.onClick = [this] { setPlainGesture (pMpMode, plainValue (pMpMode) > 0.5f ? 0.0f : 1.0f); };
    // (the switch belongs to the whole process: what counts is where it is, not what this instance's parameter says)
    tracking.onClick = [this] { proc.setTrackingBypass (! Registry::get().isTrackingBypassed()); };
    matchButton.setButtonText ("-");
    matchButton.onClick = [this] { proc.applyLevelMatch(); };
    // moving Range off "-" switches the global dynamics on
    range.onUserChange = [this]
    {
        if (juce::roundToInt (plainValue (pGdOn)) == TriOff && (std::abs (plainValue (pGdR[0])) > 0.05f || std::abs (plainValue (pGdR[1])) > 0.05f))
            setPlainGesture (pGdOn, (float) TriBoth);
    };
    for (auto* pf : { &output, &range, &pan, &scale })
        pf->setCompact (true);

    setHint (soloT, ko (u8"Solo Transient — EQ와 마스터를 거친 Transient만 듣기 (Split을 맞출 때 유용)"));
    setHint (soloN, ko (u8"Solo Tonal — EQ와 마스터를 거친 Tonal만 듣기"));
    setHint (gdButton, ko (u8"Global Dynamics — Transient / Both / Tonal 중 어디에 걸지, 또는 Off (RNG를 움직여도 켜집니다)"));
    setHint (gdPopout, ko (u8"Global Dynamics 상세(Pre/Post, Key, Thresh, Knee, Ratio, Attack, Release) 열기·닫기"));
    setHint (panModeButton, ko (u8"PAN ↔ M/S 전환 — PAN: 전체의 좌우 밸런스 / M/S: 전체의 스테레오 폭 (스테레오 트랙에서만)"));
    setHint (phase, ko (u8"Phase Invert — 출력 위상 반전"));
    setHint (delta, ko (u8"Delta — 이 플러그인이 바꾼 소리만 듣기 (출력 − 원음). Phase·Solo 중에도 바뀐 부분만. 확인 후 꼭 끄세요"));
    setHint (matchButton, ko (u8"Match — 표시 값 = EQ 전후 음량 차이(최근 약 3초). 누르면 Output T·Tn을 그만큼 반대로 옮겨 음량을 맞춥니다"));
    setHint (bypass, ko (u8"Plug-in Bypass — 전체 바이패스 (레이턴시는 유지되어 켜고 꺼도 타이밍이 밀리지 않음)"));
    setHint (eqBypass, ko (u8"EQ Bypass — 밴드만 끄고 마스터(출력·글로벌 다이내믹스·팬)는 유지"));
    setHint (tracking, ko (u8"Tracking Bypass — 이 프로젝트의 모든 Futaba를 한 번에 끄고 레이턴시를 0으로 (녹음용). 다시 누르면 전부 복귀"));
    output.describe (ko (u8"Output — EQ 뒤 출력 게인 (−30…+30 dB)"));
    range.describe (ko (u8"Global Range — 한도 (−압축 / +확장)"));
    pan.describe (ko (u8"Pan / M/S — L: 왼쪽·Mid  R: 오른쪽·Side"));
    scale.describe (ko (u8"Scale — 게인·Range 배율 (100 % = 그대로)"));

    for (auto* c : std::initializer_list<juce::Component*> { &soloT, &soloN, &gdButton, &gdPopout, &panModeButton, &output, &range, &pan, &scale,
                                                              &phase, &delta, &bypass, &eqBypass, &tracking, &matchButton })
        addAndMakeVisible (*c);

    for (auto& l : lampHints)
        setHint (l, ko (u8"오버 램프 — 출력이 0 dBFS에 닿으면 켜지고, 클릭할 때까지 남습니다"));
    setHint (nameHints[0], output.getDescription());
    copyHint (nameHints[1], matchButton);
    setHint (nameHints[2], range.getDescription());
    setHint (nameHints[3], scale.getDescription());
    setHint (nameHints[4], ko (u8"Bypass — Plug-in: 전체를 끔   EQ: 밴드만 끔   Tracking Bypass: 이 프로젝트의 모든 Futaba를 끄고 레이턴시를 0으로"));
    for (auto* a : { &meterHint, &lampHints[0], &lampHints[1], &nameHints[0], &nameHints[1], &nameHints[2], &nameHints[3], &nameHints[4] })
        addAndMakeVisible (*a);

    // peaks gathered while no window was open are not "now": the meters start from here (the clip lamps stay lit until
    // they are clicked, also over a closed window)
    for (auto& p2 : proc.engine.peak)
        p2.store (0.0f);
}

juce::PopupMenu MasterPanel::createGdMenu() const
{
    const int d = juce::roundToInt (plainValue (pGdOn));
    juce::PopupMenu m;
    m.addItem (1, "Global Dynamics Off", true, d == TriOff);
    m.addItem (2, "Transient", true, d == TriTransient);
    m.addItem (3, "Both", true, d == TriBoth);
    m.addItem (4, "Tonal", true, d == TriTonal);
    return m;
}

void MasterPanel::gdMenuChosen (int r)
{
    if (r >= 1)
        setPlainGesture (pGdOn, (float) (r - 1));
}

void MasterPanel::mouseDown (const juce::MouseEvent& e)
{
    if (otherButton (e.mods))
        return;
    for (int s = 0; s < 2; ++s)
        if (clipBox[s].expanded (4).contains (e.getPosition()))
        {
            clipped[s] = false;
            proc.engine.clip[s].store (false);
            repaint();
        }
}

void MasterPanel::tick (bool fresh, float dt, double now)
{
    if (! fresh && dt <= 0.0f)
        return;
    for (int s = 0; s < 2; ++s)
    {
        const float db = fresh ? juce::Decibels::gainToDecibels (proc.engine.peak[s].exchange (0.0f), -100.0f) : -100.0f;
        level[s] = juce::jmax (db, level[s] - 24.0f * dt);
        auto& last = peaks[s];
        while (! last.empty() && last.back().db <= db) last.pop_back();
        last.push_back ({ now, db });
        while (last.front().at < now - 1500.0) last.pop_front();
        hold[s] = last.front().db;
        const float r = fresh ? juce::Decibels::gainToDecibels (proc.engine.rms[s].load(), -100.0f) : -100.0f;
        rmsDb[s] = fresh ? r : juce::jmax (-100.0f, rmsDb[s] - 24.0f * dt);
        gdDb[s] = fresh ? proc.engine.gdGainDb[s].load() : 0.0f;
        if (proc.engine.clip[s].load())
            clipped[s] = true;
    }
    // level match: read while audio arrives; no audio (stopped, tracking bypass) = nothing to compare
    if (fresh)
        matchValid = proc.getLoudnessChange (matchDb);
    else
        matchValid = false;
    repaint (meterArea.expanded (0, simple ? 34 : 26));
}

void MasterPanel::setSimple (bool s)
{
    simple = s;
    for (auto* c : std::initializer_list<juce::Component*> { &gdButton, &gdPopout, &panModeButton, &range, &pan, &scale, &phase, &delta, &bypass, &eqBypass,
                                                              &tracking, &matchButton })
        c->setVisible (! simple);
    soloT.setButtonText (simple ? "Solo" : "Solo T");
    soloN.setButtonText (simple ? "Solo" : "Solo Tn");
    for (auto* b : { &soloT, &soloN })
        setFontHeight (*b, simple ? 18.0f : kTextEm);
    output.setFontHeight (simple ? 20.0f : kTextEm);
    const auto meters = ko (u8"미터 — 넓은 막대: 지금   안쪽 막대: 평균(RMS)   선과 숫자: 최근 1.5초의 최고(dBFS)");
    setHint (meterHint, simple ? meters : meters + ko (u8"   바깥 막대: Global Dynamics"));
    refresh();
    resized();
    repaint();
}

void MasterPanel::refresh()
{
    const auto& p = pal();
    const int solo = juce::roundToInt (plainValue (pSolo));
    // lit in the colour of its stream; unlit the Simple view shows which is which by the colour of the word
    auto lamp = [&p, this] (juce::TextButton& b, bool on, juce::Colour stream, juce::Colour word)
    {
        b.setColour (juce::TextButton::buttonColourId, on ? stream : p.field);
        b.setColour (juce::TextButton::textColourOffId, on ? inkOn (stream) : simple ? word : p.text);
    };
    lamp (soloT, solo == 1, p.transient, p.transientText);
    lamp (soloN, solo == 2, p.tonal, p.tonalText);
    const int gd = juce::roundToInt (plainValue (pGdOn));
    const auto gc = gd == TriTransient ? p.transient : gd == TriTonal ? p.tonal : p.both;
    gdButton.setColour (juce::TextButton::buttonColourId, gd != TriOff ? p.field.interpolatedWith (gc, p.light ? 0.38f : 0.5f) : p.field);
    range.setDimmed (gd == TriOff);
    const bool stereo = proc.isStereo();
    const bool ms = plainValue (pMpMode) > 0.5f;
    panModeButton.setButtonText (ms ? "M/S" : "PAN");
    panModeButton.setEnabled (stereo);
    pan.setEnabled (stereo);
    pan.setDimmed (! stereo);
    const bool trk = Registry::get().isTrackingBypassed();
    tracking.setColour (juce::TextButton::buttonColourId, trk ? p.bypassOn : p.field);
    tracking.setColour (juce::TextButton::textColourOffId, trk ? inkOn (p.bypassOn) : p.text);
    bypass.setColour (juce::TextButton::buttonOnColourId, p.bypassOn);
    delta.setColour (juce::TextButton::buttonOnColourId, p.listenOn);       // not the normal output: as the mark in the Simple view
    // a solo leaves only part of the output: the difference would not be the EQ's
    const bool canMatch = matchValid && solo == 0 && proc.soloBand.load() < 0;
    matchButton.setEnabled (canMatch);
    matchButton.setButtonText (! canMatch ? juce::String ("-")
                               : std::abs (matchDb) < 0.05f ? juce::String ("0.0 dB")
                                                            : (matchDb > 0.0f ? "+" : "") + juce::String (matchDb, 1) + " dB");
    eqBypass.setColour (juce::TextButton::buttonOnColourId, p.bypassOn);
    gdPopout.setButtonText (juce::String::fromUTF8 (proc.uiGdOpen ? u8"»" : u8"«"));
}

void MasterPanel::resized()
{
    if (simple) layoutSimple();
    else        layoutFull();
    for (int i = 0; i < 5; ++i)
        nameHints[i].setVisible (! simple || i < 2);
    copyHint (nameHints[1], simple ? soloT : matchButton);
    meterHint.setBounds (juce::Rectangle<int> (0, 6, getWidth(), meterArea.getBottom() - 6).withTrimmedLeft (4));
    for (int s = 0; s < 2; ++s)
        lampHints[s].setBounds (clipBox[s].expanded (4, 2));
}

void MasterPanel::layoutSimple()
{
    auto r = getLocalBounds().withTrimmedLeft (8).withTrimmedRight (10).withTrimmedTop (8).withTrimmedBottom (6);
    auto out = r.removeFromBottom (40 + 50);
    output.setBounds (out.removeFromTop (40));
    simpleNames[1] = out;
    r.removeFromBottom (10);
    auto solo = r.removeFromBottom (38 + 25);
    auto buttons = solo.removeFromTop (38);
    simpleNames[0] = solo;
    const int half = output.t.getWidth();
    soloT.setBounds (buttons.removeFromLeft (half));
    soloN.setBounds (buttons.removeFromRight (half));
    r.removeFromBottom (10);
    r.removeFromTop (26 + 27 + 18);          // names, peak numbers, clip lamps
    meterArea = r;
    // each meter above its own boxes
    const int mw = 46;
    clipBox[0] = { soloT.getBounds().getCentreX() - mw / 2 - 4, meterArea.getY() - 15, mw, 12 };
    clipBox[1] = { soloN.getBounds().getCentreX() - mw / 2 + 4, meterArea.getY() - 15, mw, 12 };
    nameHints[0].setBounds (simpleNames[1]);
    nameHints[1].setBounds (simpleNames[0]);
}

void MasterPanel::layoutFull()
{
    auto r = getLocalBounds().reduced (8, 6);
    const int rowH = 30, labelW = 66;
    auto bottom = r.removeFromBottom (rowH * 9 + 10);
    r.removeFromTop (44);        // stream names + peak readouts
    r.removeFromTop (14);        // clip indicators
    meterArea = r.withTrimmedBottom (6);
    {
        const int mw = juce::jmin (38, (meterArea.getWidth() - 60) / 2);
        const int cx = meterArea.getCentreX();
        clipBox[0] = { cx - 17 - mw, meterArea.getY() - 13, mw, 10 };
        clipBox[1] = { cx + 17, meterArea.getY() - 13, mw, 10 };
    }
    for (int i = 0; i < 9; ++i)
        rows[i] = bottom.removeFromTop (i == 7 ? rowH + 6 : rowH).reduced (0, 3);

    auto solo = rows[0];
    soloT.setBounds (solo.removeFromLeft (solo.getWidth() / 2 - 2));
    solo.removeFromLeft (4);
    soloN.setBounds (solo);
    output.setBounds (rows[1].withTrimmedLeft (labelW));
    matchButton.setBounds (rows[2].withTrimmedLeft (labelW));
    {
        auto rr = rows[3];
        rr.removeFromLeft (labelW - 26);          // (the name "RNG")
        gdButton.setBounds (rr.removeFromLeft (24));
        rr.removeFromLeft (2);
        gdPopout.setBounds (rr.removeFromRight (20));
        rr.removeFromRight (2);
        range.setBounds (rr);
    }
    {
        auto pr = rows[4];
        panModeButton.setBounds (pr.removeFromLeft (labelW - 6));
        pr.removeFromLeft (6);
        pan.setBounds (pr);
    }
    scale.setBounds (rows[5].withTrimmedLeft (labelW));
    {
        auto pr = rows[6];
        phase.setBounds (pr.removeFromLeft (pr.getWidth() / 2 - 2));
        pr.removeFromLeft (4);
        delta.setBounds (pr);
    }
    {
        auto br = rows[7].withTrimmedTop (6).withTrimmedLeft (labelW);
        bypass.setBounds (br.removeFromLeft (br.getWidth() * 3 / 5 - 2));
        br.removeFromLeft (4);
        eqBypass.setBounds (br);
    }
    tracking.setBounds (rows[8]);
    nameHints[0].setBounds (rows[1].withWidth (labelW - 2));
    nameHints[1].setBounds (rows[2].withWidth (labelW - 2));
    nameHints[2].setBounds (rows[3].withWidth (labelW - 28));
    nameHints[3].setBounds (rows[5].withWidth (labelW - 2));
    nameHints[4].setBounds (rows[7].withTrimmedTop (6).withWidth (labelW - 2));
}

void MasterPanel::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.bar);
    g.setColour (p.line);
    g.drawVerticalLine (0, 0.0f, (float) getHeight());
    drawMeters (g);
    if (simple)
    {
        g.setFont (uiFont (15.0f));
        g.setColour (p.textDim);
        drawLine (g, ko (u8"이것만 듣기"), simpleNames[0], juce::Justification::centred);
        auto area = simpleNames[1].withTrimmedTop (4);
        g.setFont (uiFont (18.0f, true));
        g.setColour (p.text);
        drawLine (g, "Output", area.removeFromTop (25), juce::Justification::centred);
        g.setFont (uiFont (15.0f));
        g.setColour (p.textDim);
        drawLine (g, ko (u8"각각의 크기 (dB)"), area, juce::Justification::centred);
        return;
    }

    // row names
    g.setFont (uiFont (kTextEm, true));
    g.setColour (p.textDim);
    drawLine (g, "OUTPUT", rows[1], juce::Justification::centredLeft);
    drawLine (g, "MATCH", rows[2], juce::Justification::centredLeft);
    drawLine (g, "RNG", rows[3], juce::Justification::centredLeft);
    drawLine (g, "SCALE", rows[5], juce::Justification::centredLeft);
    drawLine (g, "BYPASS", rows[7].withTrimmedTop (6), juce::Justification::centredLeft);
    g.setColour (p.line);
    g.drawHorizontalLine (rows[7].getY() + 1, 8.0f, (float) getWidth() - 8.0f);
}

void MasterPanel::drawMeters (juce::Graphics& g)
{
    const auto& p = pal();
    const int mw = clipBox[0].getWidth();
    auto mapY = [this] (float db) { return (float) meterArea.getBottom() - juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f) * (float) meterArea.getHeight(); };
    const int gd = juce::roundToInt (plainValue (pGdOn));
    g.setFont (uiFont (simple ? 13.0f : 12.5f));
    const float scaleX = 0.5f * (float) (clipBox[0].getRight() + clipBox[1].getX());
    for (float db : { 0.0f, -12.0f, -24.0f, -36.0f, -48.0f })
    {
        const float y = mapY (db);
        g.setColour (p.textDim);
        drawLine (g, juce::String (juce::roundToInt (db)), juce::Rectangle<float> (scaleX - 17.0f, y - 8.0f, 34.0f, 16.0f),
                  juce::Justification::centred);
    }
    for (int s = 0; s < 2; ++s)
    {
        const auto col = s == kT ? p.transientText : p.tonalText;
        const juce::Rectangle<float> bar ((float) clipBox[s].getX(), (float) meterArea.getY(), (float) mw, (float) meterArea.getHeight());
        g.setColour (p.meterWell);
        g.fillRect (bar);
        g.setColour (p.peakBar[s]);                           // peak: the wide bar
        g.fillRect (bar.withTop (mapY (level[s])));
        g.setColour (p.rmsBar[s]);                            // RMS: the narrow bar inside it
        g.fillRect (bar.withTop (mapY (rmsDb[s])).reduced ((float) mw * 0.22f, 0.0f));
        if (hold[s] > -60.0f)
        {
            g.setColour (p.light ? p.rmsBar[s] : p.rmsBar[s].brighter (0.6f));
            g.fillRect (juce::Rectangle<float> (bar.getX(), mapY (hold[s]) - 1.0f, bar.getWidth(), 2.0f));
        }
        g.setColour (p.line);
        g.drawRect (bar, 1.0f);
        g.setColour (p.textDim.withAlpha (0.6f));
        g.drawHorizontalLine (juce::roundToInt (mapY (0.0f)), bar.getX(), bar.getRight());

        // clip indicator (stays until clicked)
        g.setColour (clipped[s] ? p.meterClip : p.meterWell);
        g.fillRect (clipBox[s]);
        g.setColour (p.line);
        g.drawRect (clipBox[s]);

        // global dynamics: gain change (amber, from the 0 dB mark) and the range limit, outside the level meter
        const bool gdOn = gd == TriBoth || (gd == TriTransient && s == kT) || (gd == TriTonal && s == kN);
        if (gdOn && ! simple)
        {
            const float x = s == kT ? bar.getX() - 11.0f : bar.getRight() + 4.0f;
            const juce::Rectangle<float> well (x, bar.getY(), 7.0f, bar.getHeight());
            g.setColour (p.meterWell);
            g.fillRect (well);
            const float mid = well.getCentreY(), half = well.getHeight() * 0.5f;
            const float lim = plainValue (pGdR[s]);
            auto yFor = [mid, half] (float db) { return mid - juce::jlimit (-1.0f, 1.0f, db / 30.0f) * half; };
            g.setColour (p.gainChange);
            const float y = yFor (gdDb[s]);
            g.fillRect (juce::Rectangle<float> (x, juce::jmin (y, mid), 7.0f, std::abs (y - mid)));
            g.setColour (p.text);
            g.fillRect (juce::Rectangle<float> (x - 1.0f, yFor (lim) - 1.0f, 9.0f, 2.0f));
            g.setColour (p.textDim);
            g.drawHorizontalLine (juce::roundToInt (mid), x, x + 7.0f);
        }

        // name + peak hold
        const juce::Rectangle<int> head (simple ? (s == kT ? soloT.getX() - 4 : soloN.getX() - 2) : clipBox[s].getCentreX() - getWidth() / 4 + 2, 6,
                                         simple ? soloT.getWidth() + 6 : getWidth() / 2 - 4, simple ? 26 : 20);
        g.setFont (uiFont (simple ? 18.0f : kTextEm, true));
        g.setColour (col);
        drawLine (g, simple ? (s == kT ? "Transient" : "Tonal") : (s == kT ? "TRANSIENT" : "TONAL"), head, juce::Justification::centred);
        const auto number = head.translated (0, simple ? 26 : 21);
        g.setFont (uiFont (simple ? 20.0f : kTextEm, true));
        g.setColour (p.text);
        if (hold[s] > 0.0f)                     // over: a filled box, not to be missed (the lamp stays until it is clicked)
        {
            g.setColour (p.meterClip);
            g.fillRoundedRectangle (number.withSizeKeepingCentre (simple ? 66 : 54, simple ? 25 : 20).toFloat(), 3.0f);
            g.setColour (inkOn (p.meterClip));
        }
        drawLine (g, hold[s] <= -99.0f ? juce::String ("-inf") : juce::String (hold[s], 1), number, juce::Justification::centred);
    }
}

} // namespace fx

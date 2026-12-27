#include "PluginEditor.h"

using namespace fx;

namespace
{
    const float kScales[] = { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f };
    const float kZoomDb[] = { 6.0f, 12.0f, 18.0f, 30.0f };
}

//==============================================================================
MainView::MainView (FxAudioProcessor& p)
    : plot (p), master (p), bands (p), gdPanel (p), strip (p),
      bypassButton (p.apvts, pid::bypass, "Bypass"),
      analyzerButton (p.apvts, pid::anOn, "Analyzer"),
      maskButton (p.apvts, pid::maskOn, "Masking"),
      sourceButton (p.apvts, pid::source),
      lockButton (p.apvts, pid::srclock, "Lock"),
      sepField (p.apvts, pid::sep), decayField (p.apvts, pid::decay), smoothField (p.apvts, pid::smooth),
      splitLabel ("SPLIT", 15.0f, true),
      sourceLabel ("Source", 15.0f, false, juce::Justification::centredRight),
      sourceCaption (ko (u8"소리 종류"), 15.0f, false, juce::Justification::centredRight),
      sepLabel ("Transient Separation", 15.0f, false, juce::Justification::centredRight),
      decayLabel ("Transient Decay", 15.0f, false, juce::Justification::centredRight),
      smoothLabel ("Smoothing", 15.0f, false, juce::Justification::centredRight),
      hintLabel ({}, 15.5f, false),
      latencyLabel ({}, 14.5f, false, juce::Justification::centredRight),
      versionLabel (juce::String (JucePlugin_Name) + " " + JucePlugin_VersionString, 15.5f, false, juce::Justification::centredRight),
      proc (p)
{
    // top bar
    presetBox.setTextWhenNothingSelected ("-");
    presetBox.onOpen = [this] { refreshPresetBox(); };        // (another window can have saved one meanwhile)
    presetBox.onChoose = [this] (int id)
    {
        const auto name = proc.presets.getNames()[id - 1];
        if (! proc.presets.load (id - 1))
            tell (ko (u8"프리셋을 불러오지 못했습니다: ") + name + ko (u8" (파일이 없거나 손상됨). 지금 설정은 그대로입니다"));
        refreshPresetBox();
        plot.chooseOneThatIsOn();
    };
    prevButton.onClick = [this] { proc.presets.step (-1); };
    nextButton.onClick = [this] { proc.presets.step (+1); };
    saveButton.onClick = [this]
    {
        juce::Component::SafePointer<MainView> safe (this);
        showMenu (createSaveMenu(), saveButton, [safe] (int r) { if (safe != nullptr) safe->saveMenuChosen (r); });
    };
    undoButton.onClick = [this] { proc.undo(); refreshHistory(); };
    redoButton.onClick = [this] { proc.redo(); refreshHistory(); };
    aButton.onClick = [this] { proc.selectSlot (0); };
    bButton.onClick = [this] { proc.selectSlot (1); };
    copyButton.onClick = [this] { proc.copyActiveToOther(); refreshHistory(); };
    analyzerMenu.setButtonText (juce::String::fromUTF8 (u8"▾"));
    zoomMenu.setButtonText (juce::String::fromUTF8 (u8"▾"));
    analyzerMenu.onClick = [this]
    {
        juce::Component::SafePointer<MainView> safe (this);
        showMenu (createAnalyzerMenu(), analyzerMenu, [safe] (int r) { if (safe != nullptr) safe->analyzerMenuChosen (r); });
    };
    zoomButton.onClick = [this] { plot.fitZoom(); };
    zoomMenu.onClick = [this]
    {
        juce::Component::SafePointer<MainView> safe (this);
        showMenu (createZoomMenu(), zoomMenu, [safe] (int r) { if (safe != nullptr) safe->zoomMenuChosen (r); });
    };
    gearButton.onClick = [this]
    {
        juce::Component::SafePointer<MainView> safe (this);
        showMenu (createSettingsMenu(), gearButton, [safe] (int r) { if (safe != nullptr) safe->settingsMenuChosen (r); });
    };

    setHint (presetBox, ko (u8"프리셋 — 위쪽은 기본(Factory), 구분선 아래는 내가 저장한 프리셋"));
    setHint (prevButton, ko (u8"이전 프리셋"));
    setHint (nextButton, ko (u8"다음 프리셋"));
    setHint (saveButton, ko (u8"Save — 저장 / 다른 이름으로 저장 / 파일로 저장 / 파일에서 불러오기 / 가져오기(Import)"));
    setHint (undoButton, ko (u8"Undo — 마지막 변경 되돌리기 (소리 설정만: Bypass·Solo·Delta·보기 설정은 그대로. A와 B는 따로)"));
    setHint (redoButton, ko (u8"Redo — 되돌린 변경 다시 적용"));
    setHint (aButton, ko (u8"A — 비교용 설정 A. A/B는 소리 설정만 바꿉니다 (Bypass·Solo·Delta·Analyzer·Masking은 그대로)"));
    setHint (bButton, ko (u8"B — 비교용 설정 B. 두 슬롯 모두 프로젝트와 함께 저장됩니다"));
    setHint (copyButton, ko (u8"Copy — 지금 설정을 반대쪽(A↔B)에 복사. Undo로 되돌릴 수 있습니다"));
    setHint (analyzerButton, ko (u8"Analyzer — 스펙트럼 분석기 켜기/끄기"));
    setHint (analyzerMenu, ko (u8"Analyzer 옵션 — Source(All / Split / Transient / Tonal), Routing(Pre / Post), Resolution, Decay, Freeze"));
    setHint (maskButton, ko (u8"Masking — 다른 트랙과 서로 가리는 대역 표시. 켜면 그래프 위에 설정 줄이 나옵니다 (비교할 트랙에도 이 플러그인 필요)"));
    setHint (zoomButton, ko (u8"Zoom — 그래프의 dB 범위를 지금 곡선에 맞춤"));
    setHint (zoomMenu, ko (u8"Zoom 목록 — ±6 / ±12 / ±18 / ±30 dB"));
    setHint (gearButton, ko (u8"설정 — 테마(Sakura / Dark), 화면 배율, 맨 아래 줄은 버전"));
    setHint (sourceButton, ko (u8"Source — 소스 종류에 맞춘 분리 튜닝. 들어오는 소리와 맞는 것을 고르면 가장 잘 나뉩니다"));
    setHint (lockButton, ko (u8"Source Lock — 프리셋을 바꿔도 Source를 그대로 둠"));
    setHint (sepField, ko (u8"Transient Separation — 올릴수록 Transient로 나뉘는 부분이 줄고 경계가 또렷해집니다 (Solo로 들으며 맞추세요)"));
    setHint (decayField, ko (u8"Transient Decay — Transient 구간이 닫히는 속도를 늦춤 = Transient가 길어지고 Tonal이 천천히 올라옴"));
    setHint (smoothField, ko (u8"Smoothing — 판단 속도를 늦춰 튀는 소리·거친 전환을 다듬음. 올릴수록 두 곡선의 차이가 줄어듭니다"));

    for (auto* c : std::initializer_list<juce::Component*> { &presetBox, &prevButton, &nextButton, &saveButton, &undoButton, &redoButton, &aButton, &bButton,
                                                              &copyButton, &analyzerButton, &analyzerMenu, &maskButton, &zoomButton, &zoomMenu, &gearButton,
                                                              &plot, &master, &bands, &splitLabel, &sourceLabel, &sourceButton, &lockButton, &sepLabel,
                                                              &sepField, &decayLabel, &decayField, &smoothLabel, &smoothField, &hintLabel, &latencyLabel,
                                                              &strip, &viewSwitch, &listenMark, &bypassButton, &sourceCaption, &versionLabel })
        addAndMakeVisible (*c);
    addChildComponent (gdPanel);
    splitLabel.colour = hintLabel.colour = [] { return pal().text; };

    viewSwitch.onChoose = [this] (bool toSimple) { if (toSimple != theme->isSimple()) theme->setSimple (toSimple); };
    setHint (viewSwitch.simple, ko (u8"Simple — 꼭 필요한 것만 크게. 소리는 바뀌지 않습니다"));
    listenMark.onClick = [this] { endListening (proc); };
    setHint (bypassButton, ko (u8"Bypass — 플러그인 전체를 끄고 원래 소리 듣기 (타이밍은 밀리지 않습니다)"));
    strip.onChoose = [this] (int b) { plot.choose (b); };
    plot.onChosen = [this] (int b) { strip.show (b); };
    bands.onLayoutChanged = [this] { resized(); };
    bands.onAssigned = [this] (int b) { plot.showGroupOf (b); };
    master.onGdPopout = [this]
    {
        proc.uiGdOpen = ! proc.uiGdOpen;
        resized();
    };

    // The view takes the keyboard itself and has no use for any key: a click anywhere ends the typing in a value, and
    // every key goes on to the DAW.
    setWantsKeyboardFocus (true);
    dropKeyboardFocus (*this);

    theme->addChangeListener (this);
    addMouseListener (this, true);   // one undo step per click (mouseDown / mouseUp below)
    lastBlocks = proc.blockCount.load();
    refreshPresetBox();
    applyView();
    applyTheme();
    startTimerHz (30);
}

MainView::~MainView()
{
    stopTimer();
    theme->removeChangeListener (this);
    removeMouseListener (this);
}

namespace
{
    void endDrags (juce::Component& c)
    {
        if (auto* f = dynamic_cast<ValueField*> (&c)) f->endDrag();
        if (auto* f = dynamic_cast<PairField*> (&c))  f->endLinked();
        for (auto* child : c.getChildren())
            endDrags (*child);
    }
}

// The two views share their controls: only sizes, places and what is visible change.
void MainView::applyView()
{
    simple = theme->isSimple();
    for (auto* c : std::initializer_list<juce::Component*> { &saveButton, &aButton, &bButton, &copyButton, &analyzerButton, &analyzerMenu, &maskButton,
                                                              &zoomButton, &zoomMenu, &bands, &splitLabel, &lockButton, &sepLabel, &sepField, &decayLabel,
                                                              &decayField, &smoothLabel, &smoothField, &latencyLabel })
        c->setVisible (! simple);
    for (auto* c : std::initializer_list<juce::Component*> { &strip, &bypassButton, &sourceCaption, &versionLabel })
        c->setVisible (simple);
    for (auto* c : std::initializer_list<juce::Component*> { &prevButton, &nextButton, &undoButton, &redoButton, &bypassButton })
        setFontHeight (*c, simple ? 19.0f : 15.0f);
    setFontHeight (presetBox, simple ? 17.5f : 15.0f);   // (the longest name has to fit)
    sourceButton.setValueFont (simple ? 20.0f : 15.0f, simple);
    sourceLabel.setFontSize (simple ? 18.0f : 15.0f, simple);
    sourceLabel.colour = simple ? std::function<juce::Colour()> ([] { return pal().text; }) : nullptr;
    hintLabel.setFontSize (simple ? 18.0f : 15.5f, false);
    presetBox.lookAndFeelChanged();                   // (takes the font over)
    plot.setSimple (simple);
    master.setSimple (simple);
    strip.show (plot.getChosen());
    bands.refresh();
    resized();
    showHidden();
    repaint();
}

// "Full (3)": what is set where the Simple view does not show it, and the lit mark while something else than the normal
// output is heard
void MainView::showHidden()
{
    const auto now = simple ? hiddenSettings (proc) : juce::StringArray();
    listenMark.setModes (simple ? listeningModes (proc) : juce::StringArray());
    viewSwitch.setState (simple, now.size());
    if (now == hidden && hintLabel.getWidth() == hiddenRoom)
        return;
    hidden = now;
    hiddenRoom = hintLabel.getWidth();
    if (hidden.isEmpty())
    {
        setHint (viewSwitch.full, ko (u8"Full — 모든 설정: 다이내믹스, Pan, A/B, Masking, Match … 소리는 바뀌지 않습니다"));
        return;
    }
    // as many as the hint bar has room for
    juce::String text = ko (u8"Full에서 바꾼 설정 ") + juce::String (hidden.size()) + ko (u8"개: ") + hidden[0];
    for (int i = 1; i < hidden.size(); ++i)
    {
        const auto rest = i + 1 < hidden.size() ? ko (u8"   외 ") + juce::String (hidden.size() - i) + ko (u8"개") : juce::String();
        if (textWidth (hintLabel.getFont(), text + "   |   " + hidden[i] + rest) > (float) hiddenRoom - 4.0f)
        {
            text << ko (u8"   외 ") << juce::String (hidden.size() - i) << ko (u8"개");
            break;
        }
        text << "   |   " << hidden[i];
    }
    setHint (viewSwitch.full, text);
}

void MainView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (theme->isSimple() != simple)
    {
        // The view was switched, here or in another window. Whatever is in hand ends as if the mouse had been let go: a
        // value being typed is taken over, a drag closes its gesture, an open list goes away.
        ValueField::clickedOn (nullptr);
        endDrags (*this);
        plot.endDrag();
        juce::PopupMenu::dismissAllActiveMenus();
        applyView();
    }
    applyTheme();
    if (onScaleChanged && theme->getScale() != lastScale)
        onScaleChanged (theme->getScale());
    lastScale = theme->getScale();
}

void MainView::applyTheme()
{
    if (auto* lf = dynamic_cast<FxLookAndFeel*> (&getLookAndFeel()))
        lf->applyPalette (pal());
    bypassButton.setColour (juce::TextButton::buttonOnColourId, pal().bypassOn);
    sendLookAndFeelChange();
    plot.themeChanged();
    bands.refresh();
    master.refresh();
    repaint();
}

// Every click anywhere in the editor begins an undo step. (JUCE calls this after the clicked component's own mouseDown:
// one that edits right there has begun the step itself, and has ended the typing before that: ValueField::clickedOn.)
void MainView::mouseDown (const juce::MouseEvent& e)
{
    const bool begun = proc.takeEarlyBegin();
    ValueField::clickedOn (e.originalComponent);      // what was being typed still belongs to the step before
    if (! begun)
        proc.beginUserAction();
}
void MainView::mouseUp (const juce::MouseEvent&)   { proc.endUserAction(); }

//==============================================================================
juce::PopupMenu MainView::createSettingsMenu() const
{
    const auto cur = currentTheme();
    juce::PopupMenu m;
    m.addSectionHeader ("Theme");
    m.addItem (1, "Sakura", true, cur == ThemeId::Sakura);
    m.addItem (2, "Dark", true, cur == ThemeId::Dark);
    m.addSectionHeader (ko (u8"화면 배율 (UI Scale)"));
    for (int i = 0; i < 5; ++i)
        m.addItem (10 + i, juce::String (juce::roundToInt (kScales[i] * 100.0f)) + " %", true, std::abs (theme->getScale() - kScales[i]) < 0.01f);
    m.addSeparator();
    m.addItem (99, juce::String (JucePlugin_Name) + " " + JucePlugin_VersionString, false, false);      // to read, not to choose
    return m;
}

void MainView::settingsMenuChosen (int r)
{
    if (r == 1)      theme->setTheme (ThemeId::Sakura);
    else if (r == 2) theme->setTheme (ThemeId::Dark);
    else if (r >= 10 && r < 15) theme->setScale (kScales[r - 10]);
}

juce::PopupMenu MainView::createAnalyzerMenu() const
{
    auto idx = [this] (const juce::String& id) { return juce::roundToInt (plainValue (proc.apvts.getParameter (id))); };
    auto sub = [&] (const juce::String& id, int base, int disabledItem = -1)
    {
        juce::PopupMenu s;
        auto* c = dynamic_cast<juce::AudioParameterChoice*> (proc.apvts.getParameter (id));
        for (int i = 0; i < c->choices.size(); ++i)
            s.addItem (base + i, c->choices[i], i != disabledItem, idx (id) == i);
        return s;
    };
    juce::PopupMenu m;
    m.addSubMenu ("Source", sub (pid::anSrc, 100));
    m.addSubMenu ("Routing", sub (pid::anRoute, 110, idx (pid::anSrc) == 0 ? -1 : 2));   // Pre + Post only with Source = All
    m.addSubMenu ("Resolution", sub (pid::anRes, 120));
    m.addSubMenu ("Decay", sub (pid::anDecay, 130));
    m.addItem (140, "Freeze", true, proc.apvts.getParameter (pid::anFreeze)->getValue() > 0.5f);
    return m;
}

void MainView::analyzerMenuChosen (int r)
{
    auto set = [this] (const juce::String& id, float v) { setPlainGesture (proc.apvts.getParameter (id), v); };
    if (r >= 100 && r < 104)
    {
        set (pid::anSrc, (float) (r - 100));
        if (r != 100 && juce::roundToInt (plainValue (proc.apvts.getParameter (pid::anRoute))) == 2)
            set (pid::anRoute, 1.0f);
    }
    else if (r >= 110 && r < 113) set (pid::anRoute, (float) (r - 110));
    else if (r >= 120 && r < 124) set (pid::anRes, (float) (r - 120));
    else if (r >= 130 && r < 134) set (pid::anDecay, (float) (r - 130));
    else if (r == 140) set (pid::anFreeze, proc.apvts.getParameter (pid::anFreeze)->getValue() > 0.5f ? 0.0f : 1.0f);
}

juce::PopupMenu MainView::createZoomMenu() const
{
    juce::PopupMenu m;
    m.addItem (1, ko (u8"곡선에 맞춤 (Fit)"));
    m.addSeparator();
    for (int i = 0; i < 4; ++i)
        m.addItem (10 + i, juce::String::fromUTF8 (u8"±") + juce::String (juce::roundToInt (kZoomDb[i])) + " dB", true, proc.uiZoom == i);
    return m;
}

void MainView::zoomMenuChosen (int r)
{
    if (r == 1) plot.fitZoom();
    else if (r >= 10 && r < 14) { proc.uiZoom = r - 10; plot.repaint(); }
}

juce::PopupMenu MainView::createSaveMenu() const
{
    juce::PopupMenu m;
    const bool user = proc.presets.getCurrentIndex() >= proc.presets.getNumFactory();
    m.addItem (1, ko (u8"저장 (Save)") + (user ? " - " + proc.presets.getCurrentName() : juce::String()), user);
    m.addItem (2, ko (u8"다른 이름으로 저장... (Save as)"));
    m.addItem (3, ko (u8"파일로 저장... (Save to file)"));
    m.addSeparator();
    m.addItem (4, ko (u8"파일에서 불러오기... (Load)"));
    m.addItem (5, ko (u8"가져오기... (Import: 내 프리셋 폴더로 복사)"));
    return m;
}

void MainView::saveMenuChosen (int r)
{
    if (r == 1)
    {
        if (! proc.presets.saveUser (proc.presets.getCurrentName()))
            tell (ko (u8"저장하지 못했습니다: ") + proc.presets.getCurrentName() + ko (u8" (폴더 권한이나 남은 용량을 확인하세요)"));
        refreshPresetBox();
    }
    else if (r == 2) openSaveOverlay();
    else if (r >= 3 && r <= 5) chooseFile (r);
}

void MainView::chooseFile (int what)
{
    const bool saving = what == 3;
    auto start = PresetManager::getUserDirectory();
    if (! start.isDirectory())
        start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    chooser = std::make_unique<juce::FileChooser> (saving ? ko (u8"프리셋을 파일로 저장") : ko (u8"프리셋 파일 선택"),
                                                   saving ? start.getChildFile (proc.presets.getCurrentName() + ".xml") : start, "*.xml");
    juce::Component::SafePointer<MainView> safe (this);
    const int mode = saving ? juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting
                             : juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    chooser->launchAsync (mode, [safe, what] (const juce::FileChooser& fc)
    {
        if (safe == nullptr)
            return;
        if (const auto f = fc.getResult(); f != juce::File())
            safe->fileChosen (what, f);
    });
}

void MainView::fileChosen (int what, const juce::File& f)
{
    const auto name = f.getFileName();
    if (what == 3)
    {
        if (! proc.presets.saveToFile (f.withFileExtension ("xml")))
            tell (ko (u8"저장하지 못했습니다: ") + name + ko (u8" (폴더 권한이나 남은 용량을 확인하세요)"));
    }
    else if (what == 4 ? ! proc.presets.loadFromFile (f) : ! proc.presets.importFile (f))
        tell ((what == 4 ? ko (u8"불러오지 못했습니다: ") : ko (u8"가져오지 못했습니다: ")) + name + ko (u8" (Futaba 프리셋이 아니거나 손상됨)"));
    refreshPresetBox();
}

void MainView::tell (const juce::String& text)
{
    notice = text;
    noticeUntilMs = juce::Time::getMillisecondCounterHiRes() + 8000.0;
    hintLabel.setText (notice);
}

void MainView::refreshHistory()
{
    undoButton.setEnabled (proc.canUndo());
    redoButton.setEnabled (proc.canRedo());
}

void MainView::refreshPresetBox()
{
    proc.presets.refresh();
    presetBox.clear (juce::dontSendNotification);
    const auto names = proc.presets.getNames();
    const int nF = proc.presets.getNumFactory();
    juce::PopupMenu factory, user;
    for (int i = 0; i < names.size(); ++i)
    {
        if (i == 0)
            presetBox.addSectionHeading ("Factory");
        if (i == nF && nF < names.size())
        {
            presetBox.addSeparator();
            presetBox.addSectionHeading ("User");
        }
        presetBox.addItem (names[i], i + 1);
    }
    const int cur = proc.presets.getCurrentIndex();
    if (cur >= 0) presetBox.setSelectedId (cur + 1, juce::dontSendNotification);
    else          presetBox.setText (proc.presets.getCurrentName(), juce::dontSendNotification);
    lastPresetIndex = cur;
    lastPresetName = proc.presets.getCurrentName();
}

void MainView::openSaveOverlay()
{
    juce::Component::SafePointer<MainView> safe (this);
    saveOverlay = std::make_unique<SaveOverlay> (
        [safe] (const juce::String& name, bool overwrite)
        {
            using R = SaveOverlay::Result;
            if (safe == nullptr)
                return R::failed;
            auto& presets = safe->proc.presets;
            if (presets.isFactoryName (name))
                return R::factoryName;
            const bool current = presets.getCurrentIndex() >= presets.getNumFactory() && presets.getCurrentName().equalsIgnoreCase (name);
            if (! overwrite && ! current && presets.userPresetExists (name))
                return R::exists;
            if (! presets.saveUser (name))
                return R::failed;
            safe->refreshPresetBox();
            juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->closeSaveOverlay(); });
            return R::saved;
        },
        [safe] { juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->closeSaveOverlay(); }); });
    addAndMakeVisible (*saveOverlay);
    saveOverlay->setBounds (getLocalBounds());
    saveOverlay->focus();
}

void MainView::closeSaveOverlay() { saveOverlay.reset(); }

// (declared in Widgets.h: these controls know their parameters only)
void fx::wheelEdit (juce::AudioProcessor& p, WheelRun& run, const std::function<void()>& edit)
{
    auto* f = dynamic_cast<FxAudioProcessor*> (&p);
    jassert (f != nullptr);
    if (f->getUserActionCount() != run.lastAction)  // something else has been done since: a new step
    {
        f->beginUserAction();
        run.lastAction = f->getUserActionCount();
    }
    edit();
    f->endUserAction();
}

juce::String MainView::hintFor (juce::Component* c) const
{
   #if JUCE_MAC
    const bool mac = true;
   #else
    const bool mac = false;
   #endif
    for (auto* x = c; x != nullptr && x != this; x = x->getParentComponent())
    {
        if (x == &plot)
            return keyNames (plot.getHint(), mac);
        const auto& props = x->getProperties();
        if (props.contains ("hint"))
            return keyNames (props["hint"].toString(), mac);
    }
    if (simple)
        return ko (u8"소리를 순간적인 부분(초록)과 지속되는 부분(파랑)으로 나눠 따로 EQ합니다 — 그래프를 클릭하면 밴드가 생깁니다");
    return ko (u8"컨트롤 위에 마우스를 올리면 설명이 여기에 나옵니다   초록 = Transient(순간적인 소리)   파랑 = Tonal(지속되는 소리)");
}

void MainView::timerCallback()
{
    // audio arrives in bursts: move the displays only on new blocks, keep them between bursts,
    // let them fall once nothing has arrived for a while: longer than the bursts have been apart
    const double now = juce::Time::getMillisecondCounterHiRes();
    const auto blocks = proc.blockCount.load();
    const bool fresh = blocks != lastBlocks;
    lastBlocks = blocks;
    if (fresh)
    {
        const double gap = now - lastFreshMs;
        usualGapMs = juce::jmax (0.9 * usualGapMs, gap < 1500.0 ? gap : 0.0);      // (more than that: it was stopped)
        lastFreshMs = now;
    }
    const bool stale = now - lastFreshMs >= juce::jmax (250.0, 1.5 * usualGapMs);
    const float dt = lastTickMs > 0.0 ? (float) juce::jlimit (0.0, 0.5, (now - lastTickMs) / 1000.0) : 0.0f;
    if (fresh || stale)
        lastTickMs = now;
    proc.displayLive = ! stale;

    plot.tick (fresh, fresh || stale ? dt : 0.0f);
    master.tick (fresh, stale || fresh ? dt : 0.0f, now);
    if (simple) strip.refresh();
    else        bands.refresh();
    master.refresh();
    showHidden();

    if (! simple && (bands.getWantedHeight() != lastBandHeight || gdPanel.isVisible() != proc.uiGdOpen))
        resized();

    refreshHistory();
    const auto& p = pal();
    const int slot = proc.getActiveSlot();
    aButton.setColour (juce::TextButton::buttonColourId, slot == 0 ? p.buttonOn : p.field);
    bButton.setColour (juce::TextButton::buttonColourId, slot == 1 ? p.buttonOn : p.field);

    if (proc.presets.getCurrentIndex() != lastPresetIndex || proc.presets.getCurrentName() != lastPresetName)
    {
        refreshPresetBox();
        plot.chooseOneThatIsOn();
    }

    const int lat = proc.getLatencySamples();
    const double sr = proc.getSampleRate();
    if (Registry::get().isTrackingBypassed())
        latencyLabel.setText ("Tracking Bypass  -  Latency 0");
    else
        latencyLabel.setText ("Latency " + juce::String (lat) + " smp" + (sr > 0.0 ? " (" + juce::String (1000.0 * lat / sr, 1) + " ms)" : juce::String()));

    auto* under = juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();
    hintLabel.setText (now < noticeUntilMs ? notice : hintFor (under != nullptr && (under == this || isParentOf (under)) ? under : nullptr));
}

void MainView::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.bg);
    auto top = getLocalBounds().removeFromTop (kHeaderH);
    g.setColour (p.bar);
    g.fillRect (top);
    g.setColour (p.line);
    g.drawHorizontalLine (top.getBottom() - 1, 0.0f, (float) getWidth());
    if (titleArea.getWidth() > 80 && ! listenMark.isVisible())
    {
        g.setFont (uiFont (22.0f, true));
        g.setColour (p.title);
        drawLine (g, juce::String (JucePlugin_Name).toUpperCase(), titleArea, juce::Justification::centred);
    }
    auto bottom = getLocalBounds().removeFromBottom (simple ? kHintH : kHintH + 36);
    g.setColour (p.bar);
    g.fillRect (bottom);
    g.setColour (p.line);
    g.drawHorizontalLine (bottom.getY(), 0.0f, (float) getWidth());
    if (! simple)
        g.drawHorizontalLine (bottom.getY() + 36, 0.0f, (float) getWidth());
}

void MainView::resized()
{
    if (simple) layoutSimple();
    else        layoutFull();
    if (saveOverlay != nullptr)
        saveOverlay->setBounds (getLocalBounds());
}

// The corner that resizes the window is not scaled with the view: the smaller the scale, the more of the view it covers.
int MainView::cornerWidth() const { return juce::roundToInt (std::ceil (18.0f / juce::jmax (0.1f, getTransform().mat00))) + 4; }

void MainView::layoutSimple()
{
    auto r = getLocalBounds();

    auto top = r.removeFromTop (kHeaderH).reduced (8, 6);
    gearButton.setBounds (top.removeFromRight (kGearW));
    top.removeFromRight (8);
    viewSwitch.setBounds (top.removeFromRight (kSwitchW));
    top.removeFromRight (10);
    bypassButton.setBounds (top.removeFromRight (78));
    top.removeFromRight (14);
    sourceButton.setBounds (top.removeFromRight (156));
    top.removeFromRight (7);
    auto name = top.removeFromRight (58);
    sourceLabel.setBounds (name.removeFromTop (19));
    sourceCaption.setBounds (name.withTrimmedTop (-1));
    presetBox.setBounds (top.removeFromLeft (juce::jlimit (246, 320, getWidth() / 4 - 30)));
    top.removeFromLeft (4);
    prevButton.setBounds (top.removeFromLeft (30));
    top.removeFromLeft (3);
    nextButton.setBounds (top.removeFromLeft (30));
    top.removeFromLeft (10);
    undoButton.setBounds (top.removeFromLeft (60));
    top.removeFromLeft (4);
    redoButton.setBounds (top.removeFromLeft (60));
    titleArea = top.reduced (8, 0);
    listenMark.setBounds (titleArea.withSizeKeepingCentre (juce::jmin (300, titleArea.getWidth()), titleArea.getHeight()));

    auto hint = r.removeFromBottom (kHintH).withTrimmedLeft (12).withTrimmedRight (cornerWidth());
    versionLabel.setBounds (hint.removeFromRight (110));
    hintLabel.setBounds (hint);
    strip.setBounds (r.removeFromBottom (SimpleStrip::kHeight));
    master.setBounds (r.removeFromRight (190));
    plot.setBounds (r);
    gdPanel.setVisible (false);
}

void MainView::layoutFull()
{
    auto r = getLocalBounds();

    auto top = r.removeFromTop (kHeaderH).reduced (8, 7);
    presetBox.setBounds (top.removeFromLeft (juce::jlimit (208, 250, getWidth() / 5)));
    top.removeFromLeft (4);
    prevButton.setBounds (top.removeFromLeft (26));
    top.removeFromLeft (2);
    nextButton.setBounds (top.removeFromLeft (26));
    top.removeFromLeft (4);
    saveButton.setBounds (top.removeFromLeft (46));
    top.removeFromLeft (8);
    undoButton.setBounds (top.removeFromLeft (48));
    top.removeFromLeft (3);
    redoButton.setBounds (top.removeFromLeft (48));
    top.removeFromLeft (8);
    aButton.setBounds (top.removeFromLeft (28));
    top.removeFromLeft (2);
    bButton.setBounds (top.removeFromLeft (28));
    top.removeFromLeft (3);
    copyButton.setBounds (top.removeFromLeft (48));
    // the switch and the gear stay where they are in the Simple view
    auto right = getLocalBounds().removeFromTop (kHeaderH).reduced (8, 6);
    gearButton.setBounds (right.removeFromRight (kGearW));
    right.removeFromRight (8);
    viewSwitch.setBounds (right.removeFromRight (kSwitchW));
    top.setRight (viewSwitch.getX() - 8);
    zoomMenu.setBounds (top.removeFromRight (22));
    top.removeFromRight (1);
    zoomButton.setBounds (top.removeFromRight (50));
    top.removeFromRight (6);
    maskButton.setBounds (top.removeFromRight (72));
    top.removeFromRight (6);
    analyzerMenu.setBounds (top.removeFromRight (22));
    top.removeFromRight (1);
    analyzerButton.setBounds (top.removeFromRight (74));
    titleArea = juce::Rectangle<int> (copyButton.getRight() + 8, 0, juce::jmax (0, analyzerButton.getX() - 16 - copyButton.getRight()), kHeaderH);

    auto hint = r.removeFromBottom (kHintH).withTrimmedLeft (10).withTrimmedRight (cornerWidth());
    latencyLabel.setBounds (hint.removeFromRight (230));
    hintLabel.setBounds (hint);

    auto split = r.removeFromBottom (36).reduced (10, 5);
    splitLabel.setBounds (split.removeFromLeft (48));
    sourceLabel.setBounds (split.removeFromLeft (54));
    split.removeFromLeft (6);
    sourceButton.setBounds (split.removeFromLeft (150));
    split.removeFromLeft (4);
    lockButton.setBounds (split.removeFromLeft (48));
    const int fw = 62;
    auto field = [&split, fw] (TextLabel& l, ValueField& f, int lw)
    {
        l.setBounds (split.removeFromLeft (lw));
        split.removeFromLeft (6);
        f.setBounds (split.removeFromLeft (fw));
    };
    field (sepLabel, sepField, 152);
    field (decayLabel, decayField, 122);
    field (smoothLabel, smoothField, 92);

    master.setBounds (r.removeFromRight (204));
    lastBandHeight = bands.getWantedHeight();
    bands.setBounds (r.removeFromBottom (lastBandHeight));
    plot.setBounds (r.reduced (4, 2));

    gdPanel.setVisible (proc.uiGdOpen);
    if (proc.uiGdOpen)
    {
        gdPanel.setBounds (master.getX() - GlobalDynPanel::kWidth - 4,
                           juce::jmax (kHeaderH + 4, master.getBottom() - GlobalDynPanel::kHeight - 60), GlobalDynPanel::kWidth, GlobalDynPanel::kHeight);
        gdPanel.toFront (false);
    }
}

//==============================================================================
FxAudioProcessorEditor::FxAudioProcessorEditor (FxAudioProcessor& p)
    : AudioProcessorEditor (p), proc (p), view (p)
{
    proc.editorOpened (true);
    setLookAndFeel (&lnf);
    addAndMakeVisible (view);
    view.onScaleChanged = [this] (float s) { applyScale (s); };
    setResizable (true, true);
    applyScale (theme->getScale());
}

FxAudioProcessorEditor::~FxAudioProcessorEditor()
{
    juce::PopupMenu::dismissAllActiveMenus();      // they are drawn with lnf
    view.onScaleChanged = nullptr;
    setLookAndFeel (nullptr);
    proc.editorOpened (false);
}

FxAudioProcessorEditor::Fit FxAudioProcessorEditor::fitInto (juce::Rectangle<int> area, int w, int h, float s) noexcept
{
    if (area.isEmpty())
        return { w, h, s };
    const float room = juce::jmin ((float) area.getWidth() / (float) kMinW, (float) area.getHeight() / (float) kMinH);
    const float used = juce::jmin (s, juce::jmax (0.5f, room));
    return { juce::jmin (w, juce::jmax (kMinW, (int) ((float) area.getWidth() / used))),
             juce::jmin (h, juce::jmax (kMinH, (int) ((float) area.getHeight() / used))), used };
}

juce::Rectangle<int>& FxAudioProcessorEditor::screenForTesting()
{
    static juce::Rectangle<int> area;
    return area;
}

juce::Rectangle<int> FxAudioProcessorEditor::roomOnScreen() const
{
    auto area = screenForTesting();
    if (area.isEmpty())
    {
        // where the window is, or, before it is on any screen, where the mouse is that opens it
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        const auto* d = isShowing() ? displays.getDisplayForRect (getScreenBounds()) : displays.getDisplayForPoint (juce::Desktop::getMousePosition());
        if (d == nullptr)
            d = displays.getPrimaryDisplay();
        if (d == nullptr)
            return {};
        area = d->userArea;
    }
    return area.withTrimmedTop (80);
}

// What was picked and stored stays as it is, and counts again on a larger screen: only this window is smaller.
void FxAudioProcessorEditor::applyScale (float s)
{
    const juce::ScopedValueSetter<bool> now (fitting, true);
    proc.uiWidth = juce::jlimit (kMinW, kMaxW, proc.uiWidth);
    proc.uiHeight = juce::jlimit (kMinH, kMaxH, proc.uiHeight);
    const auto fit = fitInto (roomOnScreen(), proc.uiWidth, proc.uiHeight, juce::jlimit (0.75f, 2.0f, s));
    scale = fit.scale;
    setResizeLimits (juce::roundToInt (kMinW * scale), juce::roundToInt (kMinH * scale), juce::roundToInt (kMaxW * scale), juce::roundToInt (kMaxH * scale));
    view.setTransform (juce::AffineTransform::scale (scale));
    given = { juce::roundToInt ((float) fit.w * scale), juce::roundToInt ((float) fit.h * scale) };
    setSize (given.x, given.y);
    resized();
    view.resized();                 // (the corner that resizes the window takes more or less of it now)
}

void FxAudioProcessorEditor::paint (juce::Graphics& g) { g.fillAll (pal().bg); }

void FxAudioProcessorEditor::resized()
{
    const int w = juce::roundToInt ((float) getWidth() / scale), h = juce::roundToInt ((float) getHeight() / scale);
    if (! fitting && given != juce::Point<int> (getWidth(), getHeight()))
    {
        given = {};
        proc.uiWidth = w;
        proc.uiHeight = h;
    }
    view.setBounds (0, 0, w, h);
}

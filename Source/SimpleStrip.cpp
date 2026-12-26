#include "SimpleStrip.h"

namespace fx
{

namespace
{
    constexpr float kValueSize = 27.0f, kNameSize = 21.0f, kCaptionSize = 17.5f;
}

SimpleStrip::SimpleStrip (FxAudioProcessor& p) : proc (p)
{
    auto& s = proc.apvts;
    controls.resize (kNumBands);
    for (int b = 0; b < kNumBands; ++b)
    {
        refs[b].init (s, b);
        chips.push_back (std::make_unique<Chip> (b));
        auto& chip = *chips.back();
        chip.onClick = [this, b]
        {
            if (b == shown) toggle (b);
            else if (onChoose) onChoose (b);
        };
        setHint (chip, ko (u8"밴드 ") + bandLabel (b) + (b == kBandHP ? ko (u8" (저음을 깎는 필터)") : b == kBandLP ? ko (u8" (고음을 깎는 필터)") : juce::String())
                           + ko (u8" — 클릭: 고르기   고른 밴드를 한 번 더 클릭: 켜기·끄기"));
        addAndMakeVisible (chip);

        auto& c = controls[(size_t) b];
        auto id = [b] (const char* w) { return pid::band (b, w); };
        const bool numbered = isNumbered (b);
        if (numbered)
        {
            c.shape = std::make_unique<ChoiceButton> (s, id ("type"), juce::StringArray { "Low Shelf|Lo Shelf", "Peak", "Notch", "High Shelf|Hi Shelf", "Tilt Shelf|Tilt", "Bandpass" });
            setHint (*c.shape, ko (u8"Type — Peak: 한 곳만   Shelf: 한쪽 전체   Tilt: 시소처럼   Notch: 좁게 파냄   Bandpass: 그 대역만 남김"));
            c.freq = std::make_unique<ValueField> (s, id ("freq"));
            setHint (*c.freq, ko (u8"Freq — 건드릴 주파수   드래그·휠: 조절   Ctrl: 정밀   더블클릭: 입력   Alt+클릭: 기본값"));
            c.streams = std::make_unique<PairField> (s, id ("gT"), id ("gN"));
            setHint (c.streams->t, ko (u8"Transient — 이 자리의 순간적인 소리(어택)만 올리거나 내립니다   드래그·휠: 조절   더블클릭: 입력"));
            setHint (c.streams->n, ko (u8"Tonal — 이 자리의 지속되는 소리(울림)만 올리거나 내립니다   드래그·휠: 조절   더블클릭: 입력"));
        }
        else
        {
            const bool hp = b == kBandHP;
            c.shape = std::make_unique<ChoiceButton> (s, id ("slope"), juce::StringArray { "6 dB/oct|6 dB", "12 dB/oct|12 dB", "24 dB/oct|24 dB", "36 dB/oct|36 dB", "48 dB/oct|48 dB" });
            setHint (*c.shape, ko (u8"Slope — 얼마나 가파르게 깎을지 (숫자가 클수록 가파르게)"));
            c.freq = std::make_unique<ValueField> (s, id ("freq"), Tint::Neutral, id ("freq2"));
            setHint (*c.freq, (hp ? ko (u8"Freq — 이 아래를 깎습니다") : ko (u8"Freq — 이 위를 깎습니다"))
                                  + ko (u8" (Transient·Tonal 함께)   드래그·휠: 조절   더블클릭: 입력"));
            c.streams = std::make_unique<PairField> (s, id ("freq"), id ("freq2"));
            const auto side = hp ? ko (u8"의 저음을 깎을 자리   드래그·휠: 조절   더블클릭: 입력") : ko (u8"의 고음을 깎을 자리   드래그·휠: 조절   더블클릭: 입력");
            setHint (c.streams->t, ko (u8"Transient — 순간적인 소리(어택)") + side);
            setHint (c.streams->n, ko (u8"Tonal — 지속되는 소리(울림)") + side);
        }
        setHint (*c.streams, ko (u8"화살표 — 드래그: Transient와 Tonal을 함께(차이 유지)   더블클릭: Tonal을 Transient에 맞춤"));
        c.q = std::make_unique<ValueField> (s, id ("qT"), Tint::Neutral, id ("qN"));
        setHint (*c.q, numbered ? ko (u8"Q — 건드릴 폭: 클수록 좁게, 작을수록 넓게   드래그·휠: 조절   더블클릭: 입력   Alt+클릭: 기본값")
                                : ko (u8"Q — 꺾이는 곳의 모양: 1.0이 기본, 클수록 뾰족하게   드래그·휠: 조절   더블클릭: 입력"));

        c.shape->setValueFont (23.0f, true);
        c.freq->setFontHeight (kValueSize);
        c.q->setFontHeight (kValueSize);
        c.streams->setFontHeight (numbered ? kValueSize : 24.0f);
        c.streams->setGripWidth (22);

        // whoever moves a value of a band that is off wants to hear it: the band goes on (not by a reset)
        auto wake = [this, b] (std::initializer_list<juce::RangedAudioParameter*> moved)
        {
            for (auto* m : moved)
                if (! refs[b].isOn() && std::abs (m->getValue() - m->getDefaultValue()) > 1.0e-5f)
                    toggle (b);
        };
        auto* shape = numbered ? refs[b].type : refs[b].slope;
        c.shape->onUserChange = [wake, shape] { wake ({ shape }); };
        c.freq->onUserChange = [this, wake, b] { wake ({ refs[b].freq[0], refs[b].freq[1] }); };
        c.q->onUserChange = [this, wake, b] { wake ({ refs[b].q[0], refs[b].q[1] }); };
        c.streams->onUserChange = [this, wake, b] { wake ({ isNumbered (b) ? refs[b].g[0] : refs[b].freq[0], isNumbered (b) ? refs[b].g[1] : refs[b].freq[1] }); };
        for (auto* x : std::initializer_list<juce::Component*> { c.shape.get(), c.freq.get(), c.q.get(), c.streams.get() })
            addChildComponent (*x);
    }
    setFontHeight (onButton, 22.0f);
    onButton.onClick = [this] { toggle (shown); };
    setHint (onButton, ko (u8"On / Off — 고른 밴드를 켜고 끕니다 (꺼도 값은 남습니다)"));
    addAndMakeVisible (onButton);
    show (1);
}

void SimpleStrip::toggle (int b) { setPlainGesture (refs[b].on, refs[b].isOn() ? 0.0f : 1.0f); }

void SimpleStrip::show (int band)
{
    shown = juce::jlimit (0, kNumBands - 1, band);
    for (int b = 0; b < kNumBands; ++b)
    {
        auto& c = controls[(size_t) b];
        for (auto* x : std::initializer_list<juce::Component*> { c.shape.get(), c.freq.get(), c.q.get(), c.streams.get() })
            x->setVisible (b == shown);
    }
    refresh();
    resized();
}

void SimpleStrip::refresh()
{
    const auto& p = pal();
    for (auto& chip : chips)
    {
        const bool on = refs[chip->band].isOn(), chosen = chip->band == shown;
        if (on != chip->on || chosen != chip->chosen)
        {
            chip->on = on;
            chip->chosen = chosen;
            chip->repaint();
        }
    }
    const auto& r = refs[shown];
    const bool on = r.isOn(), gain = r.hasGain() || ! isNumbered (shown);
    auto& c = controls[(size_t) shown];
    c.shape->setDimmed (! on);
    c.freq->setDimmed (! on);
    c.q->setDimmed (! on);
    c.streams->setEnabled (gain);
    c.streams->setDimmed (! on || ! gain);
    onButton.setButtonText (on ? "On" : "Off");
    onButton.setColour (juce::TextButton::buttonColourId, on ? p.buttonOn : p.field);
    onButton.setColour (juce::TextButton::textColourOffId, on ? p.buttonOnText : p.textDim);
    if (gain != hasGain)
    {
        hasGain = gain;
        resized();
    }
}

void SimpleStrip::resized()
{
    // from the smallest window on, the row grows with it until everything is comfortably large, then stays together in the middle
    const int w = juce::jmin (getWidth() - 28, 1460);
    auto r = getLocalBounds().withSizeKeepingCentre (w, getHeight()).withTrimmedTop (11);
    const int boxH = 44;
    auto boxes = r.removeFromTop (boxH);
    const float grow = juce::jlimit (0.0f, 1.0f, (float) (w - 1092) / 300.0f);
    auto wide = [grow] (int from, int to) { return from + juce::roundToInt (grow * (float) (to - from)); };

    const int chip = wide (40, 48), chipGap = wide (5, 7);
    const int shapeW = wide (116, 150), freqW = wide (126, 160), streamsW = wide (250, 320), qW = wide (104, 130), onW = wide (82, 110);
    const int used = 8 * chip + 7 * chipGap + shapeW + freqW + streamsW + qW + onW;
    const int gap = (w - used) / 5;

    labels.clear();
    auto label = [this, boxH] (juce::Rectangle<int> box, const juce::String& name, const juce::String& caption, int tint = 0)
    {
        labels.push_back ({ box.translated (0, boxH + 3).withHeight (48), name, caption, tint });
    };
    auto chipArea = boxes.removeFromLeft (8 * chip + 7 * chipGap);
    label (chipArea, "Band", ko (u8"밴드 고르기 (한 번 더 누르면 켜고 끔)"));
    for (auto& ch : chips)
    {
        ch->setBounds (chipArea.removeFromLeft (chip));
        chipArea.removeFromLeft (chipGap);
    }

    auto& c = controls[(size_t) shown];
    const bool numbered = isNumbered (shown), hp = shown == kBandHP;
    boxes.removeFromLeft (gap);
    auto a = boxes.removeFromLeft (shapeW);
    c.shape->setBounds (a);
    label (a, numbered ? "Type" : "Slope", numbered ? ko (u8"모양") : ko (u8"기울기"));
    boxes.removeFromLeft (gap);
    a = boxes.removeFromLeft (freqW);
    c.freq->setBounds (a);
    label (a, "Freq", numbered ? ko (u8"건드릴 주파수") : ko (u8"둘 다 함께"));
    boxes.removeFromLeft (gap);
    a = boxes.removeFromLeft (streamsW);
    c.streams->setBounds (a);
    const auto cut = hp ? ko (u8"이 아래를 깎음") : ko (u8"이 위를 깎음"), none = ko (u8"이 모양엔 없음");
    label (c.streams->t.getBounds() + a.getPosition(), "Transient", ! numbered ? cut : hasGain ? ko (u8"순간적인 소리") : none, 1);
    label (c.streams->n.getBounds() + a.getPosition(), "Tonal", ! numbered ? cut : hasGain ? ko (u8"지속되는 소리") : none, 2);
    boxes.removeFromLeft (gap);
    a = boxes.removeFromLeft (qW);
    c.q->setBounds (a);
    label (a, "Q", numbered ? ko (u8"폭 (클수록 좁게)") : ko (u8"꺾이는 모양"));
    a = boxes.removeFromRight (onW);
    onButton.setBounds (a);
    label (a, "On / Off", ko (u8"켜고 끄기"));
    repaint();
}

void SimpleStrip::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.bar);
    g.setColour (p.line);
    g.drawHorizontalLine (0, 0.0f, (float) getWidth());
    for (auto& l : labels)
    {
        auto area = l.area;
        g.setFont (uiFont (kNameSize, true));
        g.setColour (tintText (l.tint == 1 ? Tint::Transient : l.tint == 2 ? Tint::Tonal : Tint::Neutral));
        drawLine (g, l.name, area.removeFromTop (25), juce::Justification::centred);
        g.setFont (uiFont (kCaptionSize));
        g.setColour (p.textDim);
        drawLine (g, l.caption, area.removeFromTop (22), juce::Justification::centred);
    }
}

void SimpleStrip::Chip::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto& p = pal();
    const auto c = buttonFill (on ? p.buttonOn : p.field, over, down);
    const auto r = getLocalBounds().toFloat().reduced (1.5f);
    g.setColour (c);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (chosen ? p.title : p.line);
    g.drawRoundedRectangle (r, 5.0f, chosen ? 3.0f : 1.0f);
    g.setColour (readableOn (c, on ? p.buttonOnText : p.textDim));
    g.setFont (uiFont (23.0f, true));
    drawLine (g, getName(), getLocalBounds(), juce::Justification::centred);
}

//==============================================================================
void ListenMark::setModes (const juce::StringArray& names)
{
    // "LISTEN: DELTA"; two or more in the same room: "DELTA +1"
    auto t = names[0];
    if (names.size() > 1)
        t = (t.contains (": ") ? t.fromFirstOccurrenceOf (": ", false, false) : t.replace ("TRACKING BYPASS", "TRACKING")) + " +" + juce::String (names.size() - 1);
    if (t != text)
    {
        text = t;
        setHint (*this, names.joinIntoString (", ") + ko (u8" — 평소 출력이 아닌 소리를 듣는 중입니다. 누르면 끕니다"));
        repaint();
    }
    setVisible (names.size() > 0);
}

void ListenMark::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto& p = pal();
    const auto c = buttonFill (p.bypassOn, over, down);
    g.setColour (c);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
    g.setColour (inkOn (c));
    auto r = getLocalBounds();
    const auto more = ko (u8"누르면 끕니다");
    const auto bold = uiFont (17.0f, true), plain = uiFont (15.0f);
    const float one = textWidth (bold, text), two = textWidth (plain, more);
    if (one + two + 34.0f <= (float) getWidth())
    {
        auto line = r.toFloat().withSizeKeepingCentre (one + two + 14.0f, (float) getHeight());
        g.setFont (bold);
        drawLine (g, text, line, juce::Justification::centredLeft);
        g.setFont (plain);
        drawLine (g, more, line, juce::Justification::centredRight);
        return;
    }
    g.setFont (uiFont (15.5f, true));
    drawLine (g, text, r.removeFromTop (getHeight() / 2 + 1), juce::Justification::centred);
    g.setFont (uiFont (14.0f));
    drawLine (g, more, r.translated (0, -1), juce::Justification::centred);
}

} // namespace fx

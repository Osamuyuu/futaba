#include "Widgets.h"

namespace fx
{

juce::Colour tintText (Tint t) noexcept
{
    const auto& p = pal();
    switch (t)
    {
        case Tint::Transient: return p.transientText;
        case Tint::Tonal:     return p.tonalText;
        case Tint::Neutral:
        default:              return p.text;
    }
}

namespace
{
    // How far a wheel message turned the wheel: 1 = one notch of an ordinary wheel, upwards positive. That is 120 units on
    // Windows, which JUCE hands over as 0.234. On a Mac the events of a trackpad are marked smooth; those of a mouse wheel
    // come in another unit: one step each. (With Shift held a Mac turns the wheel sideways.)
    float notchesOf (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) noexcept
    {
        constexpr float notch = 0.5f * 120.0f / 256.0f;
        const float d = juce::exactlyEqual (w.deltaY, 0.0f) && e.mods.isShiftDown() ? w.deltaX : w.deltaY;
       #if JUCE_MAC
        const bool partOfNotch = w.isSmooth;
       #else
        const bool partOfNotch = true;
       #endif
        const float steps = partOfNotch ? juce::jmin (1.0f, std::abs (d) / notch) : 1.0f;
        return d > 0.0f ? steps : d < 0.0f ? -steps : 0.0f;
    }
}

int WheelRun::take (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (w.isInertial || e.mods.isAnyMouseButtonDown())
        return 0;
    const float d = notchesOf (e, w);
    if (juce::exactlyEqual (d, 0.0f))
        return 0;
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (now - lastMs > 700.0)            // a new run: an undo step of its own
    {
        lastAction = -1;
        sum = 0.0f;
    }
    lastMs = now;
    if ((d > 0.0f) != (sum > 0.0f))      // the other way: from here
        sum = 0.0f;
    sum += d;
    const int whole = (int) (sum + (d > 0.0f ? 0.001f : -0.001f));
    sum -= (float) whole;
    return whole;
}

void copyHint (juce::Component& to, const juce::Component& from) { to.getProperties().set ("hint", from.getProperties()["hint"]); }

//==============================================================================
juce::Component*& menuParentForTesting()
{
    static juce::Component* parent = nullptr;
    return parent;
}

void showMenu (juce::PopupMenu menu, juce::Component& target, std::function<void (int)> chosen, bool atMouse)
{
    menu.setLookAndFeel (&target.getLookAndFeel());
    auto options = juce::PopupMenu::Options().withTargetComponent (&target);
    if (atMouse)
        options = options.withMousePosition();
    if (auto* parent = menuParentForTesting())
        options = options.withParentComponent (parent);
    menu.showMenuAsync (options, std::move (chosen));
}

void dropKeyboardFocus (juce::Component& c)
{
    if (dynamic_cast<juce::Button*> (&c) != nullptr || dynamic_cast<juce::ComboBox*> (&c) != nullptr)
        c.setWantsKeyboardFocus (false);
    for (auto* child : c.getChildren())
        dropKeyboardFocus (*child);
}

//==============================================================================
namespace
{
    juce::Component::SafePointer<ValueField>& typingIn()      // the field whose text box is open
    {
        static juce::Component::SafePointer<ValueField> field;
        return field;
    }
}

ValueField::ValueField (juce::AudioProcessorValueTreeState& s, const juce::String& id, Tint t, const juce::String& partnerID)
    : param (s.getParameter (id)),
      partner (partnerID.isNotEmpty() ? s.getParameter (partnerID) : nullptr),
      processor (s.processor),
      attachment (*param, [this] (float) { repaint(); }, nullptr),
      tint (t)
{
    jassert (param != nullptr);
    if (partner != nullptr)
        partnerAttachment = std::make_unique<juce::ParameterAttachment> (*partner, [this] (float) { repaint(); }, nullptr);
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
}

ValueField::~ValueField() { endDrag(); }       // closed in the middle of a drag: the host must not be left with an open gesture

namespace
{
    juce::String shortened (const juce::String& text)
    {
        return text.replace (" dB", "").replace (" ms", "ms").replace (" s", "s").replace (" %", "%").replace (" Hz", "").replace (" kHz", "k");
    }

    // "35.0 Hz" and "60.0 Hz" side by side in one box: "35 / 60"
    juce::String shortest (const juce::String& text)
    {
        auto t = shortened (text);
        const bool k = t.endsWithChar ('k');
        t = t.trimCharactersAtEnd ("k");
        if (t.containsChar ('.'))
            t = t.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
        return k ? t + "k" : t;
    }

    // the same with one digit less: "1.3k"
    juce::String rounded (const juce::String& text)
    {
        const auto t = shortest (text);
        const double v = t.getDoubleValue();
        return (std::abs (v) < 10.0 ? juce::String (v, 1) : juce::String (juce::roundToInt (v))) + (t.endsWithChar ('k') ? "k" : "");
    }
}

bool ValueField::isTwo() const { return partner != nullptr && partner->getCurrentValueAsText() != param->getCurrentValueAsText(); }

// As much of the value as the box has room for: the letters do not get smaller, the unit goes.
juce::String ValueField::getShownText() const
{
    const auto text = param->getCurrentValueAsText();
    juce::StringArray forms;
    if (isTwo())
    {
        const auto other = partner->getCurrentValueAsText();
        forms = { shortest (text) + " / " + shortest (other), rounded (text) + " / " + rounded (other) };
    }
    else
    {
        const auto brief = shortened (text);
        if (! compact) forms.add (text);
        forms.addArray (juce::StringArray { brief, brief.replace ("ms", ""), brief.replace (".0:1", ":1"), brief.upToFirstOccurrenceOf (":", false, false) });
    }
    for (auto& f : forms)
        if (getWidth() <= 0 || textWidth (getFont(), f) <= (float) getWidth() - 4.0f)
            return f;
    return forms[forms.size() - 1];
}

void ValueField::paint (juce::Graphics& g)
{
    const auto& p = pal();
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    const float corner = getHeight() > 32 ? 5.0f : 3.0f;
    g.setColour (p.field);
    g.fillRoundedRectangle (r, corner);
    g.setColour (dragging ? p.accent : p.line);
    g.drawRoundedRectangle (r, corner, dragging ? 1.5f : 1.0f);
    if (editor != nullptr)
        return;
    const auto c = tintText (tint);
    g.setColour (dimmed || ! isEnabled() ? faded (c, p.field) : c);
    g.setFont (getFont());
    drawLine (g, getShownText(), getLocalBounds(), juce::Justification::centred);
}

void ValueField::resized()
{
    if (editor != nullptr)
        editor->setBounds (getLocalBounds());
}

void ValueField::mouseDown (const juce::MouseEvent& e)
{
    clickedOn (this);       // before this click's own step, gesture and start values
    if (! isEnabled() || otherButton (e.mods))
        return;
    if (e.mods.isAltDown())
    {
        beginEarlyUserAction (processor);
        setBoth (param->getDefaultValue(), partner != nullptr ? partner->getDefaultValue() : 0.0f);
        return;
    }
    startNorm = param->getValue();
    startPartner = partner != nullptr ? partner->getValue() : 0.0f;
    startPx = lastPx = 0.0f;
    dragFine = isFine (e.mods);
    dragging = true;
    beginGesture();
    repaint();
}

void ValueField::beginGesture()
{
    attachment.beginGesture();
    if (partnerAttachment != nullptr)
        partnerAttachment->beginGesture();
}

// Two values move by the same amount and stop where the first one reaches its end, so that their distance survives.
void ValueField::moveFrom (float norm, float partnerNorm, float d)
{
    if (partner == nullptr)
    {
        attachment.setValueAsPartOfGesture (param->convertFrom0to1 (juce::jlimit (0.0f, 1.0f, norm + d)));
        return;
    }
    d = juce::jlimit (-juce::jmin (norm, partnerNorm), 1.0f - juce::jmax (norm, partnerNorm), d);
    attachment.setValueAsPartOfGesture (param->convertFrom0to1 (norm + d));
    partnerAttachment->setValueAsPartOfGesture (partner->convertFrom0to1 (partnerNorm + d));
}

void ValueField::setBoth (float norm, float partnerNorm)
{
    attachment.setValueAsCompleteGesture (param->convertFrom0to1 (norm));
    if (partner != nullptr)
        partnerAttachment->setValueAsCompleteGesture (partner->convertFrom0to1 (partnerNorm));
    if (onUserChange) onUserChange();
}

void ValueField::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    // the value goes by the distance from where the drag began. When Ctrl or Shift is pressed or let go on the way, the
    // drag begins anew from there: measured with the new factor, the whole way so far would make the value jump
    const float px = (float) (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY());
    if (isFine (e.mods) != dragFine)
    {
        dragFine = ! dragFine;
        startNorm = param->getValue();
        startPartner = partner != nullptr ? partner->getValue() : 0.0f;
        startPx = lastPx;
    }
    lastPx = px;
    moveFrom (startNorm, startPartner, (px - startPx) / (dragFine ? 1500.0f : 220.0f));
    if (onUserChange) onUserChange();
}

void ValueField::mouseUp (const juce::MouseEvent&) { endDrag(); }

void ValueField::endDrag()
{
    if (! dragging)
        return;
    dragging = false;
    attachment.endGesture();
    if (partnerAttachment != nullptr)
        partnerAttachment->endGesture();
    repaint();
}

// One notch is a 120th of the whole way: half a decibel of gain, a semitone of frequency.
void ValueField::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! isEnabled() || isEditing() || dragging)
        return;
    const int notches = wheel.take (e, w);
    if (notches == 0)
        return;
    clickedOn (this);
    const float step = (float) notches / (isFine (e.mods) ? 820.0f : 120.0f);
    const float from = param->getValue(), fromPartner = partner != nullptr ? partner->getValue() : 0.0f;
    float d = step;
    // "Auto" fills the lowest part of a scale, and a fine step can be less than the value's own: as many as it takes to move it
    for (int i = 0; i < 40 && std::abs (param->convertTo0to1 (param->convertFrom0to1 (juce::jlimit (0.0f, 1.0f, from + d))) - from) < 1.0e-6f; ++i)
        d += step;
    wheelEdit (processor, wheel, [&]
    {
        beginGesture();
        moveFrom (from, fromPartner, d);
        attachment.endGesture();
        if (partnerAttachment != nullptr)
            partnerAttachment->endGesture();
        if (onUserChange) onUserChange();
    });
    repaint();
}

void ValueField::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (isEnabled() && ! e.mods.isAltDown() && ! otherButton (e.mods))
        showEditor();
}

void ValueField::showEditor()
{
    if (editor != nullptr)
        return;
    editor = std::make_unique<juce::TextEditor>();
    textShown = isTwo() ? shortest (param->getCurrentValueAsText()) + " / " + shortest (partner->getCurrentValueAsText()) : param->getCurrentValueAsText();
    const auto font = getFont();
    editor->setFont (font);
    editor->setJustification (juce::Justification::centred);
    editor->setText (textShown, false);
    editor->setColour (juce::TextEditor::outlineColourId, pal().accent);
    editor->setColour (juce::TextEditor::focusedOutlineColourId, pal().accent);
    editor->setIndents (1, juce::jmax (1, juce::roundToInt (((float) getHeight() - font.getHeight()) * 0.5f) - 1));
    addAndMakeVisible (*editor);
    editor->setBounds (getLocalBounds());
    editor->selectAll();
    editor->onReturnKey = [this] { closeEditor (true); };
    editor->onEscapeKey = [this] { closeEditor (false); };
    editor->onFocusLost = [this] { closeEditor (true); };
    typingIn() = this;
    editor->grabKeyboardFocus();
}

void ValueField::clickedOn (const juce::Component* c)
{
    if (auto* field = typingIn().getComponent())
        if (field->isEditing() && c != field && ! field->isParentOf (c))
            field->closeEditor (true);
}

void ValueField::commitText (const juce::String& text)
{
    // (text that is no value for this parameter reads as the value it has: Params.cpp)
    if (text.trim().isEmpty())
        return;
    const bool two = partner != nullptr && text.containsChar ('/');
    const float v = juce::jlimit (0.0f, 1.0f, param->getValueForText (two ? text.upToFirstOccurrenceOf ("/", false, false) : text));
    // one value for two parameters goes to both; what is no value leaves both as they are
    const bool same = std::abs (v - param->getValue()) < 1.0e-6f;
    const float v2 = partner == nullptr ? 0.0f
                   : two ? juce::jlimit (0.0f, 1.0f, partner->getValueForText (text.fromFirstOccurrenceOf ("/", false, false)))
                   : same && ! text.containsAnyOf ("0123456789") ? partner->getValue() : v;
    if (same && (partner == nullptr || std::abs (v2 - partner->getValue()) < 1.0e-6f))
        return;
    setBoth (v, v2);
}

void ValueField::closeEditor (bool apply)
{
    if (editor == nullptr)
        return;
    const auto text = editor->getText();
    auto old = std::move (editor);       // the callbacks above may fire again while it goes away
    old->onFocusLost = nullptr;
    removeChildComponent (old.get());
    juce::MessageManager::callAsync ([o = std::shared_ptr<juce::TextEditor> (std::move (old))] {});
    // left as it was: nothing is set. (The text shows fewer digits than the value has; taking it over would round it.)
    if (apply && text != textShown)
        commitText (text);
    repaint();
}

//==============================================================================
PairField::PairField (juce::AudioProcessorValueTreeState& s, const juce::String& idT, const juce::String& idN)
    : t (s, idT, Tint::Transient), n (s, idN, Tint::Tonal), processor (s.processor)
{
    addAndMakeVisible (t);
    addAndMakeVisible (n);
    t.onUserChange = n.onUserChange = [this] { if (onUserChange) onUserChange(); };
    describe ({});
}

void PairField::describe (const juce::String& what)
{
    description = what;
    const auto pre = what.isEmpty() ? juce::String() : what + " | ";
    setHint (t, pre + ko (u8"초록 = Transient  드래그·휠  Ctrl: 정밀  더블클릭: 입력  Alt+클릭: 기본값"));
    setHint (n, pre + ko (u8"파랑 = Tonal  드래그·휠  Ctrl: 정밀  더블클릭: 입력  Alt+클릭: 기본값"));
    setHint (*this, pre + ko (u8"화살표  드래그: 둘 함께 (차이 유지)  더블클릭: Tonal을 Transient에 맞춤"));
}

void PairField::resized()
{
    auto r = getLocalBounds();
    const int gw = gripWidth > 0 ? gripWidth : juce::jlimit (10, 16, getWidth() / 8);
    const int fw = (getWidth() - gw) / 2;
    t.setBounds (r.removeFromLeft (fw));
    n.setBounds (r.removeFromRight (fw));
    grip = r;
}

void PairField::paint (juce::Graphics& g)
{
    const auto& p = pal();
    const auto c = grip.toFloat().getCentre();
    g.setColour (linking ? p.accentText : isEnabled() ? p.textDim : faded (p.textDim, p.bar));
    // two small arrows: the link grip
    juce::Path a;
    const float k = juce::jlimit (1.0f, 1.6f, (float) getHeight() / 26.0f);
    a.addTriangle (c.x - 3.5f * k, c.y - 2.0f * k, c.x + 3.5f * k, c.y - 2.0f * k, c.x, c.y - 6.5f * k);
    a.addTriangle (c.x - 3.5f * k, c.y + 2.0f * k, c.x + 3.5f * k, c.y + 2.0f * k, c.x, c.y + 6.5f * k);
    g.fillPath (a);
}

void PairField::beginLinked()
{
    startT = t.getParameter()->getValue();
    startN = n.getParameter()->getValue();
    t.getParameter()->beginChangeGesture();
    n.getParameter()->beginChangeGesture();
    linking = true;
    repaint();
}

void PairField::dragLinked (float d)
{
    // both move by the same amount; stop where the first one reaches its end so the offset survives
    d = juce::jlimit (-juce::jmin (startT, startN), 1.0f - juce::jmax (startT, startN), d);
    t.getParameter()->setValueNotifyingHost (startT + d);
    n.getParameter()->setValueNotifyingHost (startN + d);
    if (onUserChange) onUserChange();
}

void PairField::endLinked()
{
    if (! linking)
        return;
    t.getParameter()->endChangeGesture();
    n.getParameter()->endChangeGesture();
    linking = false;
    repaint();
}

void PairField::mouseDown (const juce::MouseEvent& e)
{
    ValueField::clickedOn (this);       // before this click's own step, gestures and start values
    if (! isEnabled() || otherButton (e.mods))
        return;
    if (e.mods.isAltDown())
    {
        beginEarlyUserAction (processor);
        for (auto* f : { &t, &n })
            setPlainGesture (f->getParameter(), f->getParameter()->convertFrom0to1 (f->getParameter()->getDefaultValue()));
        if (onUserChange) onUserChange();
        return;
    }
    startPx = lastPx = 0.0f;
    dragFine = isFine (e.mods);
    beginLinked();
}

void PairField::mouseDrag (const juce::MouseEvent& e)
{
    if (! linking)
        return;
    const float px = (float) (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY());
    if (isFine (e.mods) != dragFine)              // from here on with the other factor (see ValueField::mouseDrag)
    {
        dragFine = ! dragFine;
        startT = t.getParameter()->getValue();
        startN = n.getParameter()->getValue();
        startPx = lastPx;
    }
    lastPx = px;
    dragLinked ((px - startPx) / (dragFine ? 1500.0f : 220.0f));
}

void PairField::mouseUp (const juce::MouseEvent&) { endLinked(); }

void PairField::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (isEnabled() && ! otherButton (e.mods))
    {
        setPlainGesture (n.getParameter(), plainValue (t.getParameter()));
        if (onUserChange) onUserChange();
    }
}

//==============================================================================
ChoiceButton::ChoiceButton (juce::AudioProcessorValueTreeState& s, const juce::String& id, juce::StringArray names)
    : LeftOnly (id),
      param (dynamic_cast<juce::AudioParameterChoice*> (s.getParameter (id))),
      attachment (*param, [this] (float) { repaint(); }, nullptr),
      shortNames (std::move (names))
{
    jassert (param != nullptr);
}

int ChoiceButton::getIndex() const { return param->getIndex(); }

void ChoiceButton::setIndex (int i)
{
    attachment.setValueAsCompleteGesture ((float) juce::jlimit (0, param->choices.size() - 1, i));
    if (onUserChange) onUserChange();
}

juce::String ChoiceButton::getShownText() const
{
    const int i = getIndex();
    juce::StringArray forms;
    forms.addTokens (i < shortNames.size() ? shortNames[i] : param->choices[i], "|", {});
    for (auto& f : forms)
        if (textWidth (uiFont (fontHeight, isBold), f) <= (float) textRoom())
            return f;
    return forms[forms.size() - 1];
}

void ChoiceButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto& p = pal();
    getLookAndFeel().drawButtonBackground (g, *this, p.field, over, down);
    const auto c = colourFor ? colourFor (getIndex()) : p.text;
    g.setColour (isEnabled() && ! dimmed ? c : faded (c, p.field));
    g.setFont (uiFont (fontHeight, isBold));
    drawLine (g, getShownText(), getLocalBounds().withTrimmedRight (getWidth() - 6 - textRoom()), juce::Justification::centred);
    if (hasArrow())
    {
        const float k = fontHeight / 11.5f, ax = (float) getWidth() - 9.0f * k, ay = (float) getHeight() * 0.5f;
        juce::Path a;
        a.addTriangle (ax - 3.5f * k, ay - 2.0f * k, ax + 3.5f * k, ay - 2.0f * k, ax, ay + 2.5f * k);
        g.setColour (p.textDim);
        g.fillPath (a);
    }
}

juce::PopupMenu ChoiceButton::createMenu() const
{
    juce::PopupMenu m;
    for (int i = 0; i < param->choices.size(); ++i)
        m.addItem (i + 1, param->choices[i], itemEnabled ? itemEnabled (i) : true, i == getIndex());
    return m;
}

void ChoiceButton::clicked()
{
    juce::Component::SafePointer<ChoiceButton> safe (this);
    showMenu (createMenu(), *this, [safe] (int r) { if (safe != nullptr && r > 0) safe->setIndex (r - 1); });
}

//==============================================================================
ParamToggle::ParamToggle (juce::AudioProcessorValueTreeState& s, const juce::String& id, const juce::String& label)
    : PlainButton (label), attachment (s, id, *this)
{
    setClickingTogglesState (true);
}

//==============================================================================
ViewSwitch::ViewSwitch()
{
    for (auto* b : { &simple, &full })
    {
        b->onClick = [this, b] { if (onChoose) onChoose (b->isLeft); };
        addAndMakeVisible (*b);
    }
}

void ViewSwitch::resized()
{
    auto r = getLocalBounds();
    simple.setBounds (r.removeFromLeft (r.getWidth() * 9 / 20));      // (the other one needs room for its number)
    full.setBounds (r);
}

void ViewSwitch::setState (bool simpleView, int hidden)
{
    const auto text = simpleView && hidden > 0 ? "Full (" + juce::String (hidden) + ")" : juce::String ("Full");
    if (simple.getToggleState() == simpleView && full.getToggleState() != simpleView && full.text == text)
        return;
    simple.setToggleState (simpleView, juce::dontSendNotification);
    full.setToggleState (! simpleView, juce::dontSendNotification);
    full.text = text;
    full.marked = hidden > 0;
    repaint();
}

void ViewSwitch::Half::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto& p = pal();
    const bool lit = getToggleState();
    const auto c = buttonFill (lit ? p.chosen : p.field, over, down);
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    if (! lit)      // (the outline of the lit half goes all the way round, the other one leaves the middle to it)
        r = r.withTrimmedRight (isLeft ? -0.5f : 0.0f).withTrimmedLeft (isLeft ? 0.0f : -0.5f);
    juce::Path shape;
    shape.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), 4.0f, 4.0f, isLeft, ! isLeft, isLeft, ! isLeft);
    g.setColour (c);
    g.fillPath (shape);
    g.setColour (lit ? p.chosenLine : p.line);
    g.strokePath (shape, juce::PathStrokeType (1.0f));
    g.setColour (readableOn (c, lit ? p.buttonOnText : marked ? p.accentText : p.text));
    g.setFont (uiFont (15.0f, true));
    drawLine (g, text, getLocalBounds(), juce::Justification::centred);
}

//==============================================================================
namespace
{
    juce::Path makeGear (float cx, float cy, float outerR)
    {
        juce::Path gear;
        const int teeth = 8;
        const float innerR = outerR * 0.74f, holeR = outerR * 0.36f;
        const float step = juce::MathConstants<float>::twoPi / (float) teeth;
        auto at = [cx, cy] (float r, float a) { return juce::Point<float> (cx + r * std::sin (a), cy - r * std::cos (a)); };
        for (int k = 0; k < teeth; ++k)
        {
            const float a = (float) k * step;
            const auto p0 = at (innerR, a - step * 0.30f);
            if (k == 0) gear.startNewSubPath (p0);
            else        gear.lineTo (p0);
            gear.lineTo (at (outerR, a - step * 0.17f));
            gear.lineTo (at (outerR, a + step * 0.17f));
            gear.lineTo (at (innerR, a + step * 0.30f));
        }
        gear.closeSubPath();
        gear.addEllipse (cx - holeR, cy - holeR, holeR * 2.0f, holeR * 2.0f);
        gear.setUsingNonZeroWinding (false);
        return gear;
    }
}

void GearButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    getLookAndFeel().drawButtonBackground (g, *this, pal().field, over, down);
    const auto r = getLocalBounds().toFloat();
    g.setColour (over || down ? pal().text : pal().textDim);
    g.fillPath (makeGear (r.getCentreX(), r.getCentreY(), juce::jmin (r.getWidth(), r.getHeight()) * 0.31f));
}

//==============================================================================
void PresetBox::showPopup()
{
    if (! isEnabled())
        return;
    if (onOpen) onOpen();
    auto menu = *getRootMenu();
    const int now = getSelectedId();
    for (juce::PopupMenu::MenuItemIterator i (menu, true); i.next();)
        if (auto& item = i.getItem(); item.itemID != 0)
            item.isTicked = item.itemID == now;
    menu.setLookAndFeel (&getLookAndFeel());
    auto options = juce::PopupMenu::Options().withTargetComponent (this).withItemThatMustBeVisible (now).withInitiallySelectedItem (now)
                                             .withMinimumWidth (getWidth()).withMaximumNumColumns (1);
    if (auto* parent = menuParentForTesting())
        options = options.withParentComponent (parent);
    juce::Component::SafePointer<PresetBox> safe (this);
    menu.showMenuAsync (options, [safe] (int id)
    {
        if (safe == nullptr)
            return;
        safe->hidePopup();
        if (id > 0 && safe->onChoose) safe->onChoose (id);
    });
}

//==============================================================================
SaveOverlay::SaveOverlay (std::function<Result (const juce::String&, bool)> onSave, std::function<void()> onCancel)
    : save (std::move (onSave)), cancel (std::move (onCancel))
{
    title.setFont (uiFont (15.0f, true));
    addAndMakeVisible (title);

    nameEditor.setFont (uiFont (15.0f));
    nameEditor.setIndents (6, 6);
    nameEditor.onReturnKey = [this] { pressSave(); };
    nameEditor.onTextChange = [this] { ask (ko (u8"프리셋 이름"), ko (u8"저장")); };      // another name: a new question
    nameEditor.onEscapeKey = [this] { cancel(); };
    addAndMakeVisible (nameEditor);

    cancelButton.setButtonText (ko (u8"취소"));
    saveButton.onClick = [this] { pressSave(); };
    cancelButton.onClick = [this] { cancel(); };
    addAndMakeVisible (saveButton);
    addAndMakeVisible (cancelButton);
    ask (ko (u8"프리셋 이름"), ko (u8"저장"));
}

void SaveOverlay::ask (const juce::String& titleText, const juce::String& buttonText)
{
    askedFor = {};
    title.setText (titleText, juce::dontSendNotification);
    saveButton.setButtonText (buttonText);
}

void SaveOverlay::pressSave()
{
    const auto name = nameEditor.getText().trim();
    if (name.isEmpty())
        return;
    switch (save (name, name == askedFor))
    {
        case Result::saved:       break;                      // (the owner closes the dialog)
        case Result::factoryName: ask (ko (u8"기본 프리셋과 같은 이름은 쓸 수 없습니다"), ko (u8"저장")); break;
        case Result::exists:
            ask (ko (u8"같은 이름의 프리셋이 있습니다. 덮어쓸까요?"), ko (u8"덮어쓰기"));
            askedFor = name;
            break;
        case Result::failed:      ask (ko (u8"저장하지 못했습니다. 이름이나 폴더 권한을 확인하세요"), ko (u8"저장")); break;
    }
}

static constexpr int kBoxW = 470, kBoxH = 142;

void SaveOverlay::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.overlayVeil);
    auto box = getLocalBounds().withSizeKeepingCentre (kBoxW, kBoxH).toFloat();
    g.setColour (p.overlayBox);
    g.fillRoundedRectangle (box, 6.0f);
    g.setColour (p.line);
    g.drawRoundedRectangle (box, 6.0f, 1.0f);
}

void SaveOverlay::resized()
{
    auto box = getLocalBounds().withSizeKeepingCentre (kBoxW, kBoxH).reduced (16, 14);
    title.setBounds (box.removeFromTop (28));
    box.removeFromTop (6);
    nameEditor.setBounds (box.removeFromTop (34));
    box.removeFromTop (12);
    auto row = box.removeFromTop (32);
    cancelButton.setBounds (row.removeFromRight (88));
    row.removeFromRight (8);
    saveButton.setBounds (row.removeFromRight (88));
}

void SaveOverlay::focus() { nameEditor.grabKeyboardFocus(); }

//==============================================================================
void TextLabel::paint (juce::Graphics& g)
{
    const auto c = colour ? colour() : pal().textDim;
    g.setColour (isEnabled() ? c : faded (c, pal().bar));
    g.setFont (getFont());
    drawLine (g, text, getLocalBounds(), just);
}

} // namespace fx

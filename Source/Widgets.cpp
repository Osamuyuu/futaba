#include "Widgets.h"

namespace fx
{

juce::Colour tintColour (Tint t) noexcept
{
    const auto& p = pal();
    switch (t)
    {
        case Tint::Transient: return p.transient;
        case Tint::Tonal:     return p.tonal;
        case Tint::Both:      return p.both;
        case Tint::Neutral:
        default:              return p.text;
    }
}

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

ValueField::ValueField (juce::AudioProcessorValueTreeState& s, const juce::String& id, Tint t)
    : param (s.getParameter (id)),
      processor (s.processor),
      attachment (*param, [this] (float) { repaint(); }, nullptr),
      tint (t)
{
    jassert (param != nullptr);
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
}

ValueField::~ValueField()
{
    if (dragging)       // closed in the middle of a drag: the host must not be left with an open gesture
        attachment.endGesture();
}

juce::String ValueField::getShownText() const
{
    auto text = param->getCurrentValueAsText();
    if (compact)
        text = text.replace (" dB", "").replace (" ms", "ms").replace (" s", "s").replace (" %", "%").replace (" Hz", "").replace (" kHz", "k");
    return text;
}

void ValueField::paint (juce::Graphics& g)
{
    const auto& p = pal();
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    if (boxed)
    {
        g.setColour (p.field);
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (dragging ? p.accent : p.line);
        g.drawRoundedRectangle (r, 3.0f, 1.0f);
    }
    if (editor != nullptr)
        return;
    auto c = tint == Tint::Neutral ? p.text : tintColour (tint);
    if (tint != Tint::Neutral && p.light)
        c = c.darker (0.25f);
    g.setColour (c.withMultipliedAlpha (dimmed || ! isEnabled() ? 0.38f : 1.0f));
    const auto shown = getShownText();
    const bool bold = tint != Tint::Neutral;
    float size = juce::jmin (14.0f, (float) getHeight() * 0.64f);
    while (size > 10.0f && juce::GlyphArrangement::getStringWidth (uiFont (size, bold), shown) > (float) getWidth() - 4.0f)
        size -= 0.5f;
    g.setFont (uiFont (size, bold));
    g.drawText (shown, getLocalBounds().reduced (2, 0), juce::Justification::centred, false);
}

void ValueField::resized()
{
    if (editor != nullptr)
        editor->setBounds (getLocalBounds());
}

void ValueField::mouseDown (const juce::MouseEvent& e)
{
    clickedOn (this);       // before this click's own step, gesture and start values
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    if (e.mods.isAltDown())
    {
        beginEarlyUserAction (processor);
        attachment.setValueAsCompleteGesture (param->convertFrom0to1 (param->getDefaultValue()));
        if (onUserChange) onUserChange();
        return;
    }
    startNorm = param->getValue();
    startPx = lastPx = 0.0f;
    dragFine = e.mods.isCommandDown();
    dragging = true;
    attachment.beginGesture();
    repaint();
}

void ValueField::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    // the value goes by the distance from where the drag began. When Ctrl is pressed or let go on the way, the drag
    // begins anew from there: measured with the new factor, the whole way so far would make the value jump
    const float px = (float) (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY());
    if (e.mods.isCommandDown() != dragFine)
    {
        dragFine = ! dragFine;
        startNorm = param->getValue();
        startPx = lastPx;
    }
    lastPx = px;
    const float d = (px - startPx) / (dragFine ? 1500.0f : 220.0f);
    attachment.setValueAsPartOfGesture (param->convertFrom0to1 (juce::jlimit (0.0f, 1.0f, startNorm + d)));
    if (onUserChange) onUserChange();
}

void ValueField::mouseUp (const juce::MouseEvent&)
{
    if (dragging)
    {
        dragging = false;
        attachment.endGesture();
        repaint();
    }
}

void ValueField::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (isEnabled() && ! e.mods.isAltDown())
        showEditor();
}

void ValueField::showEditor()
{
    if (editor != nullptr)
        return;
    editor = std::make_unique<juce::TextEditor>();
    editor->setFont (uiFont (juce::jmin (14.0f, (float) getHeight() * 0.64f)));
    editor->setJustification (juce::Justification::centred);
    textShown = param->getCurrentValueAsText();
    editor->setText (textShown, false);
    editor->setColour (juce::TextEditor::outlineColourId, pal().accent);
    editor->setColour (juce::TextEditor::focusedOutlineColourId, pal().accent);
    editor->setIndents (1, 1);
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
    const float v = juce::jlimit (0.0f, 1.0f, param->getValueForText (text));
    if (text.trim().isEmpty() || std::abs (v - param->getValue()) < 1.0e-6f)
        return;
    attachment.setValueAsCompleteGesture (param->convertFrom0to1 (v));
    if (onUserChange) onUserChange();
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
    const auto pre = what.isEmpty() ? juce::String() : what + "  |  ";
    setHint (t, pre + ko (u8"왼쪽(초록) = Transient 값 — 드래그: 조절   Ctrl+드래그: 정밀   더블클릭: 입력   Alt+클릭: 기본값"));
    setHint (n, pre + ko (u8"오른쪽(파랑) = Tonal 값 — 드래그: 조절   Ctrl+드래그: 정밀   더블클릭: 입력   Alt+클릭: 기본값"));
    setHint (*this, pre + ko (u8"가운데 손잡이 — 드래그: Transient·Tonal 함께(차이 유지)   더블클릭: Tonal을 Transient 값에 맞춤"));
}

void PairField::resized()
{
    auto r = getLocalBounds();
    const int gw = juce::jlimit (10, 16, getWidth() / 8);
    const int fw = (getWidth() - gw) / 2;
    t.setBounds (r.removeFromLeft (fw));
    n.setBounds (r.removeFromRight (fw));
    grip = r;
}

void PairField::paint (juce::Graphics& g)
{
    const auto& p = pal();
    const auto c = grip.toFloat().getCentre();
    g.setColour (linking ? p.accent : p.textDim.withMultipliedAlpha (isEnabled() ? 1.0f : 0.4f));
    // two small arrows: the link grip
    juce::Path a;
    a.addTriangle (c.x - 3.5f, c.y - 2.0f, c.x + 3.5f, c.y - 2.0f, c.x, c.y - 6.5f);
    a.addTriangle (c.x - 3.5f, c.y + 2.0f, c.x + 3.5f, c.y + 2.0f, c.x, c.y + 6.5f);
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
    if (! isEnabled() || e.mods.isPopupMenu())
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
    dragFine = e.mods.isCommandDown();
    beginLinked();
}

void PairField::mouseDrag (const juce::MouseEvent& e)
{
    if (! linking)
        return;
    const float px = (float) (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY());
    if (e.mods.isCommandDown() != dragFine)       // from here on with the other factor (see ValueField::mouseDrag)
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

void PairField::mouseDoubleClick (const juce::MouseEvent&)
{
    if (isEnabled())
    {
        setPlainGesture (n.getParameter(), plainValue (t.getParameter()));
        if (onUserChange) onUserChange();
    }
}

//==============================================================================
ChoiceButton::ChoiceButton (juce::AudioProcessorValueTreeState& s, const juce::String& id, juce::StringArray names)
    : juce::Button (id),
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

void ChoiceButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto& p = pal();
    getLookAndFeel().drawButtonBackground (g, *this, p.field, over, down);
    const int i = getIndex();
    const auto shown = i < shortNames.size() ? shortNames[i] : param->choices[i];
    auto c = colourFor ? colourFor (i) : p.text;
    g.setColour (c.withMultipliedAlpha (isEnabled() ? 1.0f : 0.4f));
    const bool arrow = getWidth() >= 64;
    const auto area = getLocalBounds().reduced (3, 0).withTrimmedRight (arrow ? 11 : 0);
    // a narrow column gets a smaller font rather than squeezed or cut-off letters
    float size = juce::jmin (14.0f, (float) getHeight() * 0.6f);
    while (size > 10.0f && juce::GlyphArrangement::getStringWidth (uiFont (size), shown) > (float) area.getWidth())
        size -= 0.5f;
    g.setFont (uiFont (size));
    g.drawText (shown, area, juce::Justification::centred, false);
    if (arrow)
    {
        const float ax = (float) getWidth() - 9.0f, ay = (float) getHeight() * 0.5f;
        juce::Path a;
        a.addTriangle (ax - 3.5f, ay - 2.0f, ax + 3.5f, ay - 2.0f, ax, ay + 2.5f);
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
    : juce::TextButton (label), attachment (s, id, *this)
{
    setClickingTogglesState (true);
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
SaveOverlay::SaveOverlay (std::function<Result (const juce::String&, bool)> onSave, std::function<void()> onCancel)
    : save (std::move (onSave)), cancel (std::move (onCancel))
{
    title.setFont (uiFont (15.0f, true));
    addAndMakeVisible (title);

    nameEditor.setFont (uiFont (15.0f));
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

void SaveOverlay::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.overlayVeil);
    auto box = getLocalBounds().withSizeKeepingCentre (360, 132).toFloat();
    g.setColour (p.overlayBox);
    g.fillRoundedRectangle (box, 6.0f);
    g.setColour (p.line);
    g.drawRoundedRectangle (box, 6.0f, 1.0f);
}

void SaveOverlay::resized()
{
    auto box = getLocalBounds().withSizeKeepingCentre (360, 132).reduced (16, 12);
    title.setBounds (box.removeFromTop (24));
    box.removeFromTop (6);
    nameEditor.setBounds (box.removeFromTop (30));
    box.removeFromTop (12);
    auto row = box.removeFromTop (28);
    cancelButton.setBounds (row.removeFromRight (80));
    row.removeFromRight (8);
    saveButton.setBounds (row.removeFromRight (80));
}

void SaveOverlay::focus() { nameEditor.grabKeyboardFocus(); }

//==============================================================================
void TextLabel::paint (juce::Graphics& g)
{
    g.setColour ((colour ? colour() : pal().textDim).withMultipliedAlpha (isEnabled() ? 1.0f : 0.45f));
    g.setFont (uiFont (fontSize, isBold));
    g.drawText (text, getLocalBounds(), just, false);
}

} // namespace fx

#include "Tx816RackComponent.h"

namespace
{
const juce::Colour rackBlack(0xff0c0d0e);
const juce::Colour panelBlack(0xff1a1b1d);
const juce::Colour panelBlackHi(0xff232527);
const juce::Colour bevelHi(0xff3a3d40);
const juce::Colour bevelLo(0xff050606);
const juce::Colour silk(0xffe4e2da);
const juce::Colour silkDim(0xff9c9b95);
const juce::Colour segRed(0xffff3a26);
const juce::Colour ledRed(0xffff3030);
const juce::Colour ledAmber(0xffffb02e);
const juce::Colour ledGreen(0xff3cf06e);
const juce::Colour keyFace(0xff2c2e31);

juce::Font silkFont(float height, bool bold = false)
{
    juce::Font f(height, bold ? juce::Font::bold : juce::Font::plain);
    f.setExtraKerningFactor(0.06f);
    return f;
}

// 7-segment patterns, bit 0 = a (top) ... bit 6 = g (middle).
uint8_t segmentsFor(juce::juce_wchar c)
{
    switch (c)
    {
        case '0': return 0x3f; case '1': return 0x06; case '2': return 0x5b; case '3': return 0x4f;
        case '4': return 0x66; case '5': return 0x6d; case '6': return 0x7d; case '7': return 0x07;
        case '8': return 0x7f; case '9': return 0x6f; case '-': return 0x40; case 'E': return 0x79;
        case 'r': return 0x50; case 'P': return 0x73; case 'C': return 0x39; case 'o': return 0x5c;
        case 'n': return 0x54; case 'L': return 0x38; default: return 0x00;
    }
}

juce::String twoDigits(int value)
{
    return juce::String(juce::jlimit(0, 99, value)).paddedLeft('0', 2);
}
}

Tx816RackComponent::Tx816RackComponent()
{
    setRepaintsOnMouseActivity(false);
}

void Tx816RackComponent::setState(const Tx816RackState* rackState)
{
    state = rackState;
    repaint();
}

void Tx816RackComponent::setSlotSelectedCallback(SlotSelectedCallback callback) { onSlotSelected = std::move(callback); }
void Tx816RackComponent::setSlotMuteCallback(SlotToggleCallback callback) { onSlotMute = std::move(callback); }
void Tx816RackComponent::setSlotSoloCallback(SlotToggleCallback callback) { onSlotSolo = std::move(callback); }
void Tx816RackComponent::setSlotActionCallback(SlotActionCallback callback) { onSlotAction = std::move(callback); }

//==============================================================================
juce::Rectangle<float> Tx816RackComponent::getInnerBounds() const
{
    return getLocalBounds().toFloat().reduced(16.0f, 14.0f);
}

juce::Rectangle<float> Tx816RackComponent::getMasterBounds() const
{
    return getInnerBounds().withWidth(290.0f);
}

juce::Rectangle<float> Tx816RackComponent::getSlotBounds(int slot) const
{
    auto bounds = getInnerBounds();
    bounds.removeFromLeft(300.0f);

    const float gap = 6.0f;
    const float slotWidth = (bounds.getWidth() - gap * (Tx816RackState::numSlots - 1)) / (float) Tx816RackState::numSlots;
    return { bounds.getX() + (slotWidth + gap) * (float) slot, bounds.getY(), slotWidth, bounds.getHeight() };
}

juce::Rectangle<float> Tx816RackComponent::getSwitchBounds(int slot, int index) const
{
    const auto b = getSlotBounds(slot);
    const float margin = 10.0f, gap = 6.0f;
    const float w = (b.getWidth() - 2.0f * margin - 2.0f * gap) / 3.0f;
    return { b.getX() + margin + (w + gap) * (float) index, b.getY() + 206.0f, w, 24.0f };
}

juce::Rectangle<float> Tx816RackComponent::getMuteButtonBounds(int slot) const
{
    const auto b = getSlotBounds(slot);
    const float w = (b.getWidth() - 26.0f) / 2.0f;
    return { b.getX() + 10.0f, b.getY() + 266.0f, w, 22.0f };
}

juce::Rectangle<float> Tx816RackComponent::getSoloButtonBounds(int slot) const
{
    const auto mute = getMuteButtonBounds(slot);
    return mute.translated(mute.getWidth() + 6.0f, 0.0f);
}

juce::Rectangle<float> Tx816RackComponent::getMemoryProtectBounds(int slot) const
{
    const auto b = getSlotBounds(slot);
    return { b.getX() + 6.0f, b.getY() + 146.0f, b.getWidth() - 12.0f, 18.0f };
}

//==============================================================================
void Tx816RackComponent::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    paintFrame(g, bounds);
    paintMasterSection(g, getMasterBounds());

    const Tx816Tf1SlotState fallback;
    for (int i = 0; i < Tx816RackState::numSlots; ++i)
        paintTf1(g, getSlotBounds(i), i, state != nullptr ? state->slots[(size_t) i] : fallback);
}

void Tx816RackComponent::mouseDown(const juce::MouseEvent& event)
{
    const Tx816Tf1SlotState fallback;
    for (int i = 0; i < Tx816RackState::numSlots; ++i)
    {
        const auto& tf1 = state != nullptr ? state->slots[(size_t) i] : fallback;

        if (getMuteButtonBounds(i).contains(event.position))
        {
            if (onSlotMute) onSlotMute(i, ! tf1.muted);
            return;
        }
        if (getSoloButtonBounds(i).contains(event.position))
        {
            if (onSlotSolo) onSlotSolo(i, ! tf1.soloed);
            return;
        }

        static constexpr int switchActions[3] = { actionProgramUp, actionProgramDown, actionToggleCommon };
        for (int s = 0; s < 3; ++s)
        {
            if (getSwitchBounds(i, s).contains(event.position))
            {
                if (onSlotAction) onSlotAction(i, switchActions[s]);
                return;
            }
        }

        if (getMemoryProtectBounds(i).contains(event.position))
        {
            if (onSlotAction) onSlotAction(i, actionToggleMemoryProtect);
            return;
        }

        if (getSlotBounds(i).contains(event.position))
        {
            if (onSlotSelected) onSlotSelected(i);
            return;
        }
    }
}

//==============================================================================
void Tx816RackComponent::paintFrame(juce::Graphics& g, juce::Rectangle<float> bounds)
{
    // 19" rack frame: black anodised body with mounting ears on both sides.
    g.setColour(rackBlack);
    g.fillRoundedRectangle(bounds, 3.0f);

    paintEar(g, bounds.withWidth(16.0f));
    paintEar(g, bounds.withLeft(bounds.getRight() - 16.0f));

    // Top and bottom rails.
    auto rail = bounds.reduced(16.0f, 0.0f);
    g.setGradientFill({ juce::Colour(0xff2a2c2e), 0.0f, rail.getY(), juce::Colour(0xff111213), 0.0f, rail.getY() + 14.0f, false });
    g.fillRect(rail.withHeight(14.0f));
    g.setGradientFill({ juce::Colour(0xff111213), 0.0f, rail.getBottom() - 14.0f, juce::Colour(0xff2a2c2e), 0.0f, rail.getBottom(), false });
    g.fillRect(rail.withTop(rail.getBottom() - 14.0f));

    g.setColour(bevelLo);
    g.drawRoundedRectangle(bounds.reduced(0.5f), 3.0f, 1.0f);
}

void Tx816RackComponent::paintEar(juce::Graphics& g, juce::Rectangle<float> ear)
{
    g.setGradientFill({ juce::Colour(0xff3a3c3f), ear.getX(), 0.0f, juce::Colour(0xff1c1d1f), ear.getRight(), 0.0f, false });
    g.fillRect(ear);
    g.setColour(bevelLo);
    g.drawVerticalLine((int) ear.getRight() - 1, ear.getY(), ear.getBottom());

    // Oblong rack-mount slots.
    for (const float y : { ear.getY() + 26.0f, ear.getBottom() - 46.0f })
    {
        const juce::Rectangle<float> slot(ear.getCentreX() - 3.5f, y, 7.0f, 20.0f);
        g.setColour(juce::Colour(0xff050505));
        g.fillRoundedRectangle(slot, 3.5f);
        paintScrew(g, slot.getCentre(), 5.0f);
    }
}

void Tx816RackComponent::paintScrew(juce::Graphics& g, juce::Point<float> centre, float radius)
{
    const juce::Rectangle<float> head(centre.x - radius, centre.y - radius, radius * 2.0f, radius * 2.0f);
    g.setGradientFill({ juce::Colour(0xffb9bbbd), head.getX(), head.getY(), juce::Colour(0xff4a4c4e), head.getRight(), head.getBottom(), false });
    g.fillEllipse(head);
    g.setColour(juce::Colour(0xff1b1c1d));
    g.drawEllipse(head, 0.8f);
    g.drawLine(centre.x - radius * 0.6f, centre.y, centre.x + radius * 0.6f, centre.y, 1.2f);
    g.drawLine(centre.x, centre.y - radius * 0.6f, centre.x, centre.y + radius * 0.6f, 1.2f);
}

//==============================================================================
void Tx816RackComponent::paintMasterSection(juce::Graphics& g, juce::Rectangle<float> bounds)
{
    g.setGradientFill({ panelBlackHi, 0.0f, bounds.getY(), panelBlack, 0.0f, bounds.getBottom(), false });
    g.fillRect(bounds);
    g.setColour(bevelHi);
    g.drawLine(bounds.getX(), bounds.getY() + 0.5f, bounds.getRight(), bounds.getY() + 0.5f, 1.0f);
    g.drawLine(bounds.getX() + 0.5f, bounds.getY(), bounds.getX() + 0.5f, bounds.getBottom(), 1.0f);
    g.setColour(bevelLo);
    g.drawLine(bounds.getRight() - 0.5f, bounds.getY(), bounds.getRight() - 0.5f, bounds.getBottom(), 1.0f);

    const float x = bounds.getX();
    const float top = getLocalBounds().toFloat().getY();

    // Model plate.
    g.setColour(silk);
    g.setFont(silkFont(25.0f, true));
    g.drawText("Dexed TX816", juce::Rectangle<float>(x + 14.0f, top + 18.0f, 262.0f, 30.0f), juce::Justification::centredLeft, false);
    g.setColour(silkDim);
    g.setFont(silkFont(10.0f));
    g.drawText("FM TONE GENERATOR SYSTEM", juce::Rectangle<float>(x + 15.0f, top + 48.0f, 262.0f, 14.0f), juce::Justification::centredLeft, false);
    g.setColour(silkDim.withAlpha(0.5f));
    g.drawLine(x + 14.0f, top + 66.0f, bounds.getRight() - 14.0f, top + 66.0f, 0.8f);

    // POWER rocker + LED.
    const bool power = state == nullptr || state->power;
    const juce::Rectangle<float> rocker(x + 16.0f, top + 76.0f, 24.0f, 38.0f);
    g.setColour(juce::Colour(0xff050505));
    g.fillRoundedRectangle(rocker.expanded(2.0f), 3.0f);
    g.setGradientFill({ juce::Colour(0xff3b3d40), rocker.getX(), rocker.getY(), juce::Colour(0xff161718), rocker.getX(), rocker.getBottom(), false });
    g.fillRoundedRectangle(rocker, 2.5f);
    g.setColour(silk.withAlpha(0.8f));
    g.drawLine(rocker.getCentreX(), rocker.getY() + 6.0f, rocker.getCentreX(), rocker.getY() + 14.0f, 1.6f);
    g.drawEllipse(rocker.getCentreX() - 4.0f, rocker.getBottom() - 15.0f, 8.0f, 8.0f, 1.4f);
    paintLed(g, { rocker.getRight() + 8.0f, top + 80.0f, 8.0f, 8.0f }, ledRed, power);
    g.setColour(silk);
    g.setFont(silkFont(9.5f, true));
    g.drawText("POWER", juce::Rectangle<float>(x + 10.0f, top + 116.0f, 56.0f, 12.0f), juce::Justification::centredLeft, false);

    // OUT SLOT SELECT: single 7-segment digit with the selected TF1.
    const int selected = state != nullptr ? state->selectedSlot : 0;
    g.setColour(silk);
    g.drawText("OUT SLOT", juce::Rectangle<float>(x + 86.0f, top + 116.0f, 70.0f, 12.0f), juce::Justification::centred, false);
    paintSevenSegment(g, { x + 100.0f, top + 74.0f, 42.0f, 40.0f }, juce::String(selected + 1), 1.0f);

    // COMMON MIDI activity and the summed rack output meter.
    float midi = 0.0f;
    if (state != nullptr)
        for (const auto& tf1 : state->slots)
            midi = juce::jmax(midi, tf1.midiActivity);
    paintLed(g, { x + 176.0f, top + 80.0f, 8.0f, 8.0f }, ledGreen, midi > 0.05f, juce::jlimit(0.2f, 1.0f, midi));
    g.setColour(silk);
    g.drawText("MIDI IN", juce::Rectangle<float>(x + 190.0f, top + 77.0f, 70.0f, 14.0f), juce::Justification::centredLeft, false);
    g.setColour(silkDim);
    g.setFont(silkFont(8.5f));
    g.drawText("COMMON", juce::Rectangle<float>(x + 190.0f, top + 90.0f, 70.0f, 12.0f), juce::Justification::centredLeft, false);

    const float level = state != nullptr ? juce::jlimit(0.0f, 1.0f, state->rackMeter) : 0.0f;
    paintSegmentMeter(g, { x + 176.0f, top + 106.0f, 98.0f, 7.0f }, level, 12);
    g.setColour(silk);
    g.setFont(silkFont(9.5f, true));
    g.drawText("OUTPUT", juce::Rectangle<float>(x + 176.0f, top + 116.0f, 98.0f, 12.0f), juce::Justification::centredLeft, false);

    // Recessed plate behind the editor's master controls.
    const juce::Rectangle<float> plate(x + 8.0f, (float) masterControlsTop, bounds.getWidth() - 16.0f,
                                       (float) (masterControlsBottom - masterControlsTop));
    g.setColour(juce::Colour(0xff111213));
    g.fillRoundedRectangle(plate, 3.0f);
    g.setColour(bevelLo);
    g.drawRoundedRectangle(plate, 3.0f, 1.2f);
    g.setColour(bevelHi.withAlpha(0.5f));
    g.drawLine(plate.getX() + 3.0f, plate.getBottom() + 0.5f, plate.getRight() - 3.0f, plate.getBottom() + 0.5f, 1.0f);

    // Footer: frame details.
    g.setColour(silkDim);
    g.setFont(silkFont(8.5f));
    g.drawText("8 x TF1  -  COMMON / INDIVIDUAL MIDI  -  BALANCED OUT 1-8",
               juce::Rectangle<float>(x + 10.0f, (float) masterControlsBottom + 8.0f, bounds.getWidth() - 20.0f, 12.0f),
               juce::Justification::centred, false);
    paintScrew(g, { x + 14.0f, bounds.getBottom() - 9.0f }, 3.5f);
    paintScrew(g, { bounds.getRight() - 14.0f, bounds.getBottom() - 9.0f }, 3.5f);
}

//==============================================================================
void Tx816RackComponent::paintTf1(juce::Graphics& g, juce::Rectangle<float> b, int slot, const Tx816Tf1SlotState& tf1)
{
    const bool selected = state != nullptr && state->selectedSlot == slot;

    // Module front plate with bevel; a selected module gets an amber top bar.
    g.setGradientFill({ panelBlackHi, 0.0f, b.getY(), panelBlack, 0.0f, b.getBottom(), false });
    g.fillRect(b);
    g.setColour(bevelHi);
    g.drawLine(b.getX(), b.getY() + 0.5f, b.getRight(), b.getY() + 0.5f, 1.0f);
    g.drawLine(b.getX() + 0.5f, b.getY(), b.getX() + 0.5f, b.getBottom(), 1.0f);
    g.setColour(bevelLo);
    g.drawLine(b.getRight() - 0.5f, b.getY(), b.getRight() - 0.5f, b.getBottom(), 1.0f);
    g.drawLine(b.getX(), b.getBottom() - 0.5f, b.getRight(), b.getBottom() - 0.5f, 1.0f);
    if (selected)
    {
        g.setColour(ledAmber.withAlpha(0.9f));
        g.fillRect(b.withHeight(3.0f).reduced(1.0f, 0.0f));
    }

    const float x = b.getX();
    const float y = b.getY();
    const float w = b.getWidth();

    // Header.
    g.setColour(silk);
    g.setFont(silkFont(16.0f, true));
    g.drawText("TF1", juce::Rectangle<float>(x + 10.0f, y + 8.0f, 50.0f, 20.0f), juce::Justification::centredLeft, false);
    g.setFont(silkFont(10.0f, true));
    const juce::Rectangle<float> badge(x + w - 30.0f, y + 10.0f, 20.0f, 16.0f);
    g.setColour(selected ? ledAmber : silkDim);
    g.drawRoundedRectangle(badge, 2.0f, 1.0f);
    g.drawText(juce::String(slot + 1), badge, juce::Justification::centred, false);

    // 2-digit program display (P01-P32 shown as 01-32, "Er" on error,
    // "--" when the module is not loaded into the mix).
    juce::String digits = tf1.error ? "Er" : (tf1.enabled ? twoDigits(tf1.program + 1) : "--");
    paintSevenSegment(g, { x + 14.0f, y + 34.0f, w - 28.0f, 48.0f }, digits, tf1.enabled || tf1.error ? 1.0f : 0.55f);

    g.setColour(tf1.enabled ? silk.withAlpha(0.85f) : silkDim.withAlpha(0.6f));
    g.setFont(silkFont(10.0f));
    g.drawFittedText(tf1.name.toUpperCase(), juce::Rectangle<int>((int) x + 6, (int) y + 86, (int) w - 12, 14),
                     juce::Justification::centred, 1, 0.75f);

    // Mode / status LEDs.
    paintLedRow(g, { x + 6.0f, y + 110.0f, w - 12.0f, 18.0f }, ledGreen, tf1.commonMode, "COMMON");
    paintLedRow(g, { x + 6.0f, y + 128.0f, w - 12.0f, 18.0f }, ledAmber, ! tf1.commonMode, "INDIVIDUAL");
    paintLedRow(g, getMemoryProtectBounds(slot), ledRed, tf1.memoryProtect, "MEM PROTECT");
    paintLedRow(g, { x + 6.0f, y + 164.0f, w - 12.0f, 18.0f }, ledAmber, tf1.parameterChanged, "PARAM CHANGE");

    // Front-panel switches.
    g.setColour(silkDim);
    g.setFont(silkFont(8.5f, true));
    const char* switchNames[3] = { "SW1", "SW2", "SW3" };
    for (int s = 0; s < 3; ++s)
        g.drawText(switchNames[s], getSwitchBounds(slot, s).translated(0.0f, -13.0f).withHeight(12.0f), juce::Justification::centred, false);
    paintKey(g, getSwitchBounds(slot, 0), "up", false);
    paintKey(g, getSwitchBounds(slot, 1), "down", false);
    paintKey(g, getSwitchBounds(slot, 2), "C/I", false);

    // MIDI receive mode and activity.
    paintLed(g, { x + 12.0f, y + 243.0f, 7.0f, 7.0f }, ledGreen, tf1.midiActivity > 0.05f, juce::jlimit(0.2f, 1.0f, tf1.midiActivity));
    g.setColour(silk.withAlpha(0.85f));
    g.setFont(silkFont(9.5f));
    g.drawText(tf1.commonMode ? "MIDI COMMON" : "MIDI CH " + juce::String(tf1.midiChannel),
               juce::Rectangle<float>(x + 24.0f, y + 239.0f, w - 30.0f, 14.0f), juce::Justification::centredLeft, false);

    // Mixer conveniences.
    paintKey(g, getMuteButtonBounds(slot), "MUTE", tf1.muted);
    paintKey(g, getSoloButtonBounds(slot), "SOLO", tf1.soloed);
    paintLedRow(g, { x + 6.0f, y + 296.0f, w - 12.0f, 18.0f }, ledAmber, tf1.reverbEnabled, "REVERB");

    // Output level meter.
    g.setColour(silkDim);
    g.setFont(silkFont(8.5f, true));
    g.drawText("OUTPUT " + juce::String(slot + 1), juce::Rectangle<float>(x + 10.0f, y + 320.0f, w - 20.0f, 11.0f), juce::Justification::centredLeft, false);
    paintSegmentMeter(g, { x + 10.0f, y + 333.0f, w - 20.0f, 6.0f }, juce::jlimit(0.0f, 1.0f, tf1.meter), 10);

    paintScrew(g, { x + w * 0.5f, b.getBottom() - 9.0f }, 3.2f);
}

//==============================================================================
void Tx816RackComponent::paintKey(juce::Graphics& g, juce::Rectangle<float> k, const juce::String& text, bool lit)
{
    g.setColour(juce::Colour(0xff050505));
    g.fillRoundedRectangle(k.expanded(1.5f), 3.0f);
    g.setGradientFill({ lit ? juce::Colour(0xff6c2420) : juce::Colour(0xff3a3c3f), k.getX(), k.getY(),
                        lit ? juce::Colour(0xff3e1210) : keyFace.darker(0.4f), k.getX(), k.getBottom(), false });
    g.fillRoundedRectangle(k, 2.5f);
    g.setColour(juce::Colours::white.withAlpha(0.10f));
    g.drawLine(k.getX() + 2.0f, k.getY() + 1.0f, k.getRight() - 2.0f, k.getY() + 1.0f, 1.0f);

    g.setColour(lit ? juce::Colour(0xffffd9d0) : silk.withAlpha(0.85f));
    if (text == "up" || text == "down")
    {
        const auto c = k.getCentre();
        const float s = juce::jmin(k.getWidth(), k.getHeight()) * 0.22f;
        juce::Path tri;
        if (text == "up")
            tri.addTriangle(c.x - s, c.y + s * 0.7f, c.x + s, c.y + s * 0.7f, c.x, c.y - s * 0.8f);
        else
            tri.addTriangle(c.x - s, c.y - s * 0.7f, c.x + s, c.y - s * 0.7f, c.x, c.y + s * 0.8f);
        g.fillPath(tri);
        return;
    }
    g.setFont(silkFont(9.5f, true));
    g.drawFittedText(text, k.toNearestInt(), juce::Justification::centred, 1, 0.7f);
}

void Tx816RackComponent::paintLed(juce::Graphics& g, juce::Rectangle<float> led, juce::Colour colour, bool on, float glow)
{
    // Bezel.
    g.setColour(juce::Colour(0xff050505));
    g.fillEllipse(led.expanded(1.5f));

    if (on)
    {
        const float a = juce::jlimit(0.0f, 1.0f, glow);
        g.setColour(colour.withAlpha(0.18f * a));
        g.fillEllipse(led.expanded(4.0f));
        g.setGradientFill({ colour.brighter(0.6f), led.getCentreX() - led.getWidth() * 0.2f, led.getCentreY() - led.getHeight() * 0.2f,
                            colour.withMultipliedBrightness(0.55f + 0.45f * a), led.getRight(), led.getBottom(), true });
    }
    else
    {
        g.setColour(colour.withMultipliedBrightness(0.22f).withMultipliedSaturation(0.6f));
    }
    g.fillEllipse(led);
}

void Tx816RackComponent::paintLedRow(juce::Graphics& g, juce::Rectangle<float> row, juce::Colour colour, bool on, const juce::String& label)
{
    paintLed(g, { row.getX() + 6.0f, row.getCentreY() - 3.5f, 7.0f, 7.0f }, colour, on);
    g.setColour(on ? silk : silkDim);
    g.setFont(silkFont(9.0f, true));
    g.drawFittedText(label, juce::Rectangle<int>((int) row.getX() + 18, (int) row.getY(), (int) row.getWidth() - 20, (int) row.getHeight()),
                     juce::Justification::centredLeft, 1, 0.7f);
}

void Tx816RackComponent::paintSevenSegment(juce::Graphics& g, juce::Rectangle<float> bounds, const juce::String& chars, float brightness)
{
    // Recessed red filter window.
    g.setColour(juce::Colour(0xff050505));
    g.fillRoundedRectangle(bounds.expanded(2.0f), 3.0f);
    g.setGradientFill({ juce::Colour(0xff1d0605), bounds.getX(), bounds.getY(), juce::Colour(0xff0b0202), bounds.getX(), bounds.getBottom(), false });
    g.fillRoundedRectangle(bounds, 2.5f);

    const int count = juce::jmax(1, chars.length());
    const auto area = bounds.reduced(bounds.getWidth() * 0.08f, bounds.getHeight() * 0.14f);
    const float cellGap = area.getWidth() * 0.08f;
    float cellW = (area.getWidth() - cellGap * (float) (count - 1)) / (float) count;
    cellW = juce::jmin(cellW, area.getHeight() * 0.62f);
    const float totalW = cellW * (float) count + cellGap * (float) (count - 1);
    float cx = area.getCentreX() - totalW * 0.5f;

    const float h = area.getHeight();
    const float t = juce::jmax(2.0f, cellW * 0.17f);
    const float slant = 0.08f;

    for (int i = 0; i < count; ++i, cx += cellW + cellGap)
    {
        const uint8_t on = segmentsFor(chars[i]);
        const float x0 = cx, y0 = area.getY();
        const float hw = cellW, hh = h * 0.5f;

        const juce::Rectangle<float> segs[7] = {
            { x0 + t * 0.6f, y0, hw - t * 1.2f, t },                       // a
            { x0 + hw - t, y0 + t * 0.6f, t, hh - t * 0.9f },              // b
            { x0 + hw - t, y0 + hh + t * 0.3f, t, hh - t * 0.9f },         // c
            { x0 + t * 0.6f, y0 + h - t, hw - t * 1.2f, t },               // d
            { x0, y0 + hh + t * 0.3f, t, hh - t * 0.9f },                  // e
            { x0, y0 + t * 0.6f, t, hh - t * 0.9f },                       // f
            { x0 + t * 0.6f, y0 + hh - t * 0.5f, hw - t * 1.2f, t }        // g
        };

        for (int s = 0; s < 7; ++s)
        {
            juce::Path p;
            p.addRoundedRectangle(segs[s], t * 0.45f);
            p.applyTransform(juce::AffineTransform::shear(-slant, 0.0f).translated(slant * (y0 + h), 0.0f));
            const bool lit = (on >> s) & 1;
            if (lit)
            {
                g.setColour(segRed.withAlpha(0.22f * brightness));
                g.strokePath(p, juce::PathStrokeType(t * 0.6f));
                g.setColour(segRed.withMultipliedBrightness(0.45f + 0.55f * brightness));
            }
            else
            {
                g.setColour(juce::Colour(0xff3a0d0a).withAlpha(0.55f)); // ghost segment
            }
            g.fillPath(p);
        }
    }

    // Glass reflection.
    g.setColour(juce::Colours::white.withAlpha(0.04f));
    g.fillRoundedRectangle(bounds.withHeight(bounds.getHeight() * 0.42f).reduced(1.0f), 2.0f);
}

void Tx816RackComponent::paintSegmentMeter(juce::Graphics& g, juce::Rectangle<float> bounds, float level, int segments)
{
    g.setColour(juce::Colour(0xff050505));
    g.fillRect(bounds.expanded(1.0f));
    const float gap = 1.5f;
    const float segW = (bounds.getWidth() - gap * (float) (segments - 1)) / (float) segments;
    const int lit = (int) std::ceil(level * (float) segments - 0.001f);
    for (int i = 0; i < segments; ++i)
    {
        const float pos = (float) (i + 1) / (float) segments;
        const juce::Colour c = pos > 0.9f ? ledRed : pos > 0.72f ? ledAmber : ledGreen;
        g.setColour(i < lit ? c : c.withMultipliedBrightness(0.16f).withMultipliedSaturation(0.6f));
        g.fillRect(juce::Rectangle<float>(bounds.getX() + (segW + gap) * (float) i, bounds.getY(), segW, bounds.getHeight()));
    }
}

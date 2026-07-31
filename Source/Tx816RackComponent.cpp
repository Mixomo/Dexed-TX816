#include "Tx816RackComponent.h"

namespace
{
const juce::Colour panelBlack(0xff17191b);
const juce::Colour panelEdge(0xff070808);
const juce::Colour silk(0xffd8d8d2);
const juce::Colour metal(0xff2b2e31);
const juce::Colour ledRed(0xffff2727);
const juce::Colour ledOrange(0xffffc52e);
const juce::Colour ledGreen(0xff22e46c);

juce::Font smallFont()
{
    return juce::Font(11.0f);
}
}

Tx816RackComponent::Tx816RackComponent()
{
    setRepaintsOnMouseActivity(true);
}

void Tx816RackComponent::setState(const Tx816RackState* rackState)
{
    state = rackState;
    repaint();
}

void Tx816RackComponent::setSlotSelectedCallback(SlotSelectedCallback callback)
{
    onSlotSelected = std::move(callback);
}

void Tx816RackComponent::setSlotMuteCallback(SlotToggleCallback callback)
{
    onSlotMute = std::move(callback);
}

void Tx816RackComponent::setSlotSoloCallback(SlotToggleCallback callback)
{
    onSlotSolo = std::move(callback);
}

void Tx816RackComponent::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();
    paintFrame(g, bounds);

    auto inner = bounds.reduced(16.0f, 14.0f);
    paintMasterSection(g, inner.removeFromLeft(290.0f));
    inner.removeFromLeft(14.0f);

    for (int i = 0; i < Tx816RackState::numSlots; ++i)
    {
        const auto slotBounds = getSlotBounds(i);
        const auto fallback = Tx816Tf1SlotState();
        paintTf1(g, slotBounds, i, state != nullptr ? state->slots[(size_t) i] : fallback);
    }
}

void Tx816RackComponent::mouseDown(const juce::MouseEvent& event)
{
    for (int i = 0; i < Tx816RackState::numSlots; ++i)
    {
        const auto fallback = Tx816Tf1SlotState();
        const auto& tf1 = state != nullptr ? state->slots[(size_t) i] : fallback;

        if (getMuteButtonBounds(i).contains(event.position))
        {
            if (onSlotMute)
                onSlotMute(i, ! tf1.muted);
            return;
        }

        if (getSoloButtonBounds(i).contains(event.position))
        {
            if (onSlotSolo)
                onSlotSolo(i, ! tf1.soloed);
            return;
        }

        if (getSlotBounds(i).contains(event.position))
        {
            if (onSlotSelected)
                onSlotSelected(i);
            return;
        }
    }
}

juce::Rectangle<float> Tx816RackComponent::getMuteButtonBounds(int slot) const
{
    const auto bounds = getSlotBounds(slot);
    return { bounds.getRight() - 60.0f, bounds.getY() + 132.0f, 24.0f, 24.0f };
}

juce::Rectangle<float> Tx816RackComponent::getSoloButtonBounds(int slot) const
{
    const auto bounds = getSlotBounds(slot);
    return { bounds.getRight() - 32.0f, bounds.getY() + 132.0f, 24.0f, 24.0f };
}

juce::Rectangle<float> Tx816RackComponent::getSlotBounds(int slot) const
{
    auto bounds = getLocalBounds().toFloat().reduced(16.0f, 14.0f);
    bounds.removeFromLeft(304.0f);

    const float gap = 10.0f;
    const float slotWidth = (bounds.getWidth() - gap * (Tx816RackState::numSlots - 1)) / (float) Tx816RackState::numSlots;
    return { bounds.getX() + (slotWidth + gap) * slot, bounds.getY(), slotWidth, bounds.getHeight() };
}

void Tx816RackComponent::paintFrame(juce::Graphics& g, juce::Rectangle<float> bounds)
{
    g.setGradientFill({ juce::Colour(0xff303235), bounds.getTopLeft(), panelEdge, bounds.getBottomLeft(), false });
    g.fillRoundedRectangle(bounds, 4.0f);

    g.setColour(panelEdge);
    g.drawRoundedRectangle(bounds.reduced(1.0f), 4.0f, 2.0f);

    g.setColour(juce::Colour(0x33000000));
    for (int y = 7; y < bounds.getHeight(); y += 5)
        g.drawHorizontalLine(y, 12.0f, bounds.getWidth() - 12.0f);
}

void Tx816RackComponent::paintMasterSection(juce::Graphics& g, juce::Rectangle<float> bounds)
{
    g.setColour(metal);
    g.fillRoundedRectangle(bounds, 3.0f);

    g.setColour(silk);
    g.setFont(juce::Font(25.0f, juce::Font::bold));
    g.drawFittedText("Dexed TX816", bounds.withHeight(38.0f).toNearestInt(), juce::Justification::centred, 1);

    g.setFont(smallFont());
    g.drawFittedText("RACK FRAME", bounds.withY(bounds.getY() + 38.0f).withHeight(18.0f).toNearestInt(), juce::Justification::centred, 1);

    const int selected = state != nullptr ? state->selectedSlot : 0;
    const auto outDisplay = juce::Rectangle<float>(bounds.getCentreX() - 75.0f, bounds.getY() + 68.0f, 150.0f, 42.0f);
    paintDisplay(g, outDisplay, "OUT " + juce::String(selected + 1));
    const auto meter = bounds.withY(bounds.getY() + 118.0f).withHeight(7.0f).reduced(34.0f, 0.0f);
    const float level = state != nullptr ? juce::jlimit(0.0f, 1.0f, state->rackMeter) : 0.0f;
    g.setColour(juce::Colour(0xff080909));
    g.fillRect(meter);
    g.setColour(level > 0.92f ? ledRed : level > 0.74f ? ledOrange : ledGreen);
    g.fillRect(meter.withWidth(meter.getWidth() * level));

    const float powerIntensity = state == nullptr || state->power ? 1.0f : 0.12f;
    paintLed(g, bounds.withX(bounds.getX() + 26.0f).withY(bounds.getBottom() - 42.0f).withSizeKeepingCentre(22.0f, 22.0f), ledGreen, powerIntensity, "POWER");

}

void Tx816RackComponent::paintTf1(juce::Graphics& g, juce::Rectangle<float> bounds, int slot, const Tx816Tf1SlotState& tf1)
{
    const bool selected = state != nullptr && state->selectedSlot == slot;

    g.setColour(selected ? juce::Colour(0xff252a2d) : panelBlack);
    g.fillRoundedRectangle(bounds, 3.0f);

    g.setColour(selected ? juce::Colour(0xff848d92) : juce::Colour(0xff383b3e));
    g.drawRoundedRectangle(bounds, 3.0f, selected ? 2.0f : 1.0f);

    auto head = bounds.reduced(10.0f, 10.0f);
    g.setColour(silk);
    g.setFont(juce::Font(15.0f, juce::Font::bold));
    g.drawFittedText("TF1", head.withHeight(22.0f).toNearestInt(), juce::Justification::centredLeft, 1);
    g.setFont(smallFont());
    g.drawFittedText("#" + juce::String(slot + 1), head.withHeight(22.0f).toNearestInt(), juce::Justification::centredRight, 1);

    paintDisplay(g, head.withY(bounds.getY() + 42.0f).withHeight(42.0f), "P" + juce::String(tf1.program + 1).paddedLeft('0', 2));

    const float rowX = bounds.getX() + 12.0f;
    paintLed(g, { rowX, bounds.getY() + 108.0f, 15.0f, 15.0f }, ledGreen, tf1.enabled ? 0.9f : 0.12f, "LOAD");
    paintSlotButton(g, getMuteButtonBounds(slot), "M", tf1.muted);
    paintSlotButton(g, getSoloButtonBounds(slot), "S", tf1.soloed);
    paintLed(g, { rowX, bounds.getY() + 166.0f, 15.0f, 15.0f }, ledRed, tf1.memoryProtect ? 0.9f : 0.12f, "LOCK");
    paintLed(g, { rowX, bounds.getY() + 196.0f, 15.0f, 15.0f }, ledGreen, tf1.parameterChanged ? 1.0f : tf1.midiActivity * 0.7f, "ACT");
    paintLed(g, { rowX, bounds.getY() + 226.0f, 15.0f, 15.0f }, ledRed, tf1.error ? 1.0f : 0.08f, "ERR");
    paintLed(g, { rowX, bounds.getY() + 254.0f, 15.0f, 15.0f }, ledOrange, tf1.reverbEnabled ? 1.0f : 0.08f, "REVERB");

    g.setColour(silk.withAlpha(0.76f));
    g.setFont(smallFont());
    g.drawFittedText(tf1.name, bounds.reduced(10.0f, 0.0f).withY(bounds.getBottom() - 24.0f).withHeight(16.0f).toNearestInt(), juce::Justification::centred, 1);

    const auto meter = bounds.withY(bounds.getBottom() - 7.0f).withHeight(3.0f).reduced(10.0f, 0.0f);
    g.setColour(juce::Colour(0xff0a0b0c));
    g.fillRect(meter);
    g.setColour(ledGreen.withAlpha(0.25f + tf1.meter * 0.75f));
    g.fillRect(meter.withWidth(meter.getWidth() * juce::jlimit(0.0f, 1.0f, tf1.meter)));
}

void Tx816RackComponent::paintSlotButton(juce::Graphics& g, juce::Rectangle<float> bounds, const juce::String& text, bool active)
{
    g.setColour(active ? juce::Colour(0xff7a1d1d) : juce::Colour(0xff101214));
    g.fillRoundedRectangle(bounds, 3.0f);
    g.setColour(active ? ledRed : juce::Colour(0xff54595c));
    g.drawRoundedRectangle(bounds.reduced(0.5f), 3.0f, 1.0f);
    g.setColour(active ? juce::Colours::white : silk.withAlpha(0.75f));
    g.setFont(juce::Font(12.0f, juce::Font::bold));
    g.drawFittedText(text, bounds.toNearestInt(), juce::Justification::centred, 1);
}

void Tx816RackComponent::paintLed(juce::Graphics& g, juce::Rectangle<float> bounds, juce::Colour colour, float intensity, const juce::String& label)
{
    const float level = juce::jlimit(0.0f, 1.0f, intensity);

    g.setColour(colour.withAlpha(0.14f * level));
    g.fillEllipse(bounds.expanded(4.0f + level * 2.0f));
    g.setColour(colour.withAlpha(0.18f + 0.82f * level));
    g.fillEllipse(bounds);
    g.setColour(juce::Colours::black.withAlpha(0.58f));
    g.drawEllipse(bounds, 1.0f);

    g.setColour(silk.withAlpha(0.68f));
    g.setFont(smallFont());
    g.drawText(label, bounds.translated(18.0f, -2.0f).withWidth(74.0f), juce::Justification::centredLeft, false);
}

void Tx816RackComponent::paintDisplay(juce::Graphics& g, juce::Rectangle<float> bounds, const juce::String& text)
{
    g.setColour(juce::Colour(0xff070202));
    g.fillRoundedRectangle(bounds, 3.0f);
    g.setColour(juce::Colour(0xff321010));
    g.drawRoundedRectangle(bounds.reduced(1.0f), 3.0f, 1.0f);

    g.setColour(ledRed.withAlpha(0.22f));
    g.drawFittedText("88", bounds.toNearestInt(), juce::Justification::centred, 1);
    g.setColour(ledRed);
    g.setFont(juce::Font(bounds.getHeight() * 0.72f, juce::Font::bold));
    g.drawFittedText(text, bounds.reduced(2.0f).toNearestInt(), juce::Justification::centred, 1);
}

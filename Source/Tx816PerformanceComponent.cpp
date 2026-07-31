#include "Tx816PerformanceComponent.h"

namespace
{
const juce::Colour background(0xff111315);
const juce::Colour rowDark(0xff191c1f);
const juce::Colour rowSelected(0xff242a2d);
const juce::Colour line(0xff343a3f);
const juce::Colour text(0xffd8d8d2);
const juce::Colour dimText(0xff929895);
const juce::Colour green(0xff25d36b);
const juce::Colour amber(0xffffa43a);
const juce::Colour red(0xffff3b35);

juce::Font labelFont()
{
    return juce::Font(12.0f);
}

juce::Font boldFont()
{
    return juce::Font(12.0f, juce::Font::bold);
}
}

void Tx816PerformanceComponent::setState(const Tx816RackState* rackState)
{
    state = rackState;
    repaint();
}

void Tx816PerformanceComponent::setSlotActionCallback(SlotActionCallback callback)
{
    onSlotAction = std::move(callback);
}

void Tx816PerformanceComponent::paint(juce::Graphics& g)
{
    g.fillAll(background);

    auto bounds = getLocalBounds().reduced(10, 8);
    paintHeader(g, bounds.removeFromTop(34));

    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot)
    {
        auto row = getSlotRowBounds(slot);
        const auto fallback = Tx816Tf1SlotState();
        paintSlotRow(g, row, slot, state != nullptr ? state->slots[(size_t) slot] : fallback);
    }
}

void Tx816PerformanceComponent::mouseDown(const juce::MouseEvent& event)
{
    if (! onSlotAction)
        return;

    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot)
    {
        if (! getSlotRowBounds(slot).contains(event.getPosition()))
            continue;

        for (int cell = 1; cell <= 6; ++cell)
        {
            if (getCellBounds(slot, cell).contains(event.getPosition()))
            {
                const int action = cell == 1 ? toggleEnabled
                                 : cell == 2 ? toggleCommonMode
                                 : cell == 3 ? toggleMemoryProtect
                                 : cell == 4 ? previousMidiChannel
                                 : cell == 6 ? nextMidiChannel
                                             : selectSlot;
                onSlotAction(slot, action);
                return;
            }
        }

        onSlotAction(slot, selectSlot);
        return;
    }
}

juce::Rectangle<int> Tx816PerformanceComponent::getSlotRowBounds(int slot) const
{
    auto bounds = getLocalBounds().reduced(10, 8);
    bounds.removeFromTop(38);
    return bounds.removeFromTop(slot * 31).withHeight(27);
}

juce::Rectangle<int> Tx816PerformanceComponent::getCellBounds(int slot, int cell) const
{
    auto row = getSlotRowBounds(slot).reduced(6, 4);
    row.removeFromLeft(58);
    row.removeFromLeft(190);

    const int widths[] = { 66, 86, 92, 32, 58, 32 };
    for (int i = 1; i < cell; ++i)
        row.removeFromLeft(widths[i - 1] + 7);

    return row.removeFromLeft(widths[cell - 1]);
}

void Tx816PerformanceComponent::paintHeader(juce::Graphics& g, juce::Rectangle<int> bounds)
{
    g.setColour(text);
    g.setFont(juce::Font(16.0f, juce::Font::bold));
    g.drawFittedText("TX816 Performance", bounds.removeFromLeft(210), juce::Justification::centredLeft, 1);

    g.setFont(labelFont());
    g.setColour(dimText);
    const int commonChannel = state != nullptr ? state->commonMidiChannel : 1;
    g.drawFittedText("COMMON CH " + juce::String(commonChannel) + "  |  selected OUT SLOT drives the embedded DX7 core",
                     bounds, juce::Justification::centredLeft, 1);
}

void Tx816PerformanceComponent::paintSlotRow(juce::Graphics& g, juce::Rectangle<int> bounds, int slot, const Tx816Tf1SlotState& tf1)
{
    const bool selected = state != nullptr && state->selectedSlot == slot;

    g.setColour(selected ? rowSelected : rowDark);
    g.fillRoundedRectangle(bounds.toFloat(), 3.0f);
    g.setColour(selected ? amber.withAlpha(0.9f) : line);
    g.drawRoundedRectangle(bounds.toFloat(), 3.0f, selected ? 1.4f : 1.0f);

    auto content = bounds.reduced(7, 4);
    g.setFont(boldFont());
    g.setColour(text);
    g.drawFittedText("TF1-" + juce::String(slot + 1), content.removeFromLeft(58), juce::Justification::centredLeft, 1);

    g.setFont(labelFont());
    g.setColour(tf1.enabled ? text : dimText);
    g.drawFittedText(tf1.name, content.removeFromLeft(190), juce::Justification::centredLeft, 1);

    paintButtonCell(g, getCellBounds(slot, 1), tf1.enabled ? "ON" : "OFF", tf1.enabled);
    paintButtonCell(g, getCellBounds(slot, 2), tf1.commonMode ? "COMMON" : "INDIVIDUAL", tf1.commonMode);
    paintButtonCell(g, getCellBounds(slot, 3), tf1.memoryProtect ? "PROTECT" : "WRITE", tf1.memoryProtect);
    paintButtonCell(g, getCellBounds(slot, 4), "-", false);
    paintButtonCell(g, getCellBounds(slot, 5), "CH " + juce::String(tf1.midiChannel), false);
    paintButtonCell(g, getCellBounds(slot, 6), "+", false);

    content.removeFromLeft(66 + 86 + 92 + 32 + 58 + 32 + 42);
    auto meter = content.reduced(6, 8);
    g.setColour(juce::Colour(0xff070808));
    g.fillRoundedRectangle(meter.toFloat(), 2.0f);
    g.setColour(green.withAlpha(0.24f + tf1.meter * 0.76f));
    g.fillRoundedRectangle(meter.withWidth((int) (meter.getWidth() * juce::jlimit(0.0f, 1.0f, tf1.meter))).toFloat(), 2.0f);
}

void Tx816PerformanceComponent::paintButtonCell(juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& buttonText, bool active)
{
    auto fill = active ? juce::Colour(0xff283a32) : juce::Colour(0xff202326);
    auto outline = active ? green : line;

    if (buttonText == "PROTECT")
    {
        fill = juce::Colour(0xff3a2727);
        outline = red;
    }
    else if (buttonText == "COMMON")
    {
        fill = juce::Colour(0xff3c3020);
        outline = amber;
    }

    g.setColour(fill);
    g.fillRoundedRectangle(bounds.toFloat(), 3.0f);
    g.setColour(outline.withAlpha(active ? 0.95f : 0.6f));
    g.drawRoundedRectangle(bounds.toFloat(), 3.0f, 1.0f);
    g.setColour(active ? text : dimText);
    g.setFont(labelFont());
    g.drawFittedText(buttonText, bounds.reduced(4, 1), juce::Justification::centred, 1);
}

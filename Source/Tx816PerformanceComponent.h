#pragma once

#include "JuceHeader.h"
#include "Tx816RackState.h"

class Tx816PerformanceComponent : public juce::Component
{
public:
    using SlotActionCallback = std::function<void(int slot, int action)>;

    enum SlotAction
    {
        selectSlot = 0,
        toggleEnabled,
        toggleCommonMode,
        toggleMemoryProtect,
        previousMidiChannel,
        nextMidiChannel
    };

    void setState(const Tx816RackState* rackState);
    void setSlotActionCallback(SlotActionCallback callback);

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& event) override;

private:
    const Tx816RackState* state = nullptr;
    SlotActionCallback onSlotAction;

    juce::Rectangle<int> getSlotRowBounds(int slot) const;
    juce::Rectangle<int> getCellBounds(int slot, int cell) const;
    void paintHeader(juce::Graphics& g, juce::Rectangle<int> bounds);
    void paintSlotRow(juce::Graphics& g, juce::Rectangle<int> bounds, int slot, const Tx816Tf1SlotState& tf1);
    void paintButtonCell(juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& text, bool active);
};

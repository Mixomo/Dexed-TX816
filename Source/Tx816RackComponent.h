#pragma once

#include "JuceHeader.h"
#include "Tx816RackState.h"

// Hand-painted TX816 front panel: rack ears, the rack-frame master section and
// eight TF1 modules with 7-segment program displays, mode LEDs and switches.
class Tx816RackComponent : public juce::Component
{
public:
    using SlotSelectedCallback = std::function<void(int)>;
    using SlotToggleCallback = std::function<void(int, bool)>;
    using SlotActionCallback = std::function<void(int, int)>;

    // Front-panel switch actions sent through the action callback.
    enum SlotAction
    {
        actionToggleCommon = 2,       // SW3: COMMON / INDIVIDUAL
        actionToggleMemoryProtect = 3,
        actionProgramUp = 10,         // SW1
        actionProgramDown = 11        // SW2
    };

    Tx816RackComponent();

    void setState(const Tx816RackState* rackState);
    void setSlotSelectedCallback(SlotSelectedCallback callback);
    void setSlotMuteCallback(SlotToggleCallback callback);
    void setSlotSoloCallback(SlotToggleCallback callback);
    void setSlotActionCallback(SlotActionCallback callback);

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& event) override;

    // Area of the master section reserved for the editor's JUCE controls.
    static constexpr int masterControlsTop = 134;
    static constexpr int masterControlsBottom = 342;

private:
    const Tx816RackState* state = nullptr;
    SlotSelectedCallback onSlotSelected;
    SlotToggleCallback onSlotMute;
    SlotToggleCallback onSlotSolo;
    SlotActionCallback onSlotAction;

    juce::Rectangle<float> getInnerBounds() const;
    juce::Rectangle<float> getMasterBounds() const;
    juce::Rectangle<float> getSlotBounds(int slot) const;
    juce::Rectangle<float> getMuteButtonBounds(int slot) const;
    juce::Rectangle<float> getSoloButtonBounds(int slot) const;
    juce::Rectangle<float> getSwitchBounds(int slot, int index) const;
    juce::Rectangle<float> getMemoryProtectBounds(int slot) const;

    void paintFrame(juce::Graphics& g, juce::Rectangle<float> bounds);
    void paintEar(juce::Graphics& g, juce::Rectangle<float> bounds);
    void paintScrew(juce::Graphics& g, juce::Point<float> centre, float radius);
    void paintMasterSection(juce::Graphics& g, juce::Rectangle<float> bounds);
    void paintTf1(juce::Graphics& g, juce::Rectangle<float> bounds, int slot, const Tx816Tf1SlotState& tf1);
    void paintKey(juce::Graphics& g, juce::Rectangle<float> bounds, const juce::String& text, bool lit);
    void paintLed(juce::Graphics& g, juce::Rectangle<float> led, juce::Colour colour, bool on, float glow = 1.0f);
    void paintLedRow(juce::Graphics& g, juce::Rectangle<float> row, juce::Colour colour, bool on, const juce::String& label);
    void paintSevenSegment(juce::Graphics& g, juce::Rectangle<float> bounds, const juce::String& chars, float brightness);
    void paintSegmentMeter(juce::Graphics& g, juce::Rectangle<float> bounds, float level, int segments);
};

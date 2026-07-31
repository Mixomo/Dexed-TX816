#pragma once

#include "JuceHeader.h"
#include "Tx816RackState.h"

class Tx816RackComponent : public juce::Component
{
public:
    using SlotSelectedCallback = std::function<void(int)>;
    using SlotToggleCallback = std::function<void(int, bool)>;

    Tx816RackComponent();

    void setState(const Tx816RackState* rackState);
    void setSlotSelectedCallback(SlotSelectedCallback callback);
    void setSlotMuteCallback(SlotToggleCallback callback);
    void setSlotSoloCallback(SlotToggleCallback callback);

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& event) override;

private:
    const Tx816RackState* state = nullptr;
    SlotSelectedCallback onSlotSelected;
    SlotToggleCallback onSlotMute;
    SlotToggleCallback onSlotSolo;

    juce::Rectangle<float> getSlotBounds(int slot) const;
    juce::Rectangle<float> getMuteButtonBounds(int slot) const;
    juce::Rectangle<float> getSoloButtonBounds(int slot) const;
    void paintFrame(juce::Graphics& g, juce::Rectangle<float> bounds);
    void paintMasterSection(juce::Graphics& g, juce::Rectangle<float> bounds);
    void paintTf1(juce::Graphics& g, juce::Rectangle<float> bounds, int slot, const Tx816Tf1SlotState& tf1);
    void paintSlotButton(juce::Graphics& g, juce::Rectangle<float> bounds, const juce::String& text, bool active);
    void paintLed(juce::Graphics& g, juce::Rectangle<float> bounds, juce::Colour colour, float intensity, const juce::String& label);
    void paintDisplay(juce::Graphics& g, juce::Rectangle<float> bounds, const juce::String& text);
};

/*
 * TX816 rack layer for Dexed.
 *
 * This file intentionally keeps the first TX816 milestone as a lightweight
 * state model. The DSP engine is still Dexed's single DX7 engine; this state is
 * the anchor for growing toward eight TF1 engines without tangling that refactor
 * into the existing processor/editor code.
 */

#pragma once

#include "JuceHeader.h"

#include <array>

struct Tx816Tf1SlotState
{
    bool installed = true;
    bool enabled = false;
    bool commonMode = true;
    bool memoryProtect = false;
    bool muted = false;
    bool soloed = false;
    bool parameterChanged = false;
    bool error = false;
    bool reverbEnabled = false;

    int midiChannel = 1;
    int program = 0;
    int keyLow = 0;
    int keyHigh = 127;

    float tuneCents = 0.0f;
    float outputLevel = 1.0f;
    float pan = 0.0f;
    float meter = 0.0f;
    float midiActivity = 0.0f;

    juce::String name = "NO VOICE";
};

struct Tx816RackState
{
    static constexpr int numSlots = 8;

    bool power = true;
    int commonMidiChannel = 1;
    int selectedSlot = 0;
    float globalOutputLevel = 1.0f;
    float rackMeter = 0.0f;
    bool transparentLimiterEnabled = true;
    std::array<Tx816Tf1SlotState, numSlots> slots;

    Tx816RackState();

    void setSelectedSlot(int slot);
    void setSlotProgram(int slot, int program, const juce::String& name);
    void setSlotCommonMode(int slot, bool shouldUseCommonMode);
    void setSlotEnabled(int slot, bool shouldBeEnabled);
    void setSlotMemoryProtect(int slot, bool shouldProtect);
    void setSlotMuted(int slot, bool shouldMute);
    void setSlotSoloed(int slot, bool shouldSolo);
    void setSlotReverbEnabled(int slot, bool shouldEnable);
    bool anySlotSoloed() const;
    void setSlotMidiChannel(int slot, int channel);
    void setSlotPan(int slot, float pan);
    void setSlotOutputLevel(int slot, float level);
    void setSlotTuneCents(int slot, float cents);
    void setGlobalOutputLevel(float level);
    void setTransparentLimiterEnabled(bool shouldLimit);
    void noteMidiActivity(int midiChannel);
    void noteParameterChange(int slot);
    void setError(int slot, bool hasError);
    void decayActivity(float amount);
    void updateSelectedSlotFromDexed(int program, const juce::String& name, float meter);
    bool slotReceivesMessage(int slot, const juce::MidiMessage& message) const;
    void routeMidiToSlot(const juce::MidiBuffer& input, int slot, juce::MidiBuffer& routed, int numSamples);
    void routeMidiToSelectedSlot(const juce::MidiBuffer& input, juce::MidiBuffer& routed, int numSamples);

    std::unique_ptr<juce::XmlElement> createXml() const;
    void restoreFromXml(const juce::XmlElement& xml);
};

#include "Tx816RackState.h"

#include <cmath>

namespace
{
int clampSlot(int slot)
{
    return juce::jlimit(0, Tx816RackState::numSlots - 1, slot);
}
}

Tx816RackState::Tx816RackState()
{
    slots[0].enabled = true;
}

void Tx816RackState::setSelectedSlot(int slot)
{
    selectedSlot = clampSlot(slot);
}

void Tx816RackState::setSlotProgram(int slot, int program, const juce::String& name)
{
    auto& tf1 = slots[(size_t) clampSlot(slot)];
    tf1.program = juce::jlimit(0, 31, program);
    tf1.name = name.isNotEmpty() ? name : "NO VOICE";
}

void Tx816RackState::setSlotCommonMode(int slot, bool shouldUseCommonMode)
{
    slots[(size_t) clampSlot(slot)].commonMode = shouldUseCommonMode;
}

void Tx816RackState::setSlotEnabled(int slot, bool shouldBeEnabled)
{
    auto& tf1 = slots[(size_t) clampSlot(slot)];
    tf1.enabled = shouldBeEnabled;
    if (!shouldBeEnabled)
        tf1.name = "NO VOICE";
}

void Tx816RackState::setSlotMemoryProtect(int slot, bool shouldProtect)
{
    slots[(size_t) clampSlot(slot)].memoryProtect = shouldProtect;
}

void Tx816RackState::setSlotMuted(int slot, bool shouldMute)
{
    slots[(size_t) clampSlot(slot)].muted = shouldMute;
}

void Tx816RackState::setSlotSoloed(int slot, bool shouldSolo)
{
    slots[(size_t) clampSlot(slot)].soloed = shouldSolo;
}

void Tx816RackState::setSlotReverbEnabled(int slot, bool shouldEnable)
{
    slots[(size_t) clampSlot(slot)].reverbEnabled = shouldEnable;
}

bool Tx816RackState::anySlotSoloed() const
{
    for (const auto& slot : slots)
        if (slot.soloed)
            return true;

    return false;
}

void Tx816RackState::setSlotMidiChannel(int slot, int channel)
{
    slots[(size_t) clampSlot(slot)].midiChannel = juce::jlimit(1, 16, channel);
}

void Tx816RackState::setSlotPan(int slot, float pan)
{
    slots[(size_t) clampSlot(slot)].pan = juce::jlimit(-1.0f, 1.0f, pan);
}

void Tx816RackState::setSlotOutputLevel(int slot, float level)
{
    slots[(size_t) clampSlot(slot)].outputLevel = juce::jlimit(0.0f, 1.5f, level);
}

void Tx816RackState::setSlotTuneCents(int slot, float cents)
{
    // Modern rack detune: continuous post-Function pitch offset.
    // It is deliberately independent from the TF1/DX7 master-tune memory.
    slots[(size_t) clampSlot(slot)].tuneCents = juce::jlimit(-100.0f, 100.0f, cents);
}

void Tx816RackState::setGlobalOutputLevel(float level)
{
    globalOutputLevel = juce::jlimit(0.0f, 1.5f, level);
}

void Tx816RackState::setTransparentLimiterEnabled(bool shouldLimit)
{
    transparentLimiterEnabled = shouldLimit;
}

void Tx816RackState::noteMidiActivity(int midiChannel)
{
    const int channel = juce::jlimit(1, 16, midiChannel);

    for (auto& slot : slots)
    {
        if (! slot.enabled)
            continue;

        if (slot.commonMode || slot.midiChannel == channel)
            slot.midiActivity = 1.0f;
    }
}

void Tx816RackState::noteParameterChange(int slot)
{
    auto& tf1 = slots[(size_t) clampSlot(slot)];
    tf1.parameterChanged = true;
    tf1.midiActivity = 1.0f;
}

void Tx816RackState::setError(int slot, bool hasError)
{
    slots[(size_t) clampSlot(slot)].error = hasError;
}

void Tx816RackState::decayActivity(float amount)
{
    const float retained = juce::jlimit(0.0f, 1.0f, amount);

    for (auto& slot : slots)
    {
        slot.midiActivity *= retained;
        slot.meter *= retained;

        if (slot.midiActivity < 0.02f)
        {
            slot.midiActivity = 0.0f;
            slot.parameterChanged = false;
        }
    }

    rackMeter *= retained;
}

void Tx816RackState::updateSelectedSlotFromDexed(int program, const juce::String& name, float meter)
{
    auto& tf1 = slots[(size_t) selectedSlot];
    tf1.program = juce::jlimit(0, 31, program);
    tf1.name = name.isNotEmpty() ? name : "NO VOICE";
    tf1.meter = juce::jmax(tf1.meter, juce::jlimit(0.0f, 1.0f, meter));
}

bool Tx816RackState::slotReceivesMessage(int slot, const juce::MidiMessage& message) const
{
    const auto& tf1 = slots[(size_t) clampSlot(slot)];

    if (! power || ! tf1.installed || ! tf1.enabled)
        return false;

    if (message.isSysEx())
        return slot == selectedSlot;

    if (message.getChannel() != (tf1.commonMode ? commonMidiChannel : tf1.midiChannel))
        return false;

    return true;
}

void Tx816RackState::routeMidiToSlot(const juce::MidiBuffer& input, int slot, juce::MidiBuffer& routed, int numSamples)
{
    routed.clear();

    for (const auto metadata : input)
    {
        const auto message = metadata.getMessage();
        const int samplePosition = metadata.samplePosition;
        if (samplePosition >= numSamples)
            continue;

        for (int candidate = 0; candidate < numSlots; ++candidate)
        {
            if (slotReceivesMessage(candidate, message))
                slots[(size_t) candidate].midiActivity = 1.0f;
        }

        if (slotReceivesMessage(slot, message))
            routed.addEvent(message, samplePosition);
    }
}

void Tx816RackState::routeMidiToSelectedSlot(const juce::MidiBuffer& input, juce::MidiBuffer& routed, int numSamples)
{
    routeMidiToSlot(input, selectedSlot, routed, numSamples);
}

std::unique_ptr<juce::XmlElement> Tx816RackState::createXml() const
{
    auto xml = std::make_unique<juce::XmlElement>("tx816Rack");
    xml->setAttribute("power", power ? 1 : 0);
    xml->setAttribute("commonMidiChannel", commonMidiChannel);
    xml->setAttribute("selectedSlot", selectedSlot);
    xml->setAttribute("globalOutputLevel", globalOutputLevel);
    xml->setAttribute("transparentLimiterEnabled", transparentLimiterEnabled ? 1 : 0);
    xml->setAttribute("hwDacMode", hardwareOptions.dacMode);
    xml->setAttribute("hwCompanderError", hardwareOptions.companderError);
    xml->setAttribute("hwTdmMix", hardwareOptions.tdmMix ? 1 : 0);
    xml->setAttribute("hwNoiseFloorDb", hardwareOptions.noiseFloorDb);

    for (int i = 0; i < numSlots; ++i)
    {
        const auto& slot = slots[(size_t) i];
        auto* slotXml = xml->createNewChildElement("tf1");
        slotXml->setAttribute("index", i);
        slotXml->setAttribute("installed", slot.installed ? 1 : 0);
        slotXml->setAttribute("enabled", slot.enabled ? 1 : 0);
        slotXml->setAttribute("commonMode", slot.commonMode ? 1 : 0);
        slotXml->setAttribute("memoryProtect", slot.memoryProtect ? 1 : 0);
        slotXml->setAttribute("muted", slot.muted ? 1 : 0);
        slotXml->setAttribute("soloed", slot.soloed ? 1 : 0);
        slotXml->setAttribute("reverbEnabled", slot.reverbEnabled ? 1 : 0);
        slotXml->setAttribute("midiChannel", slot.midiChannel);
        slotXml->setAttribute("program", slot.program);
        slotXml->setAttribute("keyLow", slot.keyLow);
        slotXml->setAttribute("keyHigh", slot.keyHigh);
        slotXml->setAttribute("tuneCents", slot.tuneCents);
        slotXml->setAttribute("outputLevel", slot.outputLevel);
        slotXml->setAttribute("pan", slot.pan);
        slotXml->setAttribute("name", slot.name);
    }

    return xml;
}

void Tx816RackState::restoreFromXml(const juce::XmlElement& xml)
{
    power = xml.getBoolAttribute("power", true);
    commonMidiChannel = juce::jlimit(1, 16, xml.getIntAttribute("commonMidiChannel", commonMidiChannel));
    selectedSlot = clampSlot(xml.getIntAttribute("selectedSlot", selectedSlot));
    globalOutputLevel = (float) xml.getDoubleAttribute("globalOutputLevel", globalOutputLevel);
    transparentLimiterEnabled = xml.getBoolAttribute("transparentLimiterEnabled", transparentLimiterEnabled);
    hardwareOptions.dacMode = juce::jlimit(0, 1, xml.getIntAttribute("hwDacMode", hardwareOptions.dacMode));
    hardwareOptions.companderError = (float) juce::jlimit(0.0, 2.0, xml.getDoubleAttribute("hwCompanderError", hardwareOptions.companderError));
    hardwareOptions.tdmMix = xml.getBoolAttribute("hwTdmMix", hardwareOptions.tdmMix);
    hardwareOptions.noiseFloorDb = (float) juce::jlimit(-120.0, -60.0, xml.getDoubleAttribute("hwNoiseFloorDb", hardwareOptions.noiseFloorDb));

    for (auto* slotXml = xml.getChildByName("tf1"); slotXml != nullptr; slotXml = slotXml->getNextElementWithTagName("tf1"))
    {
        const int index = clampSlot(slotXml->getIntAttribute("index"));
        auto& slot = slots[(size_t) index];

        slot.installed = slotXml->getBoolAttribute("installed", slot.installed);
        slot.enabled = slotXml->getBoolAttribute("enabled", slot.enabled);
        slot.commonMode = slotXml->getBoolAttribute("commonMode", slot.commonMode);
        slot.memoryProtect = slotXml->getBoolAttribute("memoryProtect", slot.memoryProtect);
        slot.muted = slotXml->getBoolAttribute("muted", slot.muted);
        slot.soloed = slotXml->getBoolAttribute("soloed", slot.soloed);
        slot.reverbEnabled = slotXml->getBoolAttribute("reverbEnabled", slot.reverbEnabled);
        slot.midiChannel = juce::jlimit(1, 16, slotXml->getIntAttribute("midiChannel", slot.midiChannel));
        slot.program = juce::jlimit(0, 31, slotXml->getIntAttribute("program", slot.program));
        slot.keyLow = juce::jlimit(0, 127, slotXml->getIntAttribute("keyLow", slot.keyLow));
        slot.keyHigh = juce::jlimit(0, 127, slotXml->getIntAttribute("keyHigh", slot.keyHigh));
        setSlotTuneCents(index, (float) slotXml->getDoubleAttribute("tuneCents", slot.tuneCents));
        slot.outputLevel = (float) slotXml->getDoubleAttribute("outputLevel", slot.outputLevel);
        slot.pan = (float) slotXml->getDoubleAttribute("pan", slot.pan);
        slot.name = slotXml->getStringAttribute("name", slot.name);
    }
}

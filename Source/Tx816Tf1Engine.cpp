#include "Tx816Tf1Engine.h"

#include "VUMeter.h"

#include <cmath>
#include <cstring>

namespace
{
int modulationTarget(const FmMod& mod)
{
    return (mod.pitch ? 1 : 0) | (mod.amp ? 2 : 0) | (mod.eg ? 4 : 0);
}
}

Tx816Tf1Engine::Tx816Tf1Engine(int moduleIndexToUse)
    : moduleIndex(juce::jlimit(0, 7, moduleIndexToUse))
{
    controllers.core = nullptr;
    controllers.values_[kControllerPitchRangeUp] = 3;
    controllers.values_[kControllerPitchRangeDn] = 3;
    controllers.values_[kControllerPitchStep] = 0;
    controllers.masterTune = 0;
    resetPerformanceControllers();
}

Tx816Tf1Engine::~Tx816Tf1Engine() { release(); }

void Tx816Tf1Engine::prepare(double sampleRate, std::shared_ptr<TuningState> tuning, MTSClient* mtsClientToUse)
{
    tuningState = std::move(tuning);
    mtsClient = mtsClientToUse;
    juce::ignoreUnused(mtsClient, moduleIndex);
    vuDecayFactor = VuMeterOutput::getDecayFactor(sampleRate);

    reverb.setSampleRate(sampleRate);
    reverb.reset();
    juce::Reverb::Parameters params;
    params.roomSize = 0.45f;
    params.damping = 0.55f;
    params.wetLevel = 0.18f;
    params.dryLevel = 0.86f;
    params.width = 1.0f;
    reverb.setParameters(params);

    miniDexed = std::make_unique<MiniDexedCore>(maxActiveNotes, sampleRate);
    extraBufSize = 0;
    syncMiniDexedState();
}

void Tx816Tf1Engine::release()
{
    miniDexed.reset();
    extraBufSize = 0;
}

void Tx816Tf1Engine::process(juce::AudioBuffer<float>& monoOutput, juce::MidiBuffer& midiMessages)
{
    const int numSamples = monoOutput.getNumSamples();
    monoOutput.clear();
    if (miniDexed == nullptr)
        return;

    juce::MidiMessage next(0xf0);
    int nextPosition = 0;
    juce::MidiBuffer::Iterator iterator(midiMessages);
    bool hasEvent = iterator.getNextEvent(next, nextPosition);
    float* output = monoOutput.getWritePointer(0);
    int written = 0;

    while (written < numSamples)
    {
        if (extraBufSize > 0)
        {
            const int count = juce::jmin(extraBufSize, numSamples - written);
            std::memcpy(output + written, extraBuf, static_cast<size_t>(count) * sizeof(float));
            if (count < extraBufSize)
                std::memmove(extraBuf, extraBuf + count, static_cast<size_t>(extraBufSize - count) * sizeof(float));
            extraBufSize -= count;
            written += count;
            continue;
        }

        while (hasEvent && nextPosition <= written)
        {
            processMidiMessage(next);
            hasEvent = iterator.getNextEvent(next, nextPosition);
        }

        float block[64];
        miniDexed->render64(block);
        const int count = juce::jmin(64, numSamples - written);
        std::memcpy(output + written, block, static_cast<size_t>(count) * sizeof(float));
        written += count;
        extraBufSize = 64 - count;
        if (extraBufSize > 0)
            std::memcpy(extraBuf, block + count, static_cast<size_t>(extraBufSize) * sizeof(float));
    }

    while (hasEvent && nextPosition <= numSamples)
    {
        processMidiMessage(next);
        hasEvent = iterator.getNextEvent(next, nextPosition);
    }

    for (int i = 0; i < numSamples; ++i)
    {
        const float sample = std::abs(output[i]);
        if (sample > vuSignal)
            vuSignal = sample;
        else if (vuSignal > 1.26e-4f)
            vuSignal *= static_cast<float>(vuDecayFactor);
        else
            vuSignal = 0.0f;
    }

    if (reverbEnabled)
    {
        reverb.processMono(output, numSamples);
        juce::FloatVectorOperations::multiply(output, 0.58f, numSamples);
    }
}

void Tx816Tf1Engine::setReverbEnabled(bool enabled) { reverbEnabled = enabled; }
void Tx816Tf1Engine::panic() { if (miniDexed != nullptr) miniDexed->panic(); }
void Tx816Tf1Engine::loadCartridge(const Cartridge& value) { cartridge = value; }

void Tx816Tf1Engine::setCurrentProgram(int index)
{
    currentProgram = juce::jlimit(0, 31, index);
    cartridge.unpackProgram(data, currentProgram);
    unpackOpSwitch(0x3f);
    syncMiniDexedState();
}

int Tx816Tf1Engine::getCurrentProgram() const { return currentProgram; }
juce::String Tx816Tf1Engine::getProgramName(int index) { return cartridge.getProgramName(juce::jlimit(0, 31, index)); }

void Tx816Tf1Engine::setDxValue(int offset, int value)
{
    if (offset < 0 || offset >= 161)
        return;
    if (offset == 155)
    {
        packOpSwitch();
        if (miniDexed != nullptr)
            miniDexed->setOperatorMask(data[155]);
        return;
    }
    if (data[offset] == value)
        return;
    data[offset] = static_cast<uint8_t>(value);
    if (miniDexed != nullptr && offset < 156)
        miniDexed->setVoiceElement(offset, value);
}

int Tx816Tf1Engine::updateProgramFromSysex(const uint8_t* rawData)
{
    if (rawData == nullptr || sysexChecksum(rawData, 155) != rawData[155])
        return 1;
    std::memcpy(data, rawData, 155);
    unpackOpSwitch(0x3f);
    syncMiniDexedState();
    return 0;
}

void Tx816Tf1Engine::setMasterTuneCents(float cents)
{
    const float limited = juce::jlimit(-99.0f, 99.0f, cents);
    controllers.masterTune = static_cast<int32_t>(std::lround((limited / 100.0f * 0x4000) * (1 << 11) / 12.0f));
    if (miniDexed != nullptr)
        miniDexed->setMasterTune(static_cast<int>(std::lround(limited)));
}

float Tx816Tf1Engine::getMasterTuneCents() const
{
    return juce::jlimit(-99.0f, 99.0f,
                        static_cast<float>(controllers.masterTune) * 12.0f * 100.0f
                            / static_cast<float>(0x4000 * (1 << 11)));
}

void Tx816Tf1Engine::setMonoMode(bool enabled)
{
    monoMode = enabled;
    if (miniDexed != nullptr)
        miniDexed->setMono(enabled);
}
bool Tx816Tf1Engine::isMonoMode() const { return monoMode; }
void Tx816Tf1Engine::setEngineType(int) { engineType = 1; }
int Tx816Tf1Engine::getEngineType() const { return engineType; }
void Tx816Tf1Engine::setNormalizeDxVelocity(bool enabled)
{
    normalizeDxVelocity = enabled;
    if (miniDexed != nullptr)
        miniDexed->setVelocityScale(enabled);
}
void Tx816Tf1Engine::setTuning(std::shared_ptr<TuningState> tuning) { tuningState = std::move(tuning); }

void Tx816Tf1Engine::copyStateTo(uint8_t* destData, Controllers& destControllers, Cartridge& destCartridge) const
{
    std::memcpy(destData, data, 161);
    destControllers = controllers;
    destControllers.core = nullptr;
    destCartridge = cartridge;
}

void Tx816Tf1Engine::copyStateFrom(const uint8_t* sourceData, const Controllers& sourceControllers, const Cartridge& sourceCartridge)
{
    std::memcpy(data, sourceData, 161);
    controllers = sourceControllers;
    controllers.core = nullptr;
    cartridge = sourceCartridge;
    resetPerformanceControllers();
    syncMiniDexedState();
}

void Tx816Tf1Engine::applyControllerSettings(const Controllers& sourceControllers)
{
    controllers = sourceControllers;
    controllers.core = nullptr;
    resetPerformanceControllers();
    syncMiniDexedState();
}

void Tx816Tf1Engine::resetPerformanceControllers()
{
    controllers.values_[kControllerPitch] = 0x2000;
    controllers.modwheel_cc = 0;
    controllers.foot_cc = 0;
    controllers.breath_cc = 0;
    controllers.aftertouch_cc = 0;
    controllers.portamento_enable_cc = false;
    controllers.portamento_cc = 0;
    controllers.portamento_gliss_cc = false;
    controllers.refresh();
}

void Tx816Tf1Engine::syncMiniDexedState()
{
    if (miniDexed == nullptr)
        return;
    miniDexed->loadVoice(data);
    packOpSwitch();
    miniDexed->setOperatorMask(data[155]);
    miniDexed->setMasterTune(static_cast<int>(std::lround(getMasterTuneCents())));
    miniDexed->setMono(monoMode);
    miniDexed->setVelocityScale(normalizeDxVelocity);
    miniDexed->setPortamento(controllers.portamento_enable_cc, controllers.portamento_gliss_cc,
                             static_cast<int>(controllers.portamento_cc));
    miniDexed->setPitchBendRange(controllers.values_[kControllerPitchRangeUp],
                                 controllers.values_[kControllerPitchStep]);
    miniDexed->setModulation(1, controllers.wheel.range, modulationTarget(controllers.wheel));
    miniDexed->setModulation(2, controllers.breath.range, modulationTarget(controllers.breath));
    miniDexed->setModulation(4, controllers.foot.range, modulationTarget(controllers.foot));
    miniDexed->setModulation(128, controllers.at.range, modulationTarget(controllers.at));
}

void Tx816Tf1Engine::writeStateXml(juce::XmlElement& xml)
{
    xml.setAttribute("currentProgram", currentProgram);
    xml.setAttribute("engineType", engineType);
    xml.setAttribute("monoMode", monoMode ? 1 : 0);
    xml.setAttribute("reverbEnabled", reverbEnabled ? 1 : 0);
    xml.setAttribute("masterTune", controllers.masterTune);
    xml.setAttribute("opSwitch", controllers.opSwitch);
    xml.setAttribute("portamento", controllers.portamento_cc);
    xml.setAttribute("glissando", controllers.portamento_gliss_cc ? 1 : 0);
    char config[15];
    controllers.wheel.setConfig(config); xml.setAttribute("wheelMod", config);
    controllers.foot.setConfig(config); xml.setAttribute("footMod", config);
    controllers.breath.setConfig(config); xml.setAttribute("breathMod", config);
    controllers.at.setConfig(config); xml.setAttribute("aftertouchMod", config);
    juce::NamedValueSet blobs;
    blobs.set("sysex", juce::var((void*) cartridge.getVoiceSysex(), 4104));
    blobs.set("program", juce::var((void*) data, 161));
    blobs.copyToXmlAttributes(xml);
}

void Tx816Tf1Engine::restoreStateXml(const juce::XmlElement& xml)
{
    currentProgram = juce::jlimit(0, 31, xml.getIntAttribute("currentProgram", currentProgram));
    engineType = 1;
    monoMode = xml.getBoolAttribute("monoMode", monoMode);
    reverbEnabled = xml.getBoolAttribute("reverbEnabled", reverbEnabled);
    controllers.masterTune = xml.getIntAttribute("masterTune", controllers.masterTune);
    controllers.portamento_cc = xml.getIntAttribute("portamento", controllers.portamento_cc);
    controllers.portamento_enable_cc = controllers.portamento_cc > 1;
    controllers.portamento_gliss_cc = xml.getBoolAttribute("glissando", controllers.portamento_gliss_cc);
    const auto opSwitch = xml.getStringAttribute("opSwitch");
    if (opSwitch.length() == 6)
        std::strncpy(controllers.opSwitch, opSwitch.toRawUTF8(), 6);
    controllers.wheel.parseConfig(xml.getStringAttribute("wheelMod").toRawUTF8());
    controllers.foot.parseConfig(xml.getStringAttribute("footMod").toRawUTF8());
    controllers.breath.parseConfig(xml.getStringAttribute("breathMod").toRawUTF8());
    controllers.at.parseConfig(xml.getStringAttribute("aftertouchMod").toRawUTF8());
    controllers.refresh();

    juce::NamedValueSet blobs;
    blobs.setFromXmlAttributes(xml);
    if (auto* blob = blobs["sysex"].getBinaryData(); blob != nullptr && blob->getSize() == 4104)
        cartridge.load(static_cast<uint8*>(blob->getData()), 4104);
    if (auto* blob = blobs["program"].getBinaryData(); blob != nullptr && blob->getSize() == 161)
        std::memcpy(data, blob->getData(), 161);
    else
        cartridge.unpackProgram(data, currentProgram);
    syncMiniDexedState();
}

void Tx816Tf1Engine::resetToInitVoice()
{
    const uint8_t initVoice[] =
      { 99,99,99,99,99,99,99,0,0,0,0,0,0,0,0,0,0,0,1,0,7,
        99,99,99,99,99,99,99,0,0,0,0,0,0,0,0,0,0,0,1,0,7,
        99,99,99,99,99,99,99,0,0,0,0,0,0,0,0,0,0,0,1,0,7,
        99,99,99,99,99,99,99,0,0,0,0,0,0,0,0,0,0,0,1,0,7,
        99,99,99,99,99,99,99,0,0,0,0,0,0,0,0,0,0,0,1,0,7,
        99,99,99,99,99,99,99,0,0,0,0,0,0,0,0,99,0,1,0,7,
        99,99,99,99,50,50,50,50,0,0,1,35,0,0,0,1,0,3,24,
        73,78,73,84,32,86,79,73,67,69 };
    std::memcpy(data, initVoice, sizeof(initVoice));
    unpackOpSwitch(0x3f);
    syncMiniDexedState();
}

bool Tx816Tf1Engine::peekVoiceStatus(VoiceStatus& status)
{
    if (miniDexed == nullptr)
        return false;
    MiniDexedCore::Status mini {};
    if (!miniDexed->peekStatus(mini))
        return false;
    std::memcpy(status.amp, mini.amp, sizeof(status.amp));
    std::memcpy(status.ampStep, mini.ampStep, sizeof(status.ampStep));
    status.pitchStep = mini.pitchStep;
    return true;
}

void Tx816Tf1Engine::processMidiMessage(const juce::MidiMessage& message)
{
    if (message.isSysEx())
    {
        const auto* raw = message.getRawData();
        const int size = message.getRawDataSize();
        if (raw == nullptr || size < 7 || raw[0] != 0xf0 || raw[size - 1] != 0xf7)
            return;
        if (size >= 156 && raw[1] == 0x43 && ((raw[2] >> 4) & 0x0f) == 0 && raw[3] == 0)
            updateProgramFromSysex(raw + 6);
        else if (size == SYSEX_SIZE && raw[1] == 0x43 && raw[3] == 9)
        {
            Cartridge incoming;
            if (incoming.load(raw, size) == 0) { loadCartridge(incoming); setCurrentProgram(0); }
        }
        return;
    }

    const uint8* raw = message.getRawData();
    switch (raw[0] & 0xf0)
    {
        case 0x80: keyup(message.getChannel(), raw[1], raw[2]); break;
        case 0x90:
            if (raw[2] == 0) keyup(message.getChannel(), raw[1], raw[2]);
            else keydown(message.getChannel(), raw[1], raw[2]);
            break;
        case 0xb0:
            if (raw[1] == 1) { controllers.modwheel_cc = raw[2]; miniDexed->control(1, raw[2]); }
            else if (raw[1] == 2) { controllers.breath_cc = raw[2]; miniDexed->control(2, raw[2]); }
            else if (raw[1] == 4) { controllers.foot_cc = raw[2]; miniDexed->control(4, raw[2]); }
            else if (raw[1] == 5) { controllers.portamento_cc = raw[2]; syncMiniDexedState(); }
            else if (raw[1] == 64) miniDexed->sustain(raw[2] > 63);
            else if (raw[1] == 65) { controllers.portamento_enable_cc = raw[2] >= 64; syncMiniDexedState(); }
            else if (raw[1] == 120 || raw[1] == 123) panic();
            controllers.refresh();
            break;
        case 0xc0: setCurrentProgram(raw[1]); break;
        case 0xd0:
            controllers.aftertouch_cc = raw[1];
            miniDexed->control(128, raw[1]);
            controllers.refresh();
            break;
        case 0xe0:
            controllers.values_[kControllerPitch] = raw[1] | (raw[2] << 7);
            miniDexed->pitchBend(controllers.values_[kControllerPitch]);
            break;
        default: break;
    }
}

void Tx816Tf1Engine::keydown(uint8_t, uint8_t pitch, uint8_t velocity)
{
    if (miniDexed != nullptr) miniDexed->noteOn(pitch, velocity);
}
void Tx816Tf1Engine::keyup(uint8_t, uint8_t pitch, uint8_t)
{
    if (miniDexed != nullptr) miniDexed->noteOff(pitch);
}

void Tx816Tf1Engine::unpackOpSwitch(char packed)
{
    for (int i = 0; i < 6; ++i)
        controllers.opSwitch[i] = ((packed >> i) & 1) + '0';
    controllers.opSwitch[6] = 0;
}

void Tx816Tf1Engine::packOpSwitch()
{
    uint8_t packed = 0;
    for (int i = 0; i < 6; ++i)
        packed |= static_cast<uint8_t>((controllers.opSwitch[i] == '1') << i);
    data[155] = packed;
}

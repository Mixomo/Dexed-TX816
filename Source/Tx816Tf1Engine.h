#pragma once

#include "JuceHeader.h"

#include "MiniDexedCore.h"
#include "PluginData.h"
#include "msfa/controllers.h"
#include "msfa/dx7note.h"
#include "msfa/tuning.h"

class Tx816Tf1Engine
{
public:
    static constexpr int maxActiveNotes = 16;

    explicit Tx816Tf1Engine(int moduleIndex = 0);
    ~Tx816Tf1Engine();

    void prepare(double sampleRate, std::shared_ptr<TuningState> tuning, MTSClient* mtsClientToUse);
    void release();
    void process(juce::AudioBuffer<float>& monoOutput, juce::MidiBuffer& midiMessages);
    void panic();

    void loadCartridge(const Cartridge& cartridgeToLoad);
    void setCurrentProgram(int index);
    int getCurrentProgram() const;
    juce::String getProgramName(int index);
    void setDxValue(int offset, int value);
    int updateProgramFromSysex(const uint8_t* rawData);
    void setMasterTuneCents(float cents);
    float getMasterTuneCents() const;

    void setMonoMode(bool shouldUseMonoMode);
    bool isMonoMode() const;
    void setEngineType(int type);
    int getEngineType() const;
    void setNormalizeDxVelocity(bool shouldNormalize);
    void setReverbEnabled(bool shouldEnable);
    bool isReverbEnabled() const { return reverbEnabled; }
    void setTuning(std::shared_ptr<TuningState> tuning);
    void copyStateTo(uint8_t* destData, Controllers& destControllers, Cartridge& destCartridge) const;
    void copyStateFrom(const uint8_t* sourceData, const Controllers& sourceControllers, const Cartridge& sourceCartridge);
    void applyControllerSettings(const Controllers& sourceControllers);
    void writeStateXml(juce::XmlElement& xml);
    void restoreStateXml(const juce::XmlElement& xml);
    void resetToInitVoice();
    bool peekVoiceStatus(VoiceStatus& status);

    Controllers controllers;
    Cartridge cartridge;
    uint8_t data[161] = {};
    float vuSignal = 0.0f;
    double vuDecayFactor = 0.999361;
    bool refreshVoice = false;

private:
    std::unique_ptr<MiniDexedCore> miniDexed;
    int engineType = 1;

    std::shared_ptr<TuningState> tuningState;
    MTSClient* mtsClient = nullptr;

    bool monoMode = false;
    bool normalizeDxVelocity = false;
    int currentProgram = 0;
    float extraBuf[64] = {};
    int extraBufSize = 0;
    juce::Reverb reverb;
    bool reverbEnabled = false;
    int moduleIndex = 0;

    void resetPerformanceControllers();
    void syncMiniDexedState();
    void processMidiMessage(const juce::MidiMessage& message);
    void keydown(uint8_t channel, uint8_t pitch, uint8_t velocity);
    void keyup(uint8_t channel, uint8_t pitch, uint8_t velocity);
    void unpackOpSwitch(char packedValue);
    void packOpSwitch();
};

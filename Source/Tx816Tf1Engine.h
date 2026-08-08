#pragma once

#include "JuceHeader.h"

#include "MiniDexedCore.h"
#include "PluginData.h"
#include "msfa/controllers.h"
#include "msfa/dx7note.h"
#include "msfa/tuning.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

class Tx816Tf1Engine
{
public:
    static constexpr int maxActiveNotes = 128;

    // Yamaha service data gives a 9.4265 MHz TF1 master clock. The six-operator,
    // The TF1 clock-derived synthesis domain remains fixed at masterClock / 192.
    // Digital rack polyphony is no longer capped to the hardware sixteen voices.
    static constexpr double tf1MasterClockHz = 9'426'500.0;
    static constexpr double tf1InternalSampleRate = tf1MasterClockHz / 192.0;
    static constexpr int internalRenderQuantum = 64;

    struct FunctionMemory
    {
        uint8_t masterTuneRaw = 64; // Yamaha -64..+63 steps, 1.2 cents each; 64 = A4 440 Hz.
        uint8_t pitchBendRange = 3;
        uint8_t pitchBendStep = 0;
        uint8_t portamentoMode = 0;
        uint8_t portamentoGlissando = 0;
        uint8_t portamentoTime = 0;
        uint8_t wheelRange = 0;
        uint8_t wheelTarget = 0;
        uint8_t footRange = 0;
        uint8_t footTarget = 0;
        uint8_t breathRange = 0;
        uint8_t breathTarget = 0;
        uint8_t aftertouchRange = 0;
        uint8_t aftertouchTarget = 0;
        uint8_t outputAttenuator = 7; // 7 = maximum TF1 output, 0 = maximum attenuation.
        uint8_t keyLow = 0;
        uint8_t keyHigh = 127;
        bool monoMode = false;
    };

    using FunctionBank = std::array<FunctionMemory, 32>;

    explicit Tx816Tf1Engine(int moduleIndex = 0);
    ~Tx816Tf1Engine();

    void prepare(double sampleRate, int maximumBlockSize,
                 std::shared_ptr<TuningState> tuning, MTSClient* mtsClientToUse);
    void prepare(double sampleRate, std::shared_ptr<TuningState> tuning, MTSClient* mtsClientToUse)
    {
        prepare(sampleRate, 2048, std::move(tuning), mtsClientToUse);
    }
    void release();
    void process(juce::AudioBuffer<float>& monoOutput, juce::MidiBuffer& midiMessages);
    void panic();
    int getHostLatencySamples() const { return hostLatencySamples; }

    void loadCartridge(const Cartridge& cartridgeToLoad);
    void setCurrentProgram(int index);
    int getCurrentProgram() const;
    juce::String getProgramName(int index);
    void setDxValue(int offset, int value);
    int updateProgramFromSysex(const uint8_t* rawData);
    void setMasterTuneCents(float cents);
    void setRackDetuneCents(float cents);
    float getRackDetuneCents() const { return rackDetuneCents; }
    float getMasterTuneCents() const;
    uint8_t getMasterTuneRaw() const;
    void setOutputAttenuator(uint8_t value);
    uint8_t getOutputAttenuator() const;
    float getOutputAttenuatorGain() const;
    void setKeyLimits(int low, int high);
    int getKeyLow() const;
    int getKeyHigh() const;

    void setMonoMode(bool shouldUseMonoMode);
    bool isMonoMode() const;
    void setEngineType(int type);
    int getEngineType() const;
    void setNormalizeDxVelocity(bool shouldNormalize);
    void setReverbEnabled(bool shouldEnable);
    bool isReverbEnabled() const { return reverbEnabled; }
    void setTuning(std::shared_ptr<TuningState> tuning);
    void copyStateTo(uint8_t* destData, Controllers& destControllers, Cartridge& destCartridge,
                     FunctionBank* destFunctionBank = nullptr) const;
    void copyStateFrom(const uint8_t* sourceData, const Controllers& sourceControllers,
                       const Cartridge& sourceCartridge, const FunctionBank* sourceFunctionBank = nullptr);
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
    static constexpr int resamplerTaps = 64;
    static constexpr int resamplerPhases = 1024;
    static constexpr int schedulerDelayInternalSamples = 128;
    static constexpr int scheduledEventCapacity = 512;

    struct ScheduledEvent
    {
        ScheduledEvent() : message(0xf0) {}
        uint64_t quantum = 0;
        juce::MidiMessage message;
    };

    std::unique_ptr<MiniDexedCore> miniDexed;
    int engineType = 1;

    std::shared_ptr<TuningState> tuningState;
    MTSClient* mtsClient = nullptr;

    bool monoMode = false;
    bool normalizeDxVelocity = false;
    int currentProgram = 0;
    juce::Reverb reverb;
    bool reverbEnabled = false;
    float rackDetuneCents = 0.0f;
    int moduleIndex = 0;

    FunctionBank functionBank {};

    double hostSampleRate = 44100.0;
    double internalSamplesPerHostSample = tf1InternalSampleRate / 44100.0;
    uint64_t hostSampleCursor = 0;
    uint64_t internalSampleCursor = 0;
    int hostLatencySamples = 0;
    std::vector<float> internalRing;
    size_t internalRingMask = 0;
    std::array<std::array<float, resamplerTaps>, resamplerPhases> resamplerKernel {};
    std::array<ScheduledEvent, scheduledEventCapacity> scheduledEvents;
    size_t scheduledEventRead = 0;
    size_t scheduledEventWrite = 0;
    size_t scheduledEventCount = 0;

    void resetPerformanceControllers();
    void syncMiniDexedState();
    void processMidiMessage(const juce::MidiMessage& message);
    bool applyPerformanceParameter(int parameter, int value);
    void keydown(uint8_t channel, uint8_t pitch, uint8_t velocity);
    void keyup(uint8_t channel, uint8_t pitch, uint8_t velocity);
    void unpackOpSwitch(char packedValue);
    void packOpSwitch();

    void initialiseFunctionBank();
    void captureCurrentFunction();
    void applyCurrentFunction();
    static int modulationTarget(const FmMod& mod);
    static uint8_t quantizeMasterTuneRaw(float cents);
    static float masterTuneCentsFromRaw(uint8_t raw);
    static int32_t controllerMasterTuneFromCents(double cents);
    static float outputAttenuatorGain(uint8_t value);
    bool noteWithinCurrentKeyLimits(uint8_t pitch) const;

    void prepareResampler(int maximumBlockSize);
    void resetAudioPipeline();
    void enqueueMidiForFixedClock(const juce::MidiBuffer& midiMessages, int numSamples);
    bool pushScheduledEvent(uint64_t quantum, const juce::MidiMessage& message);
    void renderInternalUntil(uint64_t hostEndSample);
    void writeInternalBlock(const float* samples);
    float readInternalSample(int64_t absoluteIndex) const;
    float resampleAtHostSample(uint64_t absoluteHostSample) const;
};

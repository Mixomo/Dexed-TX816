#pragma once

#include "JuceHeader.h"

#include "MiniDexedCore.h"
#include "Tx816RackState.h"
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
    // TX816 owner's manual specification: "Polyphonic-16 (first note priority)".
    static constexpr int maxActiveNotes = 16;

    // Yamaha service data gives a 9.4265 MHz TF1 master clock; the six-operator
    // TF1 synthesis domain is fixed at masterClock / 192 (49.096 kHz).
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
    // TF1 hardware model (COM, DAC word, free-running phase, module timing).
    void setHardwareModel(bool shouldModelHardware);
    bool isHardwareModel() const { return hardwareModel; }
    // Output-stage options (DAC, scaler error, TDM mix, noise floor). Cheap
    // to call every block: only changes are applied.
    void setHardwareOptions(const Tx816HardwareOptions& options);
    const Tx816HardwareOptions& getHardwareOptions() const { return hardwareOptions; }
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
    // DX7 "INIT VOICE" in unpacked 155-byte voice format.
    static const uint8_t* getInitVoice();
    bool peekVoiceStatus(VoiceStatus& status);

    Controllers controllers;
    Cartridge cartridge;
    uint8_t data[161] = {};
    float vuSignal = 0.0f;

    // Per-module analog output stage (DAC buffer op-amp, output coupling and
    // balanced line driver). Static and per-module: component tolerances give
    // each TF1 its own gain and corner frequencies.
    struct AnalogOutputStage
    {
        float dcCoeff = 0.9986f, dcX = 0.0f, dcY = 0.0f;   // coupling capacitor HPF
        float apCoeff = 0.0f, apX = 0.0f, apY = 0.0f;      // line driver HF phase (1st order)
        float lpCoeff = 0.0f, lpY = 0.0f;                  // output RC (gentle HF rounding)
        float gain = 1.0f;                                 // channel gain tolerance
        float drive = 0.55f, bias = 0.06f, biasOffset = 0.0f;
        void prepare(double sampleRate, int module);
        void reset() { dcX = dcY = apX = apY = lpY = 0.0f; }
        void process(float* samples, int numSamples);
    };
    AnalogOutputStage analogStage;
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
    bool hardwareModel = true;
    Tx816HardwareOptions hardwareOptions;
    void applyHardwareOptions();
    // Analog output noise (op-amps, DAC reference, S/H switches).
    uint32_t noiseState = 0x9e3779b9u;
    float noiseGain = 0.0f, noiseLpCoeff = 0.0f, noiseLp = 0.0f;
    float rackDetuneCents = 0.0f;
    // Hardware model: each TF1 runs from its own crystal. A +-70 ppm part
    // tolerance is a fixed pitch offset of up to +-0.12 cents per module, so
    // eight modules tuned "to zero" still drift slowly against each other.
    float clockOffsetCents = 0.0f;
    void applyRackDetune();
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

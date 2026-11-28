#include "Tx816Tf1Engine.h"

#include "VUMeter.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace
{
constexpr double twoPi = juce::MathConstants<double>::twoPi;

size_t nextPowerOfTwo(size_t value)
{
    size_t result = 1;
    while (result < value)
        result <<= 1;
    return result;
}

double sinc(double value)
{
    if (std::abs(value) < 1.0e-12)
        return 1.0;
    const double angle = juce::MathConstants<double>::pi * value;
    return std::sin(angle) / angle;
}
}

int Tx816Tf1Engine::modulationTarget(const FmMod& mod)
{
    return (mod.pitch ? 1 : 0) | (mod.amp ? 2 : 0) | (mod.eg ? 4 : 0);
}

Tx816Tf1Engine::Tx816Tf1Engine(int moduleIndexToUse)
    : moduleIndex(juce::jlimit(0, 7, moduleIndexToUse))
{
    controllers.core = nullptr;
    controllers.values_[kControllerPitchRangeUp] = 3;
    controllers.values_[kControllerPitchRangeDn] = 3;
    controllers.values_[kControllerPitchStep] = 0;
    controllers.masterTune = 0;
    controllers.portamento_enable_cc = false;
    controllers.portamento_cc = 0;
    controllers.portamento_gliss_cc = false;
    resetPerformanceControllers();
    initialiseFunctionBank();
}

Tx816Tf1Engine::~Tx816Tf1Engine() { release(); }

void Tx816Tf1Engine::prepare(double sampleRate, int maximumBlockSize,
                             std::shared_ptr<TuningState> tuning, MTSClient* mtsClientToUse)
{
    tuningState = std::move(tuning);
    mtsClient = mtsClientToUse;
    juce::ignoreUnused(mtsClient, moduleIndex);

    hostSampleRate = std::max(1.0, sampleRate);
    internalSamplesPerHostSample = tf1InternalSampleRate / hostSampleRate;
    hostLatencySamples = static_cast<int>(std::ceil(
        schedulerDelayInternalSamples * hostSampleRate / tf1InternalSampleRate));
    vuDecayFactor = VuMeterOutput::getDecayFactor(hostSampleRate);

    analogStage.prepare(hostSampleRate, moduleIndex);
    reverb.setSampleRate(hostSampleRate);
    reverb.reset();
    juce::Reverb::Parameters params;
    params.roomSize = 0.45f;
    params.damping = 0.55f;
    params.wetLevel = 0.18f;
    params.dryLevel = 0.86f;
    params.width = 1.0f;
    reverb.setParameters(params);

    // Every TF1 runs in the rack's documented fixed clock domain. Host sample
    // rate conversion happens only after the complete nominal TF1 signal path.
    miniDexed = std::make_unique<MiniDexedCore>(maxActiveNotes, tf1InternalSampleRate);
    miniDexed->setFirstNotePriority(true);
    miniDexed->setHardwareModel(hardwareModel);
    miniDexed->setModuleSeed(static_cast<unsigned int>(moduleIndex + 1));
    noiseState = 0x9e3779b9u ^ (static_cast<uint32_t>(moduleIndex + 1) * 0x85ebca6bu);
    noiseLpCoeff = static_cast<float>(std::exp(-2.0 * 3.14159265358979323846 * std::min(20000.0, 0.45 * hostSampleRate) / hostSampleRate));
    noiseLp = 0.0f;
    {
        // Deterministic crystal tolerance per module (+-70 ppm => +-0.12 cents).
        uint32_t x = static_cast<uint32_t>(moduleIndex + 1) * 0x9e3779b1u;
        x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
        const double ppm = (static_cast<double>(x & 0xffffu) / 32767.5 - 1.0) * 70.0;
        clockOffsetCents = static_cast<float>(1200.0 * std::log2(1.0 + ppm * 1.0e-6));
    }
    applyHardwareOptions();
    prepareResampler(maximumBlockSize);
    resetAudioPipeline();
    syncMiniDexedState();
}

void Tx816Tf1Engine::AnalogOutputStage::prepare(double sampleRate, int module)
{
    // Deterministic per-module tolerance (+/-5 % parts, +/-0.1 dB gain).
    auto tolerance = [module](int salt) {
        uint32_t x = static_cast<uint32_t>(module + 1) * 2654435761u + static_cast<uint32_t>(salt) * 40503u;
        x ^= x >> 15; x *= 0x2c1b3c6du; x ^= x >> 12; x *= 0x297a2d39u; x ^= x >> 15;
        return static_cast<float>(x & 0xffffu) / 32767.5f - 1.0f; // -1..+1
    };
    const double fs = std::max(1.0, sampleRate);
    const double pi = 3.14159265358979323846;

    const double dcHz = 7.5 * (1.0 + 0.05 * tolerance(1));
    dcCoeff = static_cast<float>(std::exp(-2.0 * pi * dcHz / fs));

    // First-order all-pass with its corner well above the musical range
    // (18-24 kHz): phase difference between modules stays below a few degrees
    // through the midrange, so there is no audible comb in mono.
    const double apHz = std::min(0.45 * fs, 21000.0 * (1.0 + 0.12 * tolerance(2)));
    const double t = std::tan(pi * apHz / fs);
    apCoeff = static_cast<float>((t - 1.0) / (t + 1.0));

    const double lpHz = std::min(0.49 * fs, 30000.0 * (1.0 + 0.05 * tolerance(3)));
    lpCoeff = static_cast<float>(std::exp(-2.0 * pi * lpHz / fs));

    gain = std::pow(10.0f, 0.1f * tolerance(4) / 20.0f);
    drive = 0.55f * (1.0f + 0.04f * tolerance(5));
    bias = 0.06f * (1.0f + 0.10f * tolerance(6));
    biasOffset = std::tanh(bias);
    reset();
}

void Tx816Tf1Engine::AnalogOutputStage::process(float* samples, int numSamples)
{
    const float norm = 1.0f / (drive * (1.0f - biasOffset * biasOffset));
    for (int i = 0; i < numSamples; ++i)
    {
        float x = samples[i] * gain;

        // Soft asymmetric transfer, unity small-signal slope; the static offset
        // is removed so silence stays silent.
        x = (std::tanh(drive * x + bias) - biasOffset) * norm;

        const float ap = apCoeff * x + apX - apCoeff * apY;
        apX = x; apY = ap;

        lpY = ap + lpCoeff * (lpY - ap);

        const float dc = lpY - dcX + dcCoeff * dcY;
        dcX = lpY; dcY = dc;
        samples[i] = (std::abs(dc) < 1.0e-20f) ? 0.0f : dc;
    }
}

void Tx816Tf1Engine::release()
{
    miniDexed.reset();
    internalRing.clear();
    internalRingMask = 0;
    scheduledEventRead = scheduledEventWrite = scheduledEventCount = 0;
}

void Tx816Tf1Engine::prepareResampler(int maximumBlockSize)
{
    const auto safeBlockSize = static_cast<size_t>(std::max(64, maximumBlockSize));
    const auto internalPerBlock = static_cast<size_t>(
        std::ceil(safeBlockSize * std::max(1.0, internalSamplesPerHostSample)));
    const size_t minimumRingSize = internalPerBlock + schedulerDelayInternalSamples
                                 + resamplerTaps * 4 + 512;
    const size_t ringSize = std::max<size_t>(4096, nextPowerOfTwo(minimumRingSize));
    internalRing.assign(ringSize, 0.0f);
    internalRingMask = ringSize - 1;

    // A phase-indexed, Blackman-windowed sinc converter keeps the fixed TF1
    // clock independent of the DAW while applying an anti-alias cutoff when
    // the host runs below the native 49.096354 kHz domain.
    const double rateCutoff = std::min(1.0, hostSampleRate / tf1InternalSampleRate);
    const double cutoff = rateCutoff < 1.0 ? std::max(0.05, rateCutoff * 0.98) : 1.0;
    constexpr int leftTaps = resamplerTaps / 2 - 1;

    for (int phase = 0; phase < resamplerPhases; ++phase)
    {
        const double fraction = static_cast<double>(phase) / resamplerPhases;
        double sum = 0.0;
        for (int tap = 0; tap < resamplerTaps; ++tap)
        {
            const double normalized = static_cast<double>(tap) / (resamplerTaps - 1);
            const double window = 0.42 - 0.5 * std::cos(twoPi * normalized)
                                      + 0.08 * std::cos(2.0 * twoPi * normalized);
            const double offset = static_cast<double>(tap - leftTaps);
            const double coefficient = cutoff * sinc(cutoff * (fraction - offset)) * window;
            resamplerKernel[(size_t) phase][(size_t) tap] = static_cast<float>(coefficient);
            sum += coefficient;
        }

        if (std::abs(sum) > 1.0e-12)
            for (auto& coefficient : resamplerKernel[(size_t) phase])
                coefficient = static_cast<float>(coefficient / sum);
    }
}

void Tx816Tf1Engine::resetAudioPipeline()
{
    hostSampleCursor = 0;
    internalSampleCursor = 0;
    scheduledEventRead = scheduledEventWrite = scheduledEventCount = 0;
    std::fill(internalRing.begin(), internalRing.end(), 0.0f);
    analogStage.reset();
}

void Tx816Tf1Engine::process(juce::AudioBuffer<float>& monoOutput, juce::MidiBuffer& midiMessages)
{
    const int numSamples = monoOutput.getNumSamples();
    monoOutput.clear();
    if (miniDexed == nullptr || numSamples <= 0 || internalRing.empty())
        return;

    enqueueMidiForFixedClock(midiMessages, numSamples);
    renderInternalUntil(hostSampleCursor + static_cast<uint64_t>(numSamples));

    float* output = monoOutput.getWritePointer(0);
    for (int sample = 0; sample < numSamples; ++sample)
        output[sample] = resampleAtHostSample(hostSampleCursor + static_cast<uint64_t>(sample));
    hostSampleCursor += static_cast<uint64_t>(numSamples);

    // The TF1 function-memory attenuator is part of the module signal path,
    // before any optional modern rack reverb or stereo mixer processing.
    const float tf1Gain = getOutputAttenuatorGain();
    if (tf1Gain != 1.0f)
        juce::FloatVectorOperations::multiply(output, tf1Gain, numSamples);

    // Per-module analog output stage (hardware model only): this is where the
    // discrete TF1 outputs get their warmth - a coupling-capacitor high-pass,
    // a smooth asymmetric op-amp/transformer curve (low-order, mostly 2nd
    // harmonic, only noticeable when driven hot) and per-module tolerances.
    // It is time-invariant, so stacked modules never flange or chorus.
    if (hardwareModel) {
        if (noiseGain > 0.0f) {
            // Analog noise floor of this module's output: independent per TF1,
            // after the DAC-reference attenuator, gently band-limited.
            for (int i = 0; i < numSamples; ++i) {
                uint32_t x = noiseState;
                x ^= x << 13; x ^= x >> 17; x ^= x << 5;
                const float u1 = static_cast<float>(x >> 8) * (1.0f / 16777216.0f);
                x ^= x << 13; x ^= x >> 17; x ^= x << 5;
                const float u2 = static_cast<float>(x >> 8) * (1.0f / 16777216.0f);
                noiseState = x;
                const float white = (u1 + u2 - 1.0f) * noiseGain;
                noiseLp = white + noiseLpCoeff * (noiseLp - white);
                output[i] += noiseLp;
            }
        }
        analogStage.process(output, numSamples);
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

void Tx816Tf1Engine::enqueueMidiForFixedClock(const juce::MidiBuffer& midiMessages, int numSamples)
{
    for (const auto metadata : midiMessages)
    {
        const int position = juce::jlimit(0, std::max(0, numSamples - 1), metadata.samplePosition);
        const uint64_t absoluteHostSample = hostSampleCursor + static_cast<uint64_t>(position);
        const double exactInternalSample = absoluteHostSample * internalSamplesPerHostSample;
        const uint64_t internalSample = static_cast<uint64_t>(std::ceil(exactInternalSample));
        const uint64_t quantum = ((internalSample + internalRenderQuantum - 1)
                                  / internalRenderQuantum) * internalRenderQuantum;
        if (!pushScheduledEvent(quantum, metadata.getMessage()))
        {
            // A pathological MIDI flood must not allocate or corrupt the queue.
            // Process the overflow at the next safe quantum instead.
            processMidiMessage(metadata.getMessage());
        }
    }
}

bool Tx816Tf1Engine::pushScheduledEvent(uint64_t quantum, const juce::MidiMessage& message)
{
    if (scheduledEventCount >= scheduledEventCapacity)
        return false;
    auto& event = scheduledEvents[scheduledEventWrite];
    event.quantum = quantum;
    event.message = message;
    scheduledEventWrite = (scheduledEventWrite + 1) % scheduledEventCapacity;
    ++scheduledEventCount;
    return true;
}

void Tx816Tf1Engine::renderInternalUntil(uint64_t hostEndSample)
{
    const uint64_t knownInternalSamples = static_cast<uint64_t>(
        std::floor(hostEndSample * internalSamplesPerHostSample));

    while (internalSampleCursor + internalRenderQuantum <= knownInternalSamples)
    {
        while (scheduledEventCount > 0
               && scheduledEvents[scheduledEventRead].quantum <= internalSampleCursor)
        {
            processMidiMessage(scheduledEvents[scheduledEventRead].message);
            scheduledEventRead = (scheduledEventRead + 1) % scheduledEventCapacity;
            --scheduledEventCount;
        }

        float block[internalRenderQuantum] {};
        miniDexed->render64(block);
        writeInternalBlock(block);
        internalSampleCursor += internalRenderQuantum;
    }
}

void Tx816Tf1Engine::writeInternalBlock(const float* samples)
{
    for (int i = 0; i < internalRenderQuantum; ++i)
        internalRing[(internalSampleCursor + static_cast<uint64_t>(i)) & internalRingMask] = samples[i];
}

float Tx816Tf1Engine::readInternalSample(int64_t absoluteIndex) const
{
    if (absoluteIndex < 0)
        return 0.0f;
    const uint64_t index = static_cast<uint64_t>(absoluteIndex);
    if (index >= internalSampleCursor)
        return 0.0f;
    const uint64_t oldestAvailable = internalSampleCursor > internalRing.size()
                                   ? internalSampleCursor - internalRing.size() : 0;
    if (index < oldestAvailable)
        return 0.0f;
    return internalRing[index & internalRingMask];
}

float Tx816Tf1Engine::resampleAtHostSample(uint64_t absoluteHostSample) const
{
    double sourcePosition = absoluteHostSample * internalSamplesPerHostSample
                          - schedulerDelayInternalSamples;
    int64_t base = static_cast<int64_t>(std::floor(sourcePosition));
    double fraction = sourcePosition - static_cast<double>(base);

    int phase = static_cast<int>(std::floor(fraction * resamplerPhases + 0.5));
    if (phase >= resamplerPhases)
    {
        phase = 0;
        ++base;
    }

    constexpr int leftTaps = resamplerTaps / 2 - 1;
    const int64_t firstSample = base - leftTaps;
    const auto& kernel = resamplerKernel[(size_t) phase];
    double value = 0.0;
    for (int tap = 0; tap < resamplerTaps; ++tap)
        value += static_cast<double>(readInternalSample(firstSample + tap)) * kernel[(size_t) tap];
    return static_cast<float>(value);
}

void Tx816Tf1Engine::setReverbEnabled(bool enabled) { reverbEnabled = enabled; }

void Tx816Tf1Engine::setHardwareOptions(const Tx816HardwareOptions& options)
{
    if (options == hardwareOptions)
        return;
    hardwareOptions = options;
    applyHardwareOptions();
}

void Tx816Tf1Engine::applyHardwareOptions()
{
    if (miniDexed != nullptr) {
        miniDexed->setHardwareDacMode(hardwareOptions.dacMode);
        miniDexed->setHardwareCompanderError(hardwareOptions.companderError);
        miniDexed->setHardwareTdmMix(hardwareOptions.tdmMix);
    }
    // Two summed uniforms give a triangular distribution with RMS 1/sqrt(6).
    noiseGain = hardwareOptions.noiseFloorDb <= -120.0f
        ? 0.0f
        : std::pow(10.0f, hardwareOptions.noiseFloorDb / 20.0f) * 2.4494897f;
}

void Tx816Tf1Engine::setHardwareModel(bool enabled)
{
    hardwareModel = enabled;
    if (miniDexed != nullptr)
        miniDexed->setHardwareModel(enabled);
    applyRackDetune();
}

void Tx816Tf1Engine::panic()
{
    if (miniDexed != nullptr)
        miniDexed->panic();
    scheduledEventRead = scheduledEventWrite = scheduledEventCount = 0;
    std::fill(internalRing.begin(), internalRing.end(), 0.0f);
}

void Tx816Tf1Engine::loadCartridge(const Cartridge& value) { cartridge = value; }

void Tx816Tf1Engine::setCurrentProgram(int index)
{
    captureCurrentFunction();
    currentProgram = juce::jlimit(0, 31, index);
    cartridge.unpackProgram(data, currentProgram);
    unpackOpSwitch(0x3f);
    applyCurrentFunction();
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

uint8_t Tx816Tf1Engine::quantizeMasterTuneRaw(float cents)
{
    const int step = static_cast<int>(std::lround(static_cast<double>(cents) / 1.2));
    return static_cast<uint8_t>(juce::jlimit(0, 127, step + 64));
}

float Tx816Tf1Engine::masterTuneCentsFromRaw(uint8_t raw)
{
    return static_cast<float>((static_cast<int>(raw) - 64) * 1.2);
}

int32_t Tx816Tf1Engine::controllerMasterTuneFromCents(double cents)
{
    return static_cast<int32_t>(std::llround((cents / 100.0) * 0x4000 * (1 << 11) / 12.0));
}

void Tx816Tf1Engine::setMasterTuneCents(float cents)
{
    // TUNE MASTER PITCH is a module setting on the TF1: "All 32 voices will be
    // equally modified", so every Function Memory carries the same value.
    const uint8_t raw = quantizeMasterTuneRaw(cents);
    for (auto& function : functionBank)
        function.masterTuneRaw = raw;
    const double quantizedCents = masterTuneCentsFromRaw(raw);
    controllers.masterTune = controllerMasterTuneFromCents(quantizedCents);
    if (miniDexed != nullptr)
        miniDexed->setMasterTune(quantizedCents);
}


void Tx816Tf1Engine::setRackDetuneCents(float cents)
{
    rackDetuneCents = juce::jlimit(-100.0f, 100.0f, cents);
    applyRackDetune();
}

void Tx816Tf1Engine::applyRackDetune()
{
    if (miniDexed != nullptr)
        miniDexed->setRackDetune(rackDetuneCents + (hardwareModel ? clockOffsetCents : 0.0f));
}

float Tx816Tf1Engine::getMasterTuneCents() const
{
    return masterTuneCentsFromRaw(functionBank[(size_t) currentProgram].masterTuneRaw);
}

uint8_t Tx816Tf1Engine::getMasterTuneRaw() const
{
    return functionBank[(size_t) currentProgram].masterTuneRaw;
}

void Tx816Tf1Engine::setOutputAttenuator(uint8_t value)
{
    functionBank[(size_t) currentProgram].outputAttenuator = static_cast<uint8_t>(juce::jlimit(0, 7, static_cast<int>(value)));
}

uint8_t Tx816Tf1Engine::getOutputAttenuator() const
{
    return functionBank[(size_t) currentProgram].outputAttenuator;
}

float Tx816Tf1Engine::outputAttenuatorGain(uint8_t value)
{
    // TX816 owner's manual, ATTENUATE OUTPUT LEVEL: the level is reduced "in
    // 5 dB steps from 7 (its normal setting) thru 0" (0 = -35 dB).
    static const float gains[8] = {
        0.01778279f, 0.03162278f, 0.05623413f, 0.1f,
        0.17782794f, 0.31622777f, 0.56234133f, 1.0f
    };
    return gains[juce::jlimit(0, 7, static_cast<int>(value))];
}

float Tx816Tf1Engine::getOutputAttenuatorGain() const
{
    return outputAttenuatorGain(getOutputAttenuator());
}

void Tx816Tf1Engine::setKeyLimits(int low, int high)
{
    auto& function = functionBank[(size_t) currentProgram];
    function.keyLow = static_cast<uint8_t>(juce::jlimit(0, 127, low));
    function.keyHigh = static_cast<uint8_t>(juce::jlimit(0, 127, high));
}

int Tx816Tf1Engine::getKeyLow() const
{
    return functionBank[(size_t) currentProgram].keyLow;
}

int Tx816Tf1Engine::getKeyHigh() const
{
    return functionBank[(size_t) currentProgram].keyHigh;
}

bool Tx816Tf1Engine::noteWithinCurrentKeyLimits(uint8_t pitch) const
{
    const auto& function = functionBank[(size_t) currentProgram];
    return function.keyLow <= function.keyHigh
         ? pitch >= function.keyLow && pitch <= function.keyHigh
         : pitch >= function.keyLow || pitch <= function.keyHigh;
}

void Tx816Tf1Engine::setMonoMode(bool enabled)
{
    monoMode = enabled;
    functionBank[(size_t) currentProgram].monoMode = enabled;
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

void Tx816Tf1Engine::copyStateTo(uint8_t* destData, Controllers& destControllers,
                                 Cartridge& destCartridge, FunctionBank* destFunctionBank) const
{
    std::memcpy(destData, data, 161);
    destControllers = controllers;
    destControllers.core = nullptr;
    destCartridge = cartridge;
    if (destFunctionBank != nullptr)
        *destFunctionBank = functionBank;
}

void Tx816Tf1Engine::copyStateFrom(const uint8_t* sourceData, const Controllers& sourceControllers,
                                   const Cartridge& sourceCartridge, const FunctionBank* sourceFunctionBank)
{
    std::memcpy(data, sourceData, 161);
    controllers = sourceControllers;
    controllers.core = nullptr;
    cartridge = sourceCartridge;
    resetPerformanceControllers();
    if (sourceFunctionBank != nullptr)
    {
        // A full module/rack clone carries the complete Yamaha Function bank.
        // Do not overwrite its selected program with the destination's prior mono state.
        functionBank = *sourceFunctionBank;
    }
    else
    {
        // Advanced-editor updates carry controller data only. Preserve the other
        // 31 Function Memories and update the selected program from that data.
        captureCurrentFunction();
    }
    applyCurrentFunction();
    syncMiniDexedState();
}

void Tx816Tf1Engine::applyControllerSettings(const Controllers& sourceControllers)
{
    controllers = sourceControllers;
    controllers.core = nullptr;
    resetPerformanceControllers();
    captureCurrentFunction();
    applyCurrentFunction();
    syncMiniDexedState();
}

void Tx816Tf1Engine::resetPerformanceControllers()
{
    controllers.values_[kControllerPitch] = 0x2000;
    controllers.modwheel_cc = 0;
    controllers.foot_cc = 0;
    controllers.breath_cc = 0;
    controllers.aftertouch_cc = 0;
    controllers.refresh();
}

void Tx816Tf1Engine::initialiseFunctionBank()
{
    FunctionMemory initial;
    initial.masterTuneRaw = quantizeMasterTuneRaw(static_cast<float>(
        controllers.masterTune * 12.0 * 100.0 / static_cast<double>(0x4000 * (1 << 11))));
    initial.pitchBendRange = static_cast<uint8_t>(juce::jlimit(0, 12, controllers.values_[kControllerPitchRangeUp]));
    initial.pitchBendStep = static_cast<uint8_t>(juce::jlimit(0, 12, controllers.values_[kControllerPitchStep]));
    initial.portamentoMode = controllers.portamento_enable_cc ? 1 : 0;
    initial.portamentoGlissando = controllers.portamento_gliss_cc ? 1 : 0;
    initial.portamentoTime = static_cast<uint8_t>(juce::jlimit(0, 99, static_cast<int>(controllers.portamento_cc)));
    initial.wheelRange = static_cast<uint8_t>(juce::jlimit(0, 99, controllers.wheel.range));
    initial.wheelTarget = static_cast<uint8_t>(modulationTarget(controllers.wheel));
    initial.footRange = static_cast<uint8_t>(juce::jlimit(0, 99, controllers.foot.range));
    initial.footTarget = static_cast<uint8_t>(modulationTarget(controllers.foot));
    initial.breathRange = static_cast<uint8_t>(juce::jlimit(0, 99, controllers.breath.range));
    initial.breathTarget = static_cast<uint8_t>(modulationTarget(controllers.breath));
    initial.aftertouchRange = static_cast<uint8_t>(juce::jlimit(0, 99, controllers.at.range));
    initial.aftertouchTarget = static_cast<uint8_t>(modulationTarget(controllers.at));
    initial.monoMode = monoMode;
    functionBank.fill(initial);
}

void Tx816Tf1Engine::captureCurrentFunction()
{
    auto& function = functionBank[(size_t) currentProgram];
    const double currentCents = controllers.masterTune * 12.0 * 100.0
                              / static_cast<double>(0x4000 * (1 << 11));
    function.masterTuneRaw = quantizeMasterTuneRaw(static_cast<float>(currentCents));
    function.pitchBendRange = static_cast<uint8_t>(juce::jlimit(0, 12, controllers.values_[kControllerPitchRangeUp]));
    function.pitchBendStep = static_cast<uint8_t>(juce::jlimit(0, 12, controllers.values_[kControllerPitchStep]));
    function.portamentoMode = controllers.portamento_enable_cc ? 1 : 0;
    function.portamentoGlissando = controllers.portamento_gliss_cc ? 1 : 0;
    function.portamentoTime = static_cast<uint8_t>(juce::jlimit(0, 99, static_cast<int>(controllers.portamento_cc)));
    function.wheelRange = static_cast<uint8_t>(juce::jlimit(0, 99, controllers.wheel.range));
    function.wheelTarget = static_cast<uint8_t>(modulationTarget(controllers.wheel));
    function.footRange = static_cast<uint8_t>(juce::jlimit(0, 99, controllers.foot.range));
    function.footTarget = static_cast<uint8_t>(modulationTarget(controllers.foot));
    function.breathRange = static_cast<uint8_t>(juce::jlimit(0, 99, controllers.breath.range));
    function.breathTarget = static_cast<uint8_t>(modulationTarget(controllers.breath));
    function.aftertouchRange = static_cast<uint8_t>(juce::jlimit(0, 99, controllers.at.range));
    function.aftertouchTarget = static_cast<uint8_t>(modulationTarget(controllers.at));
    function.monoMode = monoMode;
}

void Tx816Tf1Engine::applyCurrentFunction()
{
    const auto& function = functionBank[(size_t) currentProgram];
    monoMode = function.monoMode;
    controllers.masterTune = controllerMasterTuneFromCents(masterTuneCentsFromRaw(function.masterTuneRaw));
    controllers.values_[kControllerPitchRangeUp] = function.pitchBendRange;
    controllers.values_[kControllerPitchRangeDn] = function.pitchBendRange;
    controllers.values_[kControllerPitchStep] = function.pitchBendStep;
    controllers.portamento_enable_cc = function.portamentoMode != 0;
    controllers.portamento_gliss_cc = function.portamentoGlissando != 0;
    controllers.portamento_cc = function.portamentoTime;

    auto applyMod = [](FmMod& target, uint8_t range, uint8_t assignment)
    {
        target.range = range;
        target.pitch = (assignment & 1) != 0;
        target.amp = (assignment & 2) != 0;
        target.eg = (assignment & 4) != 0;
    };
    applyMod(controllers.wheel, function.wheelRange, function.wheelTarget);
    applyMod(controllers.foot, function.footRange, function.footTarget);
    applyMod(controllers.breath, function.breathRange, function.breathTarget);
    applyMod(controllers.at, function.aftertouchRange, function.aftertouchTarget);
    controllers.refresh();
}

void Tx816Tf1Engine::syncMiniDexedState()
{
    if (miniDexed == nullptr)
        return;
    miniDexed->loadVoice(data);
    packOpSwitch();
    miniDexed->setOperatorMask(data[155]);
    miniDexed->setMasterTune(getMasterTuneCents());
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
    applyRackDetune();
}

void Tx816Tf1Engine::writeStateXml(juce::XmlElement& xml)
{
    captureCurrentFunction();
    xml.setAttribute("currentProgram", currentProgram);
    xml.setAttribute("engineType", engineType);
    xml.setAttribute("monoMode", monoMode ? 1 : 0);
    xml.setAttribute("reverbEnabled", reverbEnabled ? 1 : 0);
    xml.setAttribute("hardwareModel", hardwareModel ? 1 : 0);
    xml.setAttribute("masterTune", controllers.masterTune);
    xml.setAttribute("masterTuneRaw", static_cast<int>(getMasterTuneRaw()));
    xml.setAttribute("opSwitch", controllers.opSwitch);
    xml.setAttribute("portamento", controllers.portamento_cc);
    xml.setAttribute("glissando", controllers.portamento_gliss_cc ? 1 : 0);
    char config[15];
    controllers.wheel.setConfig(config); xml.setAttribute("wheelMod", config);
    controllers.foot.setConfig(config); xml.setAttribute("footMod", config);
    controllers.breath.setConfig(config); xml.setAttribute("breathMod", config);
    controllers.at.setConfig(config); xml.setAttribute("aftertouchMod", config);

    auto* bankXml = xml.createNewChildElement("functionBank");
    for (int index = 0; index < 32; ++index)
    {
        const auto& function = functionBank[(size_t) index];
        auto* functionXml = bankXml->createNewChildElement("function");
        functionXml->setAttribute("index", index);
        functionXml->setAttribute("masterTuneRaw", static_cast<int>(function.masterTuneRaw));
        functionXml->setAttribute("mono", function.monoMode ? 1 : 0);
        functionXml->setAttribute("pitchBendRange", static_cast<int>(function.pitchBendRange));
        functionXml->setAttribute("pitchBendStep", static_cast<int>(function.pitchBendStep));
        functionXml->setAttribute("portamentoMode", static_cast<int>(function.portamentoMode));
        functionXml->setAttribute("portamentoGlissando", static_cast<int>(function.portamentoGlissando));
        functionXml->setAttribute("portamentoTime", static_cast<int>(function.portamentoTime));
        functionXml->setAttribute("wheelRange", static_cast<int>(function.wheelRange));
        functionXml->setAttribute("wheelTarget", static_cast<int>(function.wheelTarget));
        functionXml->setAttribute("footRange", static_cast<int>(function.footRange));
        functionXml->setAttribute("footTarget", static_cast<int>(function.footTarget));
        functionXml->setAttribute("breathRange", static_cast<int>(function.breathRange));
        functionXml->setAttribute("breathTarget", static_cast<int>(function.breathTarget));
        functionXml->setAttribute("aftertouchRange", static_cast<int>(function.aftertouchRange));
        functionXml->setAttribute("aftertouchTarget", static_cast<int>(function.aftertouchTarget));
        functionXml->setAttribute("outputAttenuator", static_cast<int>(function.outputAttenuator));
        functionXml->setAttribute("keyLow", static_cast<int>(function.keyLow));
        functionXml->setAttribute("keyHigh", static_cast<int>(function.keyHigh));
    }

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
    setHardwareModel(xml.getBoolAttribute("hardwareModel", true));
    controllers.masterTune = xml.getIntAttribute("masterTune", controllers.masterTune);
    controllers.portamento_cc = xml.getIntAttribute("portamento", controllers.portamento_cc);
    controllers.portamento_enable_cc = controllers.portamento_cc > 1;
    controllers.portamento_gliss_cc = xml.getBoolAttribute("glissando", controllers.portamento_gliss_cc);
    const auto opSwitch = xml.getStringAttribute("opSwitch");
    if (opSwitch.length() == 6)
    {
        std::strncpy(controllers.opSwitch, opSwitch.toRawUTF8(), 6);
        controllers.opSwitch[6] = 0;
    }
    controllers.wheel.parseConfig(xml.getStringAttribute("wheelMod").toRawUTF8());
    controllers.foot.parseConfig(xml.getStringAttribute("footMod").toRawUTF8());
    controllers.breath.parseConfig(xml.getStringAttribute("breathMod").toRawUTF8());
    controllers.at.parseConfig(xml.getStringAttribute("aftertouchMod").toRawUTF8());
    controllers.refresh();

    initialiseFunctionBank();
    if (xml.hasAttribute("masterTuneRaw"))
        functionBank[(size_t) currentProgram].masterTuneRaw = static_cast<uint8_t>(
            juce::jlimit(0, 127, xml.getIntAttribute("masterTuneRaw", 64)));

    if (auto* bankXml = xml.getChildByName("functionBank"))
    {
        for (auto* functionXml = bankXml->getChildByName("function"); functionXml != nullptr;
             functionXml = functionXml->getNextElementWithTagName("function"))
        {
            const int index = juce::jlimit(0, 31, functionXml->getIntAttribute("index", 0));
            auto& function = functionBank[(size_t) index];
            function.masterTuneRaw = static_cast<uint8_t>(juce::jlimit(0, 127, functionXml->getIntAttribute("masterTuneRaw", function.masterTuneRaw)));
            function.monoMode = functionXml->getBoolAttribute("mono", function.monoMode);
            function.pitchBendRange = static_cast<uint8_t>(juce::jlimit(0, 12, functionXml->getIntAttribute("pitchBendRange", function.pitchBendRange)));
            function.pitchBendStep = static_cast<uint8_t>(juce::jlimit(0, 12, functionXml->getIntAttribute("pitchBendStep", function.pitchBendStep)));
            function.portamentoMode = static_cast<uint8_t>(juce::jlimit(0, 1, functionXml->getIntAttribute("portamentoMode", function.portamentoMode)));
            function.portamentoGlissando = static_cast<uint8_t>(juce::jlimit(0, 1, functionXml->getIntAttribute("portamentoGlissando", function.portamentoGlissando)));
            function.portamentoTime = static_cast<uint8_t>(juce::jlimit(0, 99, functionXml->getIntAttribute("portamentoTime", function.portamentoTime)));
            function.wheelRange = static_cast<uint8_t>(juce::jlimit(0, 99, functionXml->getIntAttribute("wheelRange", function.wheelRange)));
            function.wheelTarget = static_cast<uint8_t>(juce::jlimit(0, 7, functionXml->getIntAttribute("wheelTarget", function.wheelTarget)));
            function.footRange = static_cast<uint8_t>(juce::jlimit(0, 99, functionXml->getIntAttribute("footRange", function.footRange)));
            function.footTarget = static_cast<uint8_t>(juce::jlimit(0, 7, functionXml->getIntAttribute("footTarget", function.footTarget)));
            function.breathRange = static_cast<uint8_t>(juce::jlimit(0, 99, functionXml->getIntAttribute("breathRange", function.breathRange)));
            function.breathTarget = static_cast<uint8_t>(juce::jlimit(0, 7, functionXml->getIntAttribute("breathTarget", function.breathTarget)));
            function.aftertouchRange = static_cast<uint8_t>(juce::jlimit(0, 99, functionXml->getIntAttribute("aftertouchRange", function.aftertouchRange)));
            function.aftertouchTarget = static_cast<uint8_t>(juce::jlimit(0, 7, functionXml->getIntAttribute("aftertouchTarget", function.aftertouchTarget)));
            function.outputAttenuator = static_cast<uint8_t>(juce::jlimit(0, 7, functionXml->getIntAttribute("outputAttenuator", function.outputAttenuator)));
            function.keyLow = static_cast<uint8_t>(juce::jlimit(0, 127, functionXml->getIntAttribute("keyLow", function.keyLow)));
            function.keyHigh = static_cast<uint8_t>(juce::jlimit(0, 127, functionXml->getIntAttribute("keyHigh", function.keyHigh)));
        }
    }

    juce::NamedValueSet blobs;
    blobs.setFromXmlAttributes(xml);
    if (auto* blob = blobs["sysex"].getBinaryData(); blob != nullptr && blob->getSize() == 4104)
        cartridge.load(static_cast<uint8*>(blob->getData()), 4104);
    if (auto* blob = blobs["program"].getBinaryData(); blob != nullptr && blob->getSize() == 161)
        std::memcpy(data, blob->getData(), 161);
    else
        cartridge.unpackProgram(data, currentProgram);

    applyCurrentFunction();
    syncMiniDexedState();
}

const uint8_t* Tx816Tf1Engine::getInitVoice()
{
    static const uint8_t initVoice[155] =
      { 99,99,99,99,99,99,99,0,0,0,0,0,0,0,0,0,0,0,1,0,7,
        99,99,99,99,99,99,99,0,0,0,0,0,0,0,0,0,0,0,1,0,7,
        99,99,99,99,99,99,99,0,0,0,0,0,0,0,0,0,0,0,1,0,7,
        99,99,99,99,99,99,99,0,0,0,0,0,0,0,0,0,0,0,1,0,7,
        99,99,99,99,99,99,99,0,0,0,0,0,0,0,0,0,0,0,1,0,7,
        99,99,99,99,99,99,99,0,0,0,0,0,0,0,0,0,99,0,1,0,7,
        99,99,99,99,50,50,50,50,0,0,1,35,0,0,0,1,0,3,24,
        73,78,73,84,32,86,79,73,67,69 };
    return initVoice;
}

void Tx816Tf1Engine::resetToInitVoice()
{
    std::memcpy(data, getInitVoice(), 155);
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


bool Tx816Tf1Engine::applyPerformanceParameter(int parameter, int value)
{
    auto& function = functionBank[(size_t) currentProgram];
    const int cleanValue = value & 0x7f;
    const auto sensitivityToInternal = [](int raw) {
        return static_cast<uint8_t>((juce::jlimit(0, 15, raw) * 99 + 7) / 15);
    };

    switch (parameter)
    {
        case 2:  function.monoMode = cleanValue != 0; break;
        case 3:  function.pitchBendRange = static_cast<uint8_t>(juce::jlimit(0, 12, cleanValue)); break;
        case 4:  function.pitchBendStep = static_cast<uint8_t>(juce::jlimit(0, 12, cleanValue)); break;
        case 5:  function.portamentoTime = static_cast<uint8_t>(juce::jlimit(0, 99, cleanValue)); break;
        case 6:  function.portamentoGlissando = static_cast<uint8_t>(cleanValue != 0); break;
        case 7:  function.portamentoMode = static_cast<uint8_t>(cleanValue != 0); break;
        case 9:  function.wheelRange = sensitivityToInternal(cleanValue); break;
        case 10: function.wheelTarget = static_cast<uint8_t>(cleanValue & 0x07); break;
        case 11: function.footRange = sensitivityToInternal(cleanValue); break;
        case 12: function.footTarget = static_cast<uint8_t>(cleanValue & 0x07); break;
        case 13: function.aftertouchRange = sensitivityToInternal(cleanValue); break;
        case 14: function.aftertouchTarget = static_cast<uint8_t>(cleanValue & 0x07); break;
        case 15: function.breathRange = sensitivityToInternal(cleanValue); break;
        case 16: function.breathTarget = static_cast<uint8_t>(cleanValue & 0x07); break;
        case 26: function.outputAttenuator = static_cast<uint8_t>(cleanValue & 0x07); break;
        case 64:
            for (auto& entry : functionBank)
                entry.masterTuneRaw = static_cast<uint8_t>(cleanValue);
            break;
        default: return false;
    }

    applyCurrentFunction();
    syncMiniDexedState();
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
        if (size == 7 && raw[1] == 0x43 && (raw[2] & 0xf0) == 0x10 && raw[3] == 0x04)
        {
            applyPerformanceParameter(raw[4], raw[5]);
        }
        else if (size >= 156 && raw[1] == 0x43 && ((raw[2] >> 4) & 0x0f) == 0 && raw[3] == 0)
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
            else if (raw[1] == 5) { controllers.portamento_cc = juce::jlimit(0, 99, static_cast<int>(raw[2])); captureCurrentFunction(); syncMiniDexedState(); }
            else if (raw[1] == 64) miniDexed->sustain(raw[2] > 63);
            else if (raw[1] == 65) { controllers.portamento_enable_cc = raw[2] >= 64; captureCurrentFunction(); syncMiniDexedState(); }
            else if (raw[1] == 120) panic();
            else if (raw[1] == 123) miniDexed->allNotesOff();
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
    if (miniDexed != nullptr && noteWithinCurrentKeyLimits(pitch))
        miniDexed->noteOn(pitch, velocity);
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

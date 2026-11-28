#include "JuceHeader.h"
#include "PluginData.h"
#include "Tx816Tf1Engine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <vector>

namespace
{
struct Comparison
{
    void add(float actual, float expected)
    {
        const double a = actual;
        const double e = expected;
        const double delta = a - e;
        maxAbs = std::max(maxAbs, std::abs(delta));
        errorSquared += delta * delta;
        actualSquared += a * a;
        expectedSquared += e * e;
        cross += a * e;
        ++count;
    }

    double rmsError() const
    {
        return count == 0 ? 0.0 : std::sqrt(errorSquared / static_cast<double>(count));
    }

    double correlation() const
    {
        const double denominator = std::sqrt(actualSquared * expectedSquared);
        return denominator <= 1.0e-30 ? 1.0 : cross / denominator;
    }

    double rmsRatio() const
    {
        return expectedSquared <= 1.0e-30 ? 1.0 : std::sqrt(actualSquared / expectedSquared);
    }

    double maxAbs = 0.0;
    double errorSquared = 0.0;
    double actualSquared = 0.0;
    double expectedSquared = 0.0;
    double cross = 0.0;
    std::size_t count = 0;
};

std::vector<float> renderProgram(const Cartridge& cartridge, int program,
                                 double sampleRate, int blockSize)
{
    constexpr double durationSeconds = 1.25;
    constexpr double noteOffSeconds = 0.72;
    const int totalSamples = static_cast<int>(std::llround(durationSeconds * sampleRate));
    const int noteOffSample = static_cast<int>(std::llround(noteOffSeconds * sampleRate));

    auto tuning = createStandardTuning();
    Tx816Tf1Engine engine(0);
    engine.loadCartridge(cartridge);
    engine.setCurrentProgram(program);
    engine.setReverbEnabled(false);
    engine.setOutputAttenuator(7);
    engine.setHardwareModel(false); // parity is measured against the MiniDexed/Dexed reference path
    engine.prepare(sampleRate, blockSize, tuning, nullptr);

    std::vector<float> result(static_cast<std::size_t>(totalSamples), 0.0f);
    juce::AudioBuffer<float> block(1, blockSize);
    int cursor = 0;
    while (cursor < totalSamples)
    {
        const int samplesThisBlock = std::min(blockSize, totalSamples - cursor);
        block.setSize(1, samplesThisBlock, false, false, true);
        block.clear();
        juce::MidiBuffer midi;

        if (cursor == 0)
            midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
        if (noteOffSample >= cursor && noteOffSample < cursor + samplesThisBlock)
            midi.addEvent(juce::MidiMessage::noteOff(1, 60), noteOffSample - cursor);

        engine.process(block, midi);
        std::copy_n(block.getReadPointer(0), samplesThisBlock,
                    result.begin() + static_cast<std::ptrdiff_t>(cursor));
        cursor += samplesThisBlock;
    }

    const int latency = std::min(engine.getHostLatencySamples(), totalSamples);
    result.erase(result.begin(), result.begin() + latency);
    return result;
}

double sinc(double value)
{
    if (std::abs(value) < 1.0e-12)
        return 1.0;
    const double angle = juce::MathConstants<double>::pi * value;
    return std::sin(angle) / angle;
}

std::vector<float> resampleOffline(const std::vector<float>& input,
                                   double sourceRate, double destinationRate)
{
    constexpr int taps = 64;
    constexpr int half = taps / 2;
    const double ratio = sourceRate / destinationRate;
    const double cutoff = std::min(1.0, destinationRate / sourceRate) * 0.97;
    const std::size_t outputSize = static_cast<std::size_t>(
        std::floor(static_cast<double>(input.size()) / ratio));
    std::vector<float> output(outputSize, 0.0f);

    for (std::size_t outputIndex = 0; outputIndex < outputSize; ++outputIndex)
    {
        const double sourcePosition = static_cast<double>(outputIndex) * ratio;
        const auto centre = static_cast<std::int64_t>(std::floor(sourcePosition));
        double value = 0.0;
        double weight = 0.0;

        for (int tap = -half + 1; tap <= half; ++tap)
        {
            const auto sourceIndex = centre + tap;
            if (sourceIndex < 0 || sourceIndex >= static_cast<std::int64_t>(input.size()))
                continue;

            const double distance = sourcePosition - static_cast<double>(sourceIndex);
            const double normalized = static_cast<double>(tap + half - 1) / (taps - 1);
            const double window = 0.42 - 0.5 * std::cos(juce::MathConstants<double>::twoPi * normalized)
                                       + 0.08 * std::cos(2.0 * juce::MathConstants<double>::twoPi * normalized);
            const double coefficient = cutoff * sinc(cutoff * distance) * window;
            value += static_cast<double>(input[static_cast<std::size_t>(sourceIndex)]) * coefficient;
            weight += coefficient;
        }

        if (std::abs(weight) > 1.0e-12)
            output[outputIndex] = static_cast<float>(value / weight);
    }
    return output;
}

bool testCartridge(const juce::File& file)
{
    Cartridge cartridge;
    if (cartridge.load(file) != 0)
    {
        std::cerr << "Cannot load cartridge: " << file.getFullPathName() << std::endl;
        return false;
    }

    Comparison blockConsistency;
    Comparison hostRateConsistency;
    constexpr double referenceRate = 44100.0;
    constexpr double highRate = 96000.0;

    for (int program = 0; program < 32; ++program)
    {
        const auto block64 = renderProgram(cartridge, program, referenceRate, 64);
        const auto block511 = renderProgram(cartridge, program, referenceRate, 511);
        const auto block96k = renderProgram(cartridge, program, highRate, 257);
        const auto converted96k = resampleOffline(block96k, highRate, referenceRate);

        const auto blockCount = std::min(block64.size(), block511.size());
        for (std::size_t sample = 0; sample < blockCount; ++sample)
            blockConsistency.add(block511[sample], block64[sample]);

        const auto hostCount = std::min(block64.size(), converted96k.size());
        const std::size_t edge = std::min<std::size_t>(1024, hostCount / 8);
        for (std::size_t sample = edge; sample + edge < hostCount; ++sample)
            hostRateConsistency.add(converted96k[sample], block64[sample]);
    }

    std::cout << "Tested 32 programs: " << file.getFileName() << '\n'
              << "  block-size invariance: max_abs_error=" << blockConsistency.maxAbs
              << " rms_error=" << blockConsistency.rmsError() << '\n'
              << "  host-rate consistency: correlation=" << hostRateConsistency.correlation()
              << " rms_ratio=" << hostRateConsistency.rmsRatio()
              << " rms_error=" << hostRateConsistency.rmsError() << std::endl;

    // Block boundaries must not alter the fixed-clock sequence. The cross-rate
    // check includes two independent band-limited conversions, so it is spectral/
    // waveform consistency rather than a sample-exact hardware claim.
    return blockConsistency.maxAbs <= 1.0e-6
        && hostRateConsistency.correlation() >= 0.97
        && hostRateConsistency.rmsRatio() >= 0.94
        && hostRateConsistency.rmsRatio() <= 1.06;
}
}

int main(int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;
    std::vector<juce::File> cartridges;
    for (int i = 1; i < argc; ++i)
        cartridges.emplace_back(juce::String::fromUTF8(argv[i]));

    if (cartridges.empty())
    {
        std::cerr << "Usage: TX816ParityRender <cartridge.syx> [cartridge.syx ...]" << std::endl;
        return 2;
    }

    bool passed = true;
    for (const auto& cartridge : cartridges)
        passed = testCartridge(cartridge) && passed;

    std::cout << (passed ? "Fixed-clock host consistency passed"
                         : "Fixed-clock host consistency failed")
              << std::endl;
    return passed ? 0 : 1;
}

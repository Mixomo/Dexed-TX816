#include "JuceHeader.h"
#include "EngineMkI.h"
#include "MiniDexedCore.h"
#include "PluginData.h"
#include "PluginFx.h"
#include "Tx816Tf1Engine.h"
#include "msfa/aligned_buf.h"
#include "msfa/env.h"
#include "msfa/exp2.h"
#include "msfa/freqlut.h"
#include "msfa/lfo.h"
#include "msfa/pitchenv.h"
#include "msfa/porta.h"
#include "msfa/sin.h"

#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <vector>

namespace
{
constexpr double sampleRate = 44100.0;

class DesktopDexedCore
{
public:
    DesktopDexedCore()
        : tuning(createStandardTuning()), note(tuning, nullptr)
    {
        Exp2::init();
        Tanh::init();
        Sin::init();
        Freqlut::init(sampleRate);
        Lfo::init(sampleRate);
        PitchEnv::init(sampleRate);
        Env::init_sr(sampleRate);
        Porta::init_sr(sampleRate);
        fx.init(static_cast<int>(sampleRate));

        std::memset(controllers.values_, 0, sizeof(controllers.values_));
        controllers.core = &engine;
        controllers.values_[kControllerPitch] = 0x2000;
        controllers.values_[kControllerPitchRangeUp] = 3;
        controllers.values_[kControllerPitchRangeDn] = 3;
        controllers.values_[kControllerPitchStep] = 0;
        controllers.modwheel_cc = 0;
        controllers.foot_cc = 0;
        controllers.breath_cc = 0;
        controllers.aftertouch_cc = 0;
        controllers.portamento_enable_cc = false;
        controllers.portamento_cc = 0;
        controllers.masterTune = 0;
        controllers.refresh();
    }

    void loadVoice(const std::uint8_t* source)
    {
        std::memcpy(data, source, sizeof(data));
        lfo.reset(data + 137);
    }

    void noteOn(int midiNote, int velocity)
    {
        activeNote = midiNote + data[144] - 24;
        lfo.keydown();
        note.init(data, activeNote, velocity, 1, &controllers);
        if (data[136] != 0)
            note.oscSync();
    }

    void noteOff()
    {
        note.keyup();
    }

    void render64(float* output)
    {
        AlignedBuf<std::int32_t, N> audio;
        std::memset(audio.get(), 0, sizeof(std::int32_t) * N);
        if (note.isPlaying())
            note.compute(audio.get(), lfo.getsample(), lfo.getdelay(), &controllers);

        for (int sample = 0; sample < N; ++sample)
        {
            const auto value = audio.get()[sample] >> 4;
            const int clipped = value < -(1 << 24) ? 0x8000
                              : value >= (1 << 24) ? 0x7fff
                              : value >> 9;
            output[sample] = static_cast<float>(clipped) / 32768.0f;
        }
        fx.process(output, N);
    }

private:
    std::shared_ptr<TuningState> tuning;
    EngineMkI engine;
    Controllers controllers;
    Lfo lfo;
    PluginFx fx;
    Dx7Note note;
    std::uint8_t data[156] {};
    int activeNote = 60;
};

struct Error
{
    void add(float actual, float expected)
    {
        const double delta = static_cast<double>(actual) - expected;
        max = juce::jmax(max, std::abs(delta));
        squared += delta * delta;
        actualSquared += static_cast<double>(actual) * actual;
        referenceSquared += static_cast<double>(expected) * expected;
        cross += static_cast<double>(actual) * expected;
        actualPeak = juce::jmax(actualPeak, std::abs(static_cast<double>(actual)));
        referencePeak = juce::jmax(referencePeak, std::abs(static_cast<double>(expected)));
        ++samples;
    }

    double rms() const { return std::sqrt(squared / static_cast<double>(samples)); }
    double relativeRms() const
    {
        return std::sqrt(squared / juce::jmax(referenceSquared, 1.0e-30));
    }
    double correlation() const
    {
        return cross / std::sqrt(juce::jmax(actualSquared * referenceSquared, 1.0e-30));
    }
    double rmsRatio() const
    {
        return std::sqrt(actualSquared / juce::jmax(referenceSquared, 1.0e-30));
    }

    double max = 0.0;
    double squared = 0.0;
    double actualSquared = 0.0;
    double referenceSquared = 0.0;
    double cross = 0.0;
    double actualPeak = 0.0;
    double referencePeak = 0.0;
    std::size_t samples = 0;
};

bool testCartridge(const juce::File& file)
{
    Cartridge cartridge;
    if (cartridge.load(file) != 0)
    {
        std::cerr << "Cannot load cartridge: " << file.getFullPathName() << std::endl;
        return false;
    }

    Error miniError;
    Error desktopError;
    auto tuning = createStandardTuning();
    for (int program = 0; program < 32; ++program)
    {
        Tx816Tf1Engine adapted(0);
        adapted.loadCartridge(cartridge);
        adapted.setCurrentProgram(program);
        adapted.prepare(sampleRate, tuning, nullptr);

        MiniDexedCore mini(Tx816Tf1Engine::maxActiveNotes, sampleRate);
        mini.loadVoice(adapted.data);
        mini.setOperatorMask(0x3f);

        DesktopDexedCore desktop;
        desktop.loadVoice(adapted.data);

        juce::AudioBuffer<float> actual(1, 512);
        for (int block = 0; block < 32; ++block)
        {
            juce::MidiBuffer midi;
            if (block == 0)
            {
                midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
                mini.noteOn(60, 100);
                desktop.noteOn(60, 100);
            }
            if (block == 20)
            {
                midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
                mini.noteOff(60);
                desktop.noteOff();
            }

            actual.clear();
            adapted.process(actual, midi);
            for (int chunk = 0; chunk < 8; ++chunk)
            {
                float miniExpected[64];
                float desktopExpected[64];
                mini.render64(miniExpected);
                desktop.render64(desktopExpected);
                for (int sample = 0; sample < 64; ++sample)
                {
                    const float value = actual.getSample(0, chunk * 64 + sample);
                    miniError.add(value, miniExpected[sample]);
                    desktopError.add(value, desktopExpected[sample]);
                }
            }
        }
    }

    std::cout << "Tested 32 programs: " << file.getFileName() << std::endl;
    std::cout << "  MiniDexed: max_abs_error=" << miniError.max
              << " rms_error=" << miniError.rms() << std::endl;
    std::cout << "  Dexed desktop: max_abs_error=" << desktopError.max
              << " correlation=" << desktopError.correlation()
              << " rms_ratio=" << desktopError.rmsRatio()
              << " peak_ratio=" << desktopError.actualPeak / desktopError.referencePeak << std::endl;

    const double peakRatio = desktopError.actualPeak / desktopError.referencePeak;
    return miniError.max <= 1.0e-6
        && desktopError.max <= 0.25
        && desktopError.correlation() >= 0.95
        && desktopError.rmsRatio() >= 0.98 && desktopError.rmsRatio() <= 1.02
        && peakRatio >= 0.98 && peakRatio <= 1.02;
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

    std::cout << (passed ? "Dual-engine cartridge parity passed" : "Dual-engine cartridge parity failed")
              << std::endl;
    return passed ? 0 : 1;
}

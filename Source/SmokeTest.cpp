#include "JuceHeader.h"
#include "PluginProcessor.h"
#include "Tx816Tf1Engine.h"

#include <iostream>
#include <memory>
#include <atomic>
#include <cstdlib>
#include <new>
#include <thread>
#include <cmath>
#include <vector>

namespace
{
std::atomic<bool> allocationGuardEnabled { false };
std::atomic<uint32_t> guardedAllocations { 0 };
}

void* operator new(std::size_t size)
{
    if (allocationGuardEnabled.load(std::memory_order_relaxed))
        guardedAllocations.fetch_add(1, std::memory_order_relaxed);
    if (auto* memory = std::malloc(size))
        return memory;
    throw std::bad_alloc();
}

void* operator new[](std::size_t size)
{
    return ::operator new(size);
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }

namespace
{
bool fail(const char* message)
{
    std::cerr << "TX816 smoke test failed: " << message << std::endl;
    return false;
}

float maxMagnitude(const juce::AudioBuffer<float>& audio)
{
    float peak = 0.0f;
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        peak = juce::jmax(peak, audio.getMagnitude(channel, 0, audio.getNumSamples()));
    return peak;
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    auto* tx816 = dynamic_cast<DexedAudioProcessor*> (processor.get());
    if (processor == nullptr || tx816 == nullptr)
        return fail("createPluginFilter returned null") ? 0 : 1;

    if (processor->getName() != "Dexed-TX816")
        return fail("plugin name is not Dexed-TX816") ? 0 : 1;

    if (processor->producesMidi())
        return fail("TX816 must not advertise MIDI output") ? 0 : 1;

    int enabledSlots = 0;
    for (const auto& slot : tx816->tx816Rack.slots)
        if (slot.enabled)
            ++enabledSlots;

    if (enabledSlots != 1 || ! tx816->tx816Rack.slots[0].enabled)
        return fail("default rack must start with only TF1-1 enabled") ? 0 : 1;

    if (tx816->tx816Rack.transparentLimiterEnabled)
        return fail("hardware-raw rack must not enable limiting by default") ? 0 : 1;

    tx816->tx816Rack.commonMidiChannel = 2;
    if (!tx816->tx816Rack.slotReceivesMessage(0, juce::MidiMessage::noteOn(2, 60, (juce::uint8) 100))
        || tx816->tx816Rack.slotReceivesMessage(0, juce::MidiMessage::noteOn(1, 60, (juce::uint8) 100)))
        return fail("common-mode MIDI channel routing is incorrect") ? 0 : 1;
    tx816->tx816Rack.slots[0].commonMode = false;
    tx816->tx816Rack.slots[0].midiChannel = 5;
    if (!tx816->tx816Rack.slotReceivesMessage(0, juce::MidiMessage::noteOn(5, 60, (juce::uint8) 100))
        || tx816->tx816Rack.slotReceivesMessage(0, juce::MidiMessage::noteOn(2, 60, (juce::uint8) 100)))
        return fail("dedicated-mode MIDI channel routing is incorrect") ? 0 : 1;
    tx816->tx816Rack.slots[0].commonMode = true;
    tx816->tx816Rack.commonMidiChannel = 1;

    // Key limits belong to the active TF1 Function Memory and are applied by
    // the module after any same-block Program Change, not by the outer rack router.

    processor->prepareToPlay(44100.0, 512);

    {
        auto tuning = createStandardTuning();
        auto referenceTf1Ptr = std::make_unique<Tx816Tf1Engine>(0);
        auto& referenceTf1 = *referenceTf1Ptr;
        auto independentTf1Ptr = std::make_unique<Tx816Tf1Engine>(1);
        auto& independentTf1 = *independentTf1Ptr;
        referenceTf1.loadCartridge(tx816->currentCart);
        independentTf1.loadCartridge(tx816->currentCart);
        referenceTf1.setCurrentProgram(0);
        independentTf1.setCurrentProgram(0);
        referenceTf1.setDxValue(136, 0);
        independentTf1.setDxValue(136, 0);
        referenceTf1.setDxValue(139, 0);
        independentTf1.setDxValue(139, 0);
        referenceTf1.setDxValue(140, 0);
        independentTf1.setDxValue(140, 0);
        // MiniDexed parity reference: the TF1 hardware model is off here, so two
        // modules must be sample-identical. The hardware path is checked below.
        referenceTf1.setHardwareModel(false);
        independentTf1.setHardwareModel(false);
        referenceTf1.prepare(44100.0, 512, tuning, nullptr);
        independentTf1.prepare(44100.0, 512, tuning, nullptr);
        if (referenceTf1.getHostLatencySamples() <= 0)
            return fail("fixed-clock TF1 did not publish its resampler latency") ? 0 : 1;

        auto functionTf1Ptr = std::make_unique<Tx816Tf1Engine>(2);
        auto& functionTf1 = *functionTf1Ptr;
        functionTf1.loadCartridge(tx816->currentCart);
        functionTf1.setCurrentProgram(0);
        functionTf1.setMasterTuneCents(7.5f);
        functionTf1.setMonoMode(true);
        if (std::abs(functionTf1.getMasterTuneCents() - 7.2f) > 1.0e-5f)
            return fail("TF1 master tune did not quantize to Yamaha 1.2-cent steps") ? 0 : 1;
        if (functionTf1.getMasterTuneRaw() != 70)
            return fail("TF1 master tune raw value is not centred at Yamaha value 64") ? 0 : 1;
        if (functionTf1.getOutputAttenuator() != 7
            || std::abs(functionTf1.getOutputAttenuatorGain() - 1.0f) > 1.0e-7f)
            return fail("TF1 output attenuator did not default to maximum output") ? 0 : 1;
        functionTf1.setOutputAttenuator(6);
        if (std::abs(functionTf1.getOutputAttenuatorGain() - 0.56234133f) > 1.0e-6f)
            return fail("TF1 output attenuator must use the manual's 5 dB steps") ? 0 : 1;
        functionTf1.setOutputAttenuator(7);
        functionTf1.setCurrentProgram(1);
        functionTf1.setMasterTuneCents(-5.0f);
        functionTf1.setMonoMode(false);
        functionTf1.setCurrentProgram(0);
        // TUNE MASTER PITCH is module-wide ("All 32 voices will be equally modified").
        if (std::abs(functionTf1.getMasterTuneCents() + 4.8f) > 1.0e-5f || !functionTf1.isMonoMode())
            return fail("per-program TF1 Function Memory was not restored") ? 0 : 1;
        functionTf1.setCurrentProgram(1);
        if (std::abs(functionTf1.getMasterTuneCents() + 4.8f) > 1.0e-5f || functionTf1.isMonoMode())
            return fail("independent TF1 Function Memories were not retained") ? 0 : 1;
        functionTf1.setKeyLimits(72, 48);
        functionTf1.setCurrentProgram(0);
        functionTf1.setKeyLimits(0, 127);
        functionTf1.setCurrentProgram(1);
        if (functionTf1.getKeyLow() != 72 || functionTf1.getKeyHigh() != 48)
            return fail("wrapped key limits were not retained in the TF1 Function Memory") ? 0 : 1;

        functionTf1.prepare(44100.0, 512, tuning, nullptr);
        { Tx816HardwareOptions noNoise; noNoise.noiseFloorDb = -120.0f; functionTf1.setHardwareOptions(noNoise); } // routing test: no analog noise floor
        auto renderFunctionNoteEnergy = [](Tx816Tf1Engine& engine, int noteNumber) {
            juce::AudioBuffer<float> rendered(1, 512);
            juce::MidiBuffer renderedMidi;
            double energy = 0.0;
            for (int block = 0; block < 16; ++block) {
                rendered.clear();
                renderedMidi.clear();
                if (block == 0)
                    renderedMidi.addEvent(juce::MidiMessage::noteOn(1, noteNumber, (juce::uint8) 100), 0);
                engine.process(rendered, renderedMidi);
                for (int sample = 0; sample < rendered.getNumSamples(); ++sample)
                    energy += std::pow(rendered.getSample(0, sample), 2.0f);
            }
            engine.panic();
            return energy;
        };
        const double rejectedMiddleEnergy = renderFunctionNoteEnergy(functionTf1, 60);
        const double acceptedOuterEnergy = renderFunctionNoteEnergy(functionTf1, 36);
        if (rejectedMiddleEnergy > 1.0e-12 || acceptedOuterEnergy <= 1.0e-8)
            return fail("TF1 Function Memory key-limit routing is incorrect") ? 0 : 1;

        juce::AudioBuffer<float> referenceAudio(1, 512), independentAudio(1, 512);
        juce::MidiBuffer referenceMidi, independentMidi;
        const auto note = juce::MidiMessage::noteOn(1, 60, (juce::uint8) 100);
        referenceMidi.addEvent(note, 0);
        independentMidi.addEvent(note, 0);
        referenceTf1.process(referenceAudio, referenceMidi);
        independentTf1.process(independentAudio, independentMidi);

        float difference = 0.0f;
        for (int sample = 0; sample < 512; ++sample)
            difference = juce::jmax(difference, std::abs(referenceAudio.getSample(0, sample)
                                                       - independentAudio.getSample(0, sample)));
        if (difference > 1.0e-6f)
            return fail("identical TF1 instances diverge from MiniDexed's deterministic tone-generator behavior") ? 0 : 1;

        {
            // Hardware model: two TF1 modules on COMMON MIDI must not be
            // phase-locked copies of each other, but each module must stay
            // deterministic so renders are repeatable.
            auto renderHardware = [&](int moduleIndex) {
                auto modulePtr = std::make_unique<Tx816Tf1Engine>(moduleIndex);
                auto& module = *modulePtr;
                module.loadCartridge(tx816->currentCart);
                module.setCurrentProgram(0);
                module.setHardwareModel(true);
                module.prepare(44100.0, 512, tuning, nullptr);
                module.resetToInitVoice();
                std::vector<float> out;
                juce::AudioBuffer<float> block(1, 512);
                for (int b = 0; b < 8; ++b) {
                    juce::MidiBuffer midi;
                    if (b == 0)
                        midi.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8) 100), 0);
                    block.clear();
                    module.process(block, midi);
                    out.insert(out.end(), block.getReadPointer(0), block.getReadPointer(0) + 512);
                }
                return out;
            };
            const auto first = renderHardware(3);
            const auto again = renderHardware(3);
            const auto other = renderHardware(4);
            float repeatDiff = 0.0f, moduleDiff = 0.0f, peak = 0.0f;
            double cross = 0.0, energyA = 0.0, energyB = 0.0;
            for (size_t i = 0; i < first.size(); ++i) {
                repeatDiff = juce::jmax(repeatDiff, std::abs(first[i] - again[i]));
                moduleDiff = juce::jmax(moduleDiff, std::abs(first[i] - other[i]));
                peak = juce::jmax(peak, std::abs(first[i]));
                cross += (double) first[i] * other[i];
                energyA += (double) first[i] * first[i];
                energyB += (double) other[i] * other[i];
            }
            const double correlation = cross / std::sqrt(juce::jmax(1.0e-30, energyA * energyB));
            if (peak <= 1.0e-4f)
                return fail("TF1 hardware model produced no audio") ? 0 : 1;
            if (repeatDiff > 1.0e-6f)
                return fail("TF1 hardware model is not deterministic per module") ? 0 : 1;
            // Separate modules have their own analog output stage (component
            // tolerances), so they are never bit-identical copies...
            if (moduleDiff < 1.0e-6f)
                return fail("TF1 hardware model modules are bit-identical copies") ? 0 : 1;
            // ...but a key-synced voice on COMMON MIDI must stack coherently:
            // no inter-module delay, comb filtering or phase cancellation.
            if (correlation < 0.995)
                return fail("stacked TF1 modules are not phase-coherent (comb filtering)") ? 0 : 1;
        }

        {
            // Output-stage options: analog noise floor, DAC model and TDM mix.
            auto renderWith = [&](const Tx816HardwareOptions& options, bool playNote) {
                auto module = std::make_unique<Tx816Tf1Engine>(2);
                module->resetToInitVoice();
                module->setHardwareModel(true);
                module->prepare(44100.0, 512, tuning, nullptr);
                module->setHardwareOptions(options);
                std::vector<float> out;
                juce::AudioBuffer<float> block(1, 512);
                for (int b = 0; b < 8; ++b) {
                    juce::MidiBuffer midi;
                    if (b == 0 && playNote)
                        midi.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8) 100), 0);
                    block.clear();
                    module->process(block, midi);
                    out.insert(out.end(), block.getReadPointer(0), block.getReadPointer(0) + 512);
                }
                return out;
            };
            auto rms = [](const std::vector<float>& v, size_t from) {
                double sum = 0.0;
                for (size_t i = from; i < v.size(); ++i) sum += (double) v[i] * v[i];
                return std::sqrt(sum / (double) (v.size() - from));
            };
            auto maxDiff = [](const std::vector<float>& a, const std::vector<float>& b) {
                float d = 0.0f;
                for (size_t i = 0; i < a.size(); ++i) d = juce::jmax(d, std::abs(a[i] - b[i]));
                return d;
            };

            Tx816HardwareOptions quiet; quiet.noiseFloorDb = -120.0f;
            Tx816HardwareOptions noisy; noisy.noiseFloorDb = -84.0f;
            const double silentRms = rms(renderWith(quiet, false), 0);
            const double noiseRms = rms(renderWith(noisy, false), 2048);
            const double expected = std::pow(10.0, -84.0 / 20.0);
            if (silentRms > 1.0e-9)
                return fail("TF1 output is not silent with the noise floor off") ? 0 : 1;
            if (noiseRms < expected * 0.4 || noiseRms > expected * 1.6)
                return fail("TF1 analog noise floor is not at the requested level") ? 0 : 1;

            Tx816HardwareOptions ideal = quiet; ideal.dacMode = 1;
            Tx816HardwareOptions noTdm = quiet; noTdm.tdmMix = false;
            const auto original = renderWith(quiet, true);
            if (rms(original, 0) < 1.0e-4)
                return fail("TF1 output stage produced no audio") ? 0 : 1;
            const float dacDiff = maxDiff(original, renderWith(ideal, true));
            const float tdmDiff = maxDiff(original, renderWith(noTdm, true));
            if (dacDiff <= 0.0f || dacDiff > 0.05f)
                return fail("TF1 DAC model switch has no or excessive effect") ? 0 : 1;
            if (tdmDiff <= 0.0f || tdmDiff > 0.1f)
                return fail("TF1 TDM voice mix has no or excessive effect") ? 0 : 1;
        }

        {
            // Level and velocity. INIT VOICE is algorithm 1 (two carriers, only
            // OP1 sounding): with COM (-6.02 dB) plus the +6.02 dB output-stage
            // make-up, the hardware model must sit at the Dexed reference level.
            auto peakOf = [&](bool hardware, int velocity, int sensitivity) {
                auto module = std::make_unique<Tx816Tf1Engine>(0);
                module->resetToInitVoice();
                module->setHardwareModel(hardware);
                module->prepare(44100.0, 512, tuning, nullptr);
                Tx816HardwareOptions quiet; quiet.noiseFloorDb = -120.0f;
                module->setHardwareOptions(quiet);
                module->setDxValue(5 * 21 + 15, sensitivity); // OP1 KEY VELOCITY SENSITIVITY
                juce::AudioBuffer<float> block(1, 512);
                float p = 0.0f;
                for (int b = 0; b < 16; ++b) {
                    juce::MidiBuffer midi;
                    if (b == 0)
                        midi.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8) velocity), 0);
                    block.clear();
                    module->process(block, midi);
                    p = juce::jmax(p, block.getMagnitude(0, 0, 512));
                }
                return p;
            };
            const float reference = peakOf(false, 100, 0);
            const float hardware = peakOf(true, 100, 0);
            const float levelDb = 20.0f * std::log10(hardware / reference);
            if (std::abs(levelDb) > 0.75f)
                return fail("TF1 hardware model level does not match the Dexed reference") ? 0 : 1;

            // DX7 velocity curve: no effect at sensitivity 0, strong at 7.
            if (std::abs(peakOf(true, 30, 0) - peakOf(true, 127, 0)) > 1.0e-4f)
                return fail("velocity changes a voice with KEY VELOCITY SENSITIVITY 0") ? 0 : 1;
            const float soft = peakOf(true, 30, 7);
            const float loud = peakOf(true, 127, 7);
            const float mid = peakOf(true, 64, 7);
            if (!(soft < mid && mid < loud) || 20.0f * std::log10(loud / soft) < 12.0f)
                return fail("MIDI velocity does not scale a velocity-sensitive TF1 voice") ? 0 : 1;
            std::cout << "level hw/ref " << levelDb << " dB, velocity 30/64/127 at sens 7: "
                      << soft << " / " << mid << " / " << loud << std::endl;
        }

        {
            // Crystal tolerance: two hardware TF1s tuned to 0 cents start in
            // step but slowly drift against each other (each module has its
            // own clock), so a zero-detune stack is not a frozen copy. With the
            // hardware model off they must stay locked.
            auto renderLong = [&](int index, bool hardware) {
                Tx816Tf1Engine module(index);
                module.resetToInitVoice();
                module.setHardwareModel(hardware);
                module.prepare(44100.0, 512, tuning, nullptr);
                Tx816HardwareOptions quiet; quiet.noiseFloorDb = -120.0f;
                module.setHardwareOptions(quiet);
                std::vector<float> out;
                juce::AudioBuffer<float> block(1, 512);
                for (int b = 0; b < 520; ++b) { // ~6 s
                    juce::MidiBuffer midi;
                    if (b == 0)
                        midi.addEvent(juce::MidiMessage::noteOn(1, 96, (juce::uint8) 100), 0);
                    block.clear();
                    module.process(block, midi);
                    out.insert(out.end(), block.getReadPointer(0), block.getReadPointer(0) + 512);
                }
                return out;
            };
            auto windowCorrelation = [](const std::vector<float>& a, const std::vector<float>& b, size_t start, size_t length) {
                double cross = 0.0, ea = 0.0, eb = 0.0;
                for (size_t i = start; i < start + length && i < a.size(); ++i) {
                    cross += (double) a[i] * b[i]; ea += (double) a[i] * a[i]; eb += (double) b[i] * b[i];
                }
                return cross / std::sqrt(juce::jmax(1.0e-30, ea * eb));
            };
            double maxShift = 0.0;
            for (int pair = 0; pair < 4; ++pair) {
                const auto a = renderLong(2 * pair, true);
                const auto b = renderLong(2 * pair + 1, true);
                const double early = windowCorrelation(a, b, 4410, 4410);
                const double late = windowCorrelation(a, b, a.size() - 4410, 4410);
                maxShift = juce::jmax(maxShift, std::abs(early - late));
            }
            const auto lockedA = renderLong(0, false);
            const auto lockedB = renderLong(1, false);
            const double lockedShift = std::abs(windowCorrelation(lockedA, lockedB, 4410, 4410)
                                              - windowCorrelation(lockedA, lockedB, lockedA.size() - 4410, 4410));
            std::cout << "crystal drift: max correlation shift over 6 s " << maxShift
                      << " (reference path " << lockedShift << ")" << std::endl;
            if (maxShift < 0.02)
                return fail("hardware TF1 modules at 0 cents never drift apart (no per-module clock)") ? 0 : 1;
            if (lockedShift > 1.0e-3)
                return fail("reference path modules drift without the hardware model") ? 0 : 1;
        }

        referenceTf1.panic();
        independentTf1.panic();
        referenceTf1.setDxValue(136, 1);
        independentTf1.setDxValue(136, 1);
        referenceAudio.clear();
        independentAudio.clear();
        referenceMidi.clear();
        independentMidi.clear();
        referenceMidi.addEvent(note, 0);
        independentMidi.addEvent(note, 0);
        referenceTf1.process(referenceAudio, referenceMidi);
        independentTf1.process(independentAudio, independentMidi);

        difference = 0.0f;
        for (int sample = 0; sample < 512; ++sample)
            difference = juce::jmax(difference, std::abs(referenceAudio.getSample(0, sample)
                                                       - independentAudio.getSample(0, sample)));
        if (difference > 1.0e-6f)
            return fail("OSC KEY SYNC no longer synchronizes independent TF1 engines") ? 0 : 1;

        Tx816Tf1Engine dryTf1(0), wetTf1(0);
        for (auto* engine : { &dryTf1, &wetTf1 }) {
            engine->loadCartridge(tx816->currentCart);
            engine->setCurrentProgram(0);
            engine->setDxValue(136, 1);
            engine->setDxValue(139, 0);
            engine->setDxValue(140, 0);
            engine->prepare(44100.0, 512, tuning, nullptr);
        }
        wetTf1.setReverbEnabled(true);

        auto renderEnergy = [&note](Tx816Tf1Engine& engine) {
            juce::AudioBuffer<float> rendered(1, 512);
            juce::MidiBuffer renderedMidi;
            double energy = 0.0;
            for (int block = 0; block < 96; ++block) {
                rendered.clear();
                renderedMidi.clear();
                if (block == 0)
                    renderedMidi.addEvent(note, 0);
                else if (block == 16)
                    renderedMidi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
                engine.process(rendered, renderedMidi);
                for (int sample = 0; sample < 512; ++sample)
                    energy += std::pow(rendered.getSample(0, sample), 2.0f);
            }
            return energy;
        };

        const double dryEnergy = renderEnergy(dryTf1);
        const double wetEnergy = renderEnergy(wetTf1);
        if (wetEnergy > dryEnergy * 1.05) {
            std::cerr << "Reverb energy ratio: " << wetEnergy / dryEnergy << std::endl;
            return fail("reverb compensation increased integrated output level") ? 0 : 1;
        }
    }

    tx816->setEngineType(DEXED_ENGINE_MODERN);
    juce::AudioBuffer<float> warmup(2, 512);
    juce::MidiBuffer warmupMidi;
    processor->processBlock(warmup, warmupMidi);
    if (tx816->getEngineType() != DEXED_ENGINE_MARKI)
        return fail("TX816 must keep the MkI engine") ? 0 : 1;

    // Warmup precedes the guard so JUCE's one-time setup does not mask audio allocations.
    warmup.clear();
    processor->processBlock(warmup, warmupMidi);
    guardedAllocations.store(0, std::memory_order_relaxed);
    allocationGuardEnabled.store(true, std::memory_order_release);
    warmup.clear();
    processor->processBlock(warmup, warmupMidi);
    allocationGuardEnabled.store(false, std::memory_order_release);
    if (guardedAllocations.load(std::memory_order_relaxed) != 0)
        return fail("processBlock allocated heap memory after warmup") ? 0 : 1;

    juce::AudioBuffer<float> audio(2, 512);
    std::thread controlStress([tx816] {
        for (int i = 0; i < 512; ++i) {
            tx816->setDxValue(134, i & 31);
            tx816->setTx816SlotTune(0, (float) ((i % 151) - 75));
            tx816->setMonoMode((i & 1) != 0);
            tx816->setEngineType(i % 3);
        }
    });
    bool stressFinite = true;
    for (int block = 0; block < 128 && stressFinite; ++block) {
        juce::MidiBuffer midi;
        if ((block % 16) == 0)
            midi.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8) 96), 0);
        if ((block % 16) == 8)
            midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        audio.clear();
        processor->processBlock(audio, midi);
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int sample = 0; sample < audio.getNumSamples(); ++sample)
                if (!std::isfinite(audio.getSample(channel, sample)))
                    stressFinite = false;
    }
    controlStress.join();
    if (!stressFinite)
        return fail("stress render produced NaN or Inf") ? 0 : 1;

    float peak = 0.0f;

    for (int block = 0; block < 24; ++block)
    {
        juce::MidiBuffer midi;
        if (block == 0)
            midi.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8) 100), 0);
        if (block == 20)
            midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);

        audio.clear();
        processor->processBlock(audio, midi);
        peak = juce::jmax(peak, maxMagnitude(audio));
    }

    if (peak <= 0.0001f)
        return fail("host MIDI note processing produced silence") ? 0 : 1;

    {
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 72, (juce::uint8) 100), 0);
        audio.clear();
        processor->processBlock(audio, midi);
        if (! midi.isEmpty())
            return fail("TX816 must consume MIDI without passing it through") ? 0 : 1;
    }

    tx816->keyboardState.noteOn(1, 64, 1.0f);
    peak = 0.0f;

    for (int block = 0; block < 24; ++block)
    {
        juce::MidiBuffer midi;
        if (block == 20)
            tx816->keyboardState.noteOff(1, 64, 0.0f);

        audio.clear();
        processor->processBlock(audio, midi);
        peak = juce::jmax(peak, maxMagnitude(audio));
    }

    if (peak <= 0.0001f)
        return fail("GUI keyboard note processing produced silence") ? 0 : 1;

    if (peak >= 0.98f)
        return fail("default TF1 output is clipping") ? 0 : 1;

    // Built-in rack presets are mixer-only and must not alter loaded TF1 content.
    const auto rawContentBefore = tx816->tx816Rack.slots;
    tx816->loadTx816BuiltinRackPreset(0, 0);
    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        const auto& before = rawContentBefore[(size_t) slot];
        const auto& after = tx816->tx816Rack.slots[(size_t) slot];
        if (after.program != before.program || after.name != before.name)
            return fail("TX816 RAW changed TF1 voice metadata") ? 0 : 1;
        if (after.pan != 0.0f || after.tuneCents != 0.0f)
            return fail("TX816 RAW must centre rack pan and modern detune") ? 0 : 1;
    }

    peak = 0.0f;
    for (int block = 0; block < 24; ++block)
    {
        juce::MidiBuffer midi;
        if (block == 0)
            midi.addEvent(juce::MidiMessage::noteOn(1, 67, (juce::uint8) 96), 0);
        if (block == 20)
            midi.addEvent(juce::MidiMessage::noteOff(1, 67), 0);
        audio.clear();
        processor->processBlock(audio, midi);
        peak = juce::jmax(peak, maxMagnitude(audio));
    }
    if (peak <= 0.0001f)
        return fail("rack preset path produced silence") ? 0 : 1;

    // This checks the limiter, not absolute TF1 level: the hardware model's
    // COM carrier compensation is quieter than the MiniDexed reference path.
    tx816->setTx816HardwareModel(false);
    {
        // Drive the summed rack far above full scale: INIT VOICE on all eight
        // TF1s, a 6-note fortissimo chord, every mixer level at maximum.
        for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
            tx816->tx816Rack.setSlotEnabled(slot, true);
            tx816->tx816Rack.setSlotPan(slot, 0.0f);
            tx816->tx816Rack.slots[(size_t) slot].outputLevel = 1.5f;
            tx816->setTx816SelectedSlot(slot);
            tx816->resetToInitVoice();
        }
        tx816->tx816Rack.setGlobalOutputLevel(1.0f);
        auto renderChord = [&](bool limiterOn) {
            tx816->tx816Rack.setTransparentLimiterEnabled(limiterOn);
            tx816->panic();
            float chordPeak = 0.0f;
            for (int block = 0; block < 16; ++block) {
                juce::MidiBuffer midi;
                if (block == 0)
                    for (const int note : { 48, 55, 60, 64, 67, 72 })
                        midi.addEvent(juce::MidiMessage::noteOn(1, note, (juce::uint8) 127), 0);
                if (block == 12)
                    for (const int note : { 48, 55, 60, 64, 67, 72 })
                        midi.addEvent(juce::MidiMessage::noteOff(1, note), 0);
                audio.clear();
                processor->processBlock(audio, midi);
                if (block > 1)
                    chordPeak = juce::jmax(chordPeak, maxMagnitude(audio));
            }
            return chordPeak;
        };
        const float unlimitedPeak = renderChord(false);
        peak = renderChord(true);
        if (unlimitedPeak <= 1.0f)
            return fail("rack limiter test could not drive the rack above full scale") ? 0 : 1;
        if (peak < 0.90f || peak > 0.9801f)
            return fail("rack limiter did not apply a transparent 0.98 post-sum ceiling") ? 0 : 1;
        tx816->tx816Rack.setTransparentLimiterEnabled(false);
        tx816->setTx816SelectedSlot(0);
    }
    tx816->setTx816HardwareModel(true);
    tx816->tx816Rack.setGlobalOutputLevel(1.0f);

    const auto wideContentBefore = tx816->tx816Rack.slots;
    tx816->loadTx816BuiltinRackPreset(1, 0);
    static constexpr float expectedPans[Tx816RackState::numSlots] = { -0.25f, -0.50f, -0.75f, -1.00f, 0.25f, 0.50f, 0.75f, 1.00f };
    static constexpr float expectedDetunes[Tx816RackState::numSlots] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }; // no beating: width from pan only
    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        const auto& before = wideContentBefore[(size_t) slot];
        const auto& after = tx816->tx816Rack.slots[(size_t) slot];
        if (std::abs(after.pan - expectedPans[slot]) > 1.0e-6f
            || std::abs(after.tuneCents - expectedDetunes[slot]) > 1.0e-6f)
            return fail("Wide Sound rack layout is incorrect") ? 0 : 1;
        if (after.program != before.program || after.name != before.name)
            return fail("Wide Sound changed TF1 voice metadata") ? 0 : 1;
    }

    // Regression: rack detune is independent from the DX7/TF1 master tune.
    // An audio publication/UI sync must never replace rack detune with masterTuneCents.
    audio.clear();
    {
        juce::MidiBuffer midi;
        processor->processBlock(audio, midi);
    }
    tx816->syncSelectedTf1ToProcessor();
    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        const auto& afterAudioSync = tx816->tx816Rack.slots[(size_t) slot];
        if (std::abs(afterAudioSync.tuneCents - expectedDetunes[slot]) > 1.0e-6f)
            return fail("audio publication overwrote modern rack detune with TF1 master tune") ? 0 : 1;
    }

    {
        // Every built-in master preset: mixer-only, sane ranges, voices untouched.
        const auto voicesBefore = tx816->tx816Rack.slots;
        const int presetCount = DexedAudioProcessor::getNumTx816BuiltinRackPresets();
        if (presetCount < 12)
            return fail("missing built-in master presets") ? 0 : 1;
        for (int preset = 0; preset < presetCount; ++preset) {
            const auto category = DexedAudioProcessor::getTx816BuiltinRackPresetCategory(preset);
            if (category != "Accurate" && category != "Raw" && category != "Neutral" && category != "Creative")
                return fail("built-in master preset has no valid category") ? 0 : 1;
            tx816->loadTx816BuiltinRackPreset(preset, 0);
            if (tx816->tx816MasterPresetName != DexedAudioProcessor::getTx816BuiltinRackPresetName(preset)
                || tx816->tx816MasterPresetEdited)
                return fail("loaded master preset name is not remembered for the preset field") ? 0 : 1;
            {
                // No honky-tonk: the stack stays centred on concert pitch,
                // each stereo side holds sharp and flat modules, and no two
                // modules are more than 15 cents apart.
                double sum = 0.0, leftSum = 0.0, rightSum = 0.0;
                int leftCount = 0, rightCount = 0;
                float lowest = 1000.0f, highest = -1000.0f;
                for (const auto& slotState : tx816->tx816Rack.slots) {
                    sum += slotState.tuneCents;
                    lowest = juce::jmin(lowest, slotState.tuneCents);
                    highest = juce::jmax(highest, slotState.tuneCents);
                    if (slotState.pan < -0.05f) { leftSum += slotState.tuneCents; ++leftCount; }
                    if (slotState.pan > 0.05f) { rightSum += slotState.tuneCents; ++rightCount; }
                }
                const double mean = sum / Tx816RackState::numSlots;
                if (std::abs(mean) > 1.5)
                    return fail("built-in master preset shifts the stack's pitch centre (honky-tonk)") ? 0 : 1;
                if ((leftCount > 0 && std::abs(leftSum / leftCount) > 2.5) || (rightCount > 0 && std::abs(rightSum / rightCount) > 2.5))
                    return fail("built-in master preset leaves one stereo side out of tune") ? 0 : 1;
                if (highest - lowest > 15.0f)
                    return fail("built-in master preset detune spread is honky-tonk wide") ? 0 : 1;
                if (DexedAudioProcessor::getTx816BuiltinRackPresetCategory(preset) == "Accurate")
                    for (const auto& slotState : tx816->tx816Rack.slots)
                        if (std::abs(slotState.tuneCents / 1.2f - std::round(slotState.tuneCents / 1.2f)) > 1.0e-3f)
                            return fail("Accurate preset detune is not on the TF1 1.2-cent tune grid") ? 0 : 1;
            }
            for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
                const auto& after = tx816->tx816Rack.slots[(size_t) slot];
                if (std::abs(after.pan) > 1.0f || std::abs(after.tuneCents) > 30.0f)
                    return fail("built-in master preset out of range") ? 0 : 1;
                if (after.program != voicesBefore[(size_t) slot].program || after.name != voicesBefore[(size_t) slot].name)
                    return fail("built-in master preset changed TF1 voices") ? 0 : 1;
            }
            juce::MidiBuffer midi;
            audio.clear();
            processor->processBlock(audio, midi);
        }
        // Editing the mixer marks the master preset as edited ("name *").
        tx816->setTx816SlotPan(0, -0.5f);
        if (!tx816->tx816MasterPresetEdited)
            return fail("editing pan does not mark the master preset as edited") ? 0 : 1;

        {
            // Stack sound. All eight TF1s hold INIT VOICE here. Render one held
            // note through the full rack (stereo) for a stack preset and for a
            // single module, then check: real stereo width, a mono-compatible
            // sum (no phase cancellation) and a sound that is not just a louder
            // copy of one TF1.
            for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
                tx816->tx816Rack.slots[(size_t) slot].outputLevel = 1.0f;
                tx816->setTx816SlotReverb(slot, false);
            }
            tx816->tx816Rack.hardwareOptions = Tx816HardwareOptions();
            tx816->tx816Rack.hardwareOptions.noiseFloorDb = -120.0f;
            tx816->tx816Rack.setGlobalOutputLevel(0.5f);
            auto renderStack = [&](int soloSlot, std::vector<float>& left, std::vector<float>& right) {
                for (int slot = 0; slot < Tx816RackState::numSlots; ++slot)
                    tx816->tx816Rack.setSlotEnabled(slot, soloSlot < 0 || slot == soloSlot);
                tx816->panic();
                left.clear(); right.clear();
                for (int block = 0; block < 260; ++block) { // ~3 s
                    juce::MidiBuffer midi;
                    if (block == 0)
                        midi.addEvent(juce::MidiMessage::noteOn(1, 72, (juce::uint8) 100), 0);
                    audio.clear();
                    processor->processBlock(audio, midi);
                    left.insert(left.end(), audio.getReadPointer(0), audio.getReadPointer(0) + 512);
                    right.insert(right.end(), audio.getReadPointer(1), audio.getReadPointer(1) + 512);
                }
            };
            auto corr = [](const std::vector<float>& a, const std::vector<float>& b, size_t start) {
                double cross = 0.0, ea = 0.0, eb = 0.0;
                for (size_t i = start; i < a.size(); ++i) {
                    cross += (double) a[i] * b[i]; ea += (double) a[i] * a[i]; eb += (double) b[i] * b[i];
                }
                return cross / std::sqrt(juce::jmax(1.0e-30, ea * eb));
            };
            const size_t settle = 22050;
            for (const int stackPreset : { 2, 11, 14 }) {
                tx816->loadTx816BuiltinRackPreset(stackPreset, 0);
                tx816->tx816Rack.hardwareOptions.noiseFloorDb = -120.0f;
                for (int slot = 0; slot < Tx816RackState::numSlots; ++slot)
                    tx816->setTx816SlotReverb(slot, false);
                std::vector<float> stackL, stackR, soloL, soloR;
                renderStack(-1, stackL, stackR);
                tx816->tx816Rack.setSlotPan(0, 0.0f);
                renderStack(0, soloL, soloR);
                double el = 0.0, er = 0.0, em = 0.0;
                std::vector<float> stackMono(stackL.size()), soloMono(soloL.size());
                for (size_t i = settle; i < stackL.size(); ++i) {
                    el += (double) stackL[i] * stackL[i];
                    er += (double) stackR[i] * stackR[i];
                    const double m = (double) stackL[i] + stackR[i];
                    em += m * m;
                }
                for (size_t i = 0; i < stackL.size(); ++i) {
                    stackMono[i] = stackL[i] + stackR[i];
                    soloMono[i] = soloL[i] + soloR[i];
                }
                const double lr = corr(stackL, stackR, settle);
                const double monoRatio = em / juce::jmax(1.0e-30, el + er); // 2 = mono, 1 = decorrelated, 0 = cancels
                const double vsSolo = corr(stackMono, soloMono, settle);
                std::cout << "stack " << DexedAudioProcessor::getTx816BuiltinRackPresetName(stackPreset)
                          << ": L/R corr " << lr << ", mono ratio " << monoRatio << ", corr vs one TF1 " << vsSolo << std::endl;
                if (lr > 0.98)
                    return fail("stack preset has no stereo width") ? 0 : 1;
                if (monoRatio < 0.8)
                    return fail("stack preset cancels in mono (phasey sum)") ? 0 : 1;
                if (vsSolo > 0.99)
                    return fail("stack preset sounds like one TF1, only louder") ? 0 : 1;
            }
            for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
                tx816->tx816Rack.setSlotEnabled(slot, true);
                tx816->tx816Rack.slots[(size_t) slot].outputLevel = voicesBefore[(size_t) slot].outputLevel;
            }
            tx816->tx816Rack.setGlobalOutputLevel(1.0f);
            tx816->panic();
        }

        // Back to Wide Sound and the stock output stage for the following checks.
        for (int slot = 0; slot < Tx816RackState::numSlots; ++slot)
            tx816->setTx816SlotReverb(slot, voicesBefore[(size_t) slot].reverbEnabled);
        tx816->tx816Rack.hardwareOptions = Tx816HardwareOptions();
        tx816->loadTx816BuiltinRackPreset(1, 0);
    }

    tx816->tx816Rack.setTransparentLimiterEnabled(false);
    const auto preservedMixer = tx816->tx816Rack.slots;
    tx816->loadTx816GlobalStack(1);
    if (tx816->tx816Rack.transparentLimiterEnabled)
        return fail("UNISON STACK changed the current rack limiter state") ? 0 : 1;
    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        const auto& before = preservedMixer[(size_t) slot];
        const auto& after = tx816->tx816Rack.slots[(size_t) slot];
        if (before.pan != after.pan || before.tuneCents != after.tuneCents
            || std::abs(after.outputLevel - 0.14f) > 1.0e-6f || before.reverbEnabled != after.reverbEnabled)
            return fail("UNISON STACK changed the loaded rack preset") ? 0 : 1;
        if (!after.enabled || !after.commonMode || after.program != 1)
            return fail("UNISON STACK did not load all TF1 engines") ? 0 : 1;
    }

    tx816->setCurrentProgram(3);
    if (tx816->tx816Rack.slots[0].program != 3 || !tx816->tx816Rack.slots[0].parameterChanged)
        return fail("advanced program change did not publish to rack") ? 0 : 1;

    tx816->setDxValue(0, tx816->data[0] == 0 ? 1 : 0);
    if (!tx816->tx816Rack.slots[0].parameterChanged)
        return fail("advanced parameter change did not publish to rack") ? 0 : 1;

    tx816->setTx816RackReverb(true);
    tx816->setTx816SlotReverb(0, false);
    audio.clear();
    juce::MidiBuffer effectMidi;
    processor->processBlock(audio, effectMidi);
    if (tx816->tx816Rack.slots[0].reverbEnabled || !tx816->tx816Rack.slots[7].reverbEnabled)
        return fail("rack reverb did not synchronize") ? 0 : 1;

    juce::MemoryBlock savedState;
    tx816->tx816MasterPresetName = DexedAudioProcessor::getTx816BuiltinRackPresetName(7);
    tx816->tx816MasterPresetEdited = true;
    processor->getStateInformation(savedState);
    if (savedState.getSize() == 0)
        return fail("state serialization produced an empty blob") ? 0 : 1;
    tx816->tx816MasterPresetName = {};
    tx816->tx816MasterPresetEdited = false;
    processor->setStateInformation(savedState.getData(), (int) savedState.getSize());
    if (tx816->tx816MasterPresetName != DexedAudioProcessor::getTx816BuiltinRackPresetName(7) || !tx816->tx816MasterPresetEdited)
        return fail("master preset field is not restored with the session") ? 0 : 1;
    juce::MidiBuffer restoredStateMidi;
    audio.clear();
    processor->processBlock(audio, restoredStateMidi);

    auto rackPreset = tx816->getTx816PresetDirectory(true).getNonexistentChildFile("smoke-rack", ".tx816rack");
    auto modulePreset = tx816->getTx816PresetDirectory(false).getNonexistentChildFile("smoke-module", ".tx816tf1");
    if (!tx816->exportTx816RackPreset(rackPreset)) return fail("rack preset export failed") ? 0 : 1;
    if (!tx816->importTx816RackPreset(rackPreset)) return fail("rack preset import failed") ? 0 : 1;
    audio.clear();
    processor->processBlock(audio, restoredStateMidi);
    if (!tx816->exportTx816ModulePreset(0, modulePreset)) return fail("TF1 preset export failed") ? 0 : 1;
    if (!tx816->importTx816ModulePreset(0, modulePreset)) return fail("TF1 preset import failed") ? 0 : 1;
    rackPreset.deleteFile();
    modulePreset.deleteFile();

    const juce::File mukaiyaA("D:\\DEXED\\Dexed_cart_1.0\\AViC\\KV-03 Minoru Mukaiya\\MinoruMukaiya(KV03A).syx");
    const juce::File mukaiyaB("D:\\DEXED\\Dexed_cart_1.0\\AViC\\KV-03 Minoru Mukaiya\\MinoruMukaiya(KV03B).syx");
    if (mukaiyaA.existsAsFile() && mukaiyaB.existsAsFile()) {
        Cartridge expectedCart;
        if (expectedCart.load(mukaiyaB) != 0)
            return fail("Mukaiya smoke cartridge could not be read") ? 0 : 1;
        tx816->loadTx816SlotCartridge(0, mukaiyaA);
        tx816->loadTx816SlotCartridge(1, mukaiyaB);
        tx816->setTx816SelectedSlot(1);
        tx816->loadTx816GlobalStack(0);
        if (std::memcmp(tx816->currentCart.getVoiceSysex(), expectedCart.getVoiceSysex(), 4104) != 0)
            return fail("unison stack did not use the selected TF1 cartridge") ? 0 : 1;
    }

    std::unique_ptr<juce::AudioProcessorEditor> editor(processor->createEditorIfNeeded());
    if (editor == nullptr)
        return fail("createEditorIfNeeded returned null") ? 0 : 1;

    editor->setBounds(0, 0, 1280, 714);
    editor->resized();
    editor.reset();

    processor->releaseResources();

    std::cout << "TX816 smoke test passed" << std::endl;
    return 0;
}

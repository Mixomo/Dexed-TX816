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

    if (processor->getName() != "TX816")
        return fail("plugin name is not TX816") ? 0 : 1;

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
        Tx816Tf1Engine referenceTf1(0);
        Tx816Tf1Engine independentTf1(1);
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
        referenceTf1.prepare(44100.0, 512, tuning, nullptr);
        independentTf1.prepare(44100.0, 512, tuning, nullptr);
        if (referenceTf1.getHostLatencySamples() <= 0)
            return fail("fixed-clock TF1 did not publish its resampler latency") ? 0 : 1;

        Tx816Tf1Engine functionTf1(2);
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
        if (std::abs(functionTf1.getOutputAttenuatorGain() - 63.0f / 127.0f) > 1.0e-7f)
            return fail("TF1 output attenuator law is incorrect") ? 0 : 1;
        functionTf1.setOutputAttenuator(7);
        functionTf1.setCurrentProgram(1);
        functionTf1.setMasterTuneCents(-5.0f);
        functionTf1.setMonoMode(false);
        functionTf1.setCurrentProgram(0);
        if (std::abs(functionTf1.getMasterTuneCents() - 7.2f) > 1.0e-5f || !functionTf1.isMonoMode())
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

    tx816->tx816Rack.setTransparentLimiterEnabled(true);
    for (auto& slot : tx816->tx816Rack.slots)
        slot.outputLevel = 1.5f;
    tx816->tx816Rack.setGlobalOutputLevel(1.5f);
    tx816->panic();
    peak = 0.0f;
    for (int block = 0; block < 8; ++block) {
        juce::MidiBuffer midi;
        if (block == 0)
            midi.addEvent(juce::MidiMessage::noteOn(1, 72, (juce::uint8) 127), 0);
        audio.clear();
        processor->processBlock(audio, midi);
        peak = juce::jmax(peak, maxMagnitude(audio));
    }
    if (peak < 0.97f || peak > 0.9801f)
        return fail("rack limiter did not apply a transparent 0.98 post-sum ceiling") ? 0 : 1;
    tx816->tx816Rack.setGlobalOutputLevel(1.0f);

    const auto wideContentBefore = tx816->tx816Rack.slots;
    tx816->loadTx816BuiltinRackPreset(1, 0);
    static constexpr float expectedPans[Tx816RackState::numSlots] = { -0.25f, -0.50f, -0.75f, -1.00f, 0.25f, 0.50f, 0.75f, 1.00f };
    static constexpr float expectedDetunes[Tx816RackState::numSlots] = { 0.0f, -0.5f, -1.0f, -1.5f, 0.0f, 0.5f, 1.0f, 1.5f };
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
    processor->getStateInformation(savedState);
    if (savedState.getSize() == 0)
        return fail("state serialization produced an empty blob") ? 0 : 1;
    processor->setStateInformation(savedState.getData(), (int) savedState.getSize());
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

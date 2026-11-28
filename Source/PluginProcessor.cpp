/**
 *
 * Copyright (c) 2013-2025 Pascal Gauthier.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301  USA
 *
 */

#include <stdarg.h>
#include <bitset>

#include "PluginProcessor.h"
#include "PluginEditor.h"

#include "Dexed.h"
#include "msfa/synth.h"
#include "msfa/freqlut.h"
#include "msfa/sin.h"
#include "msfa/exp2.h"
#include "msfa/env.h"
#include "msfa/pitchenv.h"
#include "msfa/porta.h"
#include "msfa/aligned_buf.h"
#include "msfa/fm_op_kernel.h"

#if JUCE_MSVC
    #pragma comment (lib, "kernel32.lib")
    #pragma comment (lib, "user32.lib")
    #pragma comment (lib, "wininet.lib")
    #pragma comment (lib, "advapi32.lib")
    #pragma comment (lib, "ws2_32.lib")
    #pragma comment (lib, "version.lib")
    #pragma comment (lib, "shlwapi.lib")
    #pragma comment (lib, "winmm.lib")
	#pragma comment (lib, "DbgHelp.lib")
	#pragma comment (lib, "Imm32.lib")

	#ifdef _NATIVE_WCHAR_T_DEFINED
		#ifdef _DEBUG
			#pragma comment (lib, "comsuppwd.lib")
		#else
			#pragma comment (lib, "comsuppw.lib")
		#endif
	#else
		#ifdef _DEBUG
			#pragma comment (lib, "comsuppd.lib")
		#else
			#pragma comment (lib, "comsupp.lib")
		#endif
	#endif

#endif

//==============================================================================
DexedAudioProcessor::DexedAudioProcessor()
    : AudioProcessor(BusesProperties().withOutput("output", AudioChannelSet::stereo(), true)) {
#ifdef DEBUG
    // avoid creating the log file if it is in standalone mode
    if ( !JUCEApplication::isStandaloneApp() ) {
        Logger *tmp = Logger::getCurrentLogger();
        if ( tmp == NULL ) {
            Logger::setCurrentLogger(FileLogger::createDateStampedLogger("TX816", "DebugSession-", "log", "TX816 Processor Created"));
        }
    }
    TRACE("Hi");
#endif

    Exp2::init();
    Tanh::init();
    Sin::init();

    synthTuningState = createStandardTuning();
    synthTuningStateLast = createStandardTuning();
    
    lastStateSave = 0;
    currentNote = -1;
    engineType = -1;
    
    vuSignal = 0;
    monoMode = 0;

    resolvAppDir();
    
    initCtrl();
    sendSysexChange = true;
    normalizeDxVelocity = false;
    sysexComm.listener = this;
    showKeyboard = true;
    
    memset(&voiceStatus, 0, sizeof(VoiceStatus));
    setEngineType(DEXED_ENGINE_MARKI);
    
    controllers.values_[kControllerPitchRangeUp] = 3;
    controllers.values_[kControllerPitchRangeDn] = 3;
    controllers.values_[kControllerPitchStep] = 0;
    controllers.masterTune = 0;
    
    loadPreference();

    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        auto& engine = tx816Tf1Engines[(size_t) slot];
        engine = std::make_unique<Tx816Tf1Engine>(slot);
        engine->loadCartridge(currentCart);
        engine->applyControllerSettings(controllers);
        engine->setCurrentProgram(0);
    }

    for (int note = 0; note < MAX_ACTIVE_NOTES; ++note) {
        voices[note].dx7_note = NULL;
    }
    syncSelectedTf1ToProcessor();
    nextMidi = NULL;
    midiMsg = NULL;
    
    mtsClient = NULL;
    mtsClient = MTS_RegisterClient();
}

DexedAudioProcessor::~DexedAudioProcessor() {
    Logger *tmp = Logger::getCurrentLogger();
	if ( tmp != NULL ) {
		Logger::setCurrentLogger(NULL);
		delete tmp;
	}
    TRACE("Bye");
    if (mtsClient) MTS_DeregisterClient(mtsClient);
}

//==============================================================================
void DexedAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    Freqlut::init(sampleRate);
    Lfo::init(sampleRate);
    PitchEnv::init(sampleRate);
    Env::init_sr(sampleRate);
    Porta::init_sr(sampleRate);
    fx.init(sampleRate);

    vuDecayFactor = VuMeterOutput::getDecayFactor(sampleRate);
    
    for (int note = 0; note < MAX_ACTIVE_NOTES; ++note) {
        voices[note].dx7_note = new Dx7Note(synthTuningState, mtsClient);
        voices[note].midi_note = -1;
        voices[note].keydown = false;
        voices[note].sustained = false;
        voices[note].live = false;
        voices[note].keydown_seq = -1;
    }

    currentNote = 0;
    nextKeydownSeq = 0;
    controllers.values_[kControllerPitch] = 0x2000;
    controllers.modwheel_cc = 0;
    controllers.foot_cc = 0;
    controllers.breath_cc = 0;
    controllers.aftertouch_cc = 0;
    controllers.portamento_enable_cc = false;
    controllers.portamento_cc = 0;
	controllers.refresh();

    sustain = false;
    extra_buf_size = 0;

    keyboardState.reset();
    
    lfo.reset(data + 137);

    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        auto& engine = tx816Tf1Engines[(size_t) slot];
        if (engine != nullptr) {
            engine->prepare(sampleRate, samplesPerBlock, synthTuningState, mtsClient);
        }
    }

    tx816SlotBuffer.setSize(1, samplesPerBlock, false, false, true);
    limiterGain = 1.0f;
    limiterReleaseCoeff = (float) std::exp(-1.0 / (0.080 * juce::jmax(1.0, sampleRate)));
    if (tx816Tf1Engines[0] != nullptr)
        setLatencySamples(tx816Tf1Engines[0]->getHostLatencySamples());
    performanceMidi.ensureSize(8192);
    guiKeyboardMidi.ensureSize(8192);
    for (auto& routed : routedMidiBuffers)
        routed.ensureSize(8192);
    realtimeRead.store(0, std::memory_order_relaxed);
    realtimeWrite.store(0, std::memory_order_relaxed);
    realtimeReady = true;
    slotWasRendering.fill(false);
    previousRackPower = tx816Rack.power;
    
    nextMidi = new MidiMessage(0xF0);
	midiMsg = new MidiMessage(0xF0);
}

void DexedAudioProcessor::releaseResources() {
    realtimeReady = false;
    currentNote = -1;

    for (int note = 0; note < MAX_ACTIVE_NOTES; ++note) {
        if ( voices[note].dx7_note != NULL ) {
            delete voices[note].dx7_note;
            voices[note].dx7_note = NULL;
        }
        voices[note].keydown = false;
        voices[note].sustained = false;
        voices[note].live = false;
    }

    keyboardState.reset();
    if ( nextMidi != NULL ) {
        delete nextMidi;
        nextMidi = NULL;
    }
    if ( midiMsg != NULL ) {
        delete midiMsg;
        midiMsg = NULL;
    }

    for (auto& engine : tx816Tf1Engines) {
        if (engine != nullptr)
            engine->release();
    }
}

void DexedAudioProcessor::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midiMessages) {

    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();

    buffer.clear();

    consumeRealtimeCommands();

    if (tx816SlotBuffer.getNumSamples() < numSamples) {
        buffer.clear();
        return;
    }

    performanceMidi.clear();
    performanceMidi.addEvents(midiMessages, 0, numSamples, 0);
    guiKeyboardMidi.clear();

    for (const auto metadata : midiMessages)
        keyboardState.processNextMidiEvent(metadata.getMessage());

    keyboardState.processNextMidiBuffer(guiKeyboardMidi, 0, numSamples, true);
    performanceMidi.addEvents(guiKeyboardMidi, 0, numSamples, 0);

    vuSignal = 0.0f;
    const bool hasSolo = tx816Rack.anySlotSoloed();
    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        auto& slotState = tx816Rack.slots[(size_t) slot];
        auto* engine = tx816Tf1Engines[(size_t) slot].get();

        if (engine == nullptr)
            continue;

        engine->setNormalizeDxVelocity(normalizeDxVelocity);
        engine->setHardwareOptions(tx816Rack.hardwareOptions);

        const bool shouldRun = slotState.enabled && slotState.installed && tx816Rack.power;
        const bool shouldMix = shouldRun && !slotState.muted && (!hasSolo || slotState.soloed);
        if (!shouldRun) {
            if (slotWasRendering[(size_t) slot])
                engine->panic();
            slotWasRendering[(size_t) slot] = false;
            slotState.meter = 0.0f;
            publishAudioSlot((uint8_t) slot, *engine);
            continue;
        }
        slotWasRendering[(size_t) slot] = true;

        auto& routedMidi = routedMidiBuffers[(size_t) slot];
        tx816Rack.routeMidiToSlot(performanceMidi, slot, routedMidi, numSamples);

        tx816SlotBuffer.clear();
        engine->process(tx816SlotBuffer, routedMidi);

        if (!shouldMix) {
            slotState.meter = juce::jmax(slotState.meter, engine->vuSignal);
            slotState.program = engine->getCurrentProgram();
            publishAudioSlot((uint8_t) slot, *engine);
            continue;
        }

        const float level = juce::jlimit(0.0f, 1.5f, slotState.outputLevel);
        const float pan = juce::jlimit(-1.0f, 1.0f, slotState.pan);
        // MiniDexed's stereo mixer uses the same constant-power sin/cos law.
        // The GUI's -1..+1 convention is mapped so negative remains left.
        const float panAngle = (pan + 1.0f) * juce::MathConstants<float>::halfPi * 0.5f;
        const float leftGain = level * std::cos(panAngle);
        const float rightGain = level * std::sin(panAngle);
        const float* source = tx816SlotBuffer.getReadPointer(0);

        if (numChannels == 1) {
            buffer.addFrom(0, 0, source, numSamples, level);
        } else {
            buffer.addFrom(0, 0, source, numSamples, leftGain);
            buffer.addFrom(1, 0, source, numSamples, rightGain);
        }

        slotState.meter = juce::jmax(slotState.meter, engine->vuSignal);
        vuSignal = juce::jmax(vuSignal, engine->vuSignal);
        slotState.program = engine->getCurrentProgram();
        publishAudioSlot((uint8_t) slot, *engine);
    }

    tx816Rack.decayActivity(0.86f);

    if (numChannels > 2) {
        for (int channel = 2; channel < numChannels; ++channel)
            buffer.clear(channel, 0, numSamples);
    }

    const float globalLevel = juce::jlimit(0.0f, 1.0f, tx816Rack.globalOutputLevel);
    const float globalGain = globalLevel * globalLevel; // MiniDexed master-volume law.
    if (globalGain != 1.0f)
        buffer.applyGain(0, numSamples, globalGain);

    // RACK LIMITER: a sample-accurate, stereo-linked peak limiter with a 0.98
    // ceiling. The gain drops instantly to whatever keeps the current sample at
    // the ceiling and recovers with an ~80 ms exponential release, so below the
    // ceiling it is bit-transparent and above it there is no block pumping.
    float outputPeak = 0.0f;
    const int limitedChannels = juce::jmin(2, numChannels);
    if (tx816Rack.transparentLimiterEnabled) {
        constexpr float ceiling = 0.98f;
        float* channelData[2] = { buffer.getWritePointer(0), limitedChannels > 1 ? buffer.getWritePointer(1) : nullptr };
        for (int sample = 0; sample < numSamples; ++sample) {
            float samplePeak = std::abs(channelData[0][sample]);
            if (channelData[1] != nullptr)
                samplePeak = juce::jmax(samplePeak, std::abs(channelData[1][sample]));
            limiterGain = 1.0f - (1.0f - limiterGain) * limiterReleaseCoeff;
            if (samplePeak * limiterGain > ceiling)
                limiterGain = ceiling / samplePeak;
            if (limiterGain < 1.0f) {
                channelData[0][sample] *= limiterGain;
                if (channelData[1] != nullptr)
                    channelData[1][sample] *= limiterGain;
            }
            outputPeak = juce::jmax(outputPeak, samplePeak * limiterGain);
        }
    } else {
        limiterGain = 1.0f;
        for (int channel = 0; channel < limitedChannels; ++channel)
            for (int sample = 0; sample < numSamples; ++sample)
                outputPeak = juce::jmax(outputPeak, std::abs(buffer.getSample(channel, sample)));
    }
    tx816Rack.rackMeter = juce::jmax(tx816Rack.rackMeter, outputPeak);

    previousRackPower = tx816Rack.power;

    midiMessages.clear();
}

void DexedAudioProcessor::publishAudioSlot(uint8_t slot, const Tx816Tf1Engine& engine) noexcept
{
    auto& publication = audioPublication[slot];
    publication.program.store(engine.getCurrentProgram(), std::memory_order_relaxed);
    publication.engineType.store(engine.getEngineType(), std::memory_order_relaxed);
    publication.monoMode.store(engine.isMonoMode(), std::memory_order_relaxed);
    publication.keyLow.store(engine.getKeyLow(), std::memory_order_relaxed);
    publication.keyHigh.store(engine.getKeyHigh(), std::memory_order_relaxed);
    publication.meter.store(engine.vuSignal, std::memory_order_relaxed);
    publication.generation.fetch_add(1, std::memory_order_release);

    auto& snapshot = editorSnapshots[slot];
    if (!snapshot.busy.test_and_set(std::memory_order_acquire)) {
        engine.copyStateTo(snapshot.data, snapshot.controllers, snapshot.cartridge, &snapshot.functionBank);
        snapshot.engineType = engine.getEngineType();
        snapshot.monoMode = engine.isMonoMode();
        snapshot.generation.fetch_add(1, std::memory_order_release);
        snapshot.busy.clear(std::memory_order_release);
    }
}

void DexedAudioProcessor::applyPublishedAudioState()
{
    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        const auto& publication = audioPublication[(size_t) slot];
        if (publication.generation.load(std::memory_order_acquire) == 0)
            continue;
        auto& state = tx816Rack.slots[(size_t) slot];
        state.program = juce::jlimit(0, 31, publication.program.load(std::memory_order_relaxed));
        state.keyLow = publication.keyLow.load(std::memory_order_relaxed);
        state.keyHigh = publication.keyHigh.load(std::memory_order_relaxed);
        state.meter = publication.meter.load(std::memory_order_relaxed);
        if (slot == tx816Rack.selectedSlot) {
            engineType = (uint32_t) publication.engineType.load(std::memory_order_relaxed);
            monoMode = publication.monoMode.load(std::memory_order_relaxed);
        }
    }
}

bool DexedAudioProcessor::enqueueRealtimeCommand(RealtimeCommand command) noexcept
{
    if (!realtimeReady || realtimeProducerLock.test_and_set(std::memory_order_acquire))
        return false;

    const auto write = realtimeWrite.load(std::memory_order_relaxed);
    const auto read = realtimeRead.load(std::memory_order_acquire);
    if (write - read >= realtimeQueueCapacity) {
        realtimeQueueOverflows.fetch_add(1, std::memory_order_relaxed);
        realtimeProducerLock.clear(std::memory_order_release);
        return false;
    }

    realtimeQueue[write % realtimeQueueCapacity] = command;
    realtimeWrite.store(write + 1, std::memory_order_release);
    realtimeProducerLock.clear(std::memory_order_release);
    return true;
}

void DexedAudioProcessor::consumeRealtimeCommands() noexcept
{
    auto read = realtimeRead.load(std::memory_order_relaxed);
    const auto write = realtimeWrite.load(std::memory_order_acquire);
    constexpr uint32_t maxCommandsPerBlock = 64;
    uint32_t consumed = 0;
    while (read != write && consumed++ < maxCommandsPerBlock) {
        applyRealtimeCommand(realtimeQueue[read % realtimeQueueCapacity]);
        ++read;
    }
    realtimeRead.store(read, std::memory_order_release);
}

void DexedAudioProcessor::applyRealtimeCommand(const RealtimeCommand& command) noexcept
{
    if (command.type == RealtimeCommandType::Panic) {
        if (command.slot < tx816Tf1Engines.size() && tx816Tf1Engines[command.slot] != nullptr)
            tx816Tf1Engines[command.slot]->panic();
        return;
    }

    if (command.slot >= tx816Tf1Engines.size() || tx816Tf1Engines[command.slot] == nullptr)
        return;
    auto& engine = *tx816Tf1Engines[command.slot];
    switch (command.type) {
        case RealtimeCommandType::SetDxValue: engine.setDxValue(command.intValue, (int) command.floatValue); break;
        case RealtimeCommandType::SetProgram: engine.setCurrentProgram(command.intValue); break;
        case RealtimeCommandType::SetMono: engine.setMonoMode(command.intValue != 0); break;
        case RealtimeCommandType::SetTune: engine.setRackDetuneCents(command.floatValue); break;
        case RealtimeCommandType::SetEngine: engine.setEngineType(command.intValue); break;
        case RealtimeCommandType::SetReverb: engine.setReverbEnabled(command.floatValue != 0.0f); break;
        case RealtimeCommandType::SetHardwareModel: engine.setHardwareModel(command.intValue != 0); break;
        case RealtimeCommandType::SetTuning:
            if (command.payloadIndex < realtimePayloads.size()) {
                auto& payload = realtimePayloads[command.payloadIndex];
                if (payload.busy.load(std::memory_order_acquire)
                    && payload.generation == command.payloadGeneration) {
                    engine.setTuning(payload.tuning);
                    payload.tuning.reset();
                    payload.busy.store(false, std::memory_order_release);
                }
            }
            break;
        case RealtimeCommandType::LoadCartridge:
            if (command.payloadIndex < realtimePayloads.size()) {
                auto& payload = realtimePayloads[command.payloadIndex];
                if (payload.busy.load(std::memory_order_acquire)
                    && payload.generation == command.payloadGeneration) {
                    engine.loadCartridge(payload.cartridge);
                    engine.setCurrentProgram(command.intValue);
                    payload.busy.store(false, std::memory_order_release);
                }
            }
            break;
        case RealtimeCommandType::CloneState:
            if (command.payloadIndex < realtimePayloads.size()) {
                auto& payload = realtimePayloads[command.payloadIndex];
                if (payload.busy.load(std::memory_order_acquire)
                    && payload.generation == command.payloadGeneration) {
                    engine.setEngineType(payload.engineType);
                    engine.setCurrentProgram(payload.currentProgram);
                    engine.copyStateFrom(payload.data, payload.controllers, payload.cartridge, &payload.functionBank);
                    engine.setMonoMode(payload.monoMode);
                    payload.busy.store(false, std::memory_order_release);
                }
            }
            break;
        case RealtimeCommandType::LoadVoice:
            if (command.payloadIndex < realtimePayloads.size()) {
                auto& payload = realtimePayloads[command.payloadIndex];
                if (payload.busy.load(std::memory_order_acquire)
                    && payload.generation == command.payloadGeneration) {
                    engine.updateProgramFromSysex(payload.voiceSysex);
                    payload.busy.store(false, std::memory_order_release);
                }
            }
            break;
        case RealtimeCommandType::Panic: break;
    }
}

bool DexedAudioProcessor::enqueueCartridgeCommand(uint8_t slot, const Cartridge& cartridge) noexcept
{
    for (uint8_t index = 0; index < realtimePayloads.size(); ++index) {
        auto& payload = realtimePayloads[index];
        bool expected = false;
        if (!payload.busy.compare_exchange_strong(expected, true, std::memory_order_acquire))
            continue;

        payload.cartridge = cartridge;
        ++payload.generation;
        const auto generation = payload.generation;
        if (enqueueRealtimeCommand({ RealtimeCommandType::LoadCartridge, slot, (int16_t) currentProgram, 0.0f, index, generation }))
            return true;

        payload.busy.store(false, std::memory_order_release);
        return false;
    }
    realtimeQueueOverflows.fetch_add(1, std::memory_order_relaxed);
    return false;
}

bool DexedAudioProcessor::enqueueCloneCommand(uint8_t sourceSlot, uint8_t destinationSlot) noexcept
{
    if (sourceSlot >= tx816Tf1Engines.size() || destinationSlot >= tx816Tf1Engines.size()
        || tx816Tf1Engines[sourceSlot] == nullptr || tx816Tf1Engines[destinationSlot] == nullptr)
        return false;

    return enqueueStateSnapshot(destinationSlot, *tx816Tf1Engines[sourceSlot]);
}

bool DexedAudioProcessor::enqueueVoiceCommand(uint8_t slot, const uint8_t* voice) noexcept
{
    if (voice == nullptr)
        return false;
    for (uint8_t index = 0; index < realtimePayloads.size(); ++index) {
        auto& payload = realtimePayloads[index];
        bool expected = false;
        if (!payload.busy.compare_exchange_strong(expected, true, std::memory_order_acquire))
            continue;
        memcpy(payload.voiceSysex, voice, sizeof(payload.voiceSysex));
        ++payload.generation;
        const auto generation = payload.generation;
        if (enqueueRealtimeCommand({ RealtimeCommandType::LoadVoice, slot, 0, 0.0f, index, generation }))
            return true;
        payload.busy.store(false, std::memory_order_release);
        return false;
    }
    realtimeQueueOverflows.fetch_add(1, std::memory_order_relaxed);
    return false;
}

bool DexedAudioProcessor::enqueueTuningCommand(uint8_t slot, std::shared_ptr<TuningState> tuning) noexcept
{
    for (uint8_t index = 0; index < realtimePayloads.size(); ++index) {
        auto& payload = realtimePayloads[index];
        bool expected = false;
        if (!payload.busy.compare_exchange_strong(expected, true, std::memory_order_acquire))
            continue;
        payload.tuning = tuning;
        ++payload.generation;
        const auto generation = payload.generation;
        if (enqueueRealtimeCommand({ RealtimeCommandType::SetTuning, slot, 0, 0.0f, index, generation }))
            return true;
        payload.tuning.reset();
        payload.busy.store(false, std::memory_order_release);
        return false;
    }
    realtimeQueueOverflows.fetch_add(1, std::memory_order_relaxed);
    return false;
}

bool DexedAudioProcessor::enqueueStateSnapshot(uint8_t slot, const Tx816Tf1Engine& source) noexcept
{
    if (slot >= tx816Tf1Engines.size())
        return false;
    for (uint8_t index = 0; index < realtimePayloads.size(); ++index) {
        auto& payload = realtimePayloads[index];
        bool expected = false;
        if (!payload.busy.compare_exchange_strong(expected, true, std::memory_order_acquire))
            continue;
        source.copyStateTo(payload.data, payload.controllers, payload.cartridge, &payload.functionBank);
        payload.currentProgram = source.getCurrentProgram();
        payload.engineType = source.getEngineType();
        payload.monoMode = source.isMonoMode();
        ++payload.generation;
        const auto generation = payload.generation;
        if (enqueueRealtimeCommand({ RealtimeCommandType::CloneState, slot, 0, 0.0f, index, generation }))
            return true;
        payload.busy.store(false, std::memory_order_release);
        return false;
    }
    realtimeQueueOverflows.fetch_add(1, std::memory_order_relaxed);
    return false;
}

//==============================================================================
// This creates new instances of the plugin..
AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new DexedAudioProcessor();
}

bool DexedAudioProcessor::getNextEvent(MidiBuffer::Iterator* iter,const int samplePos) {
	if (hasMidiMessage && midiEventPos <= samplePos) {
		*midiMsg = *nextMidi;
		hasMidiMessage = iter->getNextEvent(*nextMidi, midiEventPos);
		return true;
	}
	return false;
}

void DexedAudioProcessor::syncSelectedTf1ToProcessor() {
    if (realtimeReady) {
        applyPublishedAudioState();
        const auto slot = (uint8_t) tx816Rack.selectedSlot;
        auto& snapshot = editorSnapshots[slot];
        if (!snapshot.busy.test_and_set(std::memory_order_acquire)) {
            memcpy(data, snapshot.data, sizeof(data));
            controllers = snapshot.controllers;
            currentCart = snapshot.cartridge;
            engineType = (uint32_t) snapshot.engineType;
            monoMode = snapshot.monoMode;
            snapshot.busy.clear(std::memory_order_release);
        }
        currentProgram = tx816Rack.slots[(size_t) slot].program;
        currentCart.getProgramNames(programNames);
        return;
    }

    auto* engine = tx816Tf1Engines[(size_t) tx816Rack.selectedSlot].get();

    if (engine == nullptr)
        return;

    engine->copyStateTo(data, controllers, currentCart);
    engineType = (uint32_t) engine->getEngineType();
    setEngineType((int) engineType);
    currentProgram = engine->getCurrentProgram();
    currentCart.getProgramNames(programNames);
    monoMode = engine->isMonoMode();
}

void DexedAudioProcessor::syncProcessorToSelectedTf1() {
    if (realtimeReady) {
        // The editor copy changed (e.g. operator/envelope paste): send the
        // voice to the selected TF1 through the realtime queue.
        loadVoiceIntoSelectedTf1(data);
        return;
    }

    auto* engine = tx816Tf1Engines[(size_t) tx816Rack.selectedSlot].get();

    if (engine == nullptr)
        return;

    engine->copyStateFrom(data, controllers, currentCart);
    currentProgram = engine->getCurrentProgram();
    tx816Rack.setSlotProgram(tx816Rack.selectedSlot, currentProgram, engine->getProgramName(currentProgram));
}

void DexedAudioProcessor::processMidiMessage(const MidiMessage *msg) {
    if ( msg->isSysEx() ) {
        handleIncomingMidiMessage(NULL, *msg);
        return;
    }

    const uint8 *buf  = msg->getRawData();
    uint8_t cmd = buf[0];
    uint8_t cf0 = cmd & 0xf0;
    auto channel = msg->getChannel();

    if( controllers.mpeEnabled && channel != 1 &&
        (
            (cf0 == 0xb0 && buf[1] == 74 ) || //timbre
            (cf0 == 0xd0 ) || // aftertouch
            (cf0 == 0xe0 ) // pb
            )
        )
    {
        // OK so find my voice index
        int voiceIndex = -1;
        for( int i=0; i<MAX_ACTIVE_NOTES; ++i )
        {
            if( voices[i].keydown && voices[i].channel == channel )
            {
                voiceIndex = i;
                break;
            }
        }
        if( voiceIndex >= 0 )
        {
            int i = voiceIndex;
            switch(cf0) {
            // THIS IS COMMENTED SINCE mepTimbre and mpePressure is not used
            // case 0xb0:
            //     voices[i].mpeTimbre = (int)buf[2];
            //     voices[i].dx7_note->mpeTimbre = (int)buf[2];
            //     break;
            // case 0xd0:
            //     voices[i].mpePressure = (int)buf[1];
            //     voices[i].dx7_note->mpePressure = (int)buf[1];
            //     break;
            case 0xe0:
                voices[i].mpePitchBend = (int)( buf[1] | (buf[2] << 7) );
                voices[i].dx7_note->mpePitchBend = (int)( buf[1] | ( buf[2] << 7 ) );
                break;
            }
        }
    }
    else
    {
        switch(cmd & 0xf0) {
        case 0x80 :
            keyup(channel, buf[1], buf[2]);
        return;

        case 0x90 :
            if (!synthTuningState->is_standard_tuning() || !buf[2] ||
                !MTS_HasMaster(mtsClient) || !MTS_ShouldFilterNote(mtsClient, buf[1], channel - 1))
                keydown(channel, buf[1], buf[2]);
        return;
            
        case 0xb0 : {
            int ctrl = buf[1];
            int value = buf[2];
                switch(ctrl) {
                case 1:
                    controllers.modwheel_cc = value;
                    controllers.refresh();
                    break;
                case 2:
                    controllers.breath_cc = value;
                    controllers.refresh();
                    break;
                case 4:
                    controllers.foot_cc = value;
                    controllers.refresh();
                    break;
                case 5:
                    controllers.portamento_cc = value;
                    break;
                case 64:
                    sustain = value > 63;
                    if (!sustain) {
                        for (int note = 0; note < MAX_ACTIVE_NOTES; note++) {
                            if (voices[note].sustained && !voices[note].keydown) {
                                voices[note].dx7_note->keyup();
                                voices[note].sustained = false;
                            }
                        }
                    }
                    break;
                case 65:
                    controllers.portamento_enable_cc = value >= 64;
                    break;
                case 120:
                    panic();
                    break;
                case 123:
                    for (int note = 0; note < MAX_ACTIVE_NOTES; note++) {
                        if (voices[note].keydown)
                            keyup(channel, voices[note].midi_note, 0);
                    }
                    break;
                default:
                    TRACE("handle channel %d CC %d = %d", channel, ctrl, value);
                    int channel_cc = (channel << 8) | ctrl;
                    if ( mappedMidiCC.contains(channel_cc) ) {
                        Ctrl *linkedCtrl = mappedMidiCC[channel_cc];
                        
                        // We are not publishing this in the DSP thread, moving that in the
                        // event thread
                        linkedCtrl->publishValueAsync((float) value / 127);
                    }
                    // this is used to notify the dialog that a CC value was received.
                    lastCCUsed.setValue(channel_cc);
                }
            }
            return;
            
        case 0xc0 :
            setCurrentProgram(buf[1]);
            return;
            
        case 0xd0 :
            controllers.aftertouch_cc = buf[1];
            controllers.refresh();
            return;
        
		case 0xe0 :
			controllers.values_[kControllerPitch] = buf[1] | (buf[2] << 7);
            return;
        }
    }
}

#define ACT(v) (v.keydown ? v.midi_note : -1)

int DexedAudioProcessor::chooseNote(uint8_t pitch) {
    // order of preference:
    // 1. a note that is not playing
    // 2. a note with its key up, playing the same pitch
    // 3. a note with its key up, playing a different pitch
    // 4. a note with its key down, playing the same pitch
    // 5. a note with its key down, playing a different pitch
    // break ties by preferring note with least recent keydown
    int bestNote = currentNote;
    int bestScore = -1;
    int note = currentNote;
    for (int i=0; i<MAX_ACTIVE_NOTES; i++) {
        int score = 0;
        if ( !voices[note].dx7_note->isPlaying() ) score += 4;
        if ( !voices[note].keydown ) score += 2;
        if ( voices[note].midi_note == pitch ) score += 1;
        if ( (score > bestScore) || (score == bestScore && voices[note].keydown_seq < voices[bestNote].keydown_seq) ) {
            bestNote = note;
            bestScore = score;
        }
        note = (note + 1) % MAX_ACTIVE_NOTES;
    }
    return bestNote;
}

void DexedAudioProcessor::keydown(uint8_t channel, uint8_t pitch, uint8_t velo) {
    if ( velo == 0 ) {
        keyup(channel, pitch, velo);
        return;
    }

    pitch += tuningTranspositionShift();
    
    if ( normalizeDxVelocity ) {
        velo = ((float)velo) * 0.7874015; // 100/127
    }
  

    if( controllers.mpeEnabled ) {
        int note = currentNote;
        for( int i=0; i<MAX_ACTIVE_NOTES; ++i ) {
            if( voices[note].keydown && voices[note].channel == channel )
            {
                // If we get two keydowns on the same channel we are getting information from a non-mpe device
                controllers.mpeEnabled = false;
            }
            note = (note + 1) % MAX_ACTIVE_NOTES;
        }
    }

    bool triggerLfo = true;
    for (int i=0; i<MAX_ACTIVE_NOTES; i++) {
        if ( voices[i].keydown ) {
            triggerLfo = false;
            break;
        }
    }
    if ( triggerLfo ) {
        lfo.keydown();
    }

    int note = chooseNote(pitch);

    currentNote = (note + 1) % MAX_ACTIVE_NOTES;
    voices[note].channel = channel;
    voices[note].midi_note = pitch;
    voices[note].velocity = velo;
    voices[note].sustained = sustain;
    voices[note].keydown = true;
    voices[note].keydown_seq = nextKeydownSeq++;
    // to avoid click, don't sync oscillators when voice stealing
    bool voice_steal = voices[note].dx7_note->isPlaying();
    voices[note].dx7_note->init(data, pitch, velo, channel, &controllers);
    if ( data[136] && !voice_steal ) {
        voices[note].dx7_note->oscSync();
    }
    if ( (voices[lastActiveVoice].midi_note != -1 && controllers.portamento_enable_cc)
       && controllers.portamento_cc > 0 ) {
        voices[note].dx7_note->initPortamento(*voices[lastActiveVoice].dx7_note);
    }

    if ( monoMode ) {
        for(int i=0; i<MAX_ACTIVE_NOTES; i++) {            
            if ( voices[i].live ) {
                // all keys are up, only transfer signal
                if ( ! voices[i].keydown ) {
                    voices[i].live = false;
                    voices[note].dx7_note->transferSignal(*voices[i].dx7_note);
                    break;
                }
                if ( voices[i].midi_note < pitch ) {
                    voices[i].live = false;
                    voices[note].dx7_note->transferState(*voices[i].dx7_note);
                    break;
                }
                return;
            }
        }
    }
    else if ( !data[136] ) {
        // if another note at the same pitch is playing, transfer phase
        // to avoid unpredictable destructive interference. this can cause
        // clicking when voice stealing, but we've tried to choose a voice
        // to steal that will minimise the chances of clicking
        for(int i=0; i<MAX_ACTIVE_NOTES; i++) {
            if ( i != note && voices[i].dx7_note->isPlaying() && voices[i].midi_note == pitch ) {
                voices[note].dx7_note->transferPhase(*voices[i].dx7_note);
                break;
            }
        }
    }

 
    voices[note].live = true;
    lastActiveVoice = note;
	//TRACE("activate %d [ %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d ]", pitch, ACT(voices[0]), ACT(voices[1]), ACT(voices[2]), ACT(voices[3]), ACT(voices[4]), ACT(voices[5]), ACT(voices[6]), ACT(voices[7]), ACT(voices[8]), ACT(voices[9]), ACT(voices[10]), ACT(voices[11]), ACT(voices[12]), ACT(voices[13]), ACT(voices[14]), ACT(voices[15]));
}

void DexedAudioProcessor::keyup(uint8_t chan, uint8_t pitch, uint8_t velo) {
    pitch += tuningTranspositionShift();

    int note;
    for (note=0; note<MAX_ACTIVE_NOTES; ++note) {
        if ( ( ( controllers.mpeEnabled && voices[note].channel == chan ) || // MPE node - find voice by channel
               (!controllers.mpeEnabled && voices[note].midi_note == pitch ) ) && // regular mode find voice by pitch
             voices[note].keydown ) // but still only grab the one which is keydown
        {
            voices[note].keydown = false;
			//TRACE("deactivate %d [ %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d ]", pitch, ACT(voices[0]), ACT(voices[1]), ACT(voices[2]), ACT(voices[3]), ACT(voices[4]), ACT(voices[5]), ACT(voices[6]), ACT(voices[7]), ACT(voices[8]), ACT(voices[9]), ACT(voices[10]), ACT(voices[11]), ACT(voices[12]), ACT(voices[13]), ACT(voices[14]), ACT(voices[15]));
            break;
        }
    }
    
    // note not found ?
    if ( note >= MAX_ACTIVE_NOTES ) {
		TRACE("note found ??? %d [ %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d ]", pitch, ACT(voices[0]), ACT(voices[1]), ACT(voices[2]), ACT(voices[3]), ACT(voices[4]), ACT(voices[5]), ACT(voices[6]), ACT(voices[7]), ACT(voices[8]), ACT(voices[9]), ACT(voices[10]), ACT(voices[11]), ACT(voices[12]), ACT(voices[13]), ACT(voices[14]), ACT(voices[15]));
        return;
    }
    
    if ( monoMode ) {
        int highNote = -1;
        int target = 0;
        for (int i=0; i<MAX_ACTIVE_NOTES;i++) {
            if ( voices[i].keydown && voices[i].midi_note > highNote ) {
                target = i;
                highNote = voices[i].midi_note;
            }
        }
        
        if ( highNote != -1 && voices[note].live ) {
            voices[note].live = false;
            voices[target].live = true;
            voices[target].dx7_note->transferState(*voices[note].dx7_note);
        }
    }
    
    if ( sustain ) {
        voices[note].sustained = true;
    } else {
        voices[note].dx7_note->keyup();
    }
}

int DexedAudioProcessor::tuningTranspositionShift()
{
    if( synthTuningState->is_standard_tuning() || ! controllers.transpose12AsScale )
        return data[144] - 24;
    else
    {
        int d144 = data[144];
        if( d144 % 12 == 0 )
        {
            int oct = (d144 - 24) / 12;
            int res = oct * synthTuningState->scale_length();
            return res;
        }
        else
            return data[144] - 24;
    }
}

void DexedAudioProcessor::panic() {
    // Never touch the TF1 engines from the message thread while audio runs.
    for (size_t slot = 0; slot < tx816Tf1Engines.size(); ++slot) {
        if (tx816Tf1Engines[slot] == nullptr)
            continue;
        if (realtimeReady)
            enqueueRealtimeCommand({ RealtimeCommandType::Panic, (uint8_t) slot, 0, 0.0f });
        else
            tx816Tf1Engines[slot]->panic();
    }

    for(int i=0;i<MAX_ACTIVE_NOTES;i++) {
        voices[i].midi_note = -1;
        voices[i].keydown = false;
        voices[i].live = false;
        if ( voices[i].dx7_note != NULL ) {
            voices[i].dx7_note->oscSync();
        }
    }
    keyboardState.reset();
}

void DexedAudioProcessor::handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) {
    const bool fromExternalMidi = source != nullptr;
    if ( message.isActiveSense() ) 
        return;

#ifdef IMPLEMENT_MidiMonitor
    sysexComm.inActivity = true; // indicate to MidiMonitor that a MIDI messages (other than Active Sense) is received
#endif //IMPLEMENT_MidiMonitor

    const uint8 *buf = message.getRawData();
    int sz = message.getRawDataSize();

    //TRACE("%X %X %X %X %X %X", buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], buf[6]);

    if ( ! message.isSysEx() )
        return;

    // test if it is a Yamaha Sysex
    if ( buf[1] != 0x43 ) {
        TRACE("not a yamaha sysex %d", buf[1]);
        return;
    }

    int substatus = buf[2] >> 4;
    switch(substatus) {
        case 0 : {
            // single voice dump
            if ( buf[3] == 0 ) {
                if ( sz < 156 ) {
                    TRACE("wrong single voice datasize %d", sz);
                    return;
                }
                if ( updateProgramFromSysex(buf + 6) )
                    TRACE("bad checksum when updating program from sysex message");
                if (!fromExternalMidi)
                    tx816Rack.noteParameterChange(tx816Rack.selectedSlot);
            }

            // 32 voice dump
            if ( buf[3] == 9 ) {
                if ( sz < 4104 ) {
                    TRACE("wrong 32 voice dump data size %d", sz);
                    return;
                }

                Cartridge received;
                if ( received.load(buf, sz) == 0 ) {
                    loadCartridge(received);
                    setCurrentProgram(0);
                    if (!fromExternalMidi)
                        tx816Rack.noteParameterChange(tx816Rack.selectedSlot);
                }
            }
        }
        break;
        case 1 : {
            // parameter change
            if ( sz < 7 ) {
            TRACE("wrong single voice datasize %d", sz);
            return;
            }

            uint8 offset = (buf[3] << 7) + buf[4];
            uint8 value = buf[5];

            TRACE("parameter change message offset:%d value:%d", offset, value);

            if ( offset > 155 ) {
                TRACE("wrong offset size");
                return;
            }

            if ( offset == 155 ) {
                unpackOpSwitch(value);
            } else {
                setDxValue(offset, value);
            }
            if (!fromExternalMidi)
                tx816Rack.noteParameterChange(tx816Rack.selectedSlot);
        }
        break;
        case 2: {
            if ( buf[3] == 0 ) {
                // single voice request
                sendCurrentSysexProgram();
            } else if ( buf[3] == 9 ) {
                // cart request
                sendCurrentSysexCartridge();
            } else {
                TRACE("Unknown voice request: %d", buf[3]);
            }
        }
        return;

        default: {
            TRACE("unknown sysex substatus: %d", substatus);
        }
        return;
    }

    if (!fromExternalMidi) {
        forceRefreshUI = true;
        triggerAsyncUpdate();
    }
}

int DexedAudioProcessor::getEngineType() {
    return engineType;
}

void DexedAudioProcessor::setEngineType(int tp) {
    juce::ignoreUnused(tp);
    tp = DEXED_ENGINE_MARKI;

    if (realtimeReady) {
        enqueueRealtimeCommand({ RealtimeCommandType::SetEngine,
                                 (uint8_t) tx816Rack.selectedSlot,
                                 (int16_t) tp,
                                 0.0f });
    }

    controllers.core = &engineMkI;
    engineType = tp;
}

void DexedAudioProcessor::setTx816SelectedSlot(int slot) {
    auto* oldEngine = tx816Tf1Engines[(size_t) tx816Rack.selectedSlot].get();
    if (oldEngine != nullptr)
        tx816Rack.setSlotProgram(tx816Rack.selectedSlot, oldEngine->getCurrentProgram(), oldEngine->getProgramName(oldEngine->getCurrentProgram()));

    tx816Rack.setSelectedSlot(slot);
    syncSelectedTf1ToProcessor();
    tx816Rack.updateSelectedSlotFromDexed(currentProgram, getProgramName(currentProgram), vuSignal);
    forceRefreshUI = true;
    triggerAsyncUpdate();
}

void DexedAudioProcessor::handleTx816SlotAction(int slot, int action) {
    setTx816SelectedSlot(slot);

    auto& tf1 = tx816Rack.slots[(size_t) tx816Rack.selectedSlot];

    switch (action) {
        case 1:
            tx816Rack.setSlotEnabled(slot, ! tf1.enabled);
            panic();
            break;
        case 2:
            tx816Rack.setSlotCommonMode(slot, ! tf1.commonMode);
            panic();
            break;
        case 3:
            tx816Rack.setSlotMemoryProtect(slot, ! tf1.memoryProtect);
            break;
        case 4:
            tx816Rack.setSlotMidiChannel(slot, tf1.midiChannel == 1 ? 16 : tf1.midiChannel - 1);
            panic();
            break;
        case 5:
            tx816Rack.setSlotMidiChannel(slot, tf1.midiChannel == 16 ? 1 : tf1.midiChannel + 1);
            panic();
            break;
        default:
            setTx816SelectedSlot(slot);
            return;
    }

    forceRefreshUI = true;
    triggerAsyncUpdate();
}

void DexedAudioProcessor::setTx816SlotProgram(int slot, int program) {
    slot = juce::jlimit(0, Tx816RackState::numSlots - 1, slot);
    program = juce::jlimit(0, 31, program);
    if (slot != tx816Rack.selectedSlot)
        setTx816SelectedSlot(slot);
    auto* engine = tx816Tf1Engines[(size_t) slot].get();

    if (engine != nullptr) {
        if (realtimeReady)
            enqueueRealtimeCommand({ RealtimeCommandType::SetProgram, (uint8_t) slot, (int16_t) program, 0.0f });
        else
            engine->setCurrentProgram(program);

        // Editor copy of the selected TF1 follows the new program at once.
        currentProgram = program;
        currentCart.unpackProgram(data, program);
        unpackOpSwitch(0x3f);
        tx816Rack.setSlotProgram(slot, program, getProgramName(program));
    }

    forceRefreshUI = true;
    triggerAsyncUpdate();
}

void DexedAudioProcessor::loadTx816SlotCartridge(int slot, File file) {
    slot = juce::jlimit(0, Tx816RackState::numSlots - 1, slot);
    if (tx816Rack.slots[(size_t) slot].memoryProtect)
        return;

    Cartridge cart;
    if (cart.load(file) < 0)
        return;

    tx816Rack.setSelectedSlot(slot);
    currentCart = cart;
    activeFileCartridge = file;

    auto* engine = tx816Tf1Engines[(size_t) tx816Rack.selectedSlot].get();
    if (engine != nullptr) {
        engine->loadCartridge(cart);
        engine->setCurrentProgram(0);
        syncSelectedTf1ToProcessor();
        tx816Rack.setSlotProgram(slot, engine->getCurrentProgram(), engine->getProgramName(engine->getCurrentProgram()));
    }

    forceRefreshUI = true;
    triggerAsyncUpdate();
}

void DexedAudioProcessor::setTx816SlotPan(int slot, float pan) {
    tx816Rack.setSlotPan(slot, pan);
    tx816MasterPresetEdited = true;
    forceRefreshUI = true;
}

void DexedAudioProcessor::setTx816SlotVolume(int slot, float volume) {
    tx816Rack.setSlotOutputLevel(slot, volume);
    forceRefreshUI = true;
}

void DexedAudioProcessor::setTx816SlotTune(int slot, float cents) {
    slot = juce::jlimit(0, Tx816RackState::numSlots - 1, slot);
    tx816MasterPresetEdited = true;
    tx816Rack.setSlotTuneCents(slot, cents);
    const float preciseCents = tx816Rack.slots[(size_t) slot].tuneCents;
    if (realtimeReady)
        enqueueRealtimeCommand({ RealtimeCommandType::SetTune, (uint8_t) slot, 0, preciseCents });
    else if (tx816Tf1Engines[(size_t) slot] != nullptr)
        tx816Tf1Engines[(size_t) slot]->setRackDetuneCents(preciseCents);

    forceRefreshUI = true;
}

void DexedAudioProcessor::cloneTx816Slot(int sourceSlot, int destSlot) {
    sourceSlot = juce::jlimit(0, Tx816RackState::numSlots - 1, sourceSlot);
    destSlot = juce::jlimit(0, Tx816RackState::numSlots - 1, destSlot);

    if (tx816Rack.slots[(size_t) destSlot].memoryProtect)
        return;

    if (sourceSlot == destSlot || tx816Tf1Engines[(size_t) sourceSlot] == nullptr || tx816Tf1Engines[(size_t) destSlot] == nullptr)
        return;

    if (realtimeReady && !enqueueCloneCommand((uint8_t) sourceSlot, (uint8_t) destSlot))
        return;
    if (!realtimeReady) {
        uint8_t clonedData[161];
        Controllers clonedControllers;
        Cartridge clonedCart;
        Tx816Tf1Engine::FunctionBank clonedFunctionBank;
        tx816Tf1Engines[(size_t) sourceSlot]->copyStateTo(clonedData, clonedControllers, clonedCart, &clonedFunctionBank);
        tx816Tf1Engines[(size_t) destSlot]->setCurrentProgram(tx816Tf1Engines[(size_t) sourceSlot]->getCurrentProgram());
        tx816Tf1Engines[(size_t) destSlot]->copyStateFrom(clonedData, clonedControllers, clonedCart, &clonedFunctionBank);
    }
    tx816Rack.slots[(size_t) destSlot] = tx816Rack.slots[(size_t) sourceSlot];
    setTx816SlotTune(destSlot, tx816Rack.slots[(size_t) destSlot].tuneCents);
    setTx816SlotReverb(destSlot, tx816Rack.slots[(size_t) destSlot].reverbEnabled);
    tx816Rack.setSelectedSlot(destSlot);
    syncSelectedTf1ToProcessor();
    forceRefreshUI = true;
    triggerAsyncUpdate();
}

void DexedAudioProcessor::unloadTx816Slot(int slot) {
    slot = juce::jlimit(0, Tx816RackState::numSlots - 1, slot);
    tx816Rack.setSlotEnabled(slot, false);

    if (tx816Tf1Engines[(size_t) slot] != nullptr)
        tx816Tf1Engines[(size_t) slot]->panic();

    forceRefreshUI = true;
    triggerAsyncUpdate();
}

void DexedAudioProcessor::loadTx816GlobalStack(int program) {
    const int sourceSlot = tx816Rack.selectedSlot;
    auto* sourceEngine = tx816Tf1Engines[(size_t) sourceSlot].get();
    if (sourceEngine == nullptr)
        return;

    Cartridge sourceCart;
    uint8_t sourceData[161];
    Controllers sourceControllers;
    Tx816Tf1Engine::FunctionBank sourceFunctionBank;
    sourceEngine->copyStateTo(sourceData, sourceControllers, sourceCart, &sourceFunctionBank);
    program = juce::jlimit(0, 31, program);

    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        tx816Rack.setSlotOutputLevel(slot, 0.14f);
        if (tx816Rack.slots[(size_t) slot].memoryProtect)
            continue;

        tx816Rack.setSlotEnabled(slot, true);
        tx816Rack.setSlotCommonMode(slot, true);
        if (auto* engine = tx816Tf1Engines[(size_t) slot].get()) {
            engine->setCurrentProgram(program);
            engine->copyStateFrom(sourceData, sourceControllers, sourceCart, &sourceFunctionBank);
            engine->setCurrentProgram(program);
            engine->setRackDetuneCents(tx816Rack.slots[(size_t) slot].tuneCents);
            tx816Rack.slots[(size_t) slot].keyLow = engine->getKeyLow();
            tx816Rack.slots[(size_t) slot].keyHigh = engine->getKeyHigh();
            tx816Rack.setSlotProgram(slot, engine->getCurrentProgram(), engine->getProgramName(engine->getCurrentProgram()));
        }
    }

    currentCart = sourceCart;
    currentCart.getProgramNames(programNames);
    currentProgram = program;
    tx816Rack.setSelectedSlot(sourceSlot);
    forceRefreshUI = true;
    triggerAsyncUpdate();
}

namespace {
// Built-in master (rack) presets. They are mixer-only: they never load or copy
// voices, cartridges, banks or TF1 Function Memories. NaN = keep the value.
// hw: -1 keep the output stage, 0 original TF1, 1 clean converter, 2 worn unit.
// reverb: -1 keep, 0 all off, 1 all on.
struct BuiltinRackPreset
{
    const char* category;
    const char* name;
    float pan[Tx816RackState::numSlots];
    float detune[Tx816RackState::numSlots];
    int hw;
    int reverb;
};

constexpr float kStep = 1.2f; // TF1 TUNE MASTER PITCH step, cents

// Design rules (see smoke tests): detunes are small and centred on 0 so the
// stack never drifts sharp or flat as a whole; each side of the stereo field
// holds both sharp and flat modules so neither speaker is out of tune; no two
// modules are more than 15 cents apart (beyond that a stack turns into a
// honky-tonk piano); Accurate presets use the TF1's own 1.2-cent TUNE MASTER
// PITCH steps, Creative presets use uneven continuous values so the beating
// never realigns into a periodic "whoosh".
const BuiltinRackPreset builtinRackPresets[] = {
    // 0 - kept at index 0 for saved sessions/tests
    { "Raw", "TX816 RAW (all centre, no detune)",
      { 0, 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0, 0 }, -1, -1 },
    // 1 - bundled wide_sound.tx816rack (pans only, no detune)
    { "Neutral", "Wide Sound (pan only)", {}, {}, -1, -1 },
    // 2 - eight XLR outs fanned across a desk, +-3 tune steps, symmetric
    { "Accurate", "Studio Stack (8 outs, +-3 steps)",
      { -1.0f, -0.714f, -0.429f, -0.143f, 0.143f, 0.429f, 0.714f, 1.0f },
      { 0, 2 * kStep, -1 * kStep, 3 * kStep, -2 * kStep, 1 * kStep, -3 * kStep, 0 }, 0, -1 },
    // 3 - two-bus desk split
    { "Neutral", "Stereo Pairs (odd L / even R)",
      { -1, 1, -1, 1, -1, 1, -1, 1 }, { 0, 0, 0, 0, 0, 0, 0, 0 }, -1, -1 },
    // 4 - eight desk channels fanned out
    { "Neutral", "Console Spread (8 outs)",
      { -1.0f, -0.714f, -0.429f, -0.143f, 0.143f, 0.429f, 0.714f, 1.0f }, { 0, 0, 0, 0, 0, 0, 0, 0 }, -1, -1 },
    // 5
    { "Raw", "Clean Converter (ideal DAC, no noise)",
      { 0, 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0, 0 }, 1, 0 },
    // 6 - all eight outs summed to the centre of a mono desk
    { "Accurate", "Mono Desk Stack (+-2 steps)",
      { 0, 0, 0, 0, 0, 0, 0, 0 },
      { 0, 1 * kStep, -1 * kStep, 2 * kStep, -2 * kStep, 1 * kStep, -1 * kStep, 0 }, 0, -1 },
    // 7 - mirrored pairs: every left module has an opposite-tuned right partner
    { "Accurate", "Mirror Pairs (+-3 steps)",
      { -1.0f, 1.0f, -0.66f, 0.66f, -0.33f, 0.33f, -0.1f, 0.1f },
      { -1 * kStep, 1 * kStep, 2 * kStep, -2 * kStep, -3 * kStep, 3 * kStep, 1 * kStep, -1 * kStep }, 0, -1 },
    // 8 - modules 1-4 on the left bus, 5-8 on the right, interleaved tuning
    { "Accurate", "Two-Bus Thick (4 L + 4 R)",
      { -1, -1, -1, -1, 1, 1, 1, 1 },
      { -3 * kStep, -1 * kStep, 1 * kStep, 3 * kStep, -2 * kStep, 0, 2 * kStep, 1 * kStep }, 0, -1 },
    // 9
    { "Neutral", "Tight Centre (narrow, solid)",
      { -0.3f, -0.2f, -0.1f, -0.04f, 0.04f, 0.1f, 0.2f, 0.3f }, { 0, 0, 0, 0, 0, 0, 0, 0 }, -1, -1 },
    // 10
    { "Creative", "Ultra Wide Mirror",
      { -1, 1, -1, 1, -1, 1, -1, 1 },
      { -1.3f, 1.7f, 2.9f, -3.4f, -4.6f, 4.1f, 6.2f, -5.8f }, 0, -1 },
    // 11
    { "Creative", "Ensemble Wobble",
      { -1.0f, -0.714f, -0.429f, -0.143f, 0.143f, 0.429f, 0.714f, 1.0f },
      { -6.7f, 5.1f, -2.3f, 1.4f, -1.1f, 2.8f, -5.6f, 6.4f }, 0, -1 },
    // 12
    { "Creative", "Hall Stack (reverb on)",
      { -1.0f, -0.714f, -0.429f, -0.143f, 0.143f, 0.429f, 0.714f, 1.0f },
      { -2.1f, 1.3f, -0.7f, 2.6f, -2.4f, 0.8f, -1.5f, 1.9f }, 0, 1 },
    // 13
    { "Creative", "Worn Vintage Unit",
      { -1, 1, -1, 1, -1, 1, -1, 1 },
      { 0, 2 * kStep, -1 * kStep, 3 * kStep, -2 * kStep, 1 * kStep, -3 * kStep, 0 }, 2, -1 },
    // 14
    { "Creative", "Ethereal Wall (reverb on)",
      { -1.0f, -0.714f, -0.429f, -0.143f, 0.143f, 0.429f, 0.714f, 1.0f },
      { -4.3f, 3.1f, -1.7f, 0.9f, -0.6f, 2.3f, -3.4f, 3.9f }, 0, 1 },
};
constexpr int numBuiltinRackPresets = (int) (sizeof(builtinRackPresets) / sizeof(builtinRackPresets[0]));
}

int DexedAudioProcessor::getNumTx816BuiltinRackPresets() { return numBuiltinRackPresets; }

String DexedAudioProcessor::getTx816BuiltinRackPresetName(int index)
{
    return builtinRackPresets[juce::jlimit(0, numBuiltinRackPresets - 1, index)].name;
}

String DexedAudioProcessor::getTx816BuiltinRackPresetCategory(int index)
{
    return builtinRackPresets[juce::jlimit(0, numBuiltinRackPresets - 1, index)].category;
}

void DexedAudioProcessor::loadTx816BuiltinRackPreset(int presetIndex, int program) {
    juce::ignoreUnused(program);
    presetIndex = juce::jlimit(0, numBuiltinRackPresets - 1, presetIndex);

    if (presetIndex == 1) {
        // Wide Sound is a real bundled .tx816rack resource applied through the
        // same parser used for user-imported rack presets.
        const String embeddedWideSound = String::fromUTF8(
            reinterpret_cast<const char*>(BinaryData::wide_sound_tx816rack),
            BinaryData::wide_sound_tx816rackSize);
        if (auto preset = XmlDocument::parse(embeddedWideSound))
            applyTx816RackPresetXml(*preset);
        tx816MasterPresetName = builtinRackPresets[1].name;
        tx816MasterPresetEdited = false;
        return;
    }

    const auto& preset = builtinRackPresets[presetIndex];
    tx816MasterPresetName = preset.name;
    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        tx816Rack.setSlotPan(slot, preset.pan[slot]);
        setTx816SlotTune(slot, preset.detune[slot]);
        if (preset.reverb >= 0)
            setTx816SlotReverb(slot, preset.reverb == 1);
    }

    if (preset.hw >= 0) {
        Tx816HardwareOptions hw;
        if (preset.hw == 1) {
            hw.dacMode = 1; hw.companderError = 0.0f; hw.tdmMix = false; hw.noiseFloorDb = -120.0f;
        } else if (preset.hw == 2) {
            hw.companderError = 2.0f; hw.noiseFloorDb = -84.0f;
        }
        tx816Rack.hardwareOptions = hw;
    }

    tx816MasterPresetEdited = false;
    forceRefreshUI = true;
    triggerAsyncUpdate();
}

void DexedAudioProcessor::setTx816SlotReverb(int slot, bool enabled)
{
    slot = juce::jlimit(0, Tx816RackState::numSlots - 1, slot);
    tx816Rack.setSlotReverbEnabled(slot, enabled);
    enqueueRealtimeCommand({ RealtimeCommandType::SetReverb, (uint8_t) slot, 0, enabled ? 1.0f : 0.0f });
    forceRefreshUI = true;
}

void DexedAudioProcessor::setTx816HardwareModel(bool enabled)
{
    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        if (realtimeReady)
            enqueueRealtimeCommand({ RealtimeCommandType::SetHardwareModel, (uint8_t) slot, (int16_t) (enabled ? 1 : 0), 0.0f });
        else if (tx816Tf1Engines[(size_t) slot] != nullptr)
            tx816Tf1Engines[(size_t) slot]->setHardwareModel(enabled);
    }
}

void DexedAudioProcessor::setTx816RackReverb(bool enabled)
{
    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot)
        setTx816SlotReverb(slot, enabled);
}

void DexedAudioProcessor::setMonoMode(bool mode) {
    enqueueRealtimeCommand({ RealtimeCommandType::SetMono,
                             (uint8_t) tx816Rack.selectedSlot,
                             (int16_t) (mode ? 1 : 0),
                             0.0f });

    monoMode = mode;
}

// ====================================================================
bool DexedAudioProcessor::peekVoiceStatus() {
    auto* engine = tx816Tf1Engines[(size_t) tx816Rack.selectedSlot].get();
    if (engine != nullptr)
        return engine->peekVoiceStatus(voiceStatus);

    if ( currentNote == -1 )
        return false;

    // we are trying to find the last "keydown" note
    int note = currentNote;
    for (int i = 0; i < MAX_ACTIVE_NOTES; i++) {
        if (voices[note].keydown) {
            voices[note].dx7_note->peekVoiceStatus(voiceStatus);
            return true;
        }
        if ( --note < 0 )
            note = MAX_ACTIVE_NOTES-1;
    }

    // not found; try a live note
    note = currentNote;
    for (int i = 0; i < MAX_ACTIVE_NOTES; i++) {
        if (voices[note].live) {
            voices[note].dx7_note->peekVoiceStatus(voiceStatus);
            return true;
        }
        if ( --note < 0 )
            note = MAX_ACTIVE_NOTES-1;
    }

    return true;
}

const String DexedAudioProcessor::getInputChannelName (int channelIndex) const {
    return String (channelIndex + 1);
}

const String DexedAudioProcessor::getOutputChannelName (int channelIndex) const {
    return String (channelIndex + 1);
}

bool DexedAudioProcessor::isInputChannelStereoPair (int index) const {
    return true;
}

bool DexedAudioProcessor::isOutputChannelStereoPair (int index) const {
    return true;
}

bool DexedAudioProcessor::isBusesLayoutSupported(const BusesLayout &layouts) const {
    return layouts.getMainOutputChannelSet() == AudioChannelSet::mono()
                || layouts.getMainOutputChannelSet() == AudioChannelSet::stereo();
}

bool DexedAudioProcessor::acceptsMidi() const {
    return true;
}

bool DexedAudioProcessor::producesMidi() const {
    return false;
}

bool DexedAudioProcessor::silenceInProducesSilenceOut() const {
    return false;
}

double DexedAudioProcessor::getTailLengthSeconds() const {
    return 0.0;
}

const String DexedAudioProcessor::getName() const {
    return JucePlugin_Name;
}

//==============================================================================
bool DexedAudioProcessor::hasEditor() const {
    return true; // (change this to false if you choose to not supply an editor)
}

void DexedAudioProcessor::updateUI() {
    // notify host something has changed
    updateHostDisplay();
 
    AudioProcessorEditor *editor = getActiveEditor();
    if ( editor == NULL ) {
        return;
    }
	DexedAudioProcessorEditor *dexedEditor = (DexedAudioProcessorEditor *) editor;
    dexedEditor->updateUI();
}

AudioProcessorEditor* DexedAudioProcessor::createEditor() {
    AudioProcessorEditor* editor = new DexedAudioProcessorEditor (this);
    return editor;
}

void DexedAudioProcessor::setZoomFactor(float factor) {
    zoomFactor = factor;
}

void DexedAudioProcessor::handleAsyncUpdate() {
    applyPublishedAudioState();
    updateUI();
}

void dexed_trace(const char *source, const char *fmt, ...) {
    char output[4096];
    va_list argptr;
    va_start(argptr, fmt);
    vsnprintf(output, 4095, fmt, argptr);
    va_end(argptr);

    String dest;
    dest << source << " " << output;
    Logger::writeToLog(dest);
}

void DexedAudioProcessor::resetTuning(std::shared_ptr<TuningState> t)
{
    synthTuningState = t;
    synthTuningStateLast = t;
    if (realtimeReady) {
        for (uint8_t slot = 0; slot < tx816Tf1Engines.size(); ++slot)
            enqueueTuningCommand(slot, synthTuningState);
    } else {
        for (auto& engine : tx816Tf1Engines) {
            if (engine != nullptr)
                engine->setTuning(synthTuningState);
        }
    }
    for( int i=0; i<MAX_ACTIVE_NOTES; ++i )
        if( voices[i].dx7_note != nullptr )
            voices[i].dx7_note->tuning_state_ = synthTuningState;
}

void DexedAudioProcessor::retuneToStandard()
{
    currentSCLData = "";
    currentKBMData = "";
    resetTuning(createStandardTuning());
}

void DexedAudioProcessor::applySCLTuning() {
    FileChooser fc( "Please select a scale (.scl) file.", File(), "*.scl" );
    File s;

    // loop to enforce the proper selection
    for (;;) {
        // open file chooser dialog
        if (!fc.browseForFileToOpen())
            // User cancelled
            return;
        s = fc.getResult();

        // enforce file extenstion ''.scl''.
        // (reason: the extension ''.scl'' is mandatory according to 
        // ''https://www.huygens-fokker.org/scala/scl_format.html''
        if (s.getFileExtension() != ".scl") {
            AlertWindow::showMessageBox(AlertWindow::WarningIcon, "Invalid file type!", "Only files with the \".scl\" extension (in lowercase!) are allowed.");
            continue;
        }

        // enforce to select file below the max limit16KB sized files
        if (s.getSize() > MAX_SCL_KBM_FILE_SIZE) {
            std::string msg;
            msg = "File size exceeded the maximum limit of " + std::to_string(MAX_SCL_KBM_FILE_SIZE) + " bytes.";
            AlertWindow::showMessageBox(AlertWindow::WarningIcon, "File size error!", msg);
            continue;
        }

        // enforce to select non-empty file
        // TODO: check, whether zero sized files may occur indeed here; if not, delete this if-statement, please
        if (s.getSize() == 0) {
            std::string msg;
            msg = "File is empty.";
            AlertWindow::showMessageBox(AlertWindow::WarningIcon, "File size error!", msg);
            continue;
        }

        // try to apply the SCL file 
        applySCLTuning(s);

        // exit the loop
        break;
    }
}

void DexedAudioProcessor::applySCLTuning(File s) {
    std::string sclcontents = s.loadFileAsString().toStdString();
    applySCLTuning(sclcontents);
}

void DexedAudioProcessor::applySCLTuning(std::string sclcontents) {
    if( currentKBMData.size() < 1 )
    {
        auto t = createTuningFromSCLData( sclcontents );
        if (t != nullptr) {            
            resetTuning(t); // update tuning            
            currentSCLData = sclcontents; // remember this SCL data            
            synthTuningStateLast = t; // remember this whole state as a "last good working state"
        }
        else {            
            resetTuning(synthTuningStateLast); // revert to the "last good working state"
        }
    }
    else
    {
        auto t = createTuningFromSCLAndKBMData( sclcontents, currentKBMData );
        if (t != nullptr) {            
            resetTuning(t); // update tuning            
            currentSCLData = sclcontents; // remember this SCL data            
            synthTuningStateLast = t; // remember this whole state as a "last good working state"
        }
        else {            
            resetTuning(synthTuningStateLast); // revert to the "last good working state"
        }
    }
}

void DexedAudioProcessor::applyKBMMapping() {
    FileChooser fc( "Please select a keyboard map (.kbm) file.", File(), "*.kbm" );
    File s;

    // loop to enforce the proper selection
    for (;;) {
        // invoke file chooser dialog
        if (!fc.browseForFileToOpen())            
            return; // User cancelled
        s = fc.getResult();

        // enforce file extenstion ''.kbm''.
        // (reason: the extension ''.kbm'' is mandatory according to 
        // ''https://www.huygens-fokker.org/scala/scl_format.html''
        if (s.getFileExtension() != ".kbm") {
            AlertWindow::showMessageBox(AlertWindow::WarningIcon, "Invalid file type!", "Only files with the \".kbm\" extension (in lowercase!) are allowed.");
            continue;
        }

        // enforce to select file below the max limit16KB sized files
        if (s.getSize() > MAX_SCL_KBM_FILE_SIZE) {
            std::string msg;
            msg = "File size exceeded the maximum limit of " + std::to_string(MAX_SCL_KBM_FILE_SIZE) + " bytes.";
            AlertWindow::showMessageBox(AlertWindow::WarningIcon, "File size error!", msg);
            continue;
        }

        // enforce to select non-empty file
        // TODO: check, whether zero sized files may occur indeed here; if not, delete this if-statement, please
        if (s.getSize() == 0) {
            std::string msg;
            msg = "File is empty.";
            AlertWindow::showMessageBox(AlertWindow::WarningIcon, "File size error!", msg);
            continue;
        }

        // try to apply KBM mapping
        applyKBMMapping(s);

        // exit the loop
        break;
    }
}

void DexedAudioProcessor::applyKBMMapping( File s )
{
    std::string kbmcontents = s.loadFileAsString().toStdString();
    applyKBMMapping(kbmcontents);
}

void DexedAudioProcessor::applyKBMMapping(std::string kbmcontents) {  
    if( currentSCLData.size() < 1 ) {
        auto t = createTuningFromKBMData(kbmcontents);
        if (t != nullptr) {            
            resetTuning(t); // update tuning
            currentKBMData = kbmcontents; // remember this KBM data
            synthTuningStateLast = t; // remember this whole state as a "last good working state"
        } else {            
            resetTuning(synthTuningStateLast); // revert to the "last good working state"
        }
    } else {
        auto t = createTuningFromSCLAndKBMData( currentSCLData, kbmcontents );
        if (t != nullptr) {            
            resetTuning(t); // update tuning            
            currentKBMData = kbmcontents; // remember this KBM data            
            synthTuningStateLast = t; // remember this whole state as a "last good working state"
        } else {            
            resetTuning(synthTuningStateLast); // revert to "last good working state"
        }
    }
}

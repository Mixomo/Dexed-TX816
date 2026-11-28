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

#ifndef PLUGINPROCESSOR_H_INCLUDED
#define PLUGINPROCESSOR_H_INCLUDED

#include "JuceHeader.h"

#include "msfa/controllers.h"
#include "msfa/dx7note.h"
#include "msfa/lfo.h"
#include "msfa/synth.h"
#include "msfa/fm_core.h"
#include "msfa/tuning.h"
#include "PluginParam.h"
#include "PluginData.h"
#include "PluginFx.h"
#include "SysexComm.h"
#include "EngineMkI.h"
#include "EngineOpl.h"
#include "Tx816RackState.h"
#include "Tx816Tf1Engine.h"

#include <array>
#include <atomic>

struct ProcessorVoice {
    int channel;
    int midi_note;
    int velocity;
    bool keydown;
    bool sustained;
    bool live;
    int32_t keydown_seq;

    int mpePitchBend;
    Dx7Note *dx7_note;
};

enum DexedEngineResolution {
    DEXED_ENGINE_MODERN,
    DEXED_ENGINE_MARKI,
    DEXED_ENGINE_OPL
};

/// Maximum allowed size for SCL and KBM files.
/// (COMMENT: Since none of the 5175 .scl files in the Scala archive
/// at https://www.huygens-fokker.org/scala/downloads.html#scales
/// exceed 6 KB (in 25th Mar 2024), a maximum size of 16 KB appears
/// to be a practical choice.)
const int MAX_SCL_KBM_FILE_SIZE = 16384;

//==============================================================================
/**
*/
class DexedAudioProcessor  : public AudioProcessor, public AsyncUpdater, public MidiInputCallback
{
    enum class RealtimeCommandType : uint8_t { SetDxValue, SetProgram, SetMono, SetTune, SetEngine, SetReverb, SetHardwareModel, SetTuning, LoadCartridge, CloneState, LoadVoice, Panic };
    struct RealtimeCommand {
        RealtimeCommandType type {};
        uint8_t slot {};
        int16_t intValue {};
        float floatValue {};
        uint8_t payloadIndex {};
        uint32_t payloadGeneration {};
    };
    static constexpr uint32_t realtimeQueueCapacity = 256;
    std::array<RealtimeCommand, realtimeQueueCapacity> realtimeQueue {};
    std::atomic<uint32_t> realtimeWrite { 0 };
    std::atomic<uint32_t> realtimeRead { 0 };
    std::atomic_flag realtimeProducerLock = ATOMIC_FLAG_INIT;
    std::atomic<uint32_t> realtimeQueueOverflows { 0 };
    struct RealtimePayload {
        Cartridge cartridge;
        Controllers controllers;
        Tx816Tf1Engine::FunctionBank functionBank {};
        uint8_t data[161] {};
        uint8_t voiceSysex[156] {};
        std::shared_ptr<TuningState> tuning;
        int currentProgram = 0;
        int engineType = DEXED_ENGINE_MARKI;
        bool monoMode = false;
        std::atomic<bool> busy { false };
        uint32_t generation = 0;
    };
    std::array<RealtimePayload, Tx816RackState::numSlots> realtimePayloads;
    std::atomic<bool> realtimeReady { false };
    struct AudioSlotPublication {
        std::atomic<uint32_t> generation { 0 };
        std::atomic<int> program { 0 };
        std::atomic<int> engineType { DEXED_ENGINE_MARKI };
        std::atomic<bool> monoMode { false };
        std::atomic<int> keyLow { 0 };
        std::atomic<int> keyHigh { 127 };
        std::atomic<float> meter { 0.0f };
    };
    std::array<AudioSlotPublication, Tx816RackState::numSlots> audioPublication;
    struct EditorSlotSnapshot {
        std::atomic_flag busy = ATOMIC_FLAG_INIT;
        std::atomic<uint32_t> generation { 0 };
        Cartridge cartridge;
        Controllers controllers;
        Tx816Tf1Engine::FunctionBank functionBank {};
        uint8_t data[161] {};
        int engineType = DEXED_ENGINE_MARKI;
        bool monoMode = false;
    };
    std::array<EditorSlotSnapshot, Tx816RackState::numSlots> editorSnapshots;

    bool enqueueRealtimeCommand(RealtimeCommand command) noexcept;
    bool enqueueCartridgeCommand(uint8_t slot, const Cartridge& cartridge) noexcept;
    bool enqueueCloneCommand(uint8_t sourceSlot, uint8_t destinationSlot) noexcept;
    bool enqueueVoiceCommand(uint8_t slot, const uint8_t* voice) noexcept;
    bool enqueueTuningCommand(uint8_t slot, std::shared_ptr<TuningState> tuning) noexcept;
    bool enqueueStateSnapshot(uint8_t slot, const Tx816Tf1Engine& source) noexcept;
    void consumeRealtimeCommands() noexcept;
    void applyRealtimeCommand(const RealtimeCommand& command) noexcept;
    void publishAudioSlot(uint8_t slot, const Tx816Tf1Engine& engine) noexcept;
    void applyPublishedAudioState();

    static const int MAX_ACTIVE_NOTES = 128;
    ProcessorVoice voices[MAX_ACTIVE_NOTES];
    int currentNote;

    // The original DX7 had one single LFO. Later units had an LFO per note.
    Lfo lfo;

    bool sustain;
    bool monoMode;
    
    // Extra buffering for when GetSamples wants a buffer not a multiple of N
    float extra_buf[N];
    int extra_buf_size;

    int currentProgram;
    
    /**
     * The last time the state was save, to be able to bypass a VST host bug.
     */
    long lastStateSave;
    
    /**
     * Plugin fx (the filter)
     */
    PluginFx fx;

    /**
     * This flag is used in the audio thread to know if the voice has changed
     * and needs to be updated.
     */
    bool refreshVoice;
    bool normalizeDxVelocity;
    bool sendSysexChange;
    
    void processMidiMessage(const MidiMessage *msg);
    void keydown(uint8_t chan, uint8_t pitch, uint8_t velo);
    void keyup(uint8_t, uint8_t pitch, uint8_t velo);
    
    /**
     * this is called from the Audio thread to tell
     * to update the UI / hostdata 
     */
    void handleAsyncUpdate() override;
    void initCtrl();

	MidiMessage* nextMidi,*midiMsg;
	bool hasMidiMessage;
    int midiEventPos;
	bool getNextEvent(MidiBuffer::Iterator* iter,const int samplePos);
    
    void handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) override;
    uint32_t engineType;
    
    FmCore engineMsfa;
    EngineMkI engineMkI;
    EngineOpl engineOpl;

    void resolvAppDir();
    
    void unpackOpSwitch(char packOpValue);
    void packOpSwitch();
    void syncProcessorToSelectedTf1();

    float zoomFactor = 1;
    std::array<std::unique_ptr<Tx816Tf1Engine>, Tx816RackState::numSlots> tx816Tf1Engines;
    AudioBuffer<float> tx816SlotBuffer;
    std::array<MidiBuffer, Tx816RackState::numSlots> routedMidiBuffers;
    MidiBuffer performanceMidi;
    MidiBuffer guiKeyboardMidi;
    std::array<bool, Tx816RackState::numSlots> slotWasRendering {};
    bool previousRackPower = true;

public :
    void syncSelectedTf1ToProcessor();
    // in MIDI units (0x4000 is neutral)
    Controllers controllers;
    StringArray programNames;
    Cartridge currentCart;
    uint8_t data[161];

    SysexComm sysexComm;
    VoiceStatus voiceStatus;
    Tx816RackState tx816Rack;
    File activeFileCartridge;
    
    bool forceRefreshUI;
    float vuSignal;
    double vuDecayFactor = 0.999361; // (for 48 kHz sampling rate)
    bool showKeyboard;
    int getEngineType();
    void setEngineType(int rs);
    void setTx816SelectedSlot(int slot);
    void handleTx816SlotAction(int slot, int action);
    void setTx816SlotProgram(int slot, int program);
    void loadTx816SlotCartridge(int slot, File file);
    void setTx816SlotPan(int slot, float pan);
    void setTx816SlotVolume(int slot, float volume);
    void setTx816SlotTune(int slot, float cents);
    void cloneTx816Slot(int sourceSlot, int destSlot);
    void unloadTx816Slot(int slot);
    void loadTx816GlobalStack(int program);
    // Rack limiter state: stereo-linked gain, instant attack, smooth release.
    float limiterGain = 1.0f;
    // On-screen keyboard velocity (1..127) and touch mode (velocity from the
    // vertical click position on the key).
    int tx816KeyboardVelocity = 100;
    // Name of the master preset last loaded (shown in the MASTER PRESET field)
    // and whether the mixer was edited since; per-slot TF1 preset names.
    String tx816MasterPresetName;
    bool tx816MasterPresetEdited = false;
    std::array<String, Tx816RackState::numSlots> tx816ModulePresetNames;
    bool tx816KeyboardTouch = false;
    float limiterReleaseCoeff = 0.9995f;
    void loadTx816BuiltinRackPreset(int presetIndex, int program);
    static int getNumTx816BuiltinRackPresets();
    static String getTx816BuiltinRackPresetName(int index);
    static String getTx816BuiltinRackPresetCategory(int index);
    void setTx816SlotReverb(int slot, bool enabled);
    // TF1 hardware model on every module (default on); off = MiniDexed reference path.
    void setTx816HardwareModel(bool enabled);
    void setTx816RackReverb(bool enabled);
    File getTx816PresetDirectory(bool rackPreset) const;
    bool exportTx816RackPreset(const File& file);
    bool importTx816RackPreset(const File& file);
    bool applyTx816RackPresetXml(const XmlElement& preset);
    bool exportTx816ModulePreset(int slot, const File& file);
    bool importTx816ModulePreset(int slot, const File& file);
    
    HashMap<int, Ctrl*> mappedMidiCC;
    
    Array<Ctrl*> ctrl;

    OperatorCtrl opCtrl[6];
    std::unique_ptr<CtrlDX> pitchEgRate[4];
    std::unique_ptr<CtrlDX> pitchEgLevel[4];
    std::unique_ptr<CtrlDX> pitchModSens;
    std::unique_ptr<CtrlDX> algo;
    std::unique_ptr<CtrlDX> oscSync;
    std::unique_ptr<CtrlDX> feedback;
    std::unique_ptr<CtrlDX> lfoRate;
    std::unique_ptr<CtrlDX> lfoDelay;
    std::unique_ptr<CtrlDX> lfoAmpDepth;
    std::unique_ptr<CtrlDX> lfoPitchDepth;
    std::unique_ptr<CtrlDX> lfoWaveform;
    std::unique_ptr<CtrlDX> lfoSync;
    std::unique_ptr<CtrlDX> transpose;

    std::unique_ptr<CtrlFloat> fxCutoff;
    std::unique_ptr<CtrlFloat> fxReso;
    std::unique_ptr<CtrlFloat> output;
    std::unique_ptr<Ctrl> tune;
    std::unique_ptr<Ctrl> monoModeCtrl;

    void loadCartridge(Cartridge &cart);
    void setDxValue(int offset, int v);

    //==============================================================================
    DexedAudioProcessor();
    ~DexedAudioProcessor();

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void processBlock (AudioSampleBuffer& buffer, MidiBuffer& midiMessages) override;
    void panic();
    bool isMonoMode() {
        return monoMode;
    }
    void setMonoMode(bool mode);
    
    void copyToClipboard(int srcOp);
    void pasteOpFromClipboard(int destOp);
    void pasteEnvFromClipboard(int destOp);
    void sendCurrentSysexProgram();
    void sendCurrentSysexCartridge();
    void sendSysexCartridge(File cart);
    
    //==============================================================================
    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;
    void updateUI();
    bool peekVoiceStatus();
    int updateProgramFromSysex(const uint8 *rawdata);
    void setupStartupCart();
    
    //==============================================================================
    const String getName() const override;
    int getNumParameters() override;
    float getParameter (int index) override;
    void setParameter (int index, float newValue) override;
    const String getParameterName (int index) override;
    const String getParameterText (int index) override;
    String getParameterID (int index) override;

    const String getInputChannelName (int channelIndex) const override;
    const String getOutputChannelName (int channelIndex) const override;
    bool isInputChannelStereoPair (int index) const override;
    bool isOutputChannelStereoPair (int index) const override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool silenceInProducesSilenceOut() const override;
    double getTailLengthSeconds() const override;

    //==============================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const String getProgramName (int index) override;
    void changeProgramName(int index, const String& newName) override;
    void resetToInitVoice() ;
    // Installs an unpacked 155-byte voice into the selected TF1: through the
    // realtime queue while audio runs, directly otherwise. Keeps the
    // processor's editor copy (data/controllers) in step.
    bool loadVoiceIntoSelectedTf1(const uint8_t* voice155);
    
    //==============================================================================
    void getStateInformation (MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    
    // this is kept up to date with the midi messages that arrive, and the UI component
    // registers with it so it can represent the incoming messages
    MidiKeyboardState keyboardState;
    void unbindUI();

    void loadPreference();
    void savePreference();
    
    static File dexedAppDir;
    static File dexedCartDir;

    Value lastCCUsed;
    int lastActiveVoice = 0;

    MTSClient *mtsClient;
    std::shared_ptr<TuningState> synthTuningState;

    // holds the previous working tuning state;
    // used to restore tuning state when there was a problem 
    // with loading/applying a new .SCL and/or .KBM file 
    std::shared_ptr<TuningState> synthTuningStateLast;

    // Prompt for a file
    void applySCLTuning();
    void applyKBMMapping();

    // Load a file
    void applySCLTuning(File sclf);
    void applyKBMMapping(File kbmf);

    // Load from text
    void applySCLTuning(std::string scld);
    void applyKBMMapping(std::string kbmd);
    
    void retuneToStandard();
    void resetTuning(std::shared_ptr<TuningState> t);
    int tuningTranspositionShift();
    
    std::string currentSCLData = "";
    std::string currentKBMData = "";
    void setZoomFactor(float factor);
    float getZoomFactor() {
        return zoomFactor;
    }    
private:
    int chooseNote(uint8_t pitch);
    int32_t nextKeydownSeq;;
    //==============================================================================
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DexedAudioProcessor)

};

#endif  // PLUGINPROCESSOR_H_INCLUDED
